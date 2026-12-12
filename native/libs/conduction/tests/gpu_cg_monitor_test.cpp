// ============================================================================================
// gpu_cg_monitor_test.cpp (label gpu) — the solve monitor on the GPU engine (E19 run window,
// step P2). Exits 125 (SKIP) where no shaderFloat64 device exists.
//
//   (a) a recording monitor changes no byte: T, residualHistory, iterations and
//       lastStats().chunkIters equal an unmonitored solve's on a fresh backend;
//   (b) the sequence: the set-up poll of solve(), the set-up poll after ensureArena(), then
//       iteration 0 and the prefix sums of chunkIters (10, 20, 30, 40, 50, 100, ...), each
//       residual bitwise residualHistory[k];
//   (c) a throw at chunk report 3 after a successful solve: SolveCancelled leaves solve(),
//       fallbackReason() is empty, lastField() is the first solve's handle, chunks == 3;
//   (d) after a throw at every point (solve() poll, post-ensureArena poll, iteration 0, chunk
//       1, chunk 3, the last chunk), on a warm backend and on a fresh one (the first solve of
//       the topology), a monitor-free solve on the SAME backend, nothing released, equals a
//       fresh backend's bytes; also after a release, and for a problem of another size;
//   (e) a throw at the post-ensureArena poll leaves fallbackReason() empty and no chunk ran;
//   (f) with setHostHeadroom(0) the solve falls back to the CPU and still reports (the CPU
//       sequence after the solve() poll); a cancel during that fallback leaves the reason set
//       (lead ruling 18) and no field; the next solve clears it before its set-up poll;
//   (e2) a solve that converges at its initial guess still reports iteration 0.
// ============================================================================================
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// The determinism suite's 12k rig (gpu_cg_chunk_test's fixture): at 1e-8 a cold solve needs
// 150 iterations, chunkIters {10, 10, 10, 10, 10, 50, 50}.
ConductionProblem rig(std::int64_t nx, std::int64_t ny, std::int64_t nz, double tolerance) {
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const std::int64_t total = nx * ny * nz;
  std::vector<std::uint8_t> solid(static_cast<std::size_t>(total), 1);
  const std::int64_t nxny = nx * ny;
  for (std::int64_t j = 5; j < ny - 5; j += 7) {
    for (std::int64_t i = 5; i < nx - 5; i += 9) {
      solid[static_cast<std::size_t>(i + nx * j + nxny * 3)] = 0;
    }
  }
  for (std::int64_t j = 0; j < ny; ++j) {
    for (std::int64_t i = 0; i < nx; ++i) {
      const std::int64_t idx = i + nx * j + nxny * (nz - 1);
      if (solid[static_cast<std::size_t>(idx)] == 1) prob.robin.push_back({idx, 4200.0, 250.0});
    }
  }
  prob.solid = freezeMask(std::move(solid));
  const double per = 220.0 / 100.0;
  std::int64_t placed = 0;
  for (std::int64_t j = 10; j < ny - 10 && placed < 100; ++j) {
    for (std::int64_t i = 10; i < nx - 10 && placed < 100; ++i) {
      prob.neumann.push_back({i + nx * j, per});
      ++placed;
    }
  }
  prob.tolerance = tolerance;
  prob.maxIterations = 5000;
  return prob;
}

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

struct Run {
  ConductionSolution sol;
  std::vector<std::int64_t> chunkIters;
};

void checkSame(const Run& expected, const Run& actual, const std::string& label) {
  check(expected.sol.ok && actual.sol.ok, label + ": both converge", actual.sol.error);
  check(bytesEqual(expected.sol.T, actual.sol.T), label + ": T bytes match");
  check(bytesEqual(expected.sol.residualHistory, actual.sol.residualHistory),
        label + ": residualHistory bytes match");
  check(expected.sol.iterations == actual.sol.iterations &&
            sameBits(expected.sol.residual, actual.sol.residual),
        label + ": iterations and final residual match",
        std::to_string(expected.sol.iterations) + " vs " + std::to_string(actual.sol.iterations));
  check(expected.chunkIters == actual.chunkIters, label + ": chunkIters match");
}

std::unique_ptr<vk::GpuBackend> fresh() {
  std::string reason;
  std::unique_ptr<vk::GpuBackend> gpu = vk::makeGpuBackend(reason);
  if (!gpu) {
    fail("a second GPU backend could not be made", reason);
    std::exit(exitCode() != 0 ? exitCode() : 1);
  }
  return gpu;
}

