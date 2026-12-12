// ============================================================================================
// plate_e2e_cli.cpp — transform-aware Plate input, prep, solve, async, and dump gates.
// ============================================================================================
#include "plate_e2e_cli.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include <nlohmann/json.hpp>

#include "bath_fluids.hpp"  // cryo::plate::bathFluidUsesTable (libs/plate/src, reached via CMake)
#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/host_memory.hpp"  // E19 no-cap: the per-run host memory budget
#include "cryo/app/project_file_io.hpp"
#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "design_file.hpp"
#include "export_field_vtk.hpp"
#include "export_stamp.hpp"
#include "export_tables.hpp"
#include "export_write.hpp"
#include "plate_cli_json.hpp"
#include "plate_import.hpp"
#include "solver_thread.hpp"
#include "submission_fingerprint.hpp"
#include "ui/transient/transient_view_model.hpp"  // transientJobToken (the window's march token)

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/coupled/coupled.hpp"  // runCoupledPlate (v0.5 coupled solve-for-power)
#include "cryo/coupled/plate_loop.hpp"  // runPlateLoop (E13/P2 loops of plates) + runSecondaryLoop (E15/M3)
#include "cryo/cycle/cycle.hpp"         // solveSystem (E15/M3: the fromCycle pre-solve + the apply re-solve)
#include "cryo/props.hpp"
#endif

#ifdef _WIN32
// E19 --plate-cancel-probe: winmm's timer resolution (declared here, not through <windows.h>,
// whose min/max macros this file does not want). MMRESULT is UINT; 0 is TIMERR_NOERROR.
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int uPeriod);
extern "C" __declspec(dllimport) unsigned int __stdcall timeEndPeriod(unsigned int uPeriod);
#endif

namespace cryostudio {

namespace {

// ---- E17 1C.3: --export-dir / --export-time ------------------------------------------------
// The headless twin of File > Export. Every file comes from a 1C.2 builder (default bom) with a
// stamp built from the sources named at each call site; the CLI formats nothing itself.

/// The wall clock in UTC as YYYY-MM-DDTHH:MM:SSZ, used only when --export-time is absent (the
/// same code as window_app.cpp's exportCsv lambda). The _WIN32 branch is compile-checked only.
std::string utcNowText() {
  const std::time_t utcNow = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &utcNow);
#else
  gmtime_r(&utcNow, &utc);
#endif
  char utcText[24] = {0};
  std::strftime(utcText, sizeof(utcText), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return utcText;
}

/// The identity stamp with exported_utc set; the caller fills the run-specific fields.
ExportStamp exportStampBase(const Options& opts) {
  ExportStamp stamp = buildIdentityStamp();
  stamp.exportedUtc = opts.exportTime.empty() ? utcNowText() : opts.exportTime;
  return stamp;
}

/// Writes `content` unchanged to <dir>/<fileName> (binary: the CSV builders emit LF and the BOM,
/// and the VTK payload holds every byte value; text mode on Windows would corrupt it).
bool writeExportFile(const std::string& dir, const std::string& fileName,
                     const std::string& content) {
  const std::string path = dir + '/' + fileName;
  // E17 1C.7: a temporary file and a rename, so a failed write keeps the earlier file.
  // The arguments are in the ANSI code page on Windows (parseWindowsCommandLine) and
  // writeExportFileAtomic reads UTF-8: nativeArgToUtf8 decodes with MultiByteToWideChar(CP_ACP)
  // and encodes UTF-8 there, and keeps the bytes on POSIX. `path` stays as given in the messages.
  std::string error;
  const std::optional<std::string> utf8Path = cryostudio::nativeArgToUtf8(path);
  if (!utf8Path) {
    std::fprintf(stderr, "plate-e2e: export write failed for '%s': %s\n", path.c_str(),
                 "the path is not valid in the ANSI code page");
    return false;
  }
  if (!cryostudio::writeExportFileAtomic(*utf8Path, content, error)) {
    std::fprintf(stderr, "plate-e2e: export write failed for '%s': %s\n", path.c_str(),
                 error.c_str());
    return false;
  }
  std::printf("plate-e2e: wrote %s\n", path.c_str());
  return true;
}

/// The three plate tables and temperature_field.vtk of one ok result. `stamp` is the run's stamp
/// (the table id is added by each CSV builder; the VTK reads its input hash and inputs_current).
/// The one VTK writer is temperatureFieldVtk (export_field_vtk.hpp).
bool exportPlateTables(const std::string& dir, const cryo::PlateSimResult& result,
                       const cryo::app::PlateResultPresentationProvenance* provenance,
                       const ExportStamp& stamp) {
  const auto csvName = [](const char* tableId) { return std::string(tableId) + ".csv"; };
  if (!writeExportFile(dir, csvName(kTablePlateSummary), plateSummaryCsv(result, stamp)) ||
      !writeExportFile(dir, csvName(kTablePlateChannelMarch), plateChannelMarchCsv(result, stamp)) ||
      !writeExportFile(dir, csvName(kTablePlateSources),
                       plateSourcesCsv(result, provenance, stamp)))
    return false;
  const std::optional<std::string> vtk = temperatureFieldVtk(result, stamp);
  if (!vtk) {
    std::fprintf(stderr,
                 "plate-e2e: export: the result has no temperature field to write to %s "
                 "(no adaptive field, and no uniform grid with T and solid of nx*ny*nz entries)\n",
                 kFieldVtkFileName);
    return false;
  }
  return writeExportFile(dir, kFieldVtkFileName, *vtk);
}

bool checkExportDir(const Options& opts) {
  if (opts.exportDir.empty()) return true;
  if (cryostudio::exportDirectoryExists(opts.exportDir)) return true;
  std::fprintf(stderr, "plate-e2e: --export-dir '%s' is not an existing directory\n",
               opts.exportDir.c_str());
  return false;
}

#ifdef CRYO_HAVE_COOLPROP
// A from-cycle flooded pool or secondary loop needs its initial inlet from a solved cycle.
bool solveCycleForPlate(cryo::app::AppState& app) {
  std::optional<cryo::app::CycleRunRequest> cycleRun = app.beginRunCycle();
  if (!cycleRun.has_value()) {
    std::fprintf(stderr, "plate-e2e: the Builder graph "
                         "does not compile (%zu error(s))\n",
                 app.compileErrors.size());
    for (const std::string& error : app.compileErrors) {
      std::fprintf(stderr, "  - %s\n", error.c_str());
    }
    return false;
  }
  std::unique_ptr<cryo::PropsAPI> cycleProps = cryo::makeCoolPropBackend();
  auto solved = std::make_shared<cryo::SystemResult>(
      cryo::cycle::solveSystem(cycleRun->spec, *cycleProps));
  const bool cycleOk = solved->ok;
  std::printf("plate-e2e: pre-solve cycle ok=%d Te=%.6g K Qevap=%.6g W COP=%.6g\n",
              cycleOk ? 1 : 0, solved->loops.empty() ? 0.0 : solved->loops[0].Te,
              solved->loops.empty() ? 0.0 : solved->loops[0].Qevap,
              solved->loops.empty() ? 0.0 : solved->loops[0].COP);
  app.finishRunCycle(cycleRun->token, std::move(solved), {}, /*stay=*/true);
  if (!cycleOk) {
    std::fprintf(stderr, "plate-e2e: the Builder cycle did not solve\n");
    return false;
  }
  return true;
}
#endif

// ---- E19 run window, lead ruling 30: --plate-cancel-probe -----------------------------------
// The headless twin of the run window's Cancel: the prepared run goes to a SolverThread as a
// TOKENED job of the lane the window uses for its kind (plate-auto; coupled for a coupled run;
// loop for --run-plate-loop; the transient lane for --run-transient, ruling 41) on the worker's
// OWN backend (chosen like the window's applyConductionEnginePreference; nothing is injected),
// the probe polls progressSnapshot() about once per millisecond and stops the job at the
// trigger, by requestPlateCancel (requestTransientCancel for a march) or, with ",destroy", by
// destroying the SolverThread (the app-close case). The stop is the first poll at which
// plateJobLive(token) is false (for a march: at which its result is published; a cancelled
// march publishes its completed steps). Times are milliseconds from the submit by a steady
// clock; the clock is read only here, never by the engine, the worker or the window. Every line
// is flushed, so a caller reading a long run sees it as it happens.
using ProbeClock = std::chrono::steady_clock;

/// The probe polls about once per millisecond with sleep_for(1 ms). On Windows that sleep rounds
/// up to the system timer step, 15.625 ms by default, which would add up to one step to every
/// time the probe prints; the probe asks for a 1 ms timer for its own lifetime. A no-op elsewhere.
class ProbeTimerResolution {
 public:
  ProbeTimerResolution() {
#ifdef _WIN32
    active_ = timeBeginPeriod(1) == 0;
#endif
  }
  ~ProbeTimerResolution() {
#ifdef _WIN32
    if (active_) (void)timeEndPeriod(1);
#endif
  }
  ProbeTimerResolution(const ProbeTimerResolution&) = delete;
  ProbeTimerResolution& operator=(const ProbeTimerResolution&) = delete;

