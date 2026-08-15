// ============================================================================================
// conduction_assembly_cache_test.cpp (label cpu) — the AssemblyCache byte-identity gate.
//
// The topology/value split in assemble.cpp promises: for EVERY problem, AssemblyCache::assemble
// produces the bit-identical AssembledSystem the free assemble() produces, whether the call
// hits or misses the topology snapshot. This suite drives one cache through value-only changes
// (Robin h/Tf, Neumann Q, warm start, E9 mass term — must REUSE topology), topology changes
// (h→0 pattern, face set, solid mask — must REBUILD), and the uncacheable negative-h path
// (must BYPASS without evicting), asserting bit equality against a fresh assemble() each time.
// Topology reuse/rebuild is observed structurally: the shared nbTable/active pointers.
// A final end-to-end case solves through CpuBackend (which owns a cache) twice with different
// Robin values and asserts byte-identical T[] versus the cache-free solveConduction().
// ============================================================================================
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "assemble.hpp"
#include "cryo/conduction.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// Fixed 24×18×5 box: checkerboard interior voids (renumbering), an ISOLATED 2×2×1 island in a
// corner with no Robin coupling (component exclusion), top-face Robin, two Neumann sources.
ConductionProblem makeProblem() {
  const int64_t nx = 24, ny = 18, nz = 5;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  // Built mutably, then FROZEN into the problem (conduction.hpp's frozen-after-handoff rule).
  std::vector<uint8_t> solid(static_cast<size_t>(total), 1);

  // Interior voids on layer 2 (fixed pattern).
  for (int64_t j = 3; j < ny - 3; j += 5) {
    for (int64_t i = 3; i < nx - 3; i += 7) {
      solid[static_cast<size_t>(i + nx * j + nxny * 2)] = 0;
    }
  }
  // Isolate a 2×2 island at the -x/-y corner of the bottom layer: sever it with a void moat.
  for (int64_t j = 0; j <= 2; ++j)
    for (int64_t i = 0; i <= 2; ++i)
      if (i == 2 || j == 2)
        for (int64_t kk = 0; kk < nz; ++kk)
          solid[static_cast<size_t>(i + nx * j + nxny * kk)] = 0;

  // Top-face Robin over every solid top cell EXCEPT the island columns (island stays uncoupled).
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      if (i < 2 && j < 2) continue;
      const int64_t idx = i + nx * j + nxny * (nz - 1);
      if (solid[static_cast<size_t>(idx)] == 1) prob.robin.push_back({idx, 4200.0, 250.0});
    }
  }
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  // Two Neumann sources: one on the coupled body, one ON THE ISLAND (excludedPower path).
  prob.neumann.push_back({5 + nx * 5, 180.0});
  prob.neumann.push_back({0, 20.0});
  prob.tolerance = 1e-8;
  prob.maxIterations = 5000;
  return prob;
}

bool bitsEqual(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}
bool sameDouble(double a, double b) {  // bit equality incl. ±0/NaN distinction
  return std::memcmp(&a, &b, sizeof(double)) == 0;
}

// Bit-exact comparison of two assembled systems (both non-early-out or both early-out).
void checkSystemsEqual(const AssembledSystem& got, const AssembledSystem& want,
                       const std::string& what) {
  check(got.earlyOut == want.earlyOut, what + ": earlyOut agrees");
  if (got.earlyOut || want.earlyOut) {
    check(got.solution.ok == want.solution.ok, what + ": early solution.ok");
    check(got.solution.error == want.solution.error, what + ": early solution.error");
    check(got.solution.excludedSolidCells == want.solution.excludedSolidCells,
          what + ": early excludedSolidCells");
    check(sameDouble(got.solution.excludedPower, want.solution.excludedPower),
          what + ": early excludedPower");
    check(got.solution.T.size() == want.solution.T.size(), what + ": early T length");
    return;
  }
  check(got.n == want.n, what + ": n");
  check(sameDouble(got.G, want.G), what + ": G");
  check(bitsEqual(got.diag, want.diag), what + ": diag bits");
  check(bitsEqual(got.b, want.b), what + ": b bits");
  check(bitsEqual(got.x0, want.x0), what + ": x0 bits");
  check(got.nbTable && want.nbTable && *got.nbTable == *want.nbTable, what + ": nbTable");
  check(got.active && want.active && *got.active == *want.active, what + ": active");
  check(got.excludedSolidCells == want.excludedSolidCells, what + ": excludedSolidCells");
  check(sameDouble(got.excludedPower, want.excludedPower), what + ": excludedPower");
}

}  // namespace

