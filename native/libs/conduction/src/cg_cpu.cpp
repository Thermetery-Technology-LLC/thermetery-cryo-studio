// ============================================================================================
// cg_cpu.cpp — deterministic threaded Jacobi-PCG (D-N5), the CPU-f64 conduction solver.
//
// Preserves the arithmetic of the fdm.ts CG loop (applyA, the convergence tests, the
// CG-breakdown guard, the iteration accounting), with deterministic threading and fused passes:
//
//   * Reduction shape is FIXED and thread-count-INDEPENDENT (D-N5). Every reduction over the
//     n active unknowns is computed as exactly K = 256 contiguous blocks; block b covers
//       [ b·ceil(n/K), min(n, (b+1)·ceil(n/K)) ).
//     Each block's partial is summed SEQUENTIALLY in ascending index order (matching the TS
//     `for (i=0..n) s += a[i]*b[i]` association within the block), and the 256 partials are
//     combined by a FIXED binary tree on the CALLING thread. The thread pool only decides which
//     thread evaluates which block; that choice cannot affect any bit because the per-block
//     summation order and the final tree are constants of n alone.
//
//     Because K = 256 and the block boundaries are `b·ceil(n/K)`, the set of block partials —
//     their count (256), their [begin,end) ranges, and the sequential sum inside each — is a
//     pure function of n. It does NOT depend on threadCount. Running with 1, 8, or 16 threads
//     partitions the SAME 256 blocks across workers differently but computes each block's
//     partial identically and combines them with the identical tree ⇒ byte-identical scalars.
//
//   * Elementwise ops (x += αp; r −= αq; z = r/diag; p = z + βp; b − q) are statically
//     partitioned into contiguous slices; each element is a pure function of its own index, so
//     any partition yields identical bytes.
//
// This file contains no wall-clock reads, no pseudo-random draws, and no stochastic headers —
// nothing that could perturb the bit-for-bit result (determinism rulebook + the grep-guard).
// ============================================================================================
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // HeapValidate — the CRYO_CG_VALIDATE deep-diagnosis mode only
#endif

#include "assemble.hpp"
#include "cg_cpu.hpp"
#include "cpu_threads.hpp"
#include "cryo/conduction.hpp"
#include "thread_pool.hpp"