 private:
  bool active_{false};
};

/// What the probe compares to see whether the job moved: the note and the last solve report.
struct ProbeMark {
  std::string note;
  bool hasSolve{false};
  std::int64_t solveIndex{0};
  std::int64_t iteration{0};
  bool operator==(const ProbeMark&) const = default;
};

ProbeMark probeMark(const SolverThread::ProgressSnapshot& snapshot) {
  ProbeMark mark;
  mark.note = snapshot.note;
  if (snapshot.solve.has_value()) {
    mark.hasSolve = true;
    mark.solveIndex = snapshot.solve->solveIndex;
    mark.iteration = snapshot.solve->iteration;
  }
  return mark;
}

double probeMsSince(ProbeClock::time_point from) {
  return std::chrono::duration<double, std::milli>(ProbeClock::now() - from).count();
}

bool probeTriggered(const PlateCancelProbe& probe, const SolverThread::ProgressSnapshot& snapshot,
                    bool mine, double t) {
  switch (probe.trigger) {
    case PlateCancelProbe::Trigger::Fraction:
      return mine && snapshot.solve.has_value() && snapshot.solve->fraction >= probe.fraction;
    case PlateCancelProbe::Trigger::Note:
      return mine && snapshot.note.find(probe.note) != std::string::npos;
    case PlateCancelProbe::Trigger::Ms:
      return t >= static_cast<double>(probe.ms);
  }
  return false;
}

/// Prints what changed in the job's snapshot: a line when the note changes, a line at the first
/// report of each solve and then at most one every 250 ms while the solve reports.
class ProbeReporter {
 public:
  ProbeReporter(const cryo::app::EngineJobToken& token, ProbeClock::time_point submitted)
      : token_(token), submitted_(submitted) {}

  /// Reads one snapshot; returns it and whether it is the job's.
  SolverThread::ProgressSnapshot poll(const SolverThread& solver, bool& mine) {
    SolverThread::ProgressSnapshot snapshot = solver.progressSnapshot();
    mine = snapshot.token == token_;
    if (!mine) return snapshot;
    const double t = probeMsSince(submitted_);
    if (!printedNote_ || *printedNote_ != snapshot.note) {
      std::printf("plate-probe: t=%.1f ms note=\"%s\"\n", t, snapshot.note.c_str());
      std::fflush(stdout);
      printedNote_ = snapshot.note;
    }
    if (snapshot.solve.has_value()) {
      const SolveProgress& solve = *snapshot.solve;
      const bool newSolve = solve.solveIndex != printedSolve_;
      if (newSolve || (solve.iteration != printedIteration_ && t - solveLineT_ >= 250.0)) {
        std::printf("plate-probe: t=%.1f ms solve=%lld iteration=%lld fraction=%.4f "
                    "residual=%.3e\n",
                    t, static_cast<long long>(solve.solveIndex),
                    static_cast<long long>(solve.iteration), solve.fraction, solve.residual);
        std::fflush(stdout);
        printedSolve_ = solve.solveIndex;
        printedIteration_ = solve.iteration;
        solveLineT_ = t;
      }
    }
    return snapshot;
  }

  /// Prints the worker's engine line when it changed; true when a GPU run is not on the GPU
  /// (the worker built a CPU engine because no device is usable, or the solve fell back).
  bool engineOffGpu(const SolverThread& solver, bool gpu) {
    const std::string engine = solver.engineDescription();
    if (!engine.empty() && engine != printedEngine_) {
      std::printf("plate-probe: t=%.1f ms engine=\"%s\"\n", probeMsSince(submitted_),
                  engine.c_str());
      std::fflush(stdout);
      printedEngine_ = engine;
    }
    return gpu && engine.starts_with("cpu");
  }
  const std::string& engine() const { return printedEngine_; }

