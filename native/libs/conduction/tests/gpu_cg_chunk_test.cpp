// ============================================================================================
// gpu_cg_chunk_test.cpp (label gpu) — the R3 two-tier chunk-schedule gate.
//
// The schedule contract (CG_KERNELS.md invariant 3, amended 2026-08-15): FINE chunks of
// kFineChunkIterations = 10 while fewer than kFinePhaseIterations = 50 iterations have
// executed, COARSE chunks of kChunkIterations = 50 after — a pure function of
// (executed-iteration count, the CRYO_GPU_CHUNK construction latch), never of device data.
// Assertions, on the determinism suite's 12 k rig (degenerate MG ⇒ the Chebyshev apply — the
// same sequence every parity fixture runs):
//   (1) ≥50-BOUNDARY PRESERVATION as a gated fact: a cold solve at 1e-8 needs > 100 iterations,
//       so it executes EXACTLY the pre-R3 count (150) with chunkIters {10,10,10,10,10,50,50},
//       and its T[] is byte-identical to the same solve under CRYO_GPU_CHUNK=uniform (which
//       executes {50,50,50}) — the schedule cannot move any solve that needs > 50 iterations.
//   (1b) shared-boundary VALUE equality: the surviving boundaries carry the same iterate, so
//       the recorded residuals match BIT-FOR-BIT against the uniform run — the byte half of
//       boundary preservation, not just the counts.
//   (2) FINE-EXIT RESOLUTION, two rigs: (a) a warm resume from the CONVERGED 1e-8 field
//       (legitimately exits at the guess — the pre-loop path); (b) the NON-VACUOUS pin: a
//       deterministic integer-hash PERTURBATION of that field pushes rr0 back above tolerance,
//       and the resume must then converge INSIDE the fine phase (0 < iterations < 50) while
//       the uniform latch pays exactly one full coarse chunk on the identical problem.
//   (3) rr0 NO LONGER FROZEN: the warm solve's residualHistory[0] is strictly below the cold
//       solve's (the profiling fingerprint R2 exists to kill, pinned at the engine level).
//   (4) WARM-START EFFECTIVENESS across a tolerance tightening: resuming a 1e-10 solve from
//       the 1e-8 field costs strictly fewer iterations than the cold 1e-10 solve.
//   (5) per-device byte determinism: the warm two-tier solve reruns bit-identically
//       (T[] + residualHistory + iteration count), and chunkIters sums to iterations.
//   (6) the dev grammar drives the schedule: twotier:fine=25,prefix=100 solves the cold rig
//       with chunk shape {25,25,25,25,50} and byte-identical T (its boundary set is also a
//       superset at the 150-iteration exit); describe() discloses every latch, and the edge
//       values the divisibility rules admit (fine=50, prefix=0, fine=2/prefix=1000) are
//       acceptance-pinned.
//   (7) REJECT-policy fuzz over malformed CRYO_GPU_CHUNK strings — including the
//       superset-breaking divisibility violations (fine=3; fine=20,prefix=100; prefix=20) —
//       "(ignored …)" disclosure + an intact compiled default, never a clamp or partial
//       application.
//   (8) cross-process latch inheritance: a child re-execution with CRYO_GPU_CHUNK=uniform in
//       its environment constructs a backend whose describe() says so (the NON-default value —
//       the mg-test 5b precedent: the default cannot prove the environment crossed).
// The env latch is process-local (_putenv before each construction, cleared after) — the
// gpu_cg_cheb_test / gpu_cg_mg_test pattern.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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
using cryo::testing::ulpDistance;

namespace {

// The determinism suite's problem verbatim (conduction_determinism_test.cpp) at tolerance
// 1e-8: internal voids exercise renumbering; the Chebyshev path needs 150 iterations here
// (> 100 — the boundary-preservation precondition, asserted rather than assumed below).
ConductionProblem makeProblem(double tolerance) {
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
  prob.tolerance = tolerance;
  prob.maxIterations = 5000;
  return prob;
}

std::unique_ptr<vk::GpuBackend> makeWithChunk(const char* mode) {
  const std::string assignment = std::string("CRYO_GPU_CHUNK=") + mode;
  _putenv(assignment.c_str());
  std::string reason;
  std::unique_ptr<vk::GpuBackend> be = vk::makeGpuBackend(reason);
  _putenv("CRYO_GPU_CHUNK=");  // clear — the latch already captured it
  if (!be) {
    std::printf("[gpu] SKIP: %s\n", reason.c_str());
    std::fflush(stdout);
    std::exit(125);
  }
  return be;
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
      std::printf("[gpu] %s: FIRST diff at [%zu]: %.17g vs %.17g, ulp distance %lld\n", what, i,
                  a[i], b[i], static_cast<long long>(ulpDistance(a[i], b[i])));
      break;
    }
  }
  return false;
}