namespace cryo::conduction {

namespace {

// Fixed reduction fan-out (D-N5). MUST be a power of two so the combine tree is exact-shaped.
constexpr int64_t kBlocks = 256;

// ---- corruption tripwire (crash-20260810-063346) --------------------------------------------
// A wild write into the LIVE neighbor table sent the stencil kernel chasing input[1506540]
// with n = 1501460 — an access violation on a pool worker, i.e. the reported in-app crash.
// The table is immutable after assembly by construction, so any out-of-range entry means
// memory corruption; validating turns that crash into a clean solver error that names the
// evidence. Pure int reads — no FP, byte-identical results for healthy solves.
constexpr int64_t kValidateStrideIters = 50;

/// CRYO_CG_VALIDATE=1 → validate EVERY iteration and walk the process heap too (diagnosis
/// mode for hunting the writer; off by default — the shipped cadence is every 50 iterations).
bool deepValidateEnabled() {
  static const bool enabled = std::getenv("CRYO_CG_VALIDATE") != nullptr;
  return enabled;
}

/// Deep-mode heap walk: false ⇒ the Win32 heap itself reports corruption.
bool processHeapHealthy() {
#ifdef _WIN32
  return HeapValidate(GetProcessHeap(), 0, nullptr) != 0;
#else
  return true;
#endif
}

std::string nbCorruptionError(int64_t badIdx, int32_t badValue, int64_t n, int64_t iteration) {
  return "conduction neighbor table corrupted (entry " + std::to_string(badIdx) + " = " +
         std::to_string(badValue) + ", valid domain [-1, " + std::to_string(n) +
         ")) detected at iteration " + std::to_string(iteration) +
         " — memory corruption; solve refused instead of crashing";
}

// The [begin,end) range of reduction block b over n elements. Pure function of (n, b).
struct BlockRange {
  int64_t begin;
  int64_t end;
};
inline BlockRange blockRange(int64_t n, int64_t b) {
  const int64_t chunk = (n + kBlocks - 1) / kBlocks;  // ceil(n/K)
  int64_t begin = b * chunk;
  int64_t end = begin + chunk;
  if (begin > n) begin = n;
  if (end > n) end = n;
  return {begin, end};
}

// Combine 256 partials with a fixed binary tree (pairwise, log2(256)=8 levels). Deterministic
// and independent of how the partials were produced. Runs on the calling thread only.
double combineTree(std::array<double, kBlocks>& part) {
  int64_t width = kBlocks;
  while (width > 1) {
    const int64_t half = width / 2;
    for (int64_t i = 0; i < half; i++) part[static_cast<size_t>(i)] += part[static_cast<size_t>(i + half)];
    width = half;
  }
  return part[0];
}

// dot(a,b) over n elements with the fixed-block/fixed-tree reduction. `pool.parallelFor` maps
// the 256 blocks onto workers; each block sums its own [begin,end) in ascending order.
double dotReduce(ThreadPool& pool, const double* a, const double* bb, int64_t n) {
  std::array<double, kBlocks> part{};  // value-initialized to 0.0
  pool.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double s = 0.0;
      for (int64_t i = rng.begin; i < rng.end; ++i) s += a[i] * bb[i];
      part[blk] = s;
    }
  });
  return combineTree(part);
}

// q = A·p : matrix-free 7-point stencil. Statically partitioned over rows; each row is
// independent. `s = diag[m]*p[m]; for each active neighbor s -= G*p[nb]` — the fdm.ts applyA.
void applyA(ThreadPool& pool, const double* input, double* out, const double* diag,
            const int32_t* nbTable, double G, int64_t n, const double* Gf = nullptr) {
  if (Gf != nullptr) {
    // E13/P1 (D-E13-6): the per-face operator — the same stencil with Gf[base+d] in place of G.
    // A separate loop so the scalar path below keeps its exact codegen and bits.
    pool.parallelFor(static_cast<std::size_t>(n), [&](std::size_t begin, std::size_t end) {
      for (std::size_t mm = begin; mm < end; ++mm) {
        const int64_t m = static_cast<int64_t>(mm);
        double s = diag[m] * input[m];
        const int64_t base = m * 6;
        for (int d = 0; d < 6; d++) {
          const int32_t nb = nbTable[base + d];
          if (nb >= 0) s -= Gf[base + d] * input[nb];
        }
        out[m] = s;
      }
    });
    return;
  }
  pool.parallelFor(static_cast<std::size_t>(n), [&](std::size_t begin, std::size_t end) {
    for (std::size_t mm = begin; mm < end; ++mm) {
      const int64_t m = static_cast<int64_t>(mm);
      double s = diag[m] * input[m];
      const int64_t base = m * 6;
      for (int d = 0; d < 6; d++) {
        const int32_t nb = nbTable[base + d];
        if (nb >= 0) s -= G * input[nb];
      }
      out[m] = s;
    }
  });
}

// q = A*p and p*q partials in one dispatch. Block boundaries and the order of each partial
// are exactly dotReduce's, while each stencil row keeps applyA's face order. The scalar and
// per-face instantiations stay separate so the scalar operator never reads Gf.
template <bool PerFace>
double applyAAndDot(ThreadPool& pool, const double* input, double* out, const double* diag,
                    const int32_t* nbTable, double G, int64_t n, const double* Gf) {
  std::array<double, kBlocks> part{};
  pool.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double sum = 0.0;
      for (int64_t m = rng.begin; m < rng.end; ++m) {
        double s = diag[m] * input[m];
        const int64_t base = m * 6;
        for (int d = 0; d < 6; d++) {
          const int32_t nb = nbTable[base + d];
          if (nb >= 0) {
            if constexpr (PerFace) {
              s -= Gf[base + d] * input[nb];
            } else {
              s -= G * input[nb];
            }
          }
        }
        out[m] = s;
        sum += input[m] * out[m];
      }
      part[blk] = sum;
    }
  });
  return combineTree(part);
}