Run solveOn(vk::GpuBackend& gpu, const ConductionProblem& problem) {
  Run run;
  run.sol = gpu.solve(problem);
  run.chunkIters = gpu.lastStats().chunkIters;
  check(gpu.fallbackReason().empty(), "the solve ran on the GPU", gpu.fallbackReason());
  return run;
}

struct Recorder {
  std::vector<SolveIteration> reports;
  SolveMonitor monitor() {
    return [this](const SolveIteration& report) { reports.push_back(report); };
  }
};

// Throws SolveCancelled at report number `throwAt` (0-based; report 0 is solve()'s set-up poll)
// and counts reports that arrive after the throw.
struct Thrower {
  std::size_t throwAt{0};
  std::size_t seen{0};
  std::size_t afterThrow{0};
  bool thrown{false};
  SolveMonitor monitor() {
    return [this](const SolveIteration&) {
      if (thrown) {
        ++afterThrow;
        return;
      }
      if (seen++ == throwAt) {
        thrown = true;
        throw SolveCancelled{};
      }
    };
  }
};

bool cancelAt(vk::GpuBackend& gpu, const ConductionProblem& problem, std::size_t throwAt,
              const std::string& label) {
  Thrower thrower;
  thrower.throwAt = throwAt;
  gpu.setSolveMonitor(thrower.monitor());
  bool cancelled = false;
  try {
    (void)gpu.solve(problem);
  } catch (const SolveCancelled&) {
    cancelled = true;
  } catch (const std::exception& error) {
    fail(label + ": solve() threw a std::exception", error.what());
  }
  gpu.setSolveMonitor({});
  check(cancelled, label + ": solve() throws SolveCancelled");
  check(thrower.thrown && thrower.seen == throwAt + 1, label + ": the throw came at the chosen report",
        "seen=" + std::to_string(thrower.seen) + " throwAt=" + std::to_string(throwAt));
  check(thrower.afterThrow == 0, label + ": no report follows the throw");
  return cancelled;
}

}  // namespace

