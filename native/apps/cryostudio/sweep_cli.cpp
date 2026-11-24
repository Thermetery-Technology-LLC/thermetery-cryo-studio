// ============================================================================================
// sweep_cli.cpp — the headless --sweep command (E18 2E.7). See sweep_cli.hpp.
//
// The run loop is the window's frame poll without a window: the WindowAsyncController owns the
// SweepRunner and the run ledger, the SolverThread solves each point on its worker, and this file
// only adapts the worker's mailboxes to WindowAsyncEvents and the controller's effects back to
// the worker (the same adapter window_app.cpp's takeWindowAsyncEvents / applyWindowAsyncEffects
// are). It formats no CSV itself: every byte goes through runRecordsCsv and 1C's csv_format.
// ============================================================================================
#include "sweep_cli.hpp"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "cryo/app/run_record.hpp"
#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"  // kSampleMeshName
#include "cryo/plate/sample.hpp"
#include "export_stamp.hpp"
#include "headless_app_source.hpp"
#include "plate_import.hpp"
#include "solver_thread.hpp"
#include "sweep_runner.hpp"
#include "window_async_controller.hpp"

namespace cryostudio {

namespace {

/// The sweep's id in its rows (sweep_id) and the prefix of each row's id. Fixed, so two runs of
/// the same sweep give the same bytes.
constexpr const char* kHeadlessSweepId = "headless";

/// Every field name, for the unknown-field message.
std::string sweepFieldList() {
  std::string names;
  for (SweepField f : {SweepField::HeatLoad, SweepField::ChannelMdot, SweepField::InletT,
                       SweepField::CoolantT, SweepField::HCoolant, SweepField::CondenserInletT,
                       SweepField::EvaporatorInletT, SweepField::CompressorSpeed,
                       SweepField::ColdPlateQ}) {
    if (!names.empty()) names += ", ";
    names += sweepFieldName(f);
  }
  return names;
}

/// The worker's ready mailboxes as one controller snapshot (window_app.cpp's
/// takeWindowAsyncEvents, without the preview, loop, progress and boot slots a sweep never uses).
/// `any` is set when something arrived.
WindowAsyncEvents takeSweepEvents(SolverThread& solver, bool& any) {
  WindowAsyncEvents events;
  any = false;
  if (std::optional<SolverThread::Done> done = solver.takePlateAutoResult()) {
    any = true;
    if (done->token.has_value()) {
      events.plate = WindowPlateCompletion{std::move(done->result), *done->token};
    } else {
      events.plateCompletionTokenMissing = true;
    }
  }
  if (std::optional<SolverThread::CycleDone> done = solver.takeCycleResult()) {
    any = true;
    if (done->token.has_value()) {
      events.cycle = WindowCycleCompletion{std::move(done->result), std::move(done->domes),
                                           *done->token};
    } else {
      events.cycleCompletionTokenMissing = true;
    }
  }
  return events;
}

/// Send a sweep point's submission to the worker (window_app.cpp's applyWindowAsyncEffects for
/// the two seams a sweep uses). A sweep point is never coupled, so the plate goes to the
/// plate-auto mailbox with its authored coolant.
void submitSweepEffects(SolverThread& solver, WindowAsyncEffects& effects) {
  if (effects.cycleSubmission.has_value()) {
    WindowCycleSubmission& run = *effects.cycleSubmission;
    solver.submitCycle(std::move(run.spec), std::move(run.domesWanted), run.token);
  }
  if (effects.plateSubmission.has_value()) {
    WindowPlateSubmission& run = *effects.plateSubmission;
    solver.submitPlateAuto(std::move(run.input), run.token, std::move(run.coolantFluid));
  }
  for (WindowAsyncNotice notice : effects.notices) {
    std::FILE* stream = windowAsyncNoticeIsError(notice) ? stderr : stdout;
    std::fprintf(stream, "sweep: %s\n", windowAsyncNoticeText(notice));
  }
}

/// True when a plate completion would fail the plain --run-plate gate (not ok, or a Critical
/// warning). The RunRecord keeps warning codes without their severity, so this is read off the
/// result before the controller takes it.
bool plateDegraded(const cryo::PlateSimResult* result) {
  if (result == nullptr || !result->ok) return true;
  for (const cryo::SimWarning& w : result->warnings) {
    if (w.severity == cryo::WarningSeverity::Critical) return true;
  }
  return false;
}

bool writeCsvFile(const std::string& path, const std::string& bytes) {
  std::ofstream output(path, std::ios::binary);  // binary: LF endings and the BOM, unchanged
  if (!output) {
    std::fprintf(stderr, "sweep: cannot open --dump-sweep-csv '%s'\n", path.c_str());
    return false;
  }
  output << bytes;
  output.flush();
  if (!output) {
    std::fprintf(stderr, "sweep: write failed for '%s'\n", path.c_str());
    return false;
  }
  return true;
}

}  // namespace

int runSweepCommand(const Options& opts) {
  // ---- options the sweep cannot run with: exit 2 before the design is read ------------------
  if (!opts.sweep.has_value()) {
    std::fprintf(stderr, "sweep: --sweep FIELD,FROM,TO,N is required\n");
    return 2;
  }
  const std::optional<SweepField> field = sweepFieldFromName(opts.sweep->field);
  if (!field.has_value()) {
    std::fprintf(stderr, "sweep: --sweep: unknown field '%s' (expected one of %s)\n",
                 opts.sweep->field.c_str(), sweepFieldList().c_str());
    return 2;
  }
  const bool cycle = sweepFieldTarget(*field) == SweepTarget::Cycle;
  if (cycle && opts.sweepNode.empty()) {
    std::fprintf(stderr, "sweep: --sweep %s edits a Builder node: pass --sweep-node <node id>\n",
                 sweepFieldName(*field));
    return 2;
  }
  if (!cycle && !opts.sweepNode.empty()) {
    std::fprintf(stderr,
                 "sweep: --sweep-node applies to cycle fields only; %s is a plate field\n",
                 sweepFieldName(*field));
    return 2;
  }
  SweepPlan plan;
  plan.field = *field;
  plan.from = opts.sweep->from;
  plan.to = opts.sweep->to;
  plan.points = opts.sweep->points;
  plan.nodeId = opts.sweepNode;
  if (const std::optional<std::string> bad = sweepPlanError(plan)) {
    std::fprintf(stderr, "sweep: --sweep: %s\n", bad->c_str());
    return 2;
  }

  // ---- the design: the plate-e2e prologue (open, then the sample or an imported STL) ----------
  cryo::app::AppState app;
  std::string loadError;
  if (!loadHeadlessAppSource(app, /*demoId=*/{}, opts.openPath, loadError)) {
    std::fprintf(stderr, "sweep: %s\n", loadError.c_str());
    return 1;
  }
  if (opts.plateUseSample) {
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
  }
  if (!opts.importStl.empty()) {
    std::string importError;
    if (!importStlIntoApp(app, opts.importStl, importError, opts.acceptLegacyBindings)) {
      std::fprintf(stderr, "sweep: import-stl: %s\n", importError.c_str());
      return 1;
    }
  }

  // The plate backend policy of --run-plate: CPU unless --plate-backend gpu, which SKIPs (125)
  // rather than silently degrading. The owner outlives the SolverThread below (declared first).
  std::unique_ptr<cryo::conduction::ConductionBackend> gpuBackend;
  if (!cycle && opts.plateBackend == "gpu") {
    gpuBackend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu,
                                                         opts.cpuThreads);
    if (!gpuBackend->fallbackReason().empty()) {
      std::fprintf(stderr, "sweep: SKIP — %s\n", gpuBackend->fallbackReason().c_str());
      return 125;
    }
  }