struct ResidualDots {
  double rr;
  double rz;
};

// Update x/r, form z, and compute the two INDEPENDENT dot products in one dispatch. Each
// accumulator sees the same ascending indices and combine tree as its former dotReduce call.
// z is scratch: computing it on the terminating iteration does not change the returned result.
ResidualDots updateResidualAndDots(ThreadPool& pool, double* x, double* r, double* z,
                                    const double* p, const double* q, const double* diag,
                                    double alpha, int64_t n) {
  std::array<double, kBlocks> rrPart{};
  std::array<double, kBlocks> rzPart{};
  pool.parallelFor(static_cast<std::size_t>(kBlocks), [&](std::size_t blkBegin, std::size_t blkEnd) {
    for (std::size_t blk = blkBegin; blk < blkEnd; ++blk) {
      const BlockRange rng = blockRange(n, static_cast<int64_t>(blk));
      double rr = 0.0;
      double rz = 0.0;
      for (int64_t m = rng.begin; m < rng.end; ++m) {
        x[m] += alpha * p[m];
        r[m] -= alpha * q[m];
        rr += r[m] * r[m];
        z[m] = r[m] / diag[m];
        rz += r[m] * z[m];
      }
      rrPart[blk] = rr;
      rzPart[blk] = rz;
    }
  });
  return {combineTree(rrPart), combineTree(rzPart)};
}

// out[i] = a[i] + scale*b[i] over [0,n), statically partitioned.
void axpyInto(ThreadPool& pool, double* out, const double* a, double scale, const double* b,
              int64_t n) {
  pool.parallelFor(static_cast<std::size_t>(n), [&](std::size_t begin, std::size_t end) {
    for (std::size_t i = begin; i < end; ++i) out[i] = a[i] + scale * b[i];
  });
}

}  // namespace

