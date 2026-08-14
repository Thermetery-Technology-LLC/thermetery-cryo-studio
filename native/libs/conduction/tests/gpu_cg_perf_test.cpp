// ============================================================================================
// gpu_cg_perf_test.cpp (label gpu) — the D-N6 perf gate: ≤ 2 ms per CG iteration @ ~500k
// active cells, measured with GPU timestamp queries over whole 50-iteration chunks, warm-up
// chunk excluded. The measured number is PRINTED (and parsed into the gate report by
// scripts/native/run-gpu-gates.ps1).
//
// Synthetic problem: a fully solid 100×100×50 slab (exactly 500,000 active unknowns), Robin
// top face, uniform bottom load. tolerance 1e-12 with maxIterations 300 ⇒ exactly 6 chunks
// (no convergence exit) — 1 warm-up + 5 measured.
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <string>

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::acquireGpuBackendOrSkip;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

ConductionProblem slab500k() {
  const int64_t nx = 100, ny = 100, nz = 50;  // 500,000 cells, all solid ⇒ all active
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid.assign(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 200.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      prob.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      prob.neumann.push_back({i + nx * j, perCell});
    }
  }
  prob.tolerance = 0.0;     // relRes ≤ 0 is impossible — a fixed-300-iteration bandwidth rig
                            // BY CONSTRUCTION, whatever the preconditioner (1e-12 was merely
                            // unreachable for Jacobi; Chebyshev would exit early and break
                            // the chunk-count assertions below)
  prob.maxIterations = 300; // 6 chunks of K = 50
  return prob;
}

}  // namespace

int main() {
  try {
    std::unique_ptr<vk::GpuBackend> gpu = acquireGpuBackendOrSkip();
    if (!gpu->context().timestampsValid()) {
      std::printf("[gpu] SKIP: compute queue has no timestamp support (cannot measure)\n");
      return 125;  // ctest SKIP_RETURN_CODE
    }

    const ConductionProblem prob = slab500k();
    const ConductionSolution sol = gpu->solve(prob);
    check(gpu->fallbackReason().empty(), "GPU ran on-device", gpu->fallbackReason());
    // Convergence is NOT expected (tolerance 1e-12); the perf gate only needs full chunks.
    const vk::GpuSolveStats& stats = gpu->lastStats();
    check(sol.iterations == 300 && stats.iterations == 300,
          "exactly 300 chunk-quantized iterations ran",
          "sol=" + std::to_string(sol.iterations) + " stats=" + std::to_string(stats.iterations));
    check(stats.chunkMs.size() == static_cast<size_t>(stats.chunks) && stats.chunks == 6,
          "timestamped all 6 chunks",
          "chunks=" + std::to_string(stats.chunks) +
              " timed=" + std::to_string(stats.chunkMs.size()));

    // Warm-up chunk excluded; mean over the remaining chunks.
    double sum = 0.0;
    for (size_t i = 1; i < stats.chunkMs.size(); ++i) sum += stats.chunkMs[i];
    const double meanChunkMs = sum / static_cast<double>(stats.chunkMs.size() - 1);
    const double msPerIter = meanChunkMs / static_cast<double>(vk::kChunkIterations);

    // Nominal per-PRECONDITIONED-iteration traffic model (bytes/cell): stencil 48 + dot1_pq 16
    // + update_xr 48 + update_p 24 + Chebyshev apply [cheb_init 24 + (k−1)·cheb_step 40 +
    // cheb_dot1 16] = 176 + 40·(k−1) → 256 at the frozen k = 3 (gather reads cache-served;
    // was 160 with the fused Jacobi precond_dot1). Effective-bandwidth ESTIMATE only —
    // printed, not gated; the ≤ 2.0 ms gate is per preconditioned iteration.
    const double nCells = 500000.0;
    const double gbPerSec = (256.0 * nCells) / (msPerIter * 1e-3) / 1e9;

    std::printf("[gpu] perf: chunks ms:");
    for (size_t i = 0; i < stats.chunkMs.size(); ++i)
      std::printf(" %.3f%s", stats.chunkMs[i], i == 0 ? " (warm-up, excluded)" : "");
    std::printf("\n");
    std::printf("[gpu] perf ms/iter=%.4f (gate <= 2.0) @ 500000 cells; est. effective bandwidth "
                "%.1f GB/s (160 B/cell/iter model)\n",
                msPerIter, gbPerSec);
    check(msPerIter <= 2.0, "mean per-iteration GPU time <= 2 ms @ 500k cells",
          "measured " + std::to_string(msPerIter) + " ms/iter");
  } catch (const std::exception& ex) {
    fail("gpu_cg_perf_test threw", ex.what());
  }
  return exitCode();
}