std::string itersOf(const vk::GpuSolveStats& st) {
  std::string s;
  for (size_t i = 0; i < st.chunkIters.size(); ++i)
    s += (i ? "," : "") + std::to_string(st.chunkIters[i]);
  return s;
}

bool chunkItersAre(const vk::GpuSolveStats& st, const std::vector<int64_t>& want) {
  return st.chunkIters == want;
}

// Latch-proof child: construct the backend from the INHERITED environment, write describe() to
// the file, exit. No solve — this exists only to prove a NON-DEFAULT chunk latch crossed the
// process boundary (the compiled default is twotier, so a default child proves nothing).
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

// Re-execute this binary with the child marker AND the given chunk latch in the environment
// block the child inherits. Returns the child exit code (−1 = spawn failure).
int spawnChild(const char* exePath, const std::string& outPath, const char* chunk) {
#ifdef _WIN32
  std::string cmd = std::string("\"") + exePath + "\"";
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  SetEnvironmentVariableA("CRYO_GPU_CHUNK_CHILD_DESCRIBE", outPath.c_str());
  SetEnvironmentVariableA("CRYO_GPU_CHUNK", chunk);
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
  SetEnvironmentVariableA("CRYO_GPU_CHUNK_CHILD_DESCRIBE", nullptr);
  SetEnvironmentVariableA("CRYO_GPU_CHUNK", nullptr);
  return spawned ? static_cast<int>(code) : -1;
#else
  setenv("CRYO_GPU_CHUNK_CHILD_DESCRIBE", outPath.c_str(), 1);
  setenv("CRYO_GPU_CHUNK", chunk, 1);
  const std::string cmd = std::string("\"") + exePath + "\"";
  const int rc = std::system(cmd.c_str());
  unsetenv("CRYO_GPU_CHUNK_CHILD_DESCRIBE");
  unsetenv("CRYO_GPU_CHUNK");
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
  if (const char* d = std::getenv("CRYO_GPU_CHUNK_CHILD_DESCRIBE"); d && d[0])
    return runChildDescribe(d);

  const ConductionProblem prob8 = makeProblem(1e-8);

  std::unique_ptr<vk::GpuBackend> def = cryo::testing::acquireGpuBackendOrSkip();
  std::unique_ptr<vk::GpuBackend> uni = makeWithChunk("uniform");

  // describe() discloses both latches.
  check(def->describe().find("[chunk=twotier f=10 p=50]") != std::string::npos,
        "default latch disclosed in describe()", def->describe());
  check(uni->describe().find("[chunk=uniform]") != std::string::npos,
        "uniform latch disclosed in describe()", uni->describe());

  // (1) ≥50-boundary preservation: cold solve, needed > 100 ⇒ identical executed count and
  //     identical bytes under BOTH schedules.
  const ConductionSolution coldT = def->solve(prob8, 0);
  const vk::GpuSolveStats coldSt = def->lastStats();
  const ConductionSolution coldU = uni->solve(prob8, 0);
  const vk::GpuSolveStats coldUSt = uni->lastStats();
  check(coldT.ok && def->fallbackReason().empty(), "two-tier cold solve on device", coldT.error);
  check(coldU.ok && uni->fallbackReason().empty(), "uniform cold solve on device", coldU.error);
  std::printf("[gpu] chunk: cold iterations twotier=%lld (chunks %s) uniform=%lld (chunks %s)\n",
              static_cast<long long>(coldT.iterations), itersOf(coldSt).c_str(),
              static_cast<long long>(coldU.iterations), itersOf(coldUSt).c_str());
  check(coldT.iterations > 2 * vk::kChunkIterations,
        "cold rig needs > 100 iterations (preservation precondition has headroom)",
        std::to_string(coldT.iterations));
  check(coldT.iterations == coldU.iterations,
        "cold executed count identical across schedules (>=50-boundary preservation)",
        std::to_string(coldT.iterations) + " vs " + std::to_string(coldU.iterations));
  check(bytesEqual(coldT.T, coldU.T, "cold two-tier vs uniform T[]"),
        "cold T[] byte-identical across schedules");
  check(chunkItersAre(coldSt, {10, 10, 10, 10, 10, 50, 50}),
        "two-tier cold chunk shape is {10x5, 50x2}", itersOf(coldSt));
  check(chunkItersAre(coldUSt, {50, 50, 50}), "uniform cold chunk shape is {50x3}",
        itersOf(coldUSt));
  check(coldT.residualHistory.size() == coldSt.chunkIters.size() + 1,
        "residualHistory = init + one entry per chunk",
        std::to_string(coldT.residualHistory.size()));
  // (1b) shared-boundary VALUE equality: entries at {init, 50, 100, 150} are computed from
  // the same iterate under both schedules — bit-equal doubles, the byte half of preservation.
  check(coldU.residualHistory.size() == 4, "uniform history = init + 3 chunks",
        std::to_string(coldU.residualHistory.size()));
  if (coldT.residualHistory.size() == 8 && coldU.residualHistory.size() == 4) {
    check(coldT.residualHistory[0] == coldU.residualHistory[0] &&
              coldT.residualHistory[5] == coldU.residualHistory[1] &&
              coldT.residualHistory[6] == coldU.residualHistory[2] &&
              coldT.residualHistory[7] == coldU.residualHistory[3],
          "residualHistory bit-equal at the shared boundaries {init, 50, 100, 150}");
  }

  // (2)+(3) fine-exit resolution + rr0 no longer frozen: warm resume at the SAME tolerance.
  ConductionProblem warm8 = prob8;
  warm8.initialT = std::make_shared<const std::vector<double>>(coldT.T);
  const ConductionSolution warmT = def->solve(warm8, 0);
  const vk::GpuSolveStats warmSt = def->lastStats();
  const ConductionSolution warmU = uni->solve(warm8, 0);
  check(warmT.ok && warmU.ok, "warm resumes converge", warmT.error + warmU.error);
  std::printf("[gpu] chunk: warm resume iterations twotier=%lld (chunks %s) uniform=%lld; "
              "rr0 warm=%.3e vs cold=%.3e\n",
              static_cast<long long>(warmT.iterations), itersOf(warmSt).c_str(),
              static_cast<long long>(warmU.iterations), warmT.residualHistory[0],
              coldT.residualHistory[0]);
  check(warmT.iterations <= vk::kFineChunkIterations,
        "warm resume exits within ONE fine chunk under two-tier",
        std::to_string(warmT.iterations));
  // On this rig the 150-boundary exit lands FAR below 1e-8, so the resume converges AT THE
  // GUESS under both schedules (iterations 0 — the pre-loop exit; the || covers a driver whose
  // rr lands within an ulp of the boundary). The STRICT fine-boundary pins live in (2b/2c).
  check(warmU.iterations == 0 || warmU.iterations == vk::kChunkIterations,
        "uniform warm resume pays the full coarse quantum (or converges at the guess)",
        std::to_string(warmU.iterations));
  check(warmT.residualHistory[0] < coldT.residualHistory[0],
        "warm rr0 strictly below the cold rr0 (no longer frozen)",
        std::to_string(warmT.residualHistory[0]) + " vs " +
            std::to_string(coldT.residualHistory[0]));

  // (2c) CONVERGENCE EXIT AT A FINE BOUNDARY — the non-vacuous pin. A deterministic
  // integer-hash perturbation (Knuth multiplicative, no <random> anywhere near the solver
  // sources) pushes the converged field's rr0 back above tolerance by a calibrated amount, so
  // the resume does REAL work and must exit inside the fine phase; the uniform latch on the
  // identical problem pays exactly one full coarse chunk (no converge-at-guess escape: rr0 >
  // tol is asserted first).
  {
    std::vector<double> pert = coldT.T;  // full grid; NaN void entries preserved (assembly skips)
    for (std::size_t i = 0; i < pert.size(); ++i) {
      if (std::isfinite(pert[i])) {
        // Magnitude calibrated so rr0 lands decades above tolerance yet the resume converges
        // comfortably inside the 50-iteration fine phase (~30 needed at the Chebyshev rate of
        // roughly 20 iterations/decade on this rig; measured counts in the commit message).
        const double noise =
            static_cast<double>((static_cast<uint32_t>(i) * 2654435761u) % 1024u) / 1024.0 - 0.5;
        pert[i] += 2e-7 * noise;
      }
    }
    ConductionProblem warmPert = prob8;
    warmPert.initialT = std::make_shared<const std::vector<double>>(std::move(pert));
    const ConductionSolution wp = def->solve(warmPert, 0);
    const vk::GpuSolveStats wpSt = def->lastStats();
    const ConductionSolution wpU = uni->solve(warmPert, 0);
    std::printf("[gpu] chunk: perturbed resume twotier=%lld iters (chunks %s, rr0=%.3e) "
                "uniform=%lld iters\n",
                static_cast<long long>(wp.iterations), itersOf(wpSt).c_str(),
                wp.residualHistory.empty() ? -1.0 : wp.residualHistory[0],
                static_cast<long long>(wpU.iterations));
    check(wp.ok && wpU.ok, "perturbed resumes converge", wp.error + wpU.error);
    check(!wp.residualHistory.empty() && wp.residualHistory[0] > prob8.tolerance,
          "perturbed rr0 above tolerance (the resume does real work)",
          wp.residualHistory.empty() ? "empty" : std::to_string(wp.residualHistory[0]));
    check(wp.iterations > 0 && wp.iterations < vk::kChunkIterations,
          "perturbed resume converges INSIDE the fine phase (0 < iters < 50)",
          std::to_string(wp.iterations));
    check(wpU.iterations == vk::kChunkIterations,
          "uniform pays exactly one full coarse chunk on the identical resume",
          std::to_string(wpU.iterations));
  }

  // (2b) SCHEDULE MECHANICS with zero convergence dependence: tolerance 0 (unreachable) and
  //      maxIterations 30 forces the loop to run to the cap — two-tier must submit exactly
  //      three FINE chunks ({10,10,10}, landing on 30 exactly), while uniform pays one full
  //      coarse chunk (50, the pre-R3 cap-overshoot semantics, preserved). This is the one
  //      assertion that proves fine chunks really submit and count, independent of any
  //      preconditioner's convergence behavior.
  {
    ConductionProblem cap = makeProblem(0.0);
    cap.maxIterations = 30;
    const ConductionSolution capT = def->solve(cap, 0);
    const vk::GpuSolveStats capSt = def->lastStats();
    const ConductionSolution capU = uni->solve(cap, 0);
    std::printf("[gpu] chunk: cap rig (tol 0, max 30) twotier=%lld (chunks %s) uniform=%lld\n",
                static_cast<long long>(capT.iterations), itersOf(capSt).c_str(),
                static_cast<long long>(capU.iterations));
    check(capT.iterations == 30 && chunkItersAre(capSt, {10, 10, 10}),
          "cap rig: two-tier lands on the cap with three fine chunks", itersOf(capSt));
    check(capU.iterations == vk::kChunkIterations,
          "cap rig: uniform pays the coarse quantum (pre-R3 overshoot semantics preserved)",
          std::to_string(capU.iterations));
  }

  // (4) warm-start effectiveness across a tolerance tightening (the 1e-8 chunk-boundary exit
  //     lands FAR below 1e-8 on this rig, so the resume may legitimately converge at the
  //     guess — the assertions below only require it to be strictly cheaper than cold).
  const ConductionProblem prob10 = makeProblem(1e-10);
  const ConductionSolution cold10 = def->solve(prob10, 0);
  ConductionProblem warm10 = prob10;
  warm10.initialT = std::make_shared<const std::vector<double>>(coldT.T);
  const ConductionSolution warmRes10 = def->solve(warm10, 0);
  const vk::GpuSolveStats warm10St = def->lastStats();
  check(cold10.ok && warmRes10.ok, "1e-10 solves converge", cold10.error + warmRes10.error);
  std::printf("[gpu] chunk: 1e-10 cold=%lld iters, warm-from-1e-8=%lld iters (chunks %s)\n",
              static_cast<long long>(cold10.iterations),
              static_cast<long long>(warmRes10.iterations), itersOf(warm10St).c_str());
  check(warmRes10.iterations < cold10.iterations,
        "warm 1e-10 resume costs strictly fewer iterations than cold",
        std::to_string(warmRes10.iterations) + " vs " + std::to_string(cold10.iterations));
  check(warmRes10.residualHistory[0] < cold10.residualHistory[0],
        "warm 1e-10 rr0 strictly below cold rr0");

  // (5) per-device byte determinism of the warm two-tier solve + chunkIters bookkeeping.
  const ConductionSolution warmT2 = def->solve(warm8, 0);
  const vk::GpuSolveStats warmSt2 = def->lastStats();
  check(bytesEqual(warmT.T, warmT2.T, "warm rerun T[]"), "warm rerun T[] byte-identical");
  check(warmT.residualHistory == warmT2.residualHistory,
        "warm rerun residualHistory byte-identical");
  check(warmT.iterations == warmT2.iterations, "warm rerun iteration count identical");
  check(warmSt.chunkIters == warmSt2.chunkIters, "warm rerun chunk shape identical");
  int64_t sumIters = 0;
  for (int64_t ci : warmSt.chunkIters) sumIters += ci;
  check(sumIters == warmT.iterations, "chunkIters sums to the executed count",
        std::to_string(sumIters) + " vs " + std::to_string(warmT.iterations));

  // (6) the dev grammar drives the schedule: fine=25, prefix=100.
  {
    std::unique_ptr<vk::GpuBackend> dev = makeWithChunk("twotier:fine=25,prefix=100");
    check(dev->describe().find("[chunk=twotier f=25 p=100]") != std::string::npos,
          "dev grammar disclosed in describe()", dev->describe());
    const ConductionSolution devCold = dev->solve(prob8, 0);
    const vk::GpuSolveStats devSt = dev->lastStats();
    check(devCold.ok, "dev-grammar cold solve converges", devCold.error);
    // Boundaries {25, 50, 75, 100, 150}: needed > 100 (asserted above) ⇒ exit at 150.
    check(devCold.iterations == coldT.iterations,
          "dev-grammar cold executed count preserved (needed > prefix)",
          std::to_string(devCold.iterations));
    check(chunkItersAre(devSt, {25, 25, 25, 25, 50}), "dev-grammar chunk shape {25x4, 50}",
          itersOf(devSt));
    check(bytesEqual(devCold.T, coldT.T, "dev-grammar cold T[]"),
          "dev-grammar cold T[] byte-identical (boundary superset at 150)");
  }

  // (6b) divisibility-edge ACCEPTANCE pins: the values the grammar admits at its bounds must
  // construct with the exact latch disclosed and no reject note — a future tightening that
  // silently drops them fails here, not in a sweep.
  {
    const struct {
      const char* mode;
      const char* want;
    } kAccept[] = {{"twotier:fine=50", "[chunk=twotier f=50 p=50]"},
                   {"twotier:prefix=0", "[chunk=twotier f=10 p=0]"},
                   {"twotier:fine=2,prefix=1000", "[chunk=twotier f=2 p=1000]"}};
    for (const auto& a : kAccept) {
      std::unique_ptr<vk::GpuBackend> be = makeWithChunk(a.mode);
      const std::string d = be->describe();
      check(d.find(a.want) != std::string::npos,
            std::string("accepted latch '") + a.mode + "' disclosed verbatim", d);
      check(d.find("(ignored CRYO_GPU_CHUNK=") == std::string::npos,
            std::string("accepted latch '") + a.mode + "' carries no reject note", d);
    }
  }

  // (7) latch fuzz — the REJECT policy is a contract, so it is gated, not just documented.
  // The last three are the boundary-superset DIVISIBILITY violations: fine=3 skips every old
  // boundary; fine=20,prefix=100 can EXECUTE MORE than uniform (60 where uniform ran 50);
  // prefix=20 shifts every coarse boundary off the multiples of 50.
  {
    const char* kBadLatches[] = {"twotier:",           "twotier:fine=1",
                                 "twotier:fine=60",    "twotier:prefix=1001",
                                 "twotier:fine=10,fine=10", "twotier:bogus=1",
                                 "twotier:fine=10,",   "TWOTIER",
                                 "uniform ",           "twotier:fine=3",
                                 "twotier:fine=20,prefix=100", "twotier:prefix=20"};
    for (const char* bad : kBadLatches) {
      std::unique_ptr<vk::GpuBackend> be = makeWithChunk(bad);
      const std::string d = be->describe();
      check(d.find("(ignored CRYO_GPU_CHUNK=") != std::string::npos,
            std::string("rejected latch '") + bad + "' is disclosed in describe()", d);
      check(d.find("[chunk=twotier f=10 p=50") != std::string::npos,
            std::string("rejected latch '") + bad + "' leaves the compiled default intact", d);
    }
    std::printf("[gpu] chunk latch fuzz: %zu malformed CRYO_GPU_CHUNK strings all rejected "
                "loudly\n",
                sizeof(kBadLatches) / sizeof(kBadLatches[0]));
  }

  // (8) cross-process inheritance of the NON-default latch.
  {
    const std::string exe = ownExePath(argv[0]);
    check(!exe.empty(), "own executable path resolvable");
    const std::string descPath = "gpu_cg_chunk_child_desc.txt";
    const int drc = spawnChild(exe.c_str(), descPath, "uniform");
    check(drc == 0, "latch-proof child re-execution succeeded", "exit code " + std::to_string(drc));
    if (drc == 0) {
      std::ifstream df(descPath, std::ios::binary);
      std::string childDesc;
      if (df.is_open()) {
        std::getline(df, childDesc);
        df.close();
      }
      std::printf("[gpu] child describe (uniform inherited): %s\n", childDesc.c_str());
      check(childDesc.find("[chunk=uniform]") != std::string::npos,
            "child inherited the NON-DEFAULT chunk latch", childDesc);
      std::remove(descPath.c_str());
    }
  }

  return exitCode();
}
