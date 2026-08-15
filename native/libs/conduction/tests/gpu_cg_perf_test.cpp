// ============================================================================================
// gpu_cg_perf_test.cpp (label gpu) — the D-N6 perf gate: ≤ 2 ms per CG iteration @ ~500k
// active cells, measured with GPU timestamp queries over whole COARSE (50-iteration) chunks.
// The measured number is PRINTED (and parsed into the gate report by
// scripts/native/run-gpu-gates.ps1).
//
// Synthetic problem: a fully solid 100×100×50 slab (exactly 500,000 active unknowns), Robin
// top face, uniform bottom load. tolerance 0.0 with maxIterations 300 ⇒ no convergence exit
// under ANY preconditioner (relRes ≤ 0 needs an exactly-zero residual). Under the R3 two-tier
// default schedule that is exactly 10 chunks — 5 fine (10 iterations each, the first 50) + 5
// coarse (50 each) — totalling the same 300 iterations. The gate averages the COARSE chunks
// only, identified by stats.chunkIters (never by index arithmetic): they are the bandwidth
// measurement, and the fine prefix doubles as the warm-up the old rig excluded by hand.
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
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 200.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      prob.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      prob.neumann.push_back({i + nx * j, perCell});
    }
  }
  prob.tolerance = 0.0;     // relRes ≤ 0 requires an exactly-zero residual — unreachable at
                            // 500k cells, making this a fixed-300-iteration bandwidth rig
                            // whatever the preconditioner (1e-12 was merely unreachable for
                            // Jacobi; Chebyshev would exit early). Any early exit fails the
                            // iterations == 300 assertion below loudly, never silently.
  prob.maxIterations = 300; // two-tier default: 5 fine (10) + 5 coarse (50) chunks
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
    // Convergence is NOT expected (tolerance 0.0); the perf gate only needs full chunks.
    const vk::GpuSolveStats& stats = gpu->lastStats();
    check(sol.iterations == 300 && stats.iterations == 300,
          "exactly 300 chunk-quantized iterations ran",
          "sol=" + std::to_string(sol.iterations) + " stats=" + std::to_string(stats.iterations));
    // R3 two-tier default schedule: 5 fine chunks (10 iterations) then 5 coarse (50) — the
    // schedule-shape pin for this rig; the dedicated schedule gate is gpu_cg_chunk_test.
    check(stats.chunkMs.size() == static_cast<size_t>(stats.chunks) && stats.chunks == 10,
          "timestamped all 10 chunks (5 fine + 5 coarse)",
          "chunks=" + std::to_string(stats.chunks) +
              " timed=" + std::to_string(stats.chunkMs.size()));
    check(stats.chunkIters.size() == static_cast<size_t>(stats.chunks),
          "chunkIters records every chunk",
          "chunkIters=" + std::to_string(stats.chunkIters.size()));
    int64_t sumIters = 0;
    for (int64_t ci : stats.chunkIters) sumIters += ci;
    check(sumIters == 300, "chunkIters sums to the executed count",
          "sum=" + std::to_string(sumIters));

    // Mean over the COARSE chunks only (identified by chunkIters, never by index): they are
    // the bandwidth measurement; the fine prefix is the warm-up (it runs first by schedule).
    double sum = 0.0;
    int64_t coarseIters = 0;
    size_t coarse = 0;
    for (size_t i = 0; i < stats.chunkMs.size() && i < stats.chunkIters.size(); ++i) {
      if (stats.chunkIters[i] == vk::kChunkIterations) {
        sum += stats.chunkMs[i];
        coarseIters += stats.chunkIters[i];
        coarse++;
      }
    }
    check(coarse == 5, "5 coarse chunks measured", "coarse=" + std::to_string(coarse));
    const double msPerIter = sum / static_cast<double>(coarseIters);

    // Nominal per-PRECONDITIONED-iteration traffic model (bytes/cell): stencil 48 + dot1_pq 16
    // + update_xr 48 + update_p 24 + Chebyshev apply [cheb_init 24 + (k−1)·cheb_step 40 +
    // cheb_dot1 16] = 176 + 40·(k−1) → 256 at the frozen k = 3 (gather reads cache-served;
    // was 160 with the fused Jacobi precond_dot1). Effective-bandwidth ESTIMATE only —
    // printed, not gated; the ≤ 2.0 ms gate is per preconditioned iteration. The ONE constant
    // below feeds both the estimate and the printed label (run-gpu-gates.ps1 parses the label
    // into the gate report's bandwidthModel — they must never drift apart again). NOTE
    // (2026-08-14): the compiled default is now the multigrid V-cycle, whose traffic depends on
    // the achieved level shape (Σ_{l≥1} n_l), so no single B/cell/iter constant describes it.
    // The model below is deliberately kept as the CHEBYSHEV yardstick — a stable reference for
    // comparing runs — and is NOT the default path's traffic. The GATE is the measured
    // ms/iter ≤ 2.0, which is preconditioner-agnostic; only the printed estimate is affected.
    constexpr double kTrafficBytesPerCellIter = 256.0;  // 176 + 40·(kChebDegree − 1)
    const double nCells = 500000.0;
    const double gbPerSec = (kTrafficBytesPerCellIter * nCells) / (msPerIter * 1e-3) / 1e9;

    std::printf("[gpu] perf: chunks ms:");
    for (size_t i = 0; i < stats.chunkMs.size(); ++i)
      std::printf(" %.3f%s", stats.chunkMs[i],
                  (i < stats.chunkIters.size() && stats.chunkIters[i] != vk::kChunkIterations)
                      ? " (fine, excluded)"
                      : "");
    std::printf("\n");
    // The achieved multigrid shape is APPENDED AFTER the "(… B/cell/iter model)" text so the
    // gate report records WHAT WAS MEASURED (0 = the preconditioner degenerated to Chebyshev on
    // this rig, i.e. the number is a cheb measurement). run-gpu-gates.ps1's regex ends at the
    // model group and is not anchored to end-of-line, so appending here leaves every parsed
    // field — msPerIter, cells, bandwidth, bandwidthModel — byte-identical.
    std::printf("[gpu] perf ms/iter=%.4f (gate <= 2.0) @ 500000 cells; est. effective bandwidth "
                "%.1f GB/s (%.0f B/cell/iter model) mgLevels=%d\n",
                msPerIter, gbPerSec, kTrafficBytesPerCellIter, stats.mgLevels);
    check(msPerIter <= 2.0, "mean per-iteration GPU time <= 2 ms @ 500k cells",
          "measured " + std::to_string(msPerIter) + " ms/iter");
  } catch (const std::exception& ex) {
    fail("gpu_cg_perf_test threw", ex.what());
  }
  return exitCode();
}