  // ---- admission: the window's beginSweep (applicability, snapshot, the first point's claim) --
  app.engineReady({});
  WindowAsyncController controller;
  // No Workshop is mounted headless, so there are no debounced writes to flush before a cycle
  // snapshot.
  WindowSweepBegin begin = controller.beginSweep(app, plan);
  if (!controller.sweep().has_value()) {
    std::fprintf(stderr, "sweep: refused: %s\n", begin.refusal.c_str());
    return 1;
  }

  SolverThread solver;
  solver.setBackendPreference(cryo::conduction::BackendPreference::Cpu);
  solver.setCpuThreadCount(opts.cpuThreads);
  if (gpuBackend) solver.setInjectedBackend(gpuBackend.get());

  const std::size_t total = controller.sweep()->points().size();
  const std::string unit = sweepFieldUnit(plan.field);
  std::printf("sweep: %s from %.17g to %.17g %s in %zu points%s%s\n", sweepFieldName(plan.field),
              plan.from, plan.to, unit.c_str(), total, cycle ? " on node " : "",
              cycle ? plan.nodeId.c_str() : "");
  std::vector<bool> degraded(total, false);

  // ---- the frame loop: one point at a time on the live worker --------------------------------
  const auto reportSettled = [&](const WindowAsyncEffects& effects) {
    for (std::size_t k : effects.sweepPointsSettled) {
      const SweepPoint& p = controller.sweep()->points()[k];
      const bool ok = p.status == SweepPointStatus::Done && p.record.has_value() && p.record->ok;
      if (!ok) degraded[k] = true;
      std::printf("sweep: point %zu of %zu %s=%.17g %s ok=%d%s%s\n", k + 1, total,
                  sweepFieldName(plan.field), p.value, unit.c_str(), ok ? 1 : 0,
                  ok ? "" : " error: ",
                  ok ? ""
                     : (p.record.has_value() && p.record->error.has_value() ? p.record->error->c_str()
                                                                            : p.error.c_str()));
    }
  };
  reportSettled(begin.effects);  // points that settled without a run (a patched graph that does not compile)
  submitSweepEffects(solver, begin.effects);
  while (controller.sweep()->active()) {
    bool any = false;
    WindowAsyncEvents events = takeSweepEvents(solver, any);
    if (!any) {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
      continue;
    }
    // The plain --run-plate gate also fails on a Critical warning; the record keeps no severity,
    // so read it here, while the result is still in hand.
    if (events.plate.has_value()) {
      if (const std::optional<std::size_t> k =
              controller.sweep()->runningIndex(events.plate->token)) {
        if (plateDegraded(events.plate->result.get())) degraded[*k] = true;
      }
    }
    WindowAsyncEffects effects = controller.advance(app, std::move(events));
    reportSettled(effects);
    submitSweepEffects(solver, effects);
  }