 private:
  cryo::app::EngineJobToken token_;
  ProbeClock::time_point submitted_;
  std::optional<std::string> printedNote_;
  std::string printedEngine_;
  std::int64_t printedSolve_{0};
  std::int64_t printedIteration_{-1};
  double solveLineT_{0.0};
};

/// The lane the probe drives: how the window submits that kind of run to the worker, and how the
/// lane's published result is taken (true when one was published). The plate-family lanes
/// leave the rest empty: the job is live while plateJobLive(token), requestPlateCancel(token)
/// cancels it, and a cancelled job publishes nothing. The transient lane (ruling 41) fills it.
struct ProbeLane {
  std::function<void(SolverThread&, const cryo::app::EngineJobToken&)> submit;
  std::function<bool(SolverThread&)> takePublished;
  /// True while the job has not finished (empty: plateJobLive).
  std::function<bool(SolverThread&, const cryo::app::EngineJobToken&)> live;
  /// Requests the cancel; false when the job had already finished (empty: requestPlateCancel).
  std::function<bool(SolverThread&, const cryo::app::EngineJobToken&)> cancel;
  /// Set for a lane whose cancelled job publishes its completed part (a march keeps its completed
  /// steps): after the take, whether that result is cancelled and its series length.
  std::function<std::pair<bool, std::size_t>()> publishedOutcome;
  /// With publishedOutcome: the series length of a job that ran to its end (a march: the seed
  /// row and one row per scheduled step), 0 when unknown. A cancelled result this long stopped
  /// nothing (the cancel was taken after the last step's solve) and the probe exits 1.
  std::size_t wholeSeries{0};
};

/// A plate-family lane: the submit and the take; the job's liveness and cancel are its token's.
ProbeLane plateLane(std::function<void(SolverThread&, const cryo::app::EngineJobToken&)> submit,
                    std::function<bool(SolverThread&)> takePublished) {
  ProbeLane lane;
  lane.submit = std::move(submit);
  lane.takePublished = std::move(takePublished);
  return lane;
}

ProbeLane plateAutoProbeLane(cryo::PlateSimInput input, std::optional<cryo::CoolantFluidSpec> fluid) {
  auto job = std::make_shared<std::pair<cryo::PlateSimInput, std::optional<cryo::CoolantFluidSpec>>>(
      std::move(input), std::move(fluid));
  return plateLane([job](SolverThread& solver, const cryo::app::EngineJobToken& token) {
            solver.submitPlateAuto(std::move(job->first), token, std::move(job->second));
          },
          [](SolverThread& solver) { return solver.takePlateAutoResult().has_value(); });
}

/// The window's coupled submit (window_app.cpp, startPlateRun): the coupled mailbox.
ProbeLane coupledProbeLane(cryo::PlateSimInput input, cryo::SystemSpec cycleSpec,
                           std::optional<double> commandedChargeKg) {
  struct Job {
    cryo::PlateSimInput input;
    cryo::SystemSpec cycleSpec;
    std::optional<double> charge;
  };
  auto job = std::make_shared<Job>(Job{std::move(input), std::move(cycleSpec), commandedChargeKg});
  return plateLane([job](SolverThread& solver, const cryo::app::EngineJobToken& token) {
            solver.submitPlateCoupled(std::move(job->input), std::move(job->cycleSpec), job->charge, token);
          },
          [](SolverThread& solver) { return solver.takeCoupledResult().has_value(); });
}

/// The window's loop submit (window_app.cpp, startPlateLoopRun): the loop mailbox.
ProbeLane loopProbeLane(cryo::PlateLoopSpec spec, std::optional<cryo::SystemSpec> cycleSpec) {
  auto job = std::make_shared<std::pair<cryo::PlateLoopSpec, std::optional<cryo::SystemSpec>>>(
      std::move(spec), std::move(cycleSpec));
  return plateLane([job](SolverThread& solver, const cryo::app::EngineJobToken& token) {
            solver.submitPlateLoop(std::move(job->first), token, std::move(job->second));
          },
          [](SolverThread& solver) { return solver.takePlateLoopResult().has_value(); });
}

/// The window's march submit (window_app.cpp, the transient controller's run): the transient
/// mailbox, cancelled by requestTransientCancel. The march is live until its result is published
/// (the lane publishes one for every march, a cancelled one included), which this lane takes and
/// keeps; its outcome is the result's cancelled flag and series length (the seed row and one row
/// per completed step, as --run-transient's steps=). A whole series is the seed row plus the
/// schedule's steps (buildTransientSchedule, which runTransient and the Adaptive march use).
ProbeLane transientProbeLane(cryo::plate::TransientInput input, cryo::plate::TransientSpec spec,
                             std::optional<cryo::SystemSpec> cycleSpec,
                             std::optional<cryo::CoolantFluidSpec> fluid) {
  const cryo::plate::TransientSchedule schedule = cryo::plate::buildTransientSchedule(input, spec);
  const std::size_t wholeSeries =
      schedule.ok && schedule.totalSteps > 0 ? static_cast<std::size_t>(schedule.totalSteps) + 1
                                             : std::size_t{0};
  struct Job {
    cryo::plate::TransientInput input;
    cryo::plate::TransientSpec spec;
    std::optional<cryo::SystemSpec> cycleSpec;
    std::optional<cryo::CoolantFluidSpec> fluid;
    std::optional<SolverThread::TransientDone> done;
  };
  auto job = std::make_shared<Job>(
      Job{std::move(input), std::move(spec), std::move(cycleSpec), std::move(fluid), std::nullopt});
  const auto take = [job](SolverThread& solver) {
    if (!job->done.has_value()) job->done = solver.takeTransientResult();
    return job->done.has_value();
  };
  ProbeLane lane;
  lane.submit = [job](SolverThread& solver, const cryo::app::EngineJobToken& token) {
    solver.submitTransient(std::move(job->input), std::move(job->spec), token,
                           std::move(job->cycleSpec), std::move(job->fluid));
  };
  lane.takePublished = take;
  lane.live = [take](SolverThread& solver, const cryo::app::EngineJobToken&) { return !take(solver); };
  lane.cancel = [take](SolverThread& solver, const cryo::app::EngineJobToken&) {
    const bool running = !take(solver);
    solver.requestTransientCancel();
    return running;
  };
  lane.publishedOutcome = [job]() -> std::pair<bool, std::size_t> {
    if (!job->done.has_value() || job->done->result == nullptr) return {false, 0};
    return {job->done->cancelled && job->done->result->cancelled, job->done->result->timeS.size()};
  };
  lane.wholeSeries = wholeSeries;
  return lane;
}

int runCancelProbe(const Options& opts, const cryo::app::EngineJobToken& token,
                   const ProbeLane& lane) {
  const PlateCancelProbe& probe = *opts.plateCancelProbe;
  const bool gpu = opts.plateBackend == "gpu";
  const ProbeTimerResolution timerResolution;
  auto solver = std::make_unique<SolverThread>();
  const auto jobLive = [&]() {
    return lane.live ? lane.live(*solver, token) : solver->plateJobLive(token);
  };
  solver->setBackendPreference(gpu ? cryo::conduction::BackendPreference::Gpu
                                   : cryo::conduction::BackendPreference::Cpu,
                               opts.plateDevice);
  solver->setCpuThreadCount(opts.cpuThreads);
  const ProbeClock::time_point submitted = ProbeClock::now();
  lane.submit(*solver, token);
  ProbeReporter reporter(token, submitted);

  // Until the trigger. A GPU run whose worker built a CPU engine (no usable device) skips at
  // once; the destructor cancels the job.
  SolverThread::ProgressSnapshot snapshot;
  double triggerT = 0.0;
  for (;;) {
    bool mine = false;
    snapshot = reporter.poll(*solver, mine);
    if (reporter.engineOffGpu(*solver, gpu)) {
      std::fprintf(stderr, "plate-probe: SKIP — %s\n", reporter.engine().c_str());
      solver.reset();
      return 125;
    }
    triggerT = probeMsSince(submitted);
    if (probeTriggered(probe, snapshot, mine, triggerT)) break;
    if (!jobLive()) {
      const bool published = lane.takePublished(*solver);
      std::printf("plate-probe: the job finished before the trigger, t=%.1f ms; published=%d\n",
                  probeMsSince(submitted), published ? 1 : 0);
      std::fflush(stdout);
      return 1;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  char at[128] = {0};
  if (snapshot.token == token && snapshot.solve.has_value()) {
    std::snprintf(at, sizeof(at), " solve=%lld iteration=%lld fraction=%.4f",
                  static_cast<long long>(snapshot.solve->solveIndex),
                  static_cast<long long>(snapshot.solve->iteration), snapshot.solve->fraction);
  }

  if (probe.destroy) {
    // The trigger can fire on the snapshot of a job the worker has already dropped.
    if (!jobLive()) {
      const bool published = lane.takePublished(*solver);
      std::printf("plate-probe: the job finished before the trigger, t=%.1f ms; published=%d\n",
                  probeMsSince(submitted), published ? 1 : 0);
      std::fflush(stdout);
      return 1;
    }
    std::printf("plate-probe: destroy requested t=%.1f ms trigger=%s%s\n", triggerT,
                probe.text.c_str(), at);
    std::fflush(stdout);
    const ProbeClock::time_point before = ProbeClock::now();
    solver.reset();
    std::printf("plate-probe: destructor returned after %.1f ms\n", probeMsSince(before));
    std::fflush(stdout);
    return 0;
  }

  const bool accepted =
      lane.cancel ? lane.cancel(*solver, token) : solver->requestPlateCancel(token);
  const ProbeClock::time_point requested = ProbeClock::now();
  std::printf("plate-probe: cancel requested t=%.1f ms trigger=%s%s\n", triggerT,
              probe.text.c_str(), at);
  std::fflush(stdout);
  if (!accepted) {
    std::printf("plate-probe: the job finished before the cancel reached it\n");
    std::fflush(stdout);
    return 1;
  }
  // The cancel must interrupt the job, not merely discard it at the end: the worker's monitor
  // and onProgress check the cancel before they publish, so after the request the job's note
  // and solve report may move at most once (one publish whose check ran just before the
  // request). A job that went on solving moves on every report. Counted from the first of the
  // job's own snapshots read after the request.
  std::optional<ProbeMark> lastMark;
  int movesAfterRequest = 0;
  const auto watchMoves = [&](const SolverThread::ProgressSnapshot& seen, bool mine) {
    if (!mine) return;
    const ProbeMark mark = probeMark(seen);
    if (lastMark.has_value() && !(mark == *lastMark)) ++movesAfterRequest;
    lastMark = mark;
  };
  {
    bool mine = false;
    const SolverThread::ProgressSnapshot first = reporter.poll(*solver, mine);
    watchMoves(first, mine);
  }
  // The stop: the first poll at which the worker has dropped the job (after its release), or for
  // the transient lane the first poll at which the march's result is published.
  while (jobLive()) {
    if (probeMsSince(requested) > 120000.0) {
      std::printf("plate-probe: FAIL — the job did not stop within 120 s of the cancel\n");
      std::fflush(stdout);
      std::_Exit(1);  // the worker still runs; a join here would wait for it
    }
    bool mine = false;
    const SolverThread::ProgressSnapshot seen = reporter.poll(*solver, mine);
    watchMoves(seen, mine);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  {
    bool mine = false;
    const SolverThread::ProgressSnapshot seen = reporter.poll(*solver, mine);
    watchMoves(seen, mine);
  }
  const double stoppedMs = probeMsSince(requested);
  // A dropped job stays dropped and publishes nothing: held for 100 ms after the stop.
  bool published = lane.takePublished(*solver);
  bool liveAgain = false;
  const ProbeClock::time_point hold = ProbeClock::now();
  while (!published && !liveAgain && probeMsSince(hold) < 100.0) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    liveAgain = jobLive();
    published = lane.takePublished(*solver);
  }
  if (liveAgain) {
    std::printf("plate-probe: FAIL — the job was live after the stop\n");
    std::fflush(stdout);
    return 1;
  }
  if (movesAfterRequest > 1) {
    std::printf("plate-probe: FAIL — the job went on after the cancel (%d progress updates)\n",
                movesAfterRequest);
    std::fflush(stdout);
    return 1;
  }
  if (lane.publishedOutcome) {
    // A march keeps its completed steps (ruling 41): it must publish, and as cancelled. A
    // cancelled result with the whole series stopped nothing: the cancel was taken by the last
    // step's callback after its solve (the README's "published a whole result after the cancel").
    const auto [cancelled, steps] = lane.publishedOutcome();
    std::printf("plate-probe: stopped after %.1f ms; published=%d cancelled=%d steps=%zu\n",
                stoppedMs, published ? 1 : 0, cancelled ? 1 : 0, steps);
    std::fflush(stdout);
    if (!published || !cancelled) return 1;
    if (lane.wholeSeries > 0 && steps >= lane.wholeSeries) return 1;
  } else {
    std::printf("plate-probe: stopped after %.1f ms; published=%d\n", stoppedMs, published ? 1 : 0);
    std::fflush(stdout);
    if (published) return 1;
  }
  if (reporter.engineOffGpu(*solver, gpu)) {
    std::fprintf(stderr, "plate-probe: SKIP — %s\n", reporter.engine().c_str());
    return 125;
  }
  return 0;
}

/// --plate-coupled when the admission gave no coupled run: the compiled graph, and for a flooded
/// pool its first loop's charge. False, with the message, when the graph does not compile.
bool forceCoupledCycleSpec(cryo::app::AppState& app, const cryo::PlateSimInput& input,
                           std::optional<cryo::SystemSpec>& cycleSpec,
                           std::optional<double>& commandedCharge) {
  cryo::app::CompileOutput compiled = app.cycleRunInputs();
  if (!compiled.spec) {
    std::fprintf(stderr, "plate-e2e: --plate-coupled: graph did not compile: %s\n",
                 compiled.errors.empty() ? "(no error)" : compiled.errors.front().c_str());
    return false;
  }
  cycleSpec = std::move(compiled.spec);
  if (input.wettedMode == cryo::WettedMode::FloodedPool && !cycleSpec->loops.empty())
    commandedCharge = cycleSpec->loops.front().refrigerantCharge;
  return true;
}

}  // namespace

int runTransientCancelProbe(const Options& opts, cryo::plate::TransientInput input,
                            cryo::plate::TransientSpec spec,
                            std::optional<cryo::SystemSpec> cycleSpec,
                            std::optional<cryo::CoolantFluidSpec> fluid) {
  // The window stamps a march with its run generation's token; the probe's march is the first.
  return runCancelProbe(opts, cryostudio::ui::transientJobToken(1),
                        transientProbeLane(std::move(input), std::move(spec), std::move(cycleSpec),
                                           std::move(fluid)));
}

int runPlateE2eCommand(const Options& opts) {
  if (!checkExportDir(opts)) return 1;
  if (opts.openPath.empty()) {
    std::fprintf(stderr, "plate-e2e: --open <design.json> is required\n");
    return 1;
  }
  std::ifstream file(opts.openPath, std::ios::binary);
  if (!file) {
    std::fprintf(stderr, "plate-e2e: cannot open design %s\n", opts.openPath.c_str());
    return 1;
  }
  std::ostringstream stream;
  stream << file.rdbuf();
  const std::string designBytes = stream.str();

  cryo::app::AppState app;
  // E19 no-cap: this machine's per-run budget (CRYO_HOST_MEMORY_BYTES overrides it).
  app.hostMemoryBudget = cryo::app::hostRunBudgetFromEnvironment();
  cryo::app::AppState::LoadResult loaded = app.loadDesign(designBytes);
  if (!loaded.ok) {
    std::fprintf(stderr, "plate-e2e: design load: %s\n", loaded.error.c_str());
    return 1;
  }

  if (opts.plateUseSample) {
    // E18 [F] ruling 35 (2A.4): keeps a generator design's block when loadDesign already
    // staged the sample that design names.
    app.stageSamplePlate();
  }

  if (!opts.importStl.empty()) {
    std::string importError;
    if (!importStlIntoApp(app, opts.importStl, importError, opts.acceptLegacyBindings)) {
      std::fprintf(stderr, "plate-e2e: import-stl: %s\n", importError.c_str());
      return 1;
    }
  }

  if (!opts.savePlateProject.empty()) {
    if (!app.plate.rawImport && !app.plate.mesh) {
      std::fprintf(stderr, "plate-e2e: no geometry to embed; import an STL or supply sample geometry\n");
      return 1;
    }
    std::string saveError;
    // E17 1A.7: saveDesignFileAtomic reads UTF-8, the argument is in the native encoding.
    const std::optional<std::string> utf8Project = cryostudio::nativeArgToUtf8(opts.savePlateProject);
    if (!utf8Project.has_value()) {
      std::fprintf(stderr, "plate-e2e: cannot save embedded project: cannot open '%s'\n",
                   opts.savePlateProject.c_str());
      return 1;
    }
    if (!cryo::app::saveDesignFileAtomic(app, *utf8Project, saveError)) {
      std::fprintf(stderr, "plate-e2e: cannot save embedded project: %s\n", saveError.c_str());
      return 1;
    }
    if (!opts.runPlateHeadless && !opts.checkInputVsLower && !opts.plateAsync &&
        opts.dumpPlateJson.empty() && !opts.plateCoupled && !opts.runPlateLoop && opts.dumpPlateLoopJson.empty()) return 0;
  }

  if (!opts.checkPlateMesh.empty()) {
    double expectedWidth = 0;
    double expectedDepth = 0;
    double expectedHeight = 0;
    double tolerance = 0;
    if (std::sscanf(opts.checkPlateMesh.c_str(), "%lfx%lfx%lf,%lf", &expectedWidth,
                    &expectedDepth, &expectedHeight, &tolerance) != 4) {
      std::fprintf(stderr, "plate-e2e: --check-plate-mesh expects WxDxH,tol in mm\n");
      return 1;
    }
    if (!app.plate.meshBounds.has_value()) {
      std::fprintf(stderr, "plate-e2e: check-plate-mesh: no session mesh\n");
      return 1;
    }
    const auto& bounds = *app.plate.meshBounds;
    const double width = (bounds[1][0] - bounds[0][0]) * 1e3;
    const double depth = (bounds[1][1] - bounds[0][1]) * 1e3;
    const double height = (bounds[1][2] - bounds[0][2]) * 1e3;
    const bool matches = std::abs(width - expectedWidth) <= tolerance &&
                         std::abs(depth - expectedDepth) <= tolerance &&
                         std::abs(height - expectedHeight) <= tolerance;
    std::printf("plate-e2e: check-plate-mesh %s (%.1f x %.1f x %.1f mm vs %s)\n",
                matches ? "OK" : "FAIL", width, depth, height, opts.checkPlateMesh.c_str());
    if (!matches) return 1;
  }

  // ---- E13/P2 (D-E13-17): the loop-of-plates path -------------------------------------------
  // A SEPARATE run path off the same prologue (open → mesh → import). It branches BEFORE
  // beginRunPlate so the plain plate gates below stay textually and behaviorally untouched.
  if (opts.runPlateLoop || !opts.dumpPlateLoopJson.empty()) {
    app.engineReady({});
#ifdef CRYO_HAVE_COOLPROP
    // E15/M3 (D-E15-10): a fromCycle sink needs a SOLVED cycle (the loopRunBlocker admission —
    // the Builder's Te seeds the placeholder anchor and the Inspector readback). The CLI solves
    // it once here, exactly as the Builder's Run would, before the loop admission.
    const bool loopSinkFromCycle = app.plate.loop.has_value() && app.plate.loop->sink.has_value() &&
                                   app.plate.loop->sink->kind == cryo::SinkKind::FromCycle;
    if (loopSinkFromCycle && !solveCycleForPlate(app)) return 1;
#endif
    const std::shared_ptr<const cryo::PlateSimResult> resultBeforeLoop = app.plate.result;
    std::optional<cryo::app::PlateLoopRunRequest> loopRun = app.beginRunPlateLoop();
    if (!loopRun.has_value()) {
      // E19 no-cap: a refused claim published its reason as the failed result; name it.
      const bool refused = app.plate.result != resultBeforeLoop && app.plate.result &&
                           app.plate.result->error.has_value();
      std::fprintf(stderr, "plate-e2e: --run-plate-loop: %s\n",
                   refused ? app.plate.result->error->c_str()
                           : app.loopRunBlocker().value_or("engine busy").c_str());
      return 1;
    }
    const cryo::app::EngineJobToken loopToken = loopRun->token;
    // E17 1C.3: the input hash is the request's, taken before anything else uses it (never
    // prep.spec).
    const std::string loopFingerprint =
        opts.exportDir.empty() ? std::string() : submissionFingerprint(*loopRun);
    // E19 run window (lead ruling 41): the cancel probe replaces the synchronous loop and sends
    // the admitted request to the worker's loop lane, as the window's Run does.
    if (opts.plateCancelProbe.has_value())
      return runCancelProbe(opts, loopToken, loopProbeLane(std::move(loopRun->spec), std::move(loopRun->cycleSpec)));
#ifdef CRYO_HAVE_COOLPROP
    // The same backend policy as the plain path: CPU unless --plate-backend gpu, which SKIPs
    // (125) rather than silently degrading.
    std::unique_ptr<cryo::conduction::ConductionBackend> loopBackend;
    if (opts.plateBackend == "gpu") {
      loopBackend =
          cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu,
                                                  opts.cpuThreads, opts.plateDevice);
      if (!loopBackend->fallbackReason().empty()) {
        std::fprintf(stderr, "plate-e2e: SKIP — %s\n", loopBackend->fallbackReason().c_str());
        return 125;
      }
    } else {
      loopBackend = cryo::conduction::makeConductionBackend(
          cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
    }
    std::unique_ptr<cryo::PropsAPI> loopProps = cryo::makeCoolPropBackend();
    PlateLoopPrepResult prep = preparePlateLoopRun(
        *loopProps, loopRun->spec, loopRun->cycleSpec ? &*loopRun->cycleSpec : nullptr);
    if (!prep.ok) {
      const std::string message = prep.warnings.empty()
                                      ? std::string("loop property tables could not be built")
                                      : prep.warnings.front().message;
      app.failRunPlateLoop(loopToken, message);
      std::fprintf(stderr, "plate-e2e: --run-plate-loop: %s\n", message.c_str());
      return 1;
    }
    // Sequential, no cancel predicate — a CLI run is the deterministic reference path. E15/M3:
    // a fromCycle sink takes the cycle door (the compiled graph + the loop's props).
    cryo::PlateLoopResult loopResult =
        (loopSinkFromCycle && loopRun->cycleSpec.has_value())
            ? cryo::coupled::runSecondaryLoop(prep.spec, prep.tables, *loopRun->cycleSpec,
                                              *loopProps, loopBackend.get())
            : cryo::coupled::runPlateLoop(prep.spec, prep.tables, loopBackend.get());
    remapLoopCoolantWarnings(prep, loopResult);  // E15/M1: no-op on a HEOS table
    for (cryo::SimWarning& w : prep.warnings) loopResult.warnings.push_back(std::move(w));
    auto shared = std::make_shared<cryo::PlateLoopResult>(std::move(loopResult));
    app.finishRunPlateLoop(loopToken, shared);

    int stationCount = 0;
    for (const cryo::PlateLoopBranchResult& b : shared->branches) {
      stationCount += static_cast<int>(b.stations.size());
    }
    std::printf(
        "plate-e2e: run-plate-loop ok=%d stations=%d dPCommon %.1f Pa totalDuty %.1f W split "
        "it=%d spread %.3e solves=%d\n",
        shared->ok ? 1 : 0, stationCount, shared->dPCommon, shared->totalDuty,
        shared->splitIterations, shared->spread, shared->plateSolves);

    // The dump is written BEFORE the degraded gate (the plain path's :278-298 rule): a refusal's
    // canonical result + warnings are exactly what the proof needs on disk.
    if (!opts.dumpPlateLoopJson.empty()) {
      nlohmann::json document;
      document["spec"] = canonicalPlateLoopSpecJson(prep.spec);
      document["result"] = canonicalPlateLoopResultJson(*shared);
      std::ofstream output(opts.dumpPlateLoopJson, std::ios::binary);
      if (!output) {
        std::fprintf(stderr, "plate-e2e: cannot open --dump-plate-loop-json '%s'\n",
                     opts.dumpPlateLoopJson.c_str());
        return 1;
      }
      output << document.dump() << '\n';
      if (!output) {
        std::fprintf(stderr, "plate-e2e: loop dump write failed\n");
        return 1;
      }
      std::printf("plate-e2e: wrote %s\n", opts.dumpPlateLoopJson.c_str());
    }

    // E17 1C.3: export the station tables of an ok loop run, beside the dump and BEFORE the
    // degraded gate and --apply-loop-to-evaporator (finishRunCycle bumps plateInputRevision, so
    // plateLoopResultCurrent() reads false after it). The station is the one finishRunPlateLoop
    // aliased into app.plate.result (the hottest), numbered branch-major.
    if (!opts.exportDir.empty() && shared->ok && app.plate.loopResult && app.plate.result &&
        app.plate.result->ok) {
      ExportStamp stamp = exportStampBase(opts);
      stamp.engineVersion = engineStamp(*app.plate.loopResult, *app.plate.result);
      stamp.inputHash = loopFingerprint;
      stamp.inputsCurrent = app.plateLoopResultCurrent();
      stamp.mesh = meshDescriptor(*app.plate.result);
      int flat = 0;
      for (const cryo::PlateLoopBranchResult& branch : app.plate.loopResult->branches) {
        for (const cryo::PlateLoopStationResult& station : branch.stations) {
          if (flat++ == app.plate.loopStationSelected) stamp.station = branch.id + "/" + station.id;
        }
      }
      if (!stamp.station.has_value()) {
        std::fprintf(stderr, "plate-e2e: export: the selected loop station %d does not exist\n",
                     app.plate.loopStationSelected);
        return 1;
      }
      const cryo::app::PlateResultPresentationProvenance* provenance =
          app.plate.resultPresentationProvenance ? &*app.plate.resultPresentationProvenance
                                                  : nullptr;
      if (!exportPlateTables(opts.exportDir, *app.plate.result, provenance, stamp)) return 1;
    }

    // E19 no-cap: a loop whose last plate solve fell back to the CPU (the Uniform GPU buffer
    // guard, or a device failure) is not GPU evidence: it SKIPs (125) where it would otherwise
    // pass, after the dump and after every FAIL gate below, so a degraded loop still exits 1.
    const std::string loopFallback =
        opts.plateBackend == "gpu" ? loopBackend->fallbackReason() : std::string();
    const auto loopPassed = [&loopFallback]() {
      if (loopFallback.empty()) return 0;
      std::fprintf(stderr, "plate-e2e: SKIP — %s\n", loopFallback.c_str());
      return 125;
    };

    bool loopCritical = false;
    for (const cryo::SimWarning& w : shared->warnings) {
      loopCritical = loopCritical || w.severity == cryo::WarningSeverity::Critical;
    }
    for (const cryo::PlateLoopBranchResult& b : shared->branches) {
      for (const cryo::PlateLoopStationResult& st : b.stations) {
        for (const cryo::SimWarning& w : st.plate.warnings) {
          loopCritical = loopCritical || w.severity == cryo::WarningSeverity::Critical;
        }
      }
    }
    if (!shared->ok || loopCritical) {
      std::fprintf(stderr, "plate-e2e: FAIL — loop degraded (ok=%d critical=%d)\n",
                   shared->ok ? 1 : 0, loopCritical ? 1 : 0);
      return 1;
    }

    // ---- E15/M3 (D-E15-10): --apply-loop-to-evaporator — apply, re-solve, check the seam ----
    // The secondary result's return state goes into the Builder's Evaporator part
    // (applySecondaryLoopToEvaporator), the cycle is re-solved on the patched graph, and the
    // ARCHITECTURE-v2 §1.2 energy invariant is checked across the seam on the REALIZED values:
    // |Q_evap,cycle − sinkDuty| ≤ 0.2 % and Q_cond = Q_evap + W_comp (1 − heatLoss) +
    // heatGain_suction ± 0.2 %. Exit 1 on a miss.
    if (opts.applyLoopToEvaporator) {
      const cryo::app::AppState::ApplyResult applied = app.applySecondaryLoopToEvaporator();
      if (!applied.ok) {
        std::fprintf(stderr, "plate-e2e: --apply-loop-to-evaporator: %s\n", applied.reason.c_str());
        return 1;
      }
      const cryo::app::PartNode* evap = nullptr;
      for (const cryo::app::PartNode& n : app.nodes) {
        if (cryo::app::kindOf(n.data) == cryo::app::PartKind::Evaporator) evap = &n;
      }
      const cryo::app::EvaporatorData& ed = std::get<cryo::app::EvaporatorData>(evap->data);
      std::printf("plate-e2e: apply-loop-to-evaporator ok mediumInletT=%.17g K "
                  "mediumFlowCapacity=%.17g W/K cycleStale=%d\n",
                  ed.mediumInletT, ed.mediumFlowCapacity, app.cycleStale ? 1 : 0);
      std::optional<cryo::app::CycleRunRequest> rerun = app.beginRunCycle();
      if (!rerun.has_value()) {
        std::fprintf(stderr, "plate-e2e: --apply-loop-to-evaporator: the patched graph does not "
                             "compile\n");
        return 1;
      }
      const cryo::SystemResult cyc = cryo::cycle::solveSystem(rerun->spec, *loopProps);
      auto cycShared = std::make_shared<cryo::SystemResult>(cyc);
      app.finishRunCycle(rerun->token, cycShared, {}, /*stay=*/true);
      if (!cyc.ok || cyc.loops.empty()) {
        std::fprintf(stderr, "plate-e2e: --apply-loop-to-evaporator: the re-solved cycle failed "
                             "(%s)\n",
                     cyc.error.value_or("no error text").c_str());
        return 1;
      }
      const cryo::LoopResult& loop = cyc.loops[0];
      const cryo::LoopSpec& loopSpec = rerun->spec.loops[0];
      const double sinkDuty = shared->secondary.has_value() ? shared->secondary->sinkDuty : 0.0;
      // heatGain_suction enters the cycle's ledger only through an ACTIVE suction line (the
      // loopModel adds it inside its line-ΔP branch; `lineDrops` is present IFF lines are
      // active) — review finding 6. A liquid-line gain is not part of the §1.2 invariant.
      double suctionGain = 0.0;
      if (loop.lineDrops.has_value() && loop.lineDrops->suction > 0 && loopSpec.lines.has_value() &&
          loopSpec.lines->suction.has_value() && loopSpec.lines->suction->heatGain.has_value()) {
        suctionGain = *loopSpec.lines->suction->heatGain;
      }
      const double seam = std::fabs(loop.Qevap - sinkDuty) / std::fabs(sinkDuty);
      const double ledgerRhs =
          loop.Qevap + loop.Wcomp * (1.0 - loopSpec.compressor.heatLossFraction) + suctionGain;
      const double ledger = std::fabs(loop.Qcond - ledgerRhs) / std::fabs(loop.Qcond);
      // A NaN (a zero sinkDuty) compares false ⇒ FAIL: the gate is closed, never silently passed.
      // Swarm review (10): the seam is an invariant ONLY for a fromCycle sink (the loop was solved
      // against THIS cycle). An evaporatorUA sink used its own UA / Tsat, so the re-solved cycle
      // need not match its duty: the seam is printed as INFO and only the cycle ledger gates.
      const bool coupledSink = shared->secondary.has_value() && shared->secondary->cycle.has_value();
      const bool seamOk = !coupledSink || seam <= 2e-3;
      const bool ledgerOk = ledger <= 2e-3;
      std::printf("plate-e2e: cycle re-solve ok=1 Te=%.17g K COP=%.17g Qevap=%.17g W "
                  "sinkDuty=%.17g W supplyT=%.17g K seam=%.3e %s ledger=%.3e %s "
                  "closureIterations=%d\n",
                  loop.Te, loop.COP, loop.Qevap, sinkDuty,
                  shared->secondary.has_value() ? shared->secondary->supply.temperature : 0.0,
                  seam, !coupledSink ? "INFO" : (seamOk ? "OK" : "FAIL"), ledger, ledgerOk ? "OK" : "FAIL",
                  shared->secondary.has_value() ? shared->secondary->closureIterations : 0);
      if (!seamOk || !ledgerOk) {
        std::fprintf(stderr, "plate-e2e: FAIL — the energy invariant across the seam missed "
                             "0.2 %% (seam %.3e, ledger %.3e)\n",
                     seam, ledger);
        return 1;
      }
    }
    return loopPassed();
#else
    app.failRunPlateLoop(loopToken,
                         "loop of plates unavailable — this shell was built without CoolProp.");
    std::fprintf(stderr,
                 "plate-e2e: --run-plate-loop: loop of plates unavailable — this shell was built "
                 "without CoolProp. Rebuild with CRYO_BUILD_COOLPROP=ON.\n");
    return 1;
#endif
  }

  app.engineReady({});
  if (opts.plateSolveFor) {
    app.plate.solveFor = {true, opts.plateSolveFor->label, opts.plateSolveFor->junctionC + 273.15};
#ifdef CRYO_HAVE_COOLPROP
    if (app.plate.wettedMode == cryo::WettedMode::FloodedPool &&
        app.plate.channels.source == cryo::app::ChannelsSource::FromCycle &&
        !solveCycleForPlate(app)) return 1;
#endif
  }
  const std::shared_ptr<const cryo::PlateSimResult> resultBeforeRun = app.plate.result;
  std::optional<cryo::app::PlateRunRequest> plateRun = app.beginRunPlate();
  if (!plateRun) {
    if (const auto blocker = app.platePowerSearchBlocker()) {
      std::fprintf(stderr, "plate-e2e: %s\n", blocker->c_str());
      return 1;
    }
    // E14 (D-E14-18): an imported mesh whose every visible component is hidden or tagged leaves
    // no plate geometry; name THAT rather than suggest the sample plate.
    const std::string emptyImport = app.emptyPlateImportReason();
    if (!emptyImport.empty()) {
      std::fprintf(stderr, "plate-e2e: beginRunPlate returned nullopt: %s\n",
                   emptyImport.c_str());
      return 1;
    }
    // E19 no-cap: a refused claim published its reason as the failed result (the memory
    // admission, the cavity check, a blocker); name it.
    if (app.plate.result != resultBeforeRun && app.plate.result &&
        app.plate.result->error.has_value()) {
      std::fprintf(stderr, "plate-e2e: beginRunPlate returned nullopt: %s\n",
                   app.plate.result->error->c_str());
      return 1;
    }
    // E18 2A.4: a generated plate that fails the void invariant is refused at Run; name it.
    if (const auto refusal = app.coldPlateGeneratorStatus().voidRefusal) {
      std::fprintf(stderr, "plate-e2e: beginRunPlate returned nullopt: %s\n", refusal->c_str());
      return 1;
    }
    std::fprintf(stderr,
                 "plate-e2e: beginRunPlate returned nullopt (no mesh or engine busy; pass "
                 "--plate-use-sample)\n");
    return 1;
  }
  // E17 1C.3: the input hash is the request's (as the window ledger hashes at admission), never
  // the prepared input or an explicitly forced coupled graph.
  const std::string plateFingerprint =
      opts.exportDir.empty() ? std::string() : submissionFingerprint(*plateRun);
  std::optional<cryo::PlateSimInput> input = plateRun->input;
  const cryo::app::EngineJobToken token = plateRun->token;

  if (opts.checkInputVsLower) {
    const std::optional<cryo::PlateSimInput>& uiInput = input;
    if (!uiInput) {
      std::fprintf(stderr,
                   "plate-e2e: check-input-vs-lower: beginRunPlate returned nullopt (no mesh — "
                   "pass --plate-use-sample)\n");
      return 1;
    }
    cryo::DesignFile design;
    // Import may have remapped component indices. Compare the post-match authored document,
    // then independently derive its raw geometry below; original stale indices are not inputs.
    const cryo::DesignOpenResult opened = design.open(opts.importStl.empty() ? designBytes : app.serializeDesign());
    if (!opened.ok) {
      std::fprintf(stderr, "plate-e2e: lower open: %s\n", opened.error.c_str());
      return 1;
    }
    std::optional<cryo::TriangleMesh> lowerMesh;
    // E14/M4: the lowering side re-derives the import from the raw STL instead of borrowing the
    // app's own split (app.plate.bodies / app.plate.mesh). Its components, plate-only mesh and
    // CAD bounds then come from rawImport + the import settings alone, while its source bodies
    // and tags come from the design file — so a stale split or a slip in the app's tag
    // bookkeeping can no longer MATCH itself by construction. The import settings (hidden
    // list, load face, centring) are still the app's own and reach both sides.
    cryo::app::DerivedImport rederived;
    if (!opts.importStl.empty()) {
      if (!app.plate.mesh || !app.plate.rawImport) {
        std::fprintf(stderr,
                     "plate-e2e: check-input-vs-lower: import produced no visible mesh\n");
        return 1;
      }
      rederived = cryo::app::deriveImportedMesh(*app.plate.rawImport, app.plate.meshImport);
      lowerMesh = rederived.merged;
    }
    const cryo::plate::DesignLowerResult lowered =
        cryo::plate::lowerDesign(design, std::move(lowerMesh),
            !opts.importStl.empty() ? &rederived.bodies : nullptr,
            !opts.importStl.empty() ? &app.plate.meshImport.hiddenBodies : nullptr);
    if (!lowered.ok) {
      std::fprintf(stderr, "plate-e2e: lowerDesign: %s\n", lowered.error.c_str());
      return 1;
    }
    const nlohmann::json uiJson = canonicalPlateInputJson(*uiInput);
    const nlohmann::json loweredJson = canonicalPlateInputJson(lowered.input);
    const bool matches = uiJson == loweredJson;
    std::printf("plate-e2e: check-input-vs-lower = %s\n", matches ? "MATCH" : "MISMATCH");
    if (!matches) {
      std::fprintf(stderr, "plate-e2e: new-UI-path input != lowerDesign input:\n%s\n",
                   nlohmann::json::diff(loweredJson, uiJson).dump(2).c_str());
      return 1;
    }
  }

  if (!input) {
    std::fprintf(stderr,
                 "plate-e2e: run-plate: beginRunPlate returned nullopt (no mesh — pass "
                 "--plate-use-sample)\n");
    return 1;
  }
  // E19 run window (lead rulings 30, 41): the cancel probe replaces the synchronous solve. The run
  // is admitted and refused exactly as above; the worker prepares it (CoolProp tables included)
  // as it does for the window. A coupled run (admitted as one, or forced with --plate-coupled as
  // below) goes to the coupled lane, anything else to plate-auto.
  if (opts.plateCancelProbe.has_value()) {
    std::optional<cryo::SystemSpec> probeCycleSpec = plateRun->coupledCycleSpec;
    std::optional<double> probeCharge = plateRun->commandedChargeKg;
    if (opts.plateCoupled && !probeCycleSpec &&
        !forceCoupledCycleSpec(app, *input, probeCycleSpec, probeCharge))
      return 1;
    if (probeCycleSpec.has_value())
      return runCancelProbe(opts, token, coupledProbeLane(*input, std::move(*probeCycleSpec), probeCharge));
    return runCancelProbe(opts, token, plateAutoProbeLane(*input, plateRun->coolantFluid));
  }

  cryo::PlateSimInput solvedInput = *input;
  const bool needsFloodedPrep =
      input->wettedMode == cryo::WettedMode::FloodedPool && input->flooded.has_value();
  // Cap-review MAJOR 1 (E7α app wiring): a nucleatePool bath on a CoolProp-sourced fluid needs its
  // pool SatTable built by the prep; naturalConvection / embedded-table fluids stay props-less
  // (the plain branch), mirroring the doAuto worker predicate.
  const bool needsBathPrep = input->wettedMode == cryo::WettedMode::Bath &&
                             input->bath.has_value() &&
                             input->bath->family == cryo::BathFamily::NucleatePool &&
                             !cryo::plate::bathFluidUsesTable(input->bath->fluid);

  // This owner must outlive the nested SolverThread below. The worker receives only a non-owning
  // pointer so sync/async use one Vulkan context and one process-global volk dispatch table.
  std::unique_ptr<cryo::conduction::ConductionBackend> syncBackend;
  if (opts.plateBackend == "gpu") {
    syncBackend =
        cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu,
                                                opts.cpuThreads, opts.plateDevice);
    if (!syncBackend->fallbackReason().empty()) {
      std::fprintf(stderr, "plate-e2e: SKIP — %s\n", syncBackend->fallbackReason().c_str());
      return 125;
    }
  } else {
    syncBackend = cryo::conduction::makeConductionBackend(
        cryo::conduction::BackendPreference::Cpu, opts.cpuThreads);
  }

  // Follow the same admission as the desktop. The explicit coupled flag also permits the
  // historical flooded-pool proof command on a manually specified pool.
  auto cycleSpec = std::move(plateRun->coupledCycleSpec);
  auto commandedCharge = plateRun->commandedChargeKg;
  if (opts.plateCoupled && !cycleSpec && !forceCoupledCycleSpec(app, *input, cycleSpec, commandedCharge))
    return 1;
  if (cycleSpec) {
#ifdef CRYO_HAVE_COOLPROP
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    cryo::coupled::CoupledPlateArgs cargs;
    cargs.input = *input;
    cargs.cycleSpec = *cycleSpec;
    cargs.commandedChargeKg = commandedCharge;
    cryo::PlateSimResult result =
        cryo::coupled::runCoupledPlate(cargs, *props, syncBackend.get());
    app.finishRunPlate(token, std::make_shared<cryo::PlateSimResult>(std::move(result)));
#else
    app.failRunPlate(token,
                     "coupled solve-for-power unavailable — this shell was built without CoolProp. "
                     "Rebuild with CRYO_BUILD_COOLPROP=ON to re-solve the cycle at each candidate load.");
#endif
  } else if (input->channels.has_value() || needsFloodedPrep || needsBathPrep) {
#ifdef CRYO_HAVE_COOLPROP
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    // preparePlateRun mirrors the web engine.worker runPlate dispatch (channels-by-phase incl. E7ζ
    // supercritical | bath | flooded): a supercritical spec builds its dense CO2 table (or emits
    // the SC_SUBCRITICAL_PRESSURE refusal) and a nucleatePool bath builds its pool SatTable
    // instead of silently degrading (review contracts#1; cap-review MAJOR 1).
    PlatePrepResult prepared = preparePlateRun(
        *props, *input, plateRun->coolantFluid.has_value() ? &*plateRun->coolantFluid : nullptr);
    solvedInput = prepared.input;
    cryo::PlateSimResult result = cryo::plate::simulatePlate(
        prepared.input, prepared.table, syncBackend.get(), {}, prepared.liquidTable,
        prepared.scTable);
    remapCoolantWarnings(prepared, result.warnings);  // E15/M0: no-op on the Water path
    for (cryo::SimWarning& warning : prepared.warnings) {
      result.warnings.push_back(std::move(warning));
    }
    app.finishRunPlate(token, std::make_shared<cryo::PlateSimResult>(std::move(result)));
#else
    app.failRunPlate(
        token,
        input->channels.has_value()
            ? "plate channels (E1) unavailable — this shell was built without CoolProp. Rebuild "
              "with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels for an E0 solve."
        : needsBathPrep
            ? "plate bath unavailable for this fluid — this shell was built without CoolProp. "
              "Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation table, or pick a "
              "table/naturalConvection bath fluid."
            : "flooded pool unavailable — this shell was built without CoolProp. Rebuild with "
              "CRYO_BUILD_COOLPROP=ON to build the pool saturation table.");
#endif
  } else {
    cryo::PlateSimResult result =
        cryo::plate::simulatePlate(*input, std::nullopt, syncBackend.get());
    app.finishRunPlate(token, std::make_shared<cryo::PlateSimResult>(std::move(result)));
  }

  const std::shared_ptr<const cryo::PlateSimResult> sync = app.plate.result;
  if (!sync) {
    std::fprintf(stderr, "plate-e2e: run-plate produced no result\n");
    return 1;
  }
  std::printf("plate-e2e: run-plate ok=%d Tmax %.2f K Rjc %.4f K/W %d iters\n",
              sync->ok ? 1 : 0, sync->Tmax, sync->Rjc, sync->iterations);

  // Write the requested dump BEFORE the degraded-solve gate below: a coupled-FORWARD run can end in
  // an INTENTIONAL refusal (ok:false + critical LOOP_CAPACITY_EXCEEDED) whose canonical result +
  // warnings are exactly what the proof needs to capture. The degraded-solve FAIL exit still fires
  // afterward (a refusal is still a non-zero exit), but the artifact is on disk for inspection.
  if (!opts.dumpPlateJson.empty()) {
    nlohmann::json document;
    document["input"] = canonicalPlateInputJson(solvedInput);
    document["result"] = canonicalPlateResultJson(*sync);
    std::ofstream output(opts.dumpPlateJson, std::ios::binary);
    if (!output) {
      std::fprintf(stderr, "plate-e2e: cannot open --dump-plate-json '%s'\n",
                   opts.dumpPlateJson.c_str());
      return 1;
    }
    output << document.dump() << '\n';
    if (!output) {
      std::fprintf(stderr, "plate-e2e: dump write failed\n");
      return 1;
    }
    std::printf("plate-e2e: wrote %s\n", opts.dumpPlateJson.c_str());
  }

  // E17 1C.3: export an ok result beside the dump, before the degraded gate (an ok result with a
  // critical warning is exported and the command still exits 1 below). A stale result is never
  // refused (D-E17-8); inputs_current says so.
  if (!opts.exportDir.empty() && sync->ok) {
    ExportStamp stamp = exportStampBase(opts);
    stamp.engineVersion = engineStamp(*sync);
    stamp.inputHash = plateFingerprint;
    stamp.inputsCurrent = app.plateResultCurrent();
    stamp.mesh = meshDescriptor(*sync);
    const cryo::app::PlateResultPresentationProvenance* provenance =
        app.plate.resultPresentationProvenance ? &*app.plate.resultPresentationProvenance
                                                : nullptr;
    if (!exportPlateTables(opts.exportDir, *sync, provenance, stamp)) return 1;
  }

  // E19 no-cap: the backend sets its fallback reason DURING the solve (the Uniform GPU buffer
  // guard, or a device failure), so it is read after it. A run that finished on the CPU is not
  // GPU evidence: it SKIPs (125) where it would otherwise pass, after the degraded-solve gate and
  // the async compare below, so a degraded solve still exits 1. The dump above holds its bytes,
  // which are CPU bytes.
  const std::string syncFallback =
      opts.plateBackend == "gpu" ? syncBackend->fallbackReason() : std::string();

  bool critical = false;
  for (const cryo::SimWarning& warning : sync->warnings) {
    critical = critical || warning.severity == cryo::WarningSeverity::Critical;
  }
  if (!sync->ok || critical ||
      (input->channels.has_value() && !sync->channels.has_value())) {
    std::fprintf(stderr,
                 "plate-e2e: FAIL — solve degraded (ok=%d critical=%d channels expected=%d "
                 "present=%d)\n",
                 sync->ok ? 1 : 0, critical ? 1 : 0, input->channels.has_value() ? 1 : 0,
                 sync->channels.has_value() ? 1 : 0);
    return 1;
  }

  const std::string syncJson = canonicalPlateResultJson(*sync).dump();
  if (opts.plateAsync) {
    SolverThread solver;
    solver.setCpuThreadCount(opts.cpuThreads);
    if (syncBackend != nullptr) solver.setInjectedBackend(syncBackend.get());
    if (cycleSpec) {
      solver.submitPlateCoupled(*input, *cycleSpec, commandedCharge);
    } else {
      solver.submitPlateAuto(*input, std::nullopt, plateRun->coolantFluid);
    }
    std::optional<SolverThread::Done> done;
    for (int i = 0; i < 20000 && !done; ++i) {
      done = cycleSpec ? solver.takeCoupledResult() : solver.takePlateAutoResult();
      if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!done || !done->result) {
      std::fprintf(stderr, "plate-e2e: async produced no result\n");
      return 1;
    }
    const std::string asyncJson = canonicalPlateResultJson(*done->result).dump();
    const bool bytesMatch = asyncJson == syncJson;
    std::printf("plate-e2e: async ok=%d; matches sync=%d\n", done->result->ok ? 1 : 0,
                bytesMatch ? 1 : 0);
    if (!bytesMatch) {
      std::fprintf(stderr, "plate-e2e: FAIL — async result is NOT byte-identical to sync\n");
      return 1;
    }
  }

  if (!syncFallback.empty()) {
    std::fprintf(stderr, "plate-e2e: SKIP — %s\n", syncFallback.c_str());
    return 125;
  }
  return 0;
}

}  // namespace cryostudio
