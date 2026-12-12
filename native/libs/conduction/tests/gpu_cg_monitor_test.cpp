// ============================================================================================
// gpu_cg_monitor_test.cpp (label gpu) — the solve monitor on the GPU engine (E19 run window,
// steps P2 and P10). Exits 125 (SKIP) where no shaderFloat64 device exists.
//
//   (a) a recording monitor changes no byte: T, residualHistory, iterations and the chunk
//       statistics (chunks, chunkIters, one chunkMs entry per chunk) equal an unmonitored
//       solve's on a fresh backend;
//   (b) the sequence: the set-up poll of solve(), the set-up poll after ensureArena(), then
//       iteration 0, the fine chunks 10..50 and, inside every coarse chunk, a report after each
//       fine sub-submission (60, 70, 80, 90, 100, 110, ...; lead ruling 39); a coarse-boundary
//       report carries residualHistory[k] bitwise, and every report carries bitwise the residual
//       a solve with fine chunks everywhere (twotier:fine=10,prefix=1000) records at that
//       iteration; each sub-chunk is one fine-CB submission, and a solve without a monitor
//       submits one CB per chunk (it is never split);
//   (c) a throw at chunk report 3 after a successful solve: SolveCancelled leaves solve(),
//       fallbackReason() is empty, lastField() is the first solve's handle, chunks == 3;
//   (d) after a throw at every point (solve() poll, post-ensureArena poll, iteration 0, chunk
//       1, chunk 3, the sub-boundaries 60 and 70, the last report), on a warm backend and on a
//       fresh one (the first solve of the topology), a monitor-free solve on the SAME backend,
//       nothing released, equals a fresh backend's bytes; also after a release, and for a
//       problem of another size;
//   (e) a throw at the post-ensureArena poll leaves fallbackReason() empty and no chunk ran;
//   (f) with setHostHeadroom(0) the solve falls back to the CPU and still reports (the CPU
//       sequence after the solve() poll); a cancel during that fallback leaves the reason set
//       (lead ruling 18) and no field; the next solve clears it before its set-up poll;
//   (e2) a solve that converges at its initial guess still reports iteration 0;
//   (g) a problem whose residual reaches its tolerance between two coarse boundaries: the
//       monitored solve shows that residual at a sub-boundary and still stops where the
//       unmonitored one does (no exit test at a sub-boundary), byte-identical;
//   (h) a throw at the report of iteration 70 stops the solve: no further submission, the
//       partial coarse chunk is not counted, and the same backend then solves byte-identically;
//   (i) with CRYO_GPU_CHUNK=uniform (no fine CB) and twotier:prefix=0 the reports stay at the
//       multiples of 50; with twotier:fine=25 they come every 25; bytes equal in every latch.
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
  std::int64_t chunks{0};
  std::int64_t statIterations{0};
  std::size_t chunkMsEntries{0};
  bool timestamps{false};
  std::int64_t submits{0};  ///< chunk CBs this solve submitted (chunkSubmitCount() delta)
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
  check(expected.chunkIters == actual.chunkIters && expected.chunks == actual.chunks &&
            expected.statIterations == actual.statIterations,
        label + ": chunk statistics match (chunks, chunkIters, iterations)",
        std::to_string(expected.chunks) + " vs " + std::to_string(actual.chunks));
  // chunkMs: one entry per chunk on a timestamped queue (a failed query readback may skip one).
  if (expected.timestamps && actual.timestamps)
    check(expected.chunkMsEntries == actual.chunkMsEntries &&
              actual.chunkMsEntries == actual.chunkIters.size(),
          label + ": one chunkMs entry per chunk",
          std::to_string(expected.chunkMsEntries) + " vs " + std::to_string(actual.chunkMsEntries));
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

// A backend whose chunk schedule is latched from `mode` (CRYO_GPU_CHUNK is read once, at
// construction; cleared again right after).
std::unique_ptr<vk::GpuBackend> withChunk(const char* mode) {
  cryo::testing::setEnv("CRYO_GPU_CHUNK", mode);
  std::unique_ptr<vk::GpuBackend> gpu = fresh();
  cryo::testing::clearEnv("CRYO_GPU_CHUNK");
  return gpu;
}

