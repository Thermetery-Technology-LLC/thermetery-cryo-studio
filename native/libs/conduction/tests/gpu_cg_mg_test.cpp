// ============================================================================================
// gpu_cg_mg_test.cpp (label gpu) — the geometric-multigrid preconditioner gate
// (docs/design/gpu-multigrid-preconditioner.md §9).
//
// Builds GPU backends through the CRYO_GPU_PRECOND construction latch and pins the V-cycle on
// the perf suite's 100×100×50 slab — 500,000 active unknowns, which under the COMPILED floor
// (kMgMinCoarseN = 4096) and level cap (kMgMaxLevels = 4) coarsens to c = 3. The rig matters:
// the 12 k determinism rig builds c = 0/1 and would make the shape pin vacuous (design review
// BLOCKER). Assertions:
//   (1) describe() discloses each latched mode (the audit-trail contract);
//   (2) the mg backend ran ON DEVICE and its ACHIEVED hierarchy is a gated fact —
//       mgLevels ≥ 2, mgLevelN sized/rooted correctly, and precondDispatchesPerIteration equal
//       to the §7 closed form c·(2ν+3) + ν_c + 1. Iteration counts alone are gameable by more
//       smoothing; the work-shape pin is what makes a win meaningful;
//   (3) mg vs the CPU truth engine within the standard parity band (|ΔT|∞ ≤ 1e-3 K);
//   (4) an mg rerun on the same backend is byte-identical (T[] + residualHistory);
//   (5) cross-process byte-identity: this binary re-executes ITSELF with the SAME env latch
//       (CRYO_GPU_PRECOND=mg is inherited through the environment) and bit-compares the child's
//       T[]. The compiled default stays cheb, so without this no gate cross-process-checks MG;
//   (6) IMPROVEMENT PIN: the mg iteration count undercuts cheb by at least one 50-iteration
//       chunk, at a tolerance where cheb needs ≥ 3 chunks;
//   (7) the DEGENERATE path (design §2): on a rig too small to coarsen (16×16×8 ⇒ n = 2048 <
//       kMgMinCoarseN ⇒ c = 0) the mg latch records the plain Chebyshev apply, allocates no MG
//       pools, DISCLOSES the degeneracy in describe(), and stays correct + byte-deterministic.
// The env latch is process-local (_putenv before each construction, cleared after) — the same
// pattern gpu_cg_cheb_test uses; the child inherits it via SetEnvironmentVariable.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// The perf gate's slab (gpu_cg_perf_test.cpp), verbatim APART FROM the exit criteria: this gate
// needs a real CONVERGENCE race, so tolerance 1e-8 / maxIterations 5000 replace the perf rig's
// fixed-300-iteration setup. 1e-8 is chosen so the cheb reference needs ≥ 3 chunks (asserted
// below, never assumed) — the improvement pin is only meaningful with headroom to undercut.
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
  prob.tolerance = 1e-8;
  prob.maxIterations = 5000;
  return prob;
}