int64_t firstBadNeighborEntry(const int32_t* nbTable, int64_t n) {
  const int64_t len = n * 6;
  for (int64_t i = 0; i < len; ++i) {
    const int32_t nb = nbTable[i];
    if (nb < -1 || nb >= n) return i;
  }
  return -1;
}

ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  ThreadPool& pool, CpuWorkspace& workspace,
                                  const SolveMonitor* monitor) {
  // Precondition (assemble() contract): a non-early-out system always carries its topology
  // arrays. Self-check instead of a blind deref — mirrors the GPU engine's entry guard.
  if (!A.active || !A.nbTable) {
    ConductionSolution failed;
    failed.excludedSolidCells = A.excludedSolidCells;
    failed.excludedPower = A.excludedPower;
    failed.ok = false;
    failed.T.assign(static_cast<size_t>(problem.nx * problem.ny * problem.nz),
                    std::numeric_limits<double>::quiet_NaN());
    failed.iterations = 0;
    failed.residual = std::numeric_limits<double>::quiet_NaN();
    failed.error = "assembled system is missing its topology arrays (active/nbTable)";
    return failed;
  }
  const int64_t total = !A.active->empty() ? static_cast<int64_t>(A.active->size())
                                           : problem.nx * problem.ny * problem.nz;
  const int64_t n = A.n;
  const double tolerance = problem.tolerance;
  const int64_t maxIterations = problem.maxIterations;
  const double G = A.G;
  const double* Gf = A.Gf.empty() ? nullptr : A.Gf.data();  // E13/P1: per-face operator iff set
  const double* diag = A.diag.data();
  const int32_t* nbTable = A.nbTable->data();

  // Reuse equal-size scratch, but release mismatched buffers before ANY fresh allocation.
  // Growing resize() geometrically otherwise retains almost twice the required capacity;
  // shrinking resize() would keep an earlier large solve's memory indefinitely. Scratch has
  // no state to preserve here, so allocation failure may leave valid empty/part-filled vectors:
  // a later solve resets them again. Releasing first also avoids old+new scratch allocation peaks.
  auto& x = workspace.x;
  auto& r = workspace.r;
  auto& z = workspace.z;
  auto& p = workspace.p;
  auto& q = workspace.q;
  const auto count = static_cast<size_t>(n);
  for (auto* buffer : std::array{&x, &r, &z, &p, &q}) {
    if (buffer->capacity() != count) std::vector<double>().swap(*buffer);
  }
  x.assign(A.x0.begin(), A.x0.end());  // explicit initial guess, including any supplied warm start
  r.resize(count);
  z.resize(count);
  p.resize(count);
  q.resize(count);

  ConductionSolution sol;
  sol.excludedSolidCells = A.excludedSolidCells;
  sol.excludedPower = A.excludedPower;

  // Corruption tripwire at solve entry (see the header note above). The mid-solve checks live
  // in the CG loop below on a 50-iteration cadence (every iteration under CRYO_CG_VALIDATE).
  const bool deepValidate = deepValidateEnabled();
  if (const int64_t bad = firstBadNeighborEntry(nbTable, n); bad >= 0) {
    ConductionSolution failed;
    failed.excludedSolidCells = A.excludedSolidCells;
    failed.excludedPower = A.excludedPower;
    failed.ok = false;
    failed.T.assign(static_cast<size_t>(total), std::numeric_limits<double>::quiet_NaN());
    failed.iterations = 0;
    failed.residual = std::numeric_limits<double>::quiet_NaN();
    failed.error = nbCorruptionError(bad, nbTable[bad], n, 0);
    return failed;
  }

  // finish(): scatter x back onto the full grid (NaN everywhere else) and package the result.
  const double kNaN = std::numeric_limits<double>::quiet_NaN();
  auto finish = [&](bool ok, int64_t iterations, double residual, std::string error) {
    sol.T.assign(static_cast<size_t>(total), kNaN);
    const std::vector<int32_t>& active = *A.active;
    for (int64_t idx = 0; idx < total; idx++) {
      const int32_t m = active[static_cast<size_t>(idx)];
      if (m >= 0) sol.T[static_cast<size_t>(idx)] = x[static_cast<size_t>(m)];
    }
    sol.ok = ok;
    sol.iterations = iterations;
    sol.residual = residual;
    sol.error = std::move(error);
    return sol;
  };

  const double bNorm = std::sqrt(dotReduce(pool, A.b.data(), A.b.data(), n));
  applyA(pool, x.data(), q.data(), diag, nbTable, G, n, Gf);
  // r = b − q, statically partitioned.
  pool.parallelFor(static_cast<std::size_t>(n), [&](std::size_t begin, std::size_t end) {
    for (std::size_t m = begin; m < end; ++m) r[m] = A.b[m] - q[m];
  });

  if (bNorm == 0.0) {
    // b = 0 → x = 0 is the exact solution (only when all Tf = 0 and no load).
    for (int64_t i = 0; i < n; i++) x[static_cast<size_t>(i)] = 0.0;
    return finish(true, 0, 0.0, std::string());
  }

  double relRes = std::sqrt(dotReduce(pool, r.data(), r.data(), n)) / bNorm;
  const double rel0 = relRes;
  // E19 run window: the monitor reads copies of scalars the loop already holds, on this thread,
  // after every parallel pass of the iteration has joined. Nothing it does flows back into the
  // iteration; a SolveCancelled it throws leaves through here with no result.
  const bool reporting = monitor != nullptr && static_cast<bool>(*monitor);
  auto report = [&](int64_t iteration, double residual) {
    SolveIteration state;
    state.iteration = iteration;
    state.maxIterations = maxIterations;
    state.initialResidual = rel0;
    state.residual = residual;
    state.tolerance = tolerance;
    (*monitor)(state);
  };
  sol.residualHistory.push_back(relRes);
  if (reporting) report(0, relRes);
  if (relRes <= tolerance) return finish(true, 0, relRes, std::string());

  // z = r/diag ; p = z
  pool.parallelFor(static_cast<std::size_t>(n), [&](std::size_t begin, std::size_t end) {
    for (std::size_t m = begin; m < end; ++m) {
      z[m] = r[m] / diag[m];
      p[m] = z[m];
    }
  });
  double rz = dotReduce(pool, r.data(), z.data(), n);

  int64_t it = 0;
  while (it < maxIterations) {
    it++;
    // Mid-solve corruption tripwire: cheap cadence shipped (0.7% of the stencil work), every
    // iteration + a Win32 heap walk under CRYO_CG_VALIDATE (the writer-hunting mode).
    if (deepValidate || it % kValidateStrideIters == 0) {
      if (const int64_t bad = firstBadNeighborEntry(nbTable, n); bad >= 0) {
        return finish(false, it, relRes, nbCorruptionError(bad, nbTable[bad], n, it));
      }
      // The heap walk is far costlier than the table scan — keep it on the 50-iteration
      // cadence even in deep mode (the per-iteration table scan is the fine-grained tell).
      if (deepValidate && it % kValidateStrideIters == 0 && !processHeapHealthy()) {
        return finish(false, it, relRes,
                      "process heap corruption detected at iteration " + std::to_string(it) +
                          " (CRYO_CG_VALIDATE HeapValidate failed)");
      }
    }
    const double pq = Gf ? applyAAndDot<true>(pool, p.data(), q.data(), diag, nbTable, G, n, Gf)
                         : applyAAndDot<false>(pool, p.data(), q.data(), diag, nbTable, G, n, Gf);
    if (!(pq > 0.0)) {
      return finish(false, it, relRes,
                    "CG breakdown at iteration " + std::to_string(it) + " (pᵀAp = " +
                        std::to_string(pq) + ")");
    }
    const double alpha = rz / pq;
    // The ordinary iteration uses three dispatches: stencil/dot, residual/dots, p update.
    const ResidualDots dots = updateResidualAndDots(pool, x.data(), r.data(), z.data(), p.data(),
                                                    q.data(), diag, alpha, n);
    relRes = std::sqrt(dots.rr) / bNorm;
    sol.residualHistory.push_back(relRes);
    if (reporting) report(it, relRes);
    if (relRes <= tolerance) return finish(true, it, relRes, std::string());
    const double rzNew = dots.rz;
    const double beta = rzNew / rz;
    // p = z + βp
    axpyInto(pool, p.data(), z.data(), beta, p.data(), n);
    rz = rzNew;
  }

  const double relResExp = relRes;
  return finish(false, it, relResExp,
                "CG did not converge in " + std::to_string(maxIterations) +
                    " iterations (relative residual " + std::to_string(relResExp) + ", target " +
                    std::to_string(tolerance) + ")");
}

ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  ThreadPool& pool, const SolveMonitor* monitor) {
  CpuWorkspace workspace;
  return solveAssembled(A, problem, pool, workspace, monitor);
}

ConductionSolution solveAssembled(const AssembledSystem& A, const ConductionProblem& problem,
                                  int threadCount, const SolveMonitor* monitor) {
  ThreadPool pool(static_cast<int>(resolveCpuThreadCount(threadCount, A.n)));
  CpuWorkspace workspace;
  return solveAssembled(A, problem, pool, workspace, monitor);
}

}  // namespace cryo::conduction