Run solveOn(vk::GpuBackend& gpu, const ConductionProblem& problem) {
  Run run;
  const std::int64_t before = gpu.chunkSubmitCount();
  run.sol = gpu.solve(problem);
  run.submits = gpu.chunkSubmitCount() - before;
  const vk::GpuSolveStats& stats = gpu.lastStats();
  run.chunkIters = stats.chunkIters;
  run.chunks = stats.chunks;
  run.statIterations = stats.iterations;
  run.chunkMsEntries = stats.chunkMs.size();
  run.timestamps = gpu.context().timestampsValid();
  check(gpu.fallbackReason().empty(), "the solve ran on the GPU", gpu.fallbackReason());
  return run;
}

// The report iterations a monitored solve gives after its two set-up polls: 0, then each chunk
// boundary, with a coarse chunk (kChunkIterations) reported every `fine` iterations when the
// latch records a fine CB (`split`).
std::vector<std::int64_t> expectedReportIterations(const std::vector<std::int64_t>& chunkIters,
                                                   bool split, std::int64_t fine) {
  std::vector<std::int64_t> out{0};
  std::int64_t it = 0;
  for (const std::int64_t k : chunkIters) {
    if (split && k == vk::kChunkIterations) {
      for (std::int64_t s = 1; s <= k / fine; ++s) out.push_back(it + s * fine);
    } else {
      out.push_back(it + k);
    }
    it += k;
  }
  return out;
}

// Chunk-CB submissions of a solve with these chunks, split as above.
std::int64_t expectedSubmits(const std::vector<std::int64_t>& chunkIters, bool split,
                             std::int64_t fine) {
  std::int64_t n = 0;
  for (const std::int64_t k : chunkIters) n += (split && k == vk::kChunkIterations) ? k / fine : 1;
  return n;
}

std::string joined(const std::vector<std::int64_t>& v) {
  std::string out;
  for (const std::int64_t x : v) out += std::to_string(x) + " ";
  return out;
}