int main() {
  std::unique_ptr<vk::GpuBackend> firstPtr = cryo::testing::acquireGpuBackendOrSkip();
  vk::GpuBackend& plainGpu = *firstPtr;
  const ConductionProblem p = rig(50, 40, 6, 1e-8);
  const ConductionProblem q = rig(44, 36, 7, 1e-8);

  try {
    // ---- (a) byte neutrality -----------------------------------------------------------------
    const Run plain = solveOn(plainGpu, p);
    Recorder recorder;
    const std::unique_ptr<vk::GpuBackend> monitoredPtr = fresh();
    monitoredPtr->setSolveMonitor(recorder.monitor());
    const Run monitored = solveOn(*monitoredPtr, p);
    monitoredPtr->setSolveMonitor({});
    checkSame(plain, monitored, "(a) monitored vs none");
    const std::size_t chunks = plain.chunkIters.size();
    check(chunks >= 6, "(a) the rig runs at least six chunks", std::to_string(chunks));

    // ---- (b) the report sequence -----------------------------------------------------------
    {
      const std::vector<SolveIteration>& r = recorder.reports;
      const std::vector<double>& h = monitored.sol.residualHistory;
      check(r.size() == chunks + 3, "(b) two set-up polls, iteration 0 and one report per chunk",
            "reports=" + std::to_string(r.size()) + " chunks=" + std::to_string(chunks));
      check(h.size() == chunks + 1, "(b) residualHistory has one entry per boundary");
      std::string seq;
      for (const SolveIteration& s : r) seq += std::to_string(s.iteration) + " ";
      std::printf("[gpu] report iterations: %s\n", seq.c_str());
      if (r.size() == chunks + 3 && h.size() == chunks + 1) {
        check(r[0].iteration == 0 && std::isnan(r[0].residual) && std::isnan(r[0].initialResidual) &&
                  r[1].iteration == 0 && std::isnan(r[1].residual) && std::isnan(r[1].initialResidual),
              "(b) reports 0 and 1 are the set-up polls (iteration 0, NaN residuals)");
        bool iterations = true, residuals = true, initial = true, bounds = true;
        std::int64_t sum = 0;
        for (std::size_t k = 0; k <= chunks; ++k) {
          if (k > 0) sum += plain.chunkIters[k - 1];
          const SolveIteration& s = r[k + 2];
          iterations = iterations && s.iteration == sum;
          residuals = residuals && sameBits(s.residual, h[k]);
          initial = initial && sameBits(s.initialResidual, h[0]);
          bounds = bounds && s.maxIterations == p.maxIterations && s.tolerance == p.tolerance;
        }
        check(iterations, "(b) report iterations are 0 and the prefix sums of chunkIters", seq);
        check(residuals, "(b) each report's residual is residualHistory[k], bitwise");
        check(initial, "(b) each report's initialResidual is residualHistory[0], bitwise");
        check(bounds && r[0].maxIterations == p.maxIterations && r[1].tolerance == p.tolerance,
              "(b) every report carries maxIterations and tolerance");
        const std::int64_t expected[] = {0, 10, 20, 30, 40, 50, 100};
        bool schedule = chunks >= 6;
        for (std::size_t k = 0; schedule && k < 7; ++k)
          schedule = r[k + 2].iteration == expected[k];
        check(schedule, "(b) the first reports are at 0, 10, 20, 30, 40, 50, 100", seq);
      }
    }

    // ---- (c) a throw at chunk report 3 after a successful solve -----------------------------
    // Report numbering: 0 solve() poll, 1 post-ensureArena poll, 2 iteration 0, 2 + c chunk c.
    const std::size_t atSolvePoll = 0, atArenaPoll = 1, atIteration0 = 2;
    const std::size_t atChunk1 = 3, atChunk3 = 5, atLast = chunks + 2;
    {
      vk::GpuBackend& gpu = *monitoredPtr;  // its last solve succeeded and published a field
      const std::shared_ptr<GpuFieldHandle> before = gpu.lastField();
      check(before != nullptr, "(c) the first solve published a field");
      cancelAt(gpu, p, atChunk3, "(c) chunk 3");
      check(gpu.fallbackReason().empty(), "(c) fallbackReason() is empty after the cancel",
            gpu.fallbackReason());
      check(gpu.lastField() == before, "(c) lastField() is the first solve's handle");
      check(gpu.lastStats().chunks == 3, "(c) lastStats().chunks == 3",
            std::to_string(gpu.lastStats().chunks));
      // (d) on the same backend, nothing released.
      checkSame(plain, solveOn(gpu, p), "(d) after a chunk-3 throw, no release");
      cancelAt(gpu, p, atChunk3, "(d) chunk 3 again");
      gpu.releaseRetained();
      checkSame(plain, solveOn(gpu, p), "(d) after a chunk-3 throw and a release");
      // Another size after a throw, then the first size again (arena rebuilt both ways).
      const std::unique_ptr<vk::GpuBackend> freshQ = fresh();
      const Run plainQ = solveOn(*freshQ, q);
      cancelAt(gpu, p, atChunk3, "(d) chunk 3 before another size");
      checkSame(plainQ, solveOn(gpu, q), "(d) another size after a chunk-3 throw, no release");
      cancelAt(gpu, q, atChunk3, "(d) chunk 3 on the other size");
      checkSame(plain, solveOn(gpu, p), "(d) the first size after a throw on the other size");
    }

    // ---- (d) every point, warm and cold; (e) the post-ensureArena poll -----------------------
    struct Point {
      const char* name;
      std::size_t index;
    };
    const Point points[] = {{"the solve() poll", atSolvePoll},   {"the post-ensureArena poll", atArenaPoll},
                            {"iteration 0", atIteration0},       {"chunk 1", atChunk1},
                            {"chunk 3", atChunk3},               {"the last chunk", atLast}};
    {
      // Warm: one backend that has solved p, a throw at each point, then a plain solve.
      const std::unique_ptr<vk::GpuBackend> warm = fresh();
      checkSame(plain, solveOn(*warm, p), "(d) warm-up");
      for (const Point& point : points) {
        const std::string at = std::string(" at ") + point.name;
        const std::shared_ptr<GpuFieldHandle> before = warm->lastField();
        cancelAt(*warm, p, point.index, "(d) warm" + at);
        check(warm->fallbackReason().empty(), "(d) warm" + at + ": fallbackReason() is empty",
              warm->fallbackReason());
        check(warm->lastField() == before && before != nullptr,
              "(d) warm" + at + ": lastField() is unchanged");
        checkSame(plain, solveOn(*warm, p), "(d) warm, after a throw" + at + ", no release");
      }
    }
    for (const Point& point : points) {
      // Cold: the throwing solve is the first solve of the topology on a fresh backend.
      const std::string at = std::string(" at ") + point.name;
      const std::unique_ptr<vk::GpuBackend> cold = fresh();
      cancelAt(*cold, p, point.index, "(d) cold" + at);
      check(cold->fallbackReason().empty(), "(d) cold" + at + ": fallbackReason() is empty",
            cold->fallbackReason());
      check(cold->lastField() == nullptr, "(d) cold" + at + ": no field is published");
      if (point.index == atArenaPoll) {
        // (e): the throw came after the arena was built and before any chunk.
        check(cold->lastStats().chunks == 0, "(e) no chunk ran before the post-ensureArena poll");
      }
      checkSame(plain, solveOn(*cold, p), "(d) cold, after a throw" + at + ", no release");
    }

    // ---- (e2) a solve that converges at its initial guess still reports iteration 0 ------
    // The report comes BEFORE the initial-guess exit (a solve-for probe of zero power takes it).
    {
      const ConductionProblem loose = rig(50, 40, 6, 1e3);
      Recorder rec;
      const std::unique_ptr<vk::GpuBackend> gpu = fresh();
      gpu->setSolveMonitor(rec.monitor());
      const Run run = solveOn(*gpu, loose);
      gpu->setSolveMonitor({});
      const std::vector<SolveIteration>& r = rec.reports;
      check(run.sol.ok && run.sol.iterations == 0, "(e2) the rig converges at its initial guess",
            std::to_string(run.sol.iterations));
      check(r.size() == 3, "(e2) two set-up polls, then the iteration-0 report",
            "reports=" + std::to_string(r.size()));
      if (r.size() == 3 && !run.sol.residualHistory.empty()) {
        check(std::isnan(r[0].residual) && std::isnan(r[1].residual) && r[2].iteration == 0 &&
                  std::isfinite(r[2].residual) && r[2].residual <= loose.tolerance &&
                  sameBits(r[2].residual, run.sol.residualHistory[0]),
              "(e2) the iteration-0 report carries residualHistory[0], within tolerance");
      }
    }

    // ---- (f) the CPU fallback reports, and a cancel during it keeps the reason ---------------
    {
      const ConductionSolution cpuRef = makeConductionBackend(BackendPreference::Cpu)->solve(p);
      const std::unique_ptr<vk::GpuBackend> gpu = fresh();
      gpu->setHostHeadroom(std::uint64_t{0});
      Recorder fallback;
      gpu->setSolveMonitor(fallback.monitor());
      const ConductionSolution s = gpu->solve(p);
      gpu->setSolveMonitor({});
      check(!gpu->fallbackReason().empty(), "(f) headroom 0 sends the solve to the CPU");
      check(s.ok && bytesEqual(s.T, cpuRef.T) && bytesEqual(s.residualHistory, cpuRef.residualHistory),
            "(f) the fallback gives the CPU engine's bytes", s.error);
      const std::vector<SolveIteration>& r = fallback.reports;
      const std::size_t n = static_cast<std::size_t>(s.iterations);
      check(r.size() == n + 2, "(f) the fallback reports: the solve() poll and iterations 0..N",
            "reports=" + std::to_string(r.size()) + " N=" + std::to_string(n));
      bool sequence = r.size() == n + 2 && std::isnan(r[0].residual);
      for (std::size_t k = 0; sequence && k <= n; ++k)
        sequence = r[k + 1].iteration == static_cast<std::int64_t>(k) &&
                   sameBits(r[k + 1].residual, s.residualHistory[k]);
      check(sequence, "(f) the fallback reports carry iteration k and residualHistory[k]");

      // Report 3 on the fallback: 0 the solve() poll (no post-ensureArena poll on a guard
      // miss), 1 iteration 0, 2 iteration 1, 3 iteration 2.
      cancelAt(*gpu, p, 3, "(f) a cancel at CPU iteration 2 of the fallback");
      check(!gpu->fallbackReason().empty(),
            "(f) fallbackReason() stays set after a cancel during the fallback (ruling 18)");
      check(gpu->lastField() == nullptr, "(f) no field after a cancel during the fallback");
      gpu->setHostHeadroom(std::nullopt);
      // The next solve clears the previous solve's reason BEFORE its set-up poll: a cancel at
      // that poll leaves the reason empty, as that solve left it (it never fell back).
      cancelAt(*gpu, p, atSolvePoll, "(f) a cancel at the solve() poll after a fallback");
      check(gpu->fallbackReason().empty(),
            "(f) a cancel at the next solve()'s poll leaves no stale fallback reason",
            gpu->fallbackReason());
      checkSame(plain, solveOn(*gpu, p), "(f) the same backend on the GPU again");
    }
  } catch (const std::exception& error) {
    fail("gpu_cg_monitor_test threw", error.what());
  } catch (const SolveCancelled&) {
    fail("gpu_cg_monitor_test: an unexpected SolveCancelled escaped", "");
  }
  return exitCode();
}
