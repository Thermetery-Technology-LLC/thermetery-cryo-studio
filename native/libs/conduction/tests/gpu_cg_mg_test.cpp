// ============================================================================================
// gpu_cg_mg_test.cpp (label gpu) — the geometric-multigrid preconditioner gate
// (docs/design/gpu-multigrid-preconditioner.md §9).
//
// Builds GPU backends through the CRYO_GPU_PRECOND construction latch and pins the V-cycle on
// the perf suite's 100×100×50 slab — 500,000 active unknowns, which under the SHIPPED floor
// (kMgMinCoarseN = 30000) and level cap (kMgMaxLevels = 4) coarsens to c = 2:
// 500000 → 62500 → 8125, where 8125 < 30000 stops it. The rig matters: the 12 k determinism rig
// is BELOW the floor entirely (c = 0, degenerate) and would make the shape pin vacuous (design
// review BLOCKER). Assertions:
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
// Plus (5b) a POSITIVE latch-inheritance proof across processes and (5c) a REJECT-policy fuzz
// over nine malformed grammar strings.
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
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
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

// The DEGENERATE rig: 16×16×8 = 2048 active cells. Coarsening only proceeds while
// n_l > kMgMinCoarseN (30000), so this grid yields ZERO coarse levels — the c = 0 branch.
//
// WHY 16×16×8 AND NOT SOMETHING NEARER THE FLOOR: the rig was sized to be degenerate under the
// ORIGINAL 4096 floor, which needed n < 4096. It is kept at that size deliberately — it stays
// degenerate under any floor the grammar admits (nmin >= 64 would still need n <= 64 to make
// this rig coarsen), so raising or lowering the shipped floor can never silently turn this case
// non-degenerate and quietly stop testing the c = 0 branch. (The determinism suite's 50×40×6
// rig, n ≈ 12 k, is ALSO degenerate under the shipped floor — but it was not under 4096, which
// is exactly the fragility this rig avoids.)
ConductionProblem tinySlab() {
  const int64_t nx = 16, ny = 16, nz = 8;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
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
  // The child must have solved ON DEVICE: a transient device hiccup (VRAM pressure from a
  // coexisting app, a TDR) silently degrades the solve to the CPU engine, and the dumped CPU
  // bytes would fail the parent's byte compare as a MYSTERY diff. Fail loudly here instead —
  // the parent then reports a child failure, not a false determinism violation. (Observed
  // once in the wild as a one-off cross-process byte mismatch that never reproduced.)
  if (!gpu->fallbackReason().empty()) {
    std::fprintf(stderr, "child: solve degraded to CPU (%s) — not a determinism sample\n",
                 gpu->fallbackReason().c_str());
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

// Latch-proof child: construct the backend from the INHERITED environment, write describe() to
// the file, exit. No solve — this variant exists only to prove a NON-DEFAULT latch crossed the
// process boundary, which the plain-"mg" child cannot show (its describe() is identical to what
// a child that inherited nothing would print, because the compiled default is also mg).
int runChildDescribe(const char* outPath) {
  std::string reason;
  std::unique_ptr<vk::GpuBackend> gpu = vk::makeGpuBackend(reason);
  if (!gpu) {
    std::printf("[gpu] SKIP: %s\n", reason.c_str());
    return 125;
  }
  std::ofstream f(outPath, std::ios::binary);
  if (!f.is_open()) return 1;
  f << gpu->describe();
  const bool ok = f.good();
  f.close();
  return ok ? 0 : 1;
}

// Re-execute this binary with the child marker AND the given latch in the environment block the
// child inherits. `describeOnly` selects the latch-proof child above. Returns the child exit
// code (−1 = spawn failure).
int spawnChild(const char* exePath, const std::string& outPath, const char* precond,
               bool describeOnly) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA(describeOnly ? "CRYO_GPU_MG_CHILD_DESCRIBE" : "CRYO_GPU_MG_CHILD",
                          outPath.c_str());
  SetEnvironmentVariableA("CRYO_GPU_PRECOND", precond);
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
  SetEnvironmentVariableA(describeOnly ? "CRYO_GPU_MG_CHILD_DESCRIBE" : "CRYO_GPU_MG_CHILD",
                          nullptr);
  SetEnvironmentVariableA("CRYO_GPU_PRECOND", nullptr);
  return spawned ? static_cast<int>(code) : -1;
#else
  const char* marker = describeOnly ? "CRYO_GPU_MG_CHILD_DESCRIBE" : "CRYO_GPU_MG_CHILD";
  setenv(marker, outPath.c_str(), 1);
  setenv("CRYO_GPU_PRECOND", precond, 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv(marker);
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
  if (const char* d = std::getenv("CRYO_GPU_MG_CHILD_DESCRIBE"); d && d[0])
    return runChildDescribe(d);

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
  // INDEPENDENT expectation, deliberately NOT a restatement of the production invariant: the
  // check above re-evaluates the same formula the engine used, so a wrong formula would agree
  // with itself. This literal is the hand-computed answer for the shape this rig is built to
  // produce — c = 2 on the 500k slab under the shipped floor, ν = kMgNu = 1, ν_c = kMgNuC = 12:
  //   2·(2·1 + 3) + 12 + 1 = 2·5 + 13 = 23.
  // If a constant moves, THIS is the assertion that must be re-derived by hand and updated;
  // the formula check above would silently follow the constant.
  check(st.mgLevels == 2 && st.precondDispatchesPerIteration == 23,
        "expected shipped work shape: c=2, 23 precond dispatches/iteration",
        "c=" + std::to_string(st.mgLevels) + " dispatches=" +
            std::to_string(st.precondDispatchesPerIteration));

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
  const int rc = spawnChild(exe.c_str(), outPath, "mg", /*describeOnly=*/false);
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

  // (5b) POSITIVE latch-inheritance proof. The byte compare above rides on CRYO_GPU_PRECOND=mg,
  // whose describe() is indistinguishable from a child that inherited NOTHING — the compiled
  // default is also mg. So it cannot actually prove the environment crossed the process
  // boundary. This spawn latches a NON-DEFAULT value (nmin=64, which the compiled default never
  // produces) and reads the child's own describe() back: seeing "nmin=64" there is only
  // possible if the child parsed the inherited string.
  {
    const std::string descPath = "gpu_cg_mg_child_desc.txt";
    const int drc = spawnChild(exe.c_str(), descPath, "mg:nmin=64", /*describeOnly=*/true);
    check(drc == 0, "latch-proof child re-execution succeeded", "exit code " + std::to_string(drc));
    if (drc == 0) {
      std::ifstream df(descPath, std::ios::binary);
      std::string childDesc;
      if (df.is_open()) {
        std::getline(df, childDesc);
        df.close();
      }
      std::printf("[gpu] child describe (mg:nmin=64 inherited): %s\n", childDesc.c_str());
      check(childDesc.find("nmin=64") != std::string::npos,
            "child inherited the NON-DEFAULT mg latch (nmin=64 in its describe())", childDesc);
      check(childDesc.find("(ignored CRYO_GPU_PRECOND=") == std::string::npos,
            "child accepted the inherited dev grammar (no reject)", childDesc);
      std::remove(descPath.c_str());
    }
  }

  // (5c) LATCH FUZZ — the REJECT policy is a contract, so it is gated, not just documented.
  // Every string below is malformed in a different way (empty list, duplicate key, unknown key,
  // out-of-range low/high, non-integer, trailing empty token, wrong case). Each must produce
  // BOTH halves of the contract: the "(ignored …)" disclosure in describe() AND an otherwise
  // intact compiled default — never a clamped or partially-applied configuration. No solves
  // needed; construction alone exercises the latch.
  {
    const char* kBadLatches[] = {"mg:",       "mg:nu=2,nu=3", "mg:bogus=1",     "mg:l=0",
                                 "mg:nmin=63", "mg:nu=1.5",   "mg:nu=2,",       "mg:alphac=9999",
                                 "MG"};
    for (const char* bad : kBadLatches) {
      std::unique_ptr<vk::GpuBackend> be = makeWithPrecond(bad);
      const std::string d = be->describe();
      check(d.find("(ignored CRYO_GPU_PRECOND=") != std::string::npos,
            std::string("rejected latch '") + bad + "' is disclosed in describe()", d);
      check(d.find("precond=mg l<=") != std::string::npos,
            std::string("rejected latch '") + bad + "' leaves the compiled default intact", d);
    }
    std::printf("[gpu] latch fuzz: %zu malformed CRYO_GPU_PRECOND strings all rejected loudly\n",
                sizeof(kBadLatches) / sizeof(kBadLatches[0]));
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

  // (8) R5 MG HIERARCHY CACHE (docs/design/gpu-multigrid-preconditioner.md §6). buildMgHierarchy
  // measured 79.02 ms median (10 reps, standalone -O3 harness against this exact function) at
  // n=1,481,040 — sized to reproduce the original profiling point (1,484,800 active cells; that
  // figure came from an ad hoc, never-committed fixture, so it is not independently reproducible
  // — cite the harness figure instead) — and is a PURE function of the topology alone
  // (mg_hierarchy.hpp): it must not re-run just because DeviceArena was torn down for a reason
  // unrelated to the topology (a solve-time device failure, a buffer-allocation failure —
  // destroyArena()'s callers list both). A fresh, dedicated backend keeps this block independent
  // of the arena/topology history the earlier sections left behind. mgHierarchyBuildCount() is
  // diagnostic-only (never touches the iterate sequence, the recorded command buffers, or any
  // device state) and counts actual buildMgHierarchy() calls, so "reused" vs "rebuilt" is
  // observed directly instead of timed. This cache does NOT guarantee every topology-cache hit
  // is a hierarchy-cache hit (cg_gpu.hpp's mgHierarchyCache_ documents two rare, byte-neutral
  // exceptions) — the checks below pin the common case and the eviction case, not that stronger
  // claim.
  {
    std::unique_ptr<vk::GpuBackend> cache = makeWithPrecond("mg");
    const ConductionSolution fresh = cache->solve(prob, 0);
    check(fresh.ok && cache->fallbackReason().empty(), "cache-test mg solve ran on device",
          cache->fallbackReason() + fresh.error);
    check(cache->mgHierarchyBuildCount() == 1,
          "first solve of a topology builds the hierarchy exactly once",
          std::to_string(cache->mgHierarchyBuildCount()));

    // Tear the arena down WITHOUT touching the topology (asmCache_'s stored snapshot, and the
    // A.nbTable/A.active it aliases out, are entirely untouched) — exactly what solve() does
    // after an internal device failure. The next same-topology solve must rebuild the
    // DeviceArena's buffers/descriptors/command buffers (there is no caching those — Vulkan
    // objects do not survive destroyArena()) but should REUSE the cached hierarchy: that reuse
    // is the R5 win.
    cache->forceArenaTeardownForTest();
    const ConductionSolution hit = cache->solve(prob, 0);
    check(hit.ok && cache->fallbackReason().empty(),
          "post-teardown same-topology solve still runs on device",
          cache->fallbackReason() + hit.error);
    check(cache->mgHierarchyBuildCount() == 1,
          "post-teardown same-topology solve reuses the cached hierarchy (no rebuild)",
          std::to_string(cache->mgHierarchyBuildCount()));
    check(bytesEqual(fresh.T, hit.T, "hit-path solve T[]"),
          "hit-path (cached-hierarchy) solve is byte-identical to the fresh-build solve");
    check(bytesEqual(fresh.residualHistory, hit.residualHistory, "hit-path residualHistory"),
          "hit-path residualHistory byte-identical to the fresh-build solve");
    check(fresh.iterations == hit.iterations, "hit-path iteration count identical");
    const vk::GpuSolveStats& hitSt = cache->lastStats();
    check(hitSt.mgLevels == st.mgLevels && hitSt.mgLevelN == st.mgLevelN,
          "hit-path hierarchy shape identical to the shipped-shape hierarchy (c=2)",
          "levels=" + std::to_string(hitSt.mgLevels));

    // A genuinely DIFFERENT topology (tinySlab, degenerate c=0) must still rebuild — proves this
    // is a real cache keyed on identity, not a latch that always hits.
    const ConductionSolution other = cache->solve(tinySlab(), 0);
    check(other.ok, "different-topology solve on the cache-test backend succeeds", other.error);
    check(cache->mgHierarchyBuildCount() == 2,
          "a genuinely different topology rebuilds the hierarchy",
          std::to_string(cache->mgHierarchyBuildCount()));

    // EVICTION WITNESS (adversarial review NIT): the cache is single-entry (mirrors
    // AssemblyCache), so the tinySlab() detour above didn't just build ITS OWN hierarchy — it
    // evicted `prob`'s. Returning to `prob` is a topology-cache HIT in asmCache_ (single-entry
    // there too, but tinySlab evicted it just the same, so this is actually a topology-cache
    // MISS as well — AssemblyCache rebuilds a fresh AssemblyTopology, a fresh nbTable pointer)
    // — either way the hierarchy cache is keyed on that (possibly new) pointer and was left
    // tagged to tinySlab's, so this is a hierarchy-cache MISS: build count goes to 3, not back
    // to a hit. This is the same single-entry-eviction shape as finding 2(a) in the review
    // (an uncacheable interleave evicting a cacheable entry) — cheaper to demonstrate here with
    // two ordinary, cacheable topologies.
    const ConductionSolution again = cache->solve(prob, 0);
    check(again.ok, "re-solving the original topology after the detour succeeds", again.error);
    check(cache->mgHierarchyBuildCount() == 3,
          "single-entry cache: the tinySlab detour evicted prob's hierarchy, so returning to "
          "prob rebuilds a third time",
          std::to_string(cache->mgHierarchyBuildCount()));
    check(bytesEqual(fresh.T, again.T, "re-solve after eviction T[]"),
          "rebuilt-after-eviction resolve of the original topology is still byte-identical to "
          "the very first solve");

    std::printf("[gpu] mg hierarchy cache: builds=%lld over 4 solves (fresh, post-teardown hit, "
                "different topology, evicted re-solve)\n",
                static_cast<long long>(cache->mgHierarchyBuildCount()));
  }

  // (9) NON-MG LATCHES NEVER TOUCH THE CACHE (adversarial review NIT). useMg_ is false for
  // cheb/jacobi, so ensureArena()'s entire `if (useMg_)` block — including the cache check —
  // never runs; mgHierarchyBuildCount() must stay 0 no matter how many times such a backend
  // solves, including across an arena teardown (there is no hierarchy for a teardown to threaten
  // here, but the count should be inert regardless of WHY the arena rebuilds).
  {
    std::unique_ptr<vk::GpuBackend> chebOnly = makeWithPrecond("cheb");
    const ConductionSolution c1 = chebOnly->solve(prob, 0);
    check(c1.ok && chebOnly->fallbackReason().empty(), "cheb-latched solve ran on device",
          chebOnly->fallbackReason() + c1.error);
    check(chebOnly->mgHierarchyBuildCount() == 0,
          "cheb latch: mgHierarchyBuildCount stays 0 after the first solve",
          std::to_string(chebOnly->mgHierarchyBuildCount()));
    chebOnly->forceArenaTeardownForTest();
    const ConductionSolution c2 = chebOnly->solve(prob, 0);
    check(c2.ok && chebOnly->fallbackReason().empty(),
          "cheb-latched post-teardown resolve ran on device",
          chebOnly->fallbackReason() + c2.error);
    check(chebOnly->mgHierarchyBuildCount() == 0,
          "cheb latch: mgHierarchyBuildCount stays 0 even after an arena teardown+rebuild",
          std::to_string(chebOnly->mgHierarchyBuildCount()));

    std::unique_ptr<vk::GpuBackend> jacobiOnly = makeWithPrecond("jacobi");
    const ConductionSolution j1 = jacobiOnly->solve(prob, 0);
    check(j1.ok && jacobiOnly->fallbackReason().empty(), "jacobi-latched solve ran on device",
          jacobiOnly->fallbackReason() + j1.error);
    check(jacobiOnly->mgHierarchyBuildCount() == 0, "jacobi latch: mgHierarchyBuildCount stays 0",
          std::to_string(jacobiOnly->mgHierarchyBuildCount()));
  }

  // (10) TEARDOWN-THEN-HIT ON THE DEGENERATE TOPOLOGY (adversarial review NIT): section (8)
  // only exercised a teardown+hit replay on a NON-degenerate (c=2) hierarchy. The degenerate
  // path (c=0, a single level, ar.mgActive false) is a distinct shape — no pools, no coarse
  // levels — and the cache stores and replays it exactly the same way: buildMgHierarchy() still
  // runs once, still gets cached, and a post-teardown resolve should still be a cache hit
  // (build count unchanged) reproducing the identical degenerate solve.
  {
    const ConductionProblem tiny = tinySlab();
    std::unique_ptr<vk::GpuBackend> deg = makeWithPrecond("mg");
    const ConductionSolution degFresh = deg->solve(tiny, 0);
    check(degFresh.ok && deg->fallbackReason().empty(), "degenerate cache-test solve ran on device",
          deg->fallbackReason() + degFresh.error);
    check(deg->mgHierarchyBuildCount() == 1,
          "degenerate topology: first solve builds the (1-level) hierarchy once",
          std::to_string(deg->mgHierarchyBuildCount()));
    check(deg->describe().find("degenerate") != std::string::npos,
          "degenerate cache-test backend discloses degeneracy", deg->describe());

    deg->forceArenaTeardownForTest();
    const ConductionSolution degHit = deg->solve(tiny, 0);
    check(degHit.ok && deg->fallbackReason().empty(),
          "degenerate post-teardown same-topology solve still runs on device",
          deg->fallbackReason() + degHit.error);
    check(deg->mgHierarchyBuildCount() == 1,
          "degenerate topology: post-teardown resolve reuses the cached 1-level hierarchy (no "
          "rebuild)",
          std::to_string(deg->mgHierarchyBuildCount()));
    check(bytesEqual(degFresh.T, degHit.T, "degenerate hit-path T[]"),
          "degenerate hit-path solve is byte-identical to the degenerate fresh-build solve");
    check(bytesEqual(degFresh.residualHistory, degHit.residualHistory,
                     "degenerate hit-path residualHistory"),
          "degenerate hit-path residualHistory byte-identical to the fresh-build solve");
    check(degFresh.iterations == degHit.iterations,
          "degenerate hit-path iteration count identical");
    const vk::GpuSolveStats& degHitSt = deg->lastStats();
    check(degHitSt.mgLevels == 0 && degHitSt.mgLevelN.empty(),
          "degenerate hit-path still reports no coarse levels (c=0 replayed correctly)",
          "mgLevels=" + std::to_string(degHitSt.mgLevels));
    check(deg->describe().find("degenerate") != std::string::npos,
          "degenerate cache-test backend still discloses degeneracy after the hit-path resolve",
          deg->describe());
  }

  return exitCode();
}