std::vector<std::int64_t> reportIterations(const std::vector<SolveIteration>& reports) {
  std::vector<std::int64_t> out;
  for (std::size_t k = 2; k < reports.size(); ++k) out.push_back(reports[k].iteration);
  return out;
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
    check(chunks >= 7 && plain.chunkIters[5] == vk::kChunkIterations,
          "(a) the rig runs the five fine chunks and at least two coarse ones",
          joined(plain.chunkIters));

    // ---- (b) the report sequence -----------------------------------------------------------
    // Fine chunks everywhere: the residual at every multiple of 10 (until that solve's own exit).
    const std::unique_ptr<vk::GpuBackend> allFine = withChunk("twotier:fine=10,prefix=1000");
    const Run fineRun = solveOn(*allFine, p);
    const std::vector<double>& h10 = fineRun.sol.residualHistory;
    {
      const std::vector<SolveIteration>& r = recorder.reports;
      const std::vector<double>& h = monitored.sol.residualHistory;
      const std::vector<std::int64_t> want =
          expectedReportIterations(plain.chunkIters, true, vk::kFineChunkIterations);
      const std::vector<std::int64_t> got = reportIterations(r);
      std::printf("[gpu] report iterations: %s\n", joined(got).c_str());
      check(r.size() >= 2 && got == want,
            "(b) two set-up polls, iteration 0, the fine chunks, and every 10 inside a coarse chunk",
            "got " + joined(got) + "want " + joined(want));
      check(h.size() == chunks + 1, "(b) residualHistory has one entry per chunk boundary");
      const std::int64_t first[] = {0, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110};
      bool schedule = got.size() >= 12;
      for (std::size_t k = 0; schedule && k < 12; ++k) schedule = got[k] == first[k];
      check(schedule, "(b) the first reports are at 0, 10, 20, ..., 100, 110", joined(got));
      if (got == want && h.size() == chunks + 1) {
        check(r[0].iteration == 0 && std::isnan(r[0].residual) && std::isnan(r[0].initialResidual) &&
                  r[1].iteration == 0 && std::isnan(r[1].residual) && std::isnan(r[1].initialResidual),
              "(b) reports 0 and 1 are the set-up polls (iteration 0, NaN residuals)");
        // Coarse-boundary reports: the k-th boundary (prefix sum of chunkIters) carries h[k].
        bool residuals = true, initial = true, bounds = true, subsMatchFine = true;
        std::size_t boundary = 0, fineCompared = 0, subReports = 0;
        std::int64_t nextBoundary = 0;
        for (std::size_t j = 2; j < r.size(); ++j) {
          const SolveIteration& s = r[j];
          initial = initial && sameBits(s.initialResidual, h[0]);
          bounds = bounds && s.maxIterations == p.maxIterations && s.tolerance == p.tolerance;
          if (s.iteration == nextBoundary) {
            residuals = residuals && sameBits(s.residual, h[boundary]);
            if (boundary < chunks) nextBoundary += plain.chunkIters[boundary];
            ++boundary;
          } else {
            ++subReports;
          }
          const std::size_t at = static_cast<std::size_t>(s.iteration / vk::kFineChunkIterations);
          if (s.iteration % vk::kFineChunkIterations == 0 && at < h10.size()) {
            subsMatchFine = subsMatchFine && sameBits(s.residual, h10[at]);
            ++fineCompared;
          }
        }
        check(boundary == chunks + 1, "(b) every chunk boundary is reported once");
        check(residuals, "(b) each chunk-boundary report's residual is residualHistory[k], bitwise");
        check(initial, "(b) each report's initialResidual is residualHistory[0], bitwise");
        check(bounds && r[0].maxIterations == p.maxIterations && r[1].tolerance == p.tolerance,
              "(b) every report carries maxIterations and tolerance");
        check(subReports == 4 * (chunks - 5), "(b) four sub-boundary reports per coarse chunk",
              std::to_string(subReports));
        check(fineCompared >= 10 && subsMatchFine,
              "(b) every report's residual is the all-fine solve's at that iteration, bitwise",
              "compared=" + std::to_string(fineCompared));
        // Bit-equivalence on this device: the all-fine history at 50, 100, ... is the coarse one.
        bool coarseFromFine = true;
        std::int64_t at = 0;
        for (std::size_t k = 0; k < chunks; ++k) {
          at += plain.chunkIters[k];
          const std::size_t f = static_cast<std::size_t>(at / vk::kFineChunkIterations);
          if (f < h10.size()) coarseFromFine = coarseFromFine && sameBits(h10[f], h[k + 1]);
        }
        check(coarseFromFine, "(b) the all-fine solve's residuals at the coarse boundaries are bitwise the coarse ones");
      }
      // Submissions: one CB per chunk without a monitor; with one, five per coarse chunk.
      check(plain.submits == static_cast<std::int64_t>(chunks),
            "(b) without a monitor every chunk is one submission (never split)",
            std::to_string(plain.submits) + " vs " + std::to_string(chunks));
      check(monitored.submits == expectedSubmits(plain.chunkIters, true, vk::kFineChunkIterations),
            "(b) with a monitor each coarse chunk is five fine submissions",
            std::to_string(monitored.submits));
    }

    // ---- (c) a throw at chunk report 3 after a successful solve -----------------------------
    // Report numbering: 0 solve() poll, 1 post-ensureArena poll, 2 iteration 0, 2 + c for the
    // report at iteration 10c (fine chunks, then the sub-boundaries 60, 70, ...).
    const std::size_t atSolvePoll = 0, atArenaPoll = 1, atIteration0 = 2;
    const std::size_t atChunk1 = 3, atChunk3 = 5, at60 = 8, at70 = 9;
    const std::size_t atLast = recorder.reports.size() - 1;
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
                            {"chunk 3", atChunk3},               {"the sub-boundary 60", at60},
                            {"the sub-boundary 70", at70},       {"the last report", atLast}};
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

    // ---- (g) a residual at the tolerance between two coarse boundaries ----------------------
    // From the all-fine history: the first sub-boundary s (past the fine phase, not a multiple
    // of 50) whose residual is below every exit-tested boundary's up to s. With tolerance
    // h10[s], no exit test before s passes, s itself is no exit test, so both solves stop at a
    // later coarse boundary; a solve that tested at s would stop there instead.
    {
      const std::int64_t fineK = vk::kFineChunkIterations;
      const std::int64_t perCoarse = vk::kChunkIterations / fineK;
      const std::int64_t firstCoarse = vk::kFinePhaseIterations / fineK;  // index of iteration 50
      std::size_t pick = 0;
      double lowestTested = h10.empty() ? 0.0 : h10[0];
      for (std::size_t j = 1; j < h10.size(); ++j) {
        const std::int64_t jj = static_cast<std::int64_t>(j);
        const bool tested = jj <= firstCoarse || jj % perCoarse == 0;
        if (!tested && h10[j] < lowestTested) {
          pick = j;
          break;
        }
        if (tested) lowestTested = std::fmin(lowestTested, h10[j]);
      }
      check(pick > 0, "(g) the rig's residual reaches a new low between two coarse boundaries");
      if (pick > 0) {
        const std::int64_t s = static_cast<std::int64_t>(pick) * fineK;
        ConductionProblem between = rig(50, 40, 6, h10[pick]);
        const std::unique_ptr<vk::GpuBackend> a = fresh();
        const Run unmonitored = solveOn(*a, between);
        Recorder rec;
        const std::unique_ptr<vk::GpuBackend> b = fresh();
        b->setSolveMonitor(rec.monitor());
        const Run withMonitor = solveOn(*b, between);
        b->setSolveMonitor({});
        std::printf("[gpu] (g) tolerance %.17g reached at the sub-boundary %lld; stops at %lld\n",
                    between.tolerance, static_cast<long long>(s),
                    static_cast<long long>(unmonitored.sol.iterations));
        check(unmonitored.sol.iterations > s && unmonitored.sol.iterations % vk::kChunkIterations == 0,
              "(g) the unmonitored solve stops at a coarse boundary after the sub-boundary",
              std::to_string(unmonitored.sol.iterations));
        checkSame(unmonitored, withMonitor, "(g) monitored vs none, converging between boundaries");
        bool shown = false;
        for (std::size_t j = 2; j < rec.reports.size(); ++j)
          shown = shown || (rec.reports[j].iteration == s &&
                            rec.reports[j].residual <= between.tolerance &&
                            sameBits(rec.reports[j].residual, h10[pick]));
        check(shown, "(g) the sub-boundary report shows the residual at the tolerance before the end");
      }
    }

    // ---- (h) a throw at the report of iteration 70 ------------------------------------------
    {
      const std::unique_ptr<vk::GpuBackend> gpu = fresh();
      const std::int64_t before = gpu->chunkSubmitCount();
      cancelAt(*gpu, p, at70, "(h) iteration 70");
      // Five fine chunks, then the sub-submissions 50-60 and 60-70; nothing after the throw.
      check(gpu->chunkSubmitCount() - before == 7, "(h) no submission after the throw at 70",
            std::to_string(gpu->chunkSubmitCount() - before));
      check(gpu->lastStats().chunks == 5 && gpu->lastStats().chunkIters.size() == 5 &&
                gpu->lastStats().chunkMs.size() <= 5,
            "(h) the coarse chunk the throw cut short is not counted",
            std::to_string(gpu->lastStats().chunks));
      checkSame(plain, solveOn(*gpu, p), "(h) the same backend after a throw at 70, no release");
    }

    // ---- (i) the other latches -----------------------------------------------------------
    {
      struct Latch {
        const char* mode;
        bool split;
        std::int64_t fine;
      };
      const Latch latches[] = {{"uniform", false, 0},
                               {"twotier:prefix=0", false, 0},
                               {"twotier:fine=25", true, 25}};
      for (const Latch& latch : latches) {
        const std::string tag = std::string("(i) CRYO_GPU_CHUNK=") + latch.mode;
        const std::unique_ptr<vk::GpuBackend> a = withChunk(latch.mode);
        const Run none = solveOn(*a, p);
        Recorder rec;
        const std::unique_ptr<vk::GpuBackend> b = withChunk(latch.mode);
        b->setSolveMonitor(rec.monitor());
        const Run mon = solveOn(*b, p);
        b->setSolveMonitor({});
        checkSame(none, mon, tag + ": monitored vs none");
        const std::vector<std::int64_t> got = reportIterations(rec.reports);
        const std::vector<std::int64_t> want =
            expectedReportIterations(none.chunkIters, latch.split, latch.fine);
        std::printf("[gpu] %s report iterations: %s\n", tag.c_str(), joined(got).c_str());
        check(got == want, tag + ": the report iterations",
              "got " + joined(got) + "want " + joined(want));
        if (!latch.split) {
          bool fifties = got.size() >= 3;
          for (const std::int64_t i : got) fifties = fifties && i % vk::kChunkIterations == 0;
          check(fifties, tag + ": the reports stay at multiples of 50", joined(got));
        }
        check(none.submits == static_cast<std::int64_t>(none.chunkIters.size()) &&
                  mon.submits == expectedSubmits(none.chunkIters, latch.split, latch.fine),
              tag + ": submissions", std::to_string(none.submits) + " / " + std::to_string(mon.submits));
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
