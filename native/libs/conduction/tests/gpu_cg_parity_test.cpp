// ============================================================================================
// gpu_cg_parity_test.cpp (label gpu) — GPU-f64 CG vs CPU-f64 CG vs the WASM golden.
//
// Gates:
//   (a) Anchor constructions (the fdm.test.ts ports from conduction_anchor_test): 1-D column,
//       slab, isolated island. GPU vs CPU |ΔT|∞ ≤ 1e-3 K (NaN==NaN void rule).
//   (b) The plate-e0 golden problem — grid + solid consumed from the fixture, BCs rebuilt with
//       the faces port exactly like conduction_golden_test. GPU |ΔT|∞ ≤ 1e-3 K and
//       Rjc within ±0.05% vs BOTH the CPU result and the fixture.
//
// Iteration counts are report-only for the GPU path: the chunk protocol quantizes the GPU
// count up to the next boundary of the R3 two-tier schedule past the CPU count — every 10
// iterations for the first 50, every 50 after (see vk/cg_gpu.hpp). NOTE these small anchors
// ARE the ≤ 50-iteration population whose executed counts (and bytes) R3 legitimately moved;
// the |ΔT|∞ ≤ 1e-3 K band here is the gate that says the movement is inside tolerance.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "faces.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::acquireGpuBackendOrSkip;
using cryo::testing::check;
using cryo::testing::compareF64Arrays;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::loadF64Array;
using cryo::testing::loadSystemCase;
using cryo::testing::loadSystemExpected;
using cryo::testing::loadU8Array;

namespace {

// GPU vs CPU on one problem: |ΔT|∞ ≤ 1e-3 K over the full grid (NaN==NaN), both engines ok.
// Returns the (cpuIterations, gpuIterations) pair for the report-only quantization print.
void gpuVsCpu(vk::GpuBackend& gpu, const ConductionProblem& prob, const std::string& what,
              bool expectOk = true) {
  const ConductionSolution cpu = solveConduction(prob, 1);
  const ConductionSolution gpuSol = gpu.solve(prob);
  if (expectOk) {
    check(cpu.ok, what + ": CPU solve ok", cpu.error);
    check(gpuSol.ok, what + ": GPU solve ok", gpuSol.error);
  }
  check(gpu.fallbackReason().empty(), what + ": GPU ran on-device (no cpu fallback)",
        gpu.fallbackReason());
  const cryo::testing::ArrayCompareReport rep = compareF64Arrays(cpu.T, gpuSol.T, 0.0, 1e-3);
  check(rep.pass, what + ": GPU vs CPU |dT|inf <= 1e-3 K", rep.describe());
  check(cpu.excludedSolidCells == gpuSol.excludedSolidCells,
        what + ": excludedSolidCells identical (same assembly)");
  std::printf("[gpu] %s: worst |dT| = %.3e K (worst ulp %lld); iterations cpu=%lld gpu=%lld "
              "(chunk-quantized, report-only)\n",
              what.c_str(), rep.worstAbsErr, static_cast<long long>(rep.worstUlp),
              static_cast<long long>(cpu.iterations), static_cast<long long>(gpuSol.iterations));
}

// ---- anchor constructions (verbatim from conduction_anchor_test.cpp) ------------------------

ConductionProblem column1DProblem() {
  const int64_t N = 20;
  ConductionProblem prob;
  prob.nx = 1;
  prob.ny = 1;
  prob.nz = N;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(N), 1);
  prob.robin.push_back({N - 1, 5000.0, 250.0});
  prob.neumann.push_back({0, 3.0});
  prob.tolerance = 1e-10;
  prob.maxIterations = 5000;
  return prob;
}

ConductionProblem slabProblem() {
  const int64_t nx = 40, ny = 40, nz = 5;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 100.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      prob.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      prob.neumann.push_back({i + nx * j, perCell});
    }
  }
  prob.tolerance = 1e-8;
  return prob;
}

ConductionProblem isolatedIslandProblem() {
  ConductionProblem prob;
  prob.nx = 3;
  prob.ny = 1;
  prob.nz = 1;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1, 0, 1});
  prob.robin.push_back({0, 1000.0, 300.0});
  prob.neumann.push_back({0, 1.0});
  prob.neumann.push_back({2, 5.0});
  return prob;
}

// Rjc from a solution: mean T over the distinct loaded cells / applied power (index.ts
// finalizeResult — the conduction_golden_test computation, verbatim).
double computeRjc(const ConductionSolution& sol, const std::vector<int64_t>& loadedCells,
                  int64_t total, double Tcoolant, double appliedPower) {
  double baseSum = 0;
  int64_t baseN = 0;
  std::vector<uint8_t> seen(static_cast<size_t>(total), 0);
  for (int64_t c : loadedCells) {
    if (seen[static_cast<size_t>(c)]) continue;
    seen[static_cast<size_t>(c)] = 1;
    const double v = sol.T[static_cast<size_t>(c)];
    if (std::isfinite(v)) {
      baseSum += v;
      ++baseN;
    }
  }
  const double TbaseAvg = baseN > 0 ? baseSum / static_cast<double>(baseN) : std::nan("");
  return appliedPower > 0 ? (TbaseAvg - Tcoolant) / appliedPower : std::nan("");
}