// The DEGENERATE rig: 16×16×8 = 2048 active cells. The coarsening rule stops while
// n_l > kMgMinCoarseN (4096), so this grid yields ZERO coarse levels — the c = 0 branch. (The
// determinism suite's 50×40×6 rig has n ≈ 12 k and would build c = 1, which is NOT degenerate.)
ConductionProblem tinySlab() {
  const int64_t nx = 16, ny = 16, nz = 8;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid.assign(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 40.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      prob.robin.push_back({i + nx * j + nx * ny * (nz - 1), 4200.0, 250.0});
      prob.neumann.push_back({i + nx * j, perCell});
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

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b, const char* what) {
  if (a.size() != b.size()) {
    std::printf("[gpu] %s: size mismatch %zu vs %zu\n", what, a.size(), b.size());
    return false;
  }
  if (a.empty()) return true;
  if (std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0) return true;
  for (size_t i = 0; i < a.size(); ++i) {
    uint64_t ba = 0, bb = 0;
    std::memcpy(&ba, &a[i], 8);
    std::memcpy(&bb, &b[i], 8);
    if (ba != bb) {
      std::printf("[gpu] %s: FIRST diff at [%zu]: %.17g (0x%016llx) vs %.17g (0x%016llx), "
                  "ulp distance %lld\n",
                  what, i, a[i], static_cast<unsigned long long>(ba), b[i],
                  static_cast<unsigned long long>(bb),
                  static_cast<long long>(cryo::testing::ulpDistance(a[i], b[i])));
      break;
    }
  }
  return false;
}

// Child mode: the mg latch arrives through the INHERITED environment (that inheritance is the
// point of this check, so the child re-asserts it rather than re-latching), solve once, dump the
// raw T[] bytes, exit.
int runChild(const char* outPath) {
  std::string reason;
  std::unique_ptr<vk::GpuBackend> gpu = vk::makeGpuBackend(reason);
  if (!gpu) {
    std::printf("[gpu] SKIP: %s\n", reason.c_str());
    return 125;
  }
  if (gpu->describe().find("precond=mg") == std::string::npos) {
    std::fprintf(stderr, "child: CRYO_GPU_PRECOND=mg was not inherited (%s)\n",
                 gpu->describe().c_str());
    return 1;
  }
  const ConductionSolution sol = gpu->solve(slab500k());
  if (!sol.ok) {
    std::fprintf(stderr, "child: GPU solve failed: %s\n", sol.error.c_str());
    return 1;
  }
  std::ofstream f(outPath, std::ios::binary);
  if (!f.is_open()) {
    std::fprintf(stderr, "child: cannot open %s\n", outPath);
    return 1;
  }
  f.write(reinterpret_cast<const char*>(sol.T.data()),
          static_cast<std::streamsize>(sol.T.size() * sizeof(double)));
  const bool ok = f.good();
  f.close();
  return ok ? 0 : 1;
}

// Re-execute this binary with the child marker AND the mg latch in the environment block the
// child inherits. Returns the child exit code (−1 = spawn failure).
int spawnChild(const char* exePath, const std::string& outPath) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_GPU_MG_CHILD", outPath.c_str());
  SetEnvironmentVariableA("CRYO_GPU_PRECOND", "mg");
  STARTUPINFOA si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL spawned = CreateProcessA(exePath, cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                      nullptr, &si, &pi);
  DWORD code = 1;
  if (spawned) {
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
  }
  SetEnvironmentVariableA("CRYO_GPU_MG_CHILD", nullptr);
  SetEnvironmentVariableA("CRYO_GPU_PRECOND", nullptr);
  return spawned ? static_cast<int>(code) : -1;
#else
  setenv("CRYO_GPU_MG_CHILD", outPath.c_str(), 1);
  setenv("CRYO_GPU_PRECOND", "mg", 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_GPU_MG_CHILD");
  unsetenv("CRYO_GPU_PRECOND");
  return rc;
#endif
}

std::string ownExePath(const char* argv0) {
#ifdef _WIN32
  char buf[MAX_PATH];
  const DWORD len = GetModuleFileNameA(nullptr, buf, MAX_PATH);
  if (len > 0 && len < MAX_PATH) return std::string(buf, len);
#endif
  return argv0 ? std::string(argv0) : std::string();
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  if (const char* childOut = std::getenv("CRYO_GPU_MG_CHILD"); childOut && childOut[0])
    return runChild(childOut);

  const ConductionProblem prob = slab500k();

  std::unique_ptr<vk::GpuBackend> cheb = makeWithPrecond("cheb");
  std::printf("[gpu] device=%s (vendorID 0x%04x, deviceID 0x%04x, timestamps %s)\n",
              cheb->context().deviceName().c_str(), cheb->context().vendorID(),
              cheb->context().deviceID(), cheb->context().timestampsValid() ? "yes" : "no");
  std::fflush(stdout);
  std::unique_ptr<vk::GpuBackend> mg = makeWithPrecond("mg");

  // (1) both latches disclose themselves.
  check(cheb->describe().find("precond=cheb") != std::string::npos,
        "cheb latch disclosed in describe()", cheb->describe());
  check(mg->describe().find("precond=mg") != std::string::npos,
        "mg latch disclosed in describe()", mg->describe());
  std::printf("[gpu] mg describe: %s\n", mg->describe().c_str());

  const ConductionSolution sa = cheb->solve(prob, 0);
  const ConductionSolution sb = mg->solve(prob, 0);
  const ConductionSolution cpu = solveConduction(prob, 8);
  check(sa.ok && cheb->fallbackReason().empty(), "cheb GPU solve converged on device",
        cheb->fallbackReason() + sa.error);
  check(sb.ok && mg->fallbackReason().empty(), "mg GPU solve converged on device",
        mg->fallbackReason() + sb.error);
  check(cpu.ok, "CPU reference converged", cpu.error);

  // (2) the ACHIEVED hierarchy + the recorded work shape are GATED FACTS.
  const vk::GpuSolveStats& st = mg->lastStats();
  std::string shape;
  for (size_t i = 0; i < st.mgLevelN.size(); ++i)
    shape += (i ? " -> " : "") + std::to_string(st.mgLevelN[i]);
  std::printf("[gpu] mg levels: c=%d  n per level: %s  precondDispatches/iter=%lld\n", st.mgLevels,
              shape.c_str(), static_cast<long long>(st.precondDispatchesPerIteration));
  check(st.mgLevels >= 2, "mg built at least 2 coarse levels on the 500k slab",
        "mgLevels=" + std::to_string(st.mgLevels));
  check(st.mgLevelN.size() == static_cast<size_t>(st.mgLevels) + 1,
        "mgLevelN carries every level including level 0",
        std::to_string(st.mgLevelN.size()) + " entries for c=" + std::to_string(st.mgLevels));
  check(!st.mgLevelN.empty() && st.mgLevelN[0] == 500000, "mg level 0 is the assembled system",
        st.mgLevelN.empty() ? "empty" : std::to_string(st.mgLevelN[0]));
  const int64_t closedForm =
      static_cast<int64_t>(st.mgLevels) * (2 * vk::kMgNu + 3) + vk::kMgNuC + 1;
  check(st.precondDispatchesPerIteration == closedForm,
        "recorded precond dispatch count == c(2nu+3)+nuc+1",
        std::to_string(st.precondDispatchesPerIteration) + " vs " + std::to_string(closedForm));

  // (3) cross-backend parity band, the standard 1e-3 K.
  const double dvsCpu = maxAbsDiff(sb.T, cpu.T);
  std::printf("[gpu] mg |dT|inf vs cpu = %.3e K\n", dvsCpu);
  check(dvsCpu <= 1e-3, "mg vs CPU |dT|inf <= 1e-3 K", std::to_string(dvsCpu));

  // (4) per-device byte determinism (in-process rerun).
  const ConductionSolution sb2 = mg->solve(prob, 0);
  check(bytesEqual(sb.T, sb2.T, "mg rerun T[]"), "mg rerun T[] byte-identical");
  check(bytesEqual(sb.residualHistory, sb2.residualHistory, "mg rerun residualHistory"),
        "mg rerun residualHistory byte-identical");
  check(sb.iterations == sb2.iterations, "mg rerun iteration count identical");

  // (5) cross-process byte-identity under the SAME env latch (fresh process, fresh context).
  const std::string exe = ownExePath(argv[0]);
  check(!exe.empty(), "own executable path resolvable");
  const std::string outPath = "gpu_cg_mg_child_T.bin";
  const int rc = spawnChild(exe.c_str(), outPath);
  check(rc == 0, "mg child re-execution succeeded", "exit code " + std::to_string(rc));
  if (rc == 0) {
    std::ifstream f(outPath, std::ios::binary | std::ios::ate);
    check(f.is_open(), "child T[] dump readable");
    if (f.is_open()) {
      const std::streamoff sz = f.tellg();
      const std::streamoff want = static_cast<std::streamoff>(sb.T.size() * sizeof(double));
      check(sz == want, "child T[] dump has the exact length",
            std::to_string(static_cast<long long>(sz)) + " vs expected " +
                std::to_string(static_cast<long long>(want)));
      if (sz == want) {
        std::vector<double> childT(sb.T.size(), 0.0);
        f.seekg(0);
        f.read(reinterpret_cast<char*>(childT.data()), sz);
        check(f.good(), "child T[] dump fully read");
        check(bytesEqual(sb.T, childT, "cross-process T[]"),
              "mg T[] byte-identical across processes");
      }
      f.close();
    }
    std::remove(outPath.c_str());
  }

  // (6) the improvement pin, with the cheb reference's headroom asserted rather than assumed.
  std::printf("[gpu] iterations: cheb=%lld mg=%lld (chunk=%lld)\n",
              static_cast<long long>(sa.iterations), static_cast<long long>(sb.iterations),
              static_cast<long long>(vk::kChunkIterations));
  check(sa.iterations >= 3 * vk::kChunkIterations,
        "cheb reference needs >= 3 chunks at this tolerance (pin has headroom)",
        "cheb " + std::to_string(sa.iterations));
  check(sb.iterations <= sa.iterations - vk::kChunkIterations,
        "mg undercuts cheb by >= one chunk",
        "cheb " + std::to_string(sa.iterations) + " vs mg " + std::to_string(sb.iterations));

  // (7) the DEGENERATE path: c = 0 ⇒ plain Chebyshev apply, no MG pools, disclosed in
  // describe(). The disclosure is appended when the arena is built, i.e. at the first solve.
  {
    const ConductionProblem tiny = tinySlab();
    std::unique_ptr<vk::GpuBackend> deg = makeWithPrecond("mg");
    const ConductionSolution sd = deg->solve(tiny, 0);
    const ConductionSolution tinyCpu = solveConduction(tiny, 8);
    check(sd.ok && deg->fallbackReason().empty(), "degenerate mg solve ran on device",
          deg->fallbackReason() + sd.error);
    check(tinyCpu.ok, "CPU reference converged on the tiny rig", tinyCpu.error);
    std::printf("[gpu] degenerate describe: %s\n", deg->describe().c_str());
    check(deg->describe().find("degenerate") != std::string::npos,
          "degenerate hierarchy disclosed in describe()", deg->describe());
    const vk::GpuSolveStats& sdt = deg->lastStats();
    check(sdt.mgLevels == 0 && sdt.mgLevelN.empty(), "degenerate arena reports no hierarchy",
          "mgLevels=" + std::to_string(sdt.mgLevels));
    check(sdt.precondDispatchesPerIteration == vk::kChebDegree + 1,
          "degenerate arena records the compiled Chebyshev apply",
          std::to_string(sdt.precondDispatchesPerIteration));
    const double dtiny = maxAbsDiff(sd.T, tinyCpu.T);
    std::printf("[gpu] degenerate |dT|inf vs cpu = %.3e K (iterations=%lld)\n", dtiny,
                static_cast<long long>(sd.iterations));
    check(dtiny <= 1e-3, "degenerate mg vs CPU |dT|inf <= 1e-3 K", std::to_string(dtiny));
    const ConductionSolution sd2 = deg->solve(tiny, 0);
    check(bytesEqual(sd.T, sd2.T, "degenerate rerun T[]"),
          "degenerate mg rerun T[] byte-identical");
    check(bytesEqual(sd.residualHistory, sd2.residualHistory, "degenerate rerun residualHistory"),
          "degenerate mg rerun residualHistory byte-identical");
  }

  return exitCode();
}
