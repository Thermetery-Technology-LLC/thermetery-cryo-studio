// ============================================================================================
// gpu_cg_cheb_test.cpp (label gpu) — the Chebyshev–Jacobi preconditioner gate.
//
// Builds TWO GPU backends through the CRYO_GPU_PRECOND construction latch — one forced
// "jacobi" (the rollback/A-B reference), one "cheb" — and asserts on the determinism suite's
// rig:
//   (1) describe() discloses each latched mode (the audit-trail contract);
//   (2) the Chebyshev solve matches the CPU truth engine within the standard cross-backend
//       parity band (|ΔT|∞ ≤ 1e-3 K over solid cells);
//   (3) a Chebyshev rerun on the same backend is byte-identical (T[] + residualHistory) —
//       the per-device determinism contract survives the new kernels;
//   (4) IMPROVEMENT PIN: the Chebyshev iteration count undercuts the Jacobi count by at
//       least one 50-iteration chunk. A silent regression to Jacobi-like behavior (e.g. a
//       coefficient-upload bug making z a scaled Jacobi step) fails loudly here while the
//       tolerance gates would still pass.
// The env latch is process-local (_putenv before each construction, cleared after) — the
// same pattern the cross-process determinism child uses to inherit its configuration.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// The determinism suite's problem, verbatim (conduction_determinism_test.cpp): internal
// voids exercise renumbering; enough cells that Jacobi needs several chunks.
ConductionProblem makeProblem() {
  const int64_t nx = 50, ny = 40, nz = 6;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const int64_t total = nx * ny * nz;
  std::vector<uint8_t> solid(static_cast<size_t>(total), 1);  // frozen into `prob` below

  const int64_t nxny = nx * ny;
  for (int64_t j = 5; j < ny - 5; j += 7) {
    for (int64_t i = 5; i < nx - 5; i += 9) {
      const int64_t idx = i + nx * j + nxny * 3;
      solid[static_cast<size_t>(idx)] = 0;
    }
  }
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      const int64_t idx = i + nx * j + nxny * (nz - 1);
      if (solid[static_cast<size_t>(idx)] == 1) prob.robin.push_back({idx, 4200.0, 250.0});
    }
  }
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  double per = 220.0 / 100.0;
  int64_t placed = 0;
  for (int64_t j = 10; j < ny - 10 && placed < 100; ++j) {
    for (int64_t i = 10; i < nx - 10 && placed < 100; ++i) {
      prob.neumann.push_back({i + nx * j, per});
      ++placed;
    }
  }
  prob.tolerance = 1e-8;
  prob.maxIterations = 5000;
  return prob;
}

std::unique_ptr<vk::GpuBackend> makeWithPrecond(const char* mode) {
  const std::string assignment = std::string("CRYO_GPU_PRECOND=") + mode;
  _putenv(assignment.c_str());
  std::string reason;
  std::unique_ptr<vk::GpuBackend> be = vk::makeGpuBackend(reason);
  _putenv("CRYO_GPU_PRECOND=");  // clear — the latch already captured it
  if (!be) {
    std::printf("[gpu] SKIP: %s\n", reason.c_str());
    std::fflush(stdout);
    std::exit(125);
  }
  return be;
}

double maxAbsDiff(const std::vector<double>& a, const std::vector<double>& b) {
  double m = 0.0;
  for (size_t i = 0; i < a.size(); ++i) {
    const bool fa = std::isfinite(a[i]);
    const bool fb = std::isfinite(b[i]);
    if (fa != fb) return std::numeric_limits<double>::infinity();
    if (!fa) continue;  // both NaN (void/excluded cells) — agreeing non-solid
    const double d = std::abs(a[i] - b[i]);
    if (d > m) m = d;
  }
  return m;
}

}  // namespace

int main() {
  const ConductionProblem prob = makeProblem();

  std::unique_ptr<vk::GpuBackend> jacobi = makeWithPrecond("jacobi");
  std::printf("[gpu] device=%s (vendorID 0x%04x, deviceID 0x%04x, timestamps %s)\n",
              jacobi->context().deviceName().c_str(), jacobi->context().vendorID(),
              jacobi->context().deviceID(), jacobi->context().timestampsValid() ? "yes" : "no");
  std::unique_ptr<vk::GpuBackend> cheb = makeWithPrecond("cheb");

  // (1) the latch discloses itself.
  check(jacobi->describe().find("precond=jacobi") != std::string::npos,
        "jacobi latch disclosed in describe()", jacobi->describe());
  check(cheb->describe().find("precond=cheb") != std::string::npos,
        "cheb latch disclosed in describe()", cheb->describe());

  const ConductionSolution sj = jacobi->solve(prob, 0);
  const ConductionSolution sc = cheb->solve(prob, 0);
  const ConductionSolution cpu = solveConduction(prob, 8);
  check(sj.ok && jacobi->fallbackReason().empty(), "jacobi GPU solve converged on device");
  check(sc.ok && cheb->fallbackReason().empty(), "cheb GPU solve converged on device");
  check(cpu.ok, "CPU reference converged");

  // (2) cross-backend parity band, the standard 1e-3 K.
  const double dvsCpu = maxAbsDiff(sc.T, cpu.T);
  std::printf("[gpu] cheb |dT|inf vs cpu = %.3e K\n", dvsCpu);
  check(dvsCpu <= 1e-3, "cheb vs CPU |dT|inf <= 1e-3 K");

  // (3) per-device byte determinism.
  const ConductionSolution sc2 = cheb->solve(prob, 0);
  check(sc.T.size() == sc2.T.size() &&
            std::memcmp(sc.T.data(), sc2.T.data(), sc.T.size() * sizeof(double)) == 0,
        "cheb rerun T[] byte-identical");
  check(sc.residualHistory == sc2.residualHistory, "cheb rerun residualHistory identical");
  check(sc.iterations == sc2.iterations, "cheb rerun iteration count identical");

  // (4) the improvement pin: at least one whole chunk fewer than Jacobi.
  std::printf("[gpu] iterations: jacobi=%lld cheb=%lld\n",
              static_cast<long long>(sj.iterations), static_cast<long long>(sc.iterations));
  check(sc.iterations <= sj.iterations - vk::kChunkIterations,
        "cheb undercuts jacobi by >= one chunk",
        "jacobi " + std::to_string(sj.iterations) + " vs cheb " +
            std::to_string(sc.iterations));

  return exitCode();
}