// ---- (b) the plate-e0 golden problem (BC rebuild identical to conduction_golden_test) -------
void plateE0(vk::GpuBackend& gpu) {
  const nlohmann::json caseJson = loadSystemCase("plate-e0-sample-200w");
  const nlohmann::json expJson = loadSystemExpected("plate-e0-sample-200w");
  const nlohmann::json& input = caseJson.at("input");
  const nlohmann::json& result = expJson.at("result");

  const int64_t nx = result.at("grid").at("nx").get<int64_t>();
  const int64_t ny = result.at("grid").at("ny").get<int64_t>();
  const int64_t nz = result.at("grid").at("nz").get<int64_t>();
  const double dx = result.at("grid").at("dx").get<double>();
  const std::vector<uint8_t> solid = loadU8Array(result.at("solid"));
  const std::vector<double> Texp = loadF64Array(result.at("T"));

  const double k = input.at("material").at("k").get<double>();
  const double hCoolant = input.at("hCoolant").get<double>();
  const double Tcoolant = input.at("Tcoolant").get<double>();
  const std::string wettedModeStr = input.at("wettedMode").get<std::string>();
  const WettedMode wettedMode = wettedModeStr == "internalChannels" ? WettedMode::InternalChannels
                                                                    : WettedMode::AllExceptBase;

  GridView grid;
  grid.nx = nx;
  grid.ny = ny;
  grid.nz = nz;
  grid.dx = dx;
  grid.solid = &solid;

  const std::vector<uint8_t> cls = classifyVoids(grid);
  const BoundaryFaces faces = collectBoundaryFaces(grid, cls, wettedMode);
  check(!faces.wetted.empty(), "plate-e0: wetted faces found");

  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = dx;
  prob.k = k;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(solid);
  prob.tolerance = 1e-6;
  prob.maxIterations = 5000;
  for (int64_t cell : faces.wetted) prob.robin.push_back({cell, hCoolant, Tcoolant});

  double appliedPower = 0;
  std::vector<int64_t> loadedCells;
  for (const auto& rect : input.at("load").at("sources")) {
    LoadRect r;
    r.x = rect.at("x").get<double>();
    r.y = rect.at("y").get<double>();
    r.w = rect.at("w").get<double>();
    r.d = rect.at("d").get<double>();
    const double power = rect.at("power").get<double>();
    const std::vector<int64_t> cells = findLoadedCells(grid, r);
    if (cells.empty()) continue;
    const double perCell = power / static_cast<double>(cells.size());
    for (int64_t c : cells) {
      prob.neumann.push_back({c, perCell});
      loadedCells.push_back(c);
    }
    appliedPower += power;
  }
  check(appliedPower > 0, "plate-e0: some load applied");

  const ConductionSolution cpu = solveConduction(prob, 1);
  check(cpu.ok, "plate-e0: CPU solve converged", cpu.error);
  const ConductionSolution gpuSol = gpu.solve(prob);
  check(gpuSol.ok, "plate-e0: GPU solve converged", gpuSol.error);
  check(gpu.fallbackReason().empty(), "plate-e0: GPU ran on-device", gpu.fallbackReason());

  // |ΔT|∞ ≤ 1e-3 K vs the fixture AND vs the CPU engine.
  const cryo::testing::ArrayCompareReport repFix = compareF64Arrays(Texp, gpuSol.T, 0.0, 1e-3);
  check(repFix.pass, "plate-e0: GPU vs fixture |dT|inf <= 1e-3 K", repFix.describe());
  const cryo::testing::ArrayCompareReport repCpu = compareF64Arrays(cpu.T, gpuSol.T, 0.0, 1e-3);
  check(repCpu.pass, "plate-e0: GPU vs CPU |dT|inf <= 1e-3 K", repCpu.describe());

  // Rjc ±0.05% vs BOTH.
  const int64_t total = nx * ny * nz;
  const double RjcGpu = computeRjc(gpuSol, loadedCells, total, Tcoolant, appliedPower);
  const double RjcCpu = computeRjc(cpu, loadedCells, total, Tcoolant, appliedPower);
  const double RjcExp = result.at("Rjc").get<double>();
  const double relFix = std::fabs(RjcGpu - RjcExp) / std::fabs(RjcExp);
  const double relCpu = std::fabs(RjcGpu - RjcCpu) / std::fabs(RjcCpu);
  check(relFix <= 5e-4, "plate-e0: GPU Rjc within ±0.05% of fixture",
        "RjcGpu=" + std::to_string(RjcGpu) + " expected=" + std::to_string(RjcExp) +
            " relErr=" + std::to_string(relFix));
  check(relCpu <= 5e-4, "plate-e0: GPU Rjc within ±0.05% of CPU",
        "RjcGpu=" + std::to_string(RjcGpu) + " RjcCpu=" + std::to_string(RjcCpu) +
            " relErr=" + std::to_string(relCpu));

  std::printf("[gpu] plate-e0: GPU worst |dT| vs fixture = %.3e K, vs CPU = %.3e K (ulp %lld)\n",
              repFix.worstAbsErr, repCpu.worstAbsErr, static_cast<long long>(repCpu.worstUlp));
  std::printf("[gpu] plate-e0: Rjc gpu=%.10g cpu=%.10g fixture=%.10g\n", RjcGpu, RjcCpu, RjcExp);
  std::printf("[gpu] plate-e0: iterations cpu=%lld gpu=%lld (chunk-quantized, report-only); "
              "residual gpu(true)=%.6e cpu(recursive)=%.6e\n",
              static_cast<long long>(cpu.iterations), static_cast<long long>(gpuSol.iterations),
              gpuSol.residual, cpu.residual);
}

}  // namespace