  const SweepRunner& sweep = *controller.sweep();
  const bool stopped = sweep.state() == SweepState::Stopped;
  if (stopped) std::fprintf(stderr, "sweep: %s\n", sweep.stopReason().c_str());

  // ---- the SI CSV: one row per settled point, through runRecordsCsv and 1C's stamp ----------
  std::vector<cryo::app::RunRecord> records;
  for (std::size_t k = 0; k < sweep.points().size(); ++k) {
    const SweepPointStatus status = sweep.points()[k].status;
    if (status != SweepPointStatus::Done && status != SweepPointStatus::Failed) continue;
    cryo::app::RunRecordMeta meta;
    meta.id = std::string(kHeadlessSweepId) + "-" + std::to_string(k + 1);
    meta.label = "point " + std::to_string(k + 1) + " of " + std::to_string(total);
    meta.createdUtc = opts.exportTime;  // never the clock: empty unless --export-time
    // The requested conduction engine (a GPU without a device SKIPs above), never the device
    // name, which is machine-specific. A cycle point runs no conduction solve.
    meta.backend = cycle ? std::string() : (opts.plateBackend.empty() ? "cpu" : opts.plateBackend);
    records.push_back(sweepPointRecord(sweep, k, meta, kHeadlessSweepId));
  }
  ExportStamp stamp = buildIdentityStamp();
  stamp.exportedUtc = opts.exportTime.empty() ? std::string(kStampUnavailable) : opts.exportTime;
  // runRecordsCsv writes table, the three per-row lines and mesh over the stamp's values. The
  // status column stays empty: a status compares a row with the live document, which a headless
  // dump does not have (each row carries its own input_hash and engine_version instead).
  const std::string csv =
      cryo::app::runRecordsCsv(records, /*statuses=*/{},
                               stampLines(stamp, cryo::app::kRunRecordsTableId),
                               cryo::app::RunCsvUnits::SI, unit);
  if (!writeCsvFile(opts.dumpSweepCsv, csv)) return 1;
  std::printf("sweep: wrote %s (%zu rows)\n", opts.dumpSweepCsv.c_str(), records.size());

  std::size_t failedPoints = 0;
  for (std::size_t k = 0; k < total; ++k) {
    const SweepPointStatus status = sweep.points()[k].status;
    if (degraded[k] || (status != SweepPointStatus::Done && status != SweepPointStatus::Failed)) {
      ++failedPoints;
    }
  }
  if (stopped || failedPoints != 0) {
    std::fprintf(stderr, "sweep: FAIL — %zu of %zu points did not solve ok%s\n", failedPoints,
                 total, stopped ? " (the sweep stopped)" : "");
    return 1;
  }
  return 0;
}

}  // namespace cryostudio