int main() {
  AssemblyCache cache;
  const ConductionProblem base = makeProblem();

  // (1) Cold call equals the free function; a repeat call REUSES the topology.
  AssembledSystem a1 = cache.assemble(base);
  checkSystemsEqual(a1, assemble(base), "cold");
  check(a1.excludedSolidCells > 0, "fixture exercises component exclusion");
  AssembledSystem a2 = cache.assemble(base);
  checkSystemsEqual(a2, assemble(base), "repeat");
  check(a2.nbTable.get() == a1.nbTable.get(), "repeat reuses the nbTable snapshot");
  check(a2.active.get() == a1.active.get(), "repeat reuses the active snapshot");

  // (2) Value-only changes must HIT: h scale, Tf shift, Neumann power, warm start, mass term.
  {
    ConductionProblem p = base;
    for (auto& f : p.robin) f.h *= 1.7;
    for (auto& f : p.robin) f.Tf += 3.25;
    p.neumann[0].Q = 240.5;
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "h/Tf/Q values moved");
    check(got.nbTable.get() == a1.nbTable.get(), "value change reuses topology");
  }
  {
    ConductionProblem p = base;
    std::vector<double> warm(static_cast<size_t>(p.nx * p.ny * p.nz), 260.0);
    warm[100] = std::numeric_limits<double>::quiet_NaN();  // non-finite entries skipped
    p.initialT = std::make_shared<const std::vector<double>>(std::move(warm));
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "warm start");
    check(got.nbTable.get() == a1.nbTable.get(), "warm start reuses topology");
  }
  {
    ConductionProblem p = base;
    p.rhoCp = 3.4e6;
    p.dt = 0.05;
    p.prevT = std::make_shared<const std::vector<double>>(
        static_cast<size_t>(p.nx * p.ny * p.nz), 255.0);
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "E9 mass term");
    check(got.nbTable.get() == a1.nbTable.get(), "mass term reuses topology");
  }

  // (3) Topology changes must MISS and still match the free function.
  {
    ConductionProblem p = base;
    p.robin[4].h = 0.0;  // the h==0 pattern is part of the key
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "h vanished on one face");
    check(got.nbTable.get() != a1.nbTable.get(), "h→0 rebuilds topology");
  }
  {
    ConductionProblem p = base;
    p.robin.pop_back();
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "face dropped");
  }
  {
    // Review finding: a subnormal h whose h·area product underflows to exactly 0.0 excludes
    // like h == 0, so it must key like h == 0 — both directions of the transition are misses.
    ConductionProblem sub = base;
    sub.robin[3].h = 5e-320;  // area = 1e-6 ⇒ h·area < DBL_TRUE_MIN ⇒ exactly 0.0
    AssembledSystem primed = cache.assemble(base);
    AssembledSystem gotSub = cache.assemble(sub);
    checkSystemsEqual(gotSub, assemble(sub), "subnormal h (product underflows)");
    check(gotSub.nbTable.get() != primed.nbTable.get(), "subnormal h rebuilds topology");
    AssembledSystem gotBack = cache.assemble(base);  // the review's exact scenario, reversed
    checkSystemsEqual(gotBack, assemble(base), "normal h after subnormal prime");
    check(gotBack.nbTable.get() != gotSub.nbTable.get(),
          "returning to normal h rebuilds topology (no stale exclusion verdict)");
  }
  {
    ConductionProblem p = base;
    // The mask is frozen once shared, so a topology-moving edit forks a NEW buffer — which is
    // exactly what a real producer does. (`base` keeps its own, unchanged.)
    std::vector<uint8_t> moved = *base.solid;
    moved[static_cast<size_t>(10 + p.nx * 9 + p.nx * p.ny * 1)] = 0;
    p.solid = std::make_shared<const std::vector<uint8_t>>(std::move(moved));
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "solid mask moved");
  }
  {
    // The CONTENT-COMPARE HIT branch: a DIFFERENT buffer carrying the SAME bytes must still
    // hit. This is the case the pointer-identity fast path must not swallow — every steady
    // producer (the couple/bath/flooded Picard ladders) rebuilds its mask on each solve, so
    // their topology reuse rides entirely on this branch, not on identity.
    AssembledSystem primed = cache.assemble(base);  // re-prime after the mask-moved miss above
    ConductionProblem p = base;
    p.solid = std::make_shared<const std::vector<uint8_t>>(*base.solid);  // same bytes, new buffer
    check(p.solid.get() != base.solid.get(),
          "content-hit case really does present a distinct buffer");
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "distinct buffer, identical mask bytes");
    check(got.nbTable.get() == primed.nbTable.get(),
          "identical mask bytes through a DIFFERENT pointer still HIT the topology snapshot");
  }

  // (4) Negative h: bit-equal via BYPASS, and the stored snapshot is NOT evicted.
  {
    AssembledSystem re = cache.assemble(base);  // re-prime with the base topology
    ConductionProblem p = base;
    p.robin[0].h = -5.0;
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "negative h");
    AssembledSystem back = cache.assemble(base);
    check(back.nbTable.get() == re.nbTable.get(), "negative-h call did not evict the snapshot");
    checkSystemsEqual(back, assemble(base), "post-bypass hit");
  }

  // (5) Early-outs through the cache: no Robin faces; all components excluded.
  {
    ConductionProblem p = base;
    p.robin.clear();
    checkSystemsEqual(cache.assemble(p), assemble(p), "no Robin faces");
  }
  {
    ConductionProblem p = base;
    for (auto& f : p.robin) f.h = 0.0;  // every component's ΣhA is 0 → all excluded
    AssembledSystem got = cache.assemble(p);
    checkSystemsEqual(got, assemble(p), "all components excluded");
    check(got.earlyOut, "all-zero h reaches the n==0 early-out");
  }

  // (6) End-to-end: a caching CpuBackend matches the cache-free solveConduction bit for bit
  // across a value-moved pair (the Picard-rung shape).
  {
    std::unique_ptr<ConductionBackend> be = makeConductionBackend(BackendPreference::Cpu);
    ConductionProblem p2 = base;
    for (auto& f : p2.robin) f.h *= 0.6;
    const ConductionSolution s1 = be->solve(base, 4);
    const ConductionSolution s2 = be->solve(p2, 4);  // topology cache hit
    const ConductionSolution r1 = solveConduction(base, 4);
    const ConductionSolution r2 = solveConduction(p2, 4);
    check(s1.ok && s2.ok && r1.ok && r2.ok, "end-to-end solves converge");
    check(bitsEqual(s1.T, r1.T), "backend(1) T bits == solveConduction(1)");
    check(bitsEqual(s2.T, r2.T), "backend(2, cache hit) T bits == solveConduction(2)");
    check(s1.iterations == r1.iterations && s2.iterations == r2.iterations,
          "iteration counts agree");
  }

  return exitCode();
}