int main() {
  try {
    // Exercise the positive CPU-budget factory adapter through its public surface. A Cpu kind
    // from the Gpu preference means no usable device → SKIP like acquireGpuBackendOrSkip.
    {
      const std::unique_ptr<ConductionBackend> g = makeConductionBackend(BackendPreference::Gpu, 3);
      if (std::string(g->kind()) != "gpu") {
        std::printf("[gpu] SKIP: %s\n", g->fallbackReason().c_str());
        return 125;  // ctest SKIP_RETURN_CODE
      }
      check(g->fallbackReason().empty(), "factory Gpu preference: no fallback reason",
            g->fallbackReason());
      check(g->lastField() == nullptr, "configured GPU factory: no device field before a solve");
      check(g->describe().find("gpu") == 0 &&
                g->describe().find("[precond=") != std::string::npos &&
                g->describe().find("[chunk=") != std::string::npos,
            "configured GPU factory forwards device and latch disclosure", g->describe());

      const ConductionProblem problem = slabProblem();
      const ConductionSolution configured = g->solve(problem);
      check(configured.ok, "configured GPU factory: default-width solve converges", configured.error);
      check(g->lastField() != nullptr, "configured GPU factory forwards the published device field");
      const ConductionSolution explicitWidth = g->solve(problem, 8);
      check(explicitWidth.ok, "configured GPU factory: explicit-width replay converges",
            explicitWidth.error);
      check(std::string(g->kind()) == "gpu" && g->fallbackReason().empty(),
            "configured GPU factory: both solves remain on-device", g->fallbackReason());
      check(g->describe().find("gpu") == 0 && g->lastField() != nullptr,
            "configured GPU factory retains disclosure and device publication after replay");
      check(!configured.T.empty() && configured.T.size() == explicitWidth.T.size() &&
                std::memcmp(configured.T.data(), explicitWidth.T.data(),
                            configured.T.size() * sizeof(double)) == 0,
            "configured GPU factory: explicit CPU width leaves GPU field bytes unchanged");
      check(configured.residualHistory.size() == explicitWidth.residualHistory.size() &&
                (configured.residualHistory.empty() ||
                 std::memcmp(configured.residualHistory.data(), explicitWidth.residualHistory.data(),
                             configured.residualHistory.size() * sizeof(double)) == 0) &&
                configured.iterations == explicitWidth.iterations &&
                configured.residual == explicitWidth.residual,
            "configured GPU factory: replay preserves residual history and iteration summary");
    }
    {
      const std::unique_ptr<ConductionBackend> c = makeConductionBackend(BackendPreference::Cpu);
      check(std::string(c->kind()) == "cpu", "factory Cpu preference → cpu backend");
      check(c->fallbackReason().empty(), "factory Cpu preference: no fallback reason");
      check(c->lastField() == nullptr, "cpu backend exposes no device field handle");
    }

    std::unique_ptr<vk::GpuBackend> gpu = acquireGpuBackendOrSkip();

    // (a) anchors.
    gpuVsCpu(*gpu, column1DProblem(), "column1D");
    gpuVsCpu(*gpu, slabProblem(), "slab");
    gpuVsCpu(*gpu, isolatedIslandProblem(), "isolatedIsland");
    check(gpu->lastField() != nullptr, "gpu backend keeps a device-resident field handle");

    // (b) plate-e0 golden.
    plateE0(*gpu);
  } catch (const std::exception& ex) {
    fail("gpu_cg_parity_test threw", ex.what());
  }
  return exitCode();
}
