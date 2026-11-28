// ============================================================================================
// window_async_controller_test.cpp — window/worker orchestration without a live worker or GPU.
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/demos.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "export_stamp.hpp"
#include "json_adapters.hpp"  // cryo_core src: to_json(SystemSpec)
#include "plate_cli_json.hpp"
#include "submission_fingerprint.hpp"
#include "sweep_runner.hpp"
#include "window_async_controller.hpp"

namespace {

using cryo::app::AppState;
using cryo::app::AppView;
using cryo::app::EngineJobKind;
using cryo::app::EngineJobToken;
using cryo::app::WorkerStatus;
using cryostudio::WindowAsyncController;
using cryostudio::WindowAsyncEvents;
using cryostudio::WindowAsyncNotice;
using cryostudio::WindowBootCompletion;
using cryostudio::WindowCycleCompletion;
using cryostudio::WindowPlateCompletion;
using cryostudio::WindowPlateLoopCompletion;
using cryostudio::WindowPlateProgress;

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

bool hasNotice(const cryostudio::WindowAsyncEffects& effects, WindowAsyncNotice wanted) {
  for (WindowAsyncNotice notice : effects.notices) {
    if (notice == wanted) return true;
  }
  return false;
}

void ready(AppState& app) {
  app.engineReady({});
}

void loadDemoGraph(AppState& app) {
  const cryo::app::DemoDesign* demo = cryo::app::findDemo("r290-chiller-1kw");
  check(demo != nullptr, "single-loop demo fixture exists");
  if (demo) app.setGraph(demo->nodes, demo->edges);
}

void bootAndStartupCycle() {
  AppState app;
  loadDemoGraph(app);
  WindowAsyncController controller;
  controller.stageStartupRun(cryostudio::WindowStartupRun::DemoCycle);

  int flushes = 0;
  WindowAsyncEvents events;
  events.boot = WindowBootCompletion{true, {}, {}};
  cryostudio::WindowAsyncEffects effects =
      controller.advance(app, std::move(events), [&flushes]() { ++flushes; });

  check(flushes == 1, "staged cycle flushes pending graph writes before compile");
  check(effects.cycleSubmission.has_value(), "ready boot submits staged demo cycle");
  check(hasNotice(effects, WindowAsyncNotice::DemoRunStarted),
        "successful staged cycle reports fired notice");
  check(app.workerStatus() == WorkerStatus::Busy, "cycle admission owns the worker");
  if (effects.cycleSubmission.has_value()) {
    check(effects.cycleSubmission->token.kind == EngineJobKind::Cycle,
          "cycle submission carries a cycle token");
    check(effects.cycleSubmission->domesWanted.size() ==
              effects.cycleSubmission->spec.loops.size(),
          "cycle submission carries one dome request per loop");
  }
}

void startupFailuresAreOneShot() {
  {
    AppState app;
    WindowAsyncController controller;
    controller.stageStartupRun(cryostudio::WindowStartupRun::DemoCycle);
    WindowAsyncEvents events;
    events.boot = WindowBootCompletion{false, {}, "boot failed"};
    auto effects = controller.advance(app, std::move(events));
    check(hasNotice(effects, WindowAsyncNotice::DemoRunBootFailed),
          "failed boot cancels staged cycle with a diagnostic");
    check(!controller.advance(app, {}).cycleSubmission.has_value(),
          "failed staged cycle latch is consumed once");
  }

  {
    AppState app;
    ready(app);
    WindowAsyncController controller;
    controller.stageStartupRun(cryostudio::WindowStartupRun::DemoCycle);
    int flushes = 0;
    auto effects = controller.advance(app, {}, [&flushes]() { ++flushes; });
    check(flushes == 1, "compile-rejected staged cycle still flushes before compilation");
    check(!effects.cycleSubmission.has_value(), "invalid staged graph is not submitted");
    check(hasNotice(effects, WindowAsyncNotice::DemoRunRejected),
          "invalid staged graph reports compile rejection");
    check(controller.advance(app, {}).notices.empty(),
          "compile-rejected staged latch is consumed once");
  }
}

void plateStartupRunContract() {
  {
    AppState app;
    ready(app);
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
    WindowAsyncController controller;
    controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
    auto effects = controller.advance(app, {});
    check(effects.plateSubmission.has_value(), "ready Plate demo submits one Plate job");
    check(hasNotice(effects, WindowAsyncNotice::PlateDemoStarted),
          "successful Plate demo reports fired notice");
    check(!effects.cycleSubmission.has_value(), "typed Plate startup cannot also submit a cycle");
  }

  {
    AppState app;
    ready(app);
    WindowAsyncController controller;
    controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
    auto effects = controller.advance(app, {});
    check(!effects.plateSubmission.has_value(), "Plate demo without a mesh is rejected");
    check(hasNotice(effects, WindowAsyncNotice::PlateDemoRejected),
          "unavailable Plate input reports rejection");
  }

  {
    AppState app;
    WindowAsyncController controller;
    controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
    WindowAsyncEvents events;
    events.boot = WindowBootCompletion{false, {}, "boot failed"};
    auto effects = controller.advance(app, std::move(events));
    check(hasNotice(effects, WindowAsyncNotice::PlateDemoBootFailed),
          "failed boot cancels staged Plate run");
  }
}

void cycleNavigationBelongsToInvocation() {
  AppState app;
  ready(app);
  loadDemoGraph(app);
  app.setView(AppView::Workshop);
  WindowAsyncController controller;

  int flushes = 0;
  auto submission =
      controller.beginCycleRun(app, /*stay=*/true, [&flushes]() { ++flushes; });
  check(flushes == 1, "direct cycle admission structurally flushes before compilation");
  check(submission.has_value(), "Workshop cycle run is admitted");
  if (!submission.has_value()) return;

  // Switching tabs while the solve is in flight must not rewrite the invocation's stay policy.
  app.setView(AppView::Builder);
  WindowAsyncEvents wrong;
  wrong.cycle = WindowCycleCompletion{
      std::make_shared<cryo::SystemResult>(), {},
      EngineJobToken{EngineJobKind::Cycle, submission->token.generation + 100}};
  controller.advance(app, std::move(wrong));
  check(app.workerStatus() == WorkerStatus::Busy,
        "wrong-token completion cannot release the active generation");

  auto result = std::make_shared<cryo::SystemResult>();
  result->ok = true;
  WindowAsyncEvents events;
  events.cycle = WindowCycleCompletion{result, {}, submission->token};
  controller.advance(app, std::move(events));
  check(app.view == AppView::Builder, "stay=true preserves the tab visible at completion");
  check(app.workerStatus() == WorkerStatus::Ready, "cycle completion releases worker ownership");

  auto topBar = controller.beginCycleRun(app, /*stay=*/false, []() {});
  check(topBar.has_value(), "top-bar cycle run is admitted after completion");
  if (!topBar.has_value()) return;
  WindowAsyncEvents topBarEvents;
  topBarEvents.cycle = WindowCycleCompletion{
      std::make_shared<cryo::SystemResult>(), {}, topBar->token};
  controller.advance(app, std::move(topBarEvents));
  check(app.view == AppView::Results, "stay=false navigates to Results on completion");
}

void missingNavigationPolicyFailsSafe() {
  AppState app;
  ready(app);
  loadDemoGraph(app);
  app.setView(AppView::Workshop);
  std::optional<cryo::app::CycleRunRequest> run = app.beginRunCycle();
  check(run.has_value(), "missing-policy fixture owns a cycle generation");
  if (!run.has_value()) return;

  WindowAsyncController controller;
  WindowAsyncEvents events;
  events.cycle = WindowCycleCompletion{
      std::make_shared<cryo::SystemResult>(), {}, run->token};
  auto effects = controller.advance(app, std::move(events));
  check(app.view == AppView::Workshop,
        "missing navigation sidecar fails safe by preserving the current view");
  check(hasNotice(effects, WindowAsyncNotice::CycleCompletionPolicyMissing),
        "missing navigation sidecar emits an internal diagnostic");
}

void plateProgressAndRevisionAcceptance() {
  AppState app;
  ready(app);
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
  WindowAsyncController controller;

  auto submission = controller.beginPlateRun(app);
  check(submission.has_value(), "plate run is admitted with a mesh");
  if (!submission.has_value()) return;

  WindowAsyncEvents progress;
  progress.plateProgress = WindowPlateProgress{0.25, "quarter", submission->token};
  controller.advance(app, std::move(progress));
  check(app.plate.progress.has_value() && app.plate.progress->pct == std::optional<double>(0.25) &&
            app.plate.progress->note == "quarter",
        "owned progress snapshot publishes atomically");

  auto solved = std::make_shared<cryo::PlateSimResult>();
  solved->ok = true;
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{solved, submission->token};
  done.plateProgress = WindowPlateProgress{0.99, "stale-final", submission->token};
  auto effects = controller.advance(app, std::move(done));
  check(effects.plateResultAccepted, "current plate completion requests viewport refresh");
  check(app.plate.result == solved, "current plate completion publishes the result");
  check(!app.plate.progress.has_value(), "completion clears rather than republishes final progress");

  auto staleSubmission = controller.beginPlateRun(app);
  check(staleSubmission.has_value(), "second plate run is admitted");
  if (!staleSubmission.has_value()) return;
  app.markPlateInputChanged();
  WindowAsyncEvents staleDone;
  staleDone.plate = WindowPlateCompletion{
      std::make_shared<cryo::PlateSimResult>(), staleSubmission->token};
  auto staleEffects = controller.advance(app, std::move(staleDone));
  check(!staleEffects.plateResultAccepted,
        "obsolete plate completion does not request a viewport refresh");
  check(app.plate.result == solved, "obsolete plate completion does not replace the visible result");
  check(app.workerStatus() == WorkerStatus::Ready,
        "obsolete owning plate completion still releases the worker");
}

void missingTransportPayloadsFailOwnedRuns() {
  {
    AppState app;
    ready(app);
    loadDemoGraph(app);
    WindowAsyncController controller;
    auto submission = controller.beginCycleRun(app, /*stay=*/false, []() {});
    check(submission.has_value(), "cycle transport-failure setup is admitted");
    if (submission.has_value()) {
      WindowAsyncEvents events;
      events.cycle = WindowCycleCompletion{nullptr, {}, submission->token};
      controller.advance(app, std::move(events));
      check(app.cycleResult && !app.cycleResult->ok &&
                app.cycleResult->error == "cycle solve produced no result",
            "missing cycle payload becomes the established error-shaped result");
    }
  }

  {
    AppState app;
    ready(app);
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
    WindowAsyncController controller;
    auto submission = controller.beginPlateRun(app);
    check(submission.has_value(), "plate transport-failure setup is admitted");
    if (submission.has_value()) {
      WindowAsyncEvents events;
      events.plate = WindowPlateCompletion{nullptr, submission->token};
      auto effects = controller.advance(app, std::move(events));
      check(!effects.plateResultAccepted, "missing plate payload never refreshes the viewport");
      check(app.plate.result && !app.plate.result->ok &&
                app.plate.result->error == "plate solve produced no result",
            "missing plate payload becomes the established error-shaped result");
    }
  }
}

void tokenlessCompletionsFailLoudAndReleaseOwnership() {
  {
    AppState app;
    ready(app);
    loadDemoGraph(app);
    WindowAsyncController controller;
    auto submission = controller.beginCycleRun(app, /*stay=*/false, []() {});
    check(submission.has_value(), "tokenless cycle fixture owns a generation");
    if (submission.has_value()) {
      WindowAsyncEvents events;
      events.cycleCompletionTokenMissing = true;
      auto effects = controller.advance(app, std::move(events));
      check(hasNotice(effects, WindowAsyncNotice::CycleCompletionTokenMissing),
            "tokenless cycle completion emits an invariant diagnostic");
      check(app.cycleResult && !app.cycleResult->ok &&
                app.cycleResult->error ==
                    "cycle solve completion missing ownership token",
            "tokenless cycle completion publishes an error-shaped result");
      check(app.workerStatus() == WorkerStatus::Ready,
            "tokenless cycle completion cannot strand worker ownership");
    }
  }

  {
    AppState app;
    ready(app);
    app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                     std::string(cryo::plate::kSampleMeshName));
    WindowAsyncController controller;
    auto submission = controller.beginPlateRun(app);
    check(submission.has_value(), "tokenless Plate fixture owns a generation");
    if (submission.has_value()) {
      WindowAsyncEvents events;
      events.plateCompletionTokenMissing = true;
      auto effects = controller.advance(app, std::move(events));
      check(hasNotice(effects, WindowAsyncNotice::PlateCompletionTokenMissing),
            "tokenless Plate completion emits an invariant diagnostic");
      check(app.plate.result && !app.plate.result->ok &&
                app.plate.result->error ==
                    "plate solve completion missing ownership token",
            "tokenless Plate completion publishes an error-shaped result");
      check(app.workerStatus() == WorkerStatus::Ready,
            "tokenless Plate completion cannot strand worker ownership");
    }
  }
}

// E13/P2 (D-E13-17, acceptance xiii): the loop-of-plates lane through the controller — the
// submission seam, the completion drain into finishRunPlateLoop, and the tokenless-completion
// fail-safe. The loop shares EngineJobKind::Plate with the plain plate run.
void plateLoopRunContract() {
  const auto meshed = [](AppState& app) {
    auto mesh = std::make_shared<cryo::TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    app.setPlateMesh(mesh, std::string("plate.stl"));
  };
  const auto manualLoop = []() {
    cryo::app::PlateLoopUI ui;
    ui.enabled = true;
    ui.branches = 2;
    ui.stationsPerBranch = 1;
    ui.source = cryo::app::LoopInletSource::Manual;
    ui.fluidManual = "R134a";
    ui.phaseManual = cryo::LoopPhase::TwoPhase;
    ui.mdotManual = 0.02;
    ui.pressureManual = 3e5;
    ui.qualityManual = 0.2;
    ui.temperatureManual = 300.0;
    return ui;
  };
  // No loop block ⇒ nullopt, and the Plate slot is never claimed.
  {
    AppState app;
    ready(app);
    meshed(app);
    WindowAsyncController controller;
    check(!controller.beginPlateLoopRun(app).has_value(),
          "beginPlateLoopRun without a plate.loop block ⇒ nullopt");
    check(app.workerStatus() == WorkerStatus::Ready,
          "a refused loop run leaves the worker free");
  }
  // A configured loop ⇒ a submission whose token is the app's active Plate job; the completion
  // drain publishes plate.loopResult and clears running.
  {
    AppState app;
    ready(app);
    meshed(app);
    app.plate.loop = manualLoop();
    WindowAsyncController controller;
    std::optional<cryostudio::WindowPlateLoopSubmission> sub = controller.beginPlateLoopRun(app);
    check(sub.has_value(), "beginPlateLoopRun with a mesh + a manual inlet ⇒ a submission");
    if (!sub.has_value()) return;
    check(sub->token.kind == EngineJobKind::Plate, "the loop submission claims the Plate slot");
    check(app.engineCoordinator.active.has_value() &&
              *app.engineCoordinator.active == sub->token,
          "the submission token IS the app's active job");
    check(sub->spec.branches.size() == 2 && sub->spec.branches[0].stations.size() == 1 &&
              sub->spec.branches[1].stations[0].id == "b2s1",
          "the submission carries the instantiated 2 x 1 station grid");
    check(app.plate.running, "the loop run marks the plate lane running");

    auto result = std::make_shared<cryo::PlateLoopResult>();
    result->ok = true;
    result->totalDuty = 321.0;
    cryo::PlateLoopBranchResult branch;
    branch.id = "b1";
    cryo::PlateLoopStationResult station;
    station.id = "b1s1";
    station.plate.ok = true;
    station.plate.Tmax = 305.0;
    branch.stations.push_back(station);
    result->branches.push_back(branch);

    WindowAsyncEvents events;
    events.plateLoop = WindowPlateLoopCompletion{result, sub->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(events));
    check(effects.plateLoopResultAccepted, "the completion drain accepts the current revision");
    check(app.plate.loopResult == result, "the drain publishes plate.loopResult");
    check(app.plate.result.get() == &app.plate.loopResult->branches[0].stations[0].plate,
          "the drain leaves plate.result aliased into the selected station");
    check(!app.plate.running, "the completion clears running");
    check(app.workerStatus() == WorkerStatus::Ready, "the completion releases the worker");
  }
  // A payload-less completion fails the owned run rather than stranding it.
  {
    AppState app;
    ready(app);
    meshed(app);
    app.plate.loop = manualLoop();
    WindowAsyncController controller;
    std::optional<cryostudio::WindowPlateLoopSubmission> sub = controller.beginPlateLoopRun(app);
    check(sub.has_value(), "payload-less arm: the loop run starts");
    if (!sub.has_value()) return;
    WindowAsyncEvents events;
    events.plateLoop = WindowPlateLoopCompletion{nullptr, sub->token};
    controller.advance(app, std::move(events));
    check(app.plate.loopResult && !app.plate.loopResult->ok &&
              app.plate.loopResult->error ==
                  std::optional<std::string>("loop solve produced no result"),
          "a payload-less loop completion fails the run with the pinned message");
    check(app.workerStatus() == WorkerStatus::Ready,
          "a payload-less loop completion releases the worker");
  }
  // A tokenless completion notices loudly and fails the active Plate job.
  {
    AppState app;
    ready(app);
    meshed(app);
    app.plate.loop = manualLoop();
    WindowAsyncController controller;
    std::optional<cryostudio::WindowPlateLoopSubmission> sub = controller.beginPlateLoopRun(app);
    check(sub.has_value(), "tokenless arm: the loop run starts");
    WindowAsyncEvents events;
    events.plateLoopCompletionTokenMissing = true;
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(events));
    check(hasNotice(effects, WindowAsyncNotice::PlateLoopCompletionTokenMissing),
          "a tokenless loop completion raises its notice");
    check(app.workerStatus() == WorkerStatus::Ready,
          "a tokenless loop completion cannot strand worker ownership");
    check(app.plate.loopResult && !app.plate.loopResult->ok,
          "a tokenless loop completion fails the owned run");
  }
}

// ---- E17 1C.1 run ledger (spec 1C acceptance test 3) -----------------------------------------

void sampleMesh(AppState& app) {
  app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                   std::string(cryo::plate::kSampleMeshName));
}

/// The fingerprint the headless CLI computes: the PlateRunRequest beginRunPlate returns on an
/// AppState identical to the controller's, fingerprinted directly.
std::string directPlateFingerprint() {
  AppState twin;
  ready(twin);
  sampleMesh(twin);
  std::optional<cryo::app::PlateRunRequest> request = twin.beginRunPlate();
  check(request.has_value(), "ledger: the twin AppState admits the same plate run");
  return request.has_value() ? cryostudio::submissionFingerprint(*request) : std::string();
}

std::shared_ptr<cryo::PlateSimResult> okPlate() {
  auto r = std::make_shared<cryo::PlateSimResult>();
  r->ok = true;
  return r;
}

void ledgerStartupAndUserPlateRuns() {
  const std::string direct = directPlateFingerprint();
  check(!direct.empty(), "ledger: the direct fingerprint exists");

  for (const bool startup : {true, false}) {
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    std::optional<cryostudio::WindowPlateSubmission> submission;
    if (startup) {
      controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
      submission = controller.advance(app, {}).plateSubmission;
    } else {
      submission = controller.beginPlateRun(app);
    }
    check(submission.has_value(), "ledger: the plate run is admitted");
    if (!submission.has_value()) continue;
    const std::optional<cryostudio::RunLedgerEntry> entry =
        controller.runLedgerEntry(submission->token);
    check(entry.has_value(), startup ? "ledger: a startup-staged run gets an entry at admission"
                                     : "ledger: a user run gets an entry at admission");
    if (!entry.has_value()) continue;
    check(entry->kind == cryostudio::RunLedgerKind::Plate, "ledger: the entry kind is Plate");
    check(!entry->sweep, "ledger: an admitted run is not sweep-owned");
    check(entry->token == submission->token, "ledger: the entry is keyed by the full token");
    check(entry->fingerprint == direct,
          "ledger: the admission fingerprint equals the directly computed one");

    auto solved = okPlate();
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{solved, submission->token};
    auto effects = controller.advance(app, std::move(done));
    check(effects.plateResultAccepted, "ledger: the completion is accepted");
    check(controller.publishedFingerprint(app.plate.result) == std::optional<std::string>(direct),
          "ledger: publishedFingerprint resolves plate.result after acceptance");
    check(controller.publishedFingerprint(app.plate.lastCompletedResult) ==
              std::optional<std::string>(direct),
          "ledger: publishedFingerprint resolves the retained lastCompletedResult");
    check(!controller.runLedgerEntry(submission->token).has_value(),
          "ledger: binding consumes the pending entry");

    // A rejected (obsolete-revision) completion binds nothing and drops its entry.
    auto stale = controller.beginPlateRun(app);
    check(stale.has_value(), "ledger: a second plate run is admitted");
    if (!stale.has_value()) continue;
    check(controller.runLedgerEntry(stale->token).has_value(), "ledger: the second run is pending");
    app.markPlateInputChanged();
    auto staleResult = okPlate();
    WindowAsyncEvents staleDone;
    staleDone.plate = WindowPlateCompletion{staleResult, stale->token};
    auto staleEffects = controller.advance(app, std::move(staleDone));
    check(!staleEffects.plateResultAccepted, "ledger: the obsolete completion is rejected");
    check(!controller.publishedFingerprint(staleResult).has_value(),
          "ledger: a rejected completion binds nothing");
    check(!controller.runLedgerEntry(stale->token).has_value(),
          "ledger: a rejected completion drops its pending entry");
    check(controller.publishedFingerprint(app.plate.result) == std::optional<std::string>(direct),
          "ledger: the earlier published entry survives a rejected completion");
  }
}

void ledgerFailedRunsAndSupersede() {
  AppState app;
  ready(app);
  sampleMesh(app);
  WindowAsyncController controller;
  auto failed = controller.beginPlateRun(app);
  check(failed.has_value(), "ledger: the failing run is admitted");
  if (!failed.has_value()) return;
  WindowAsyncEvents events;
  events.plate = WindowPlateCompletion{nullptr, failed->token};
  controller.advance(app, std::move(events));
  check(app.plate.result && !app.plate.result->ok, "ledger: the failure published an error result");
  check(!controller.publishedFingerprint(app.plate.result).has_value(),
        "ledger: a failed completion's error result is not bound");
  check(!controller.runLedgerEntry(failed->token).has_value(),
        "ledger: a failed completion drops its pending entry");

  // A run whose completion never reaches advance() is superseded by the next same-kind admission.
  auto orphan = controller.beginPlateRun(app);
  check(orphan.has_value(), "ledger: the orphaned run is admitted");
  if (!orphan.has_value()) return;
  app.failRunPlate(orphan->token, "released outside the controller");
  auto next = controller.beginPlateRun(app);
  check(next.has_value(), "ledger: the next plate run is admitted");
  check(!controller.runLedgerEntry(orphan->token).has_value(),
        "ledger: a new admission drops the older pending entry of the same job kind");
  if (next.has_value()) {
    check(controller.runLedgerEntry(next->token).has_value(), "ledger: the new entry is pending");
  }
}

void ledgerSweepPoints() {
  AppState app;
  ready(app);
  sampleMesh(app);
  WindowAsyncController controller;
  const EngineJobToken sweepToken{EngineJobKind::Plate, 1000};
  const std::string sweepFp = "fnv1a64:00000000000000aa";
  check(controller.admitWithFingerprint(sweepToken, cryostudio::RunLedgerKind::Plate, sweepFp),
        "ledger: admitWithFingerprint admits a sweep point");
  check(!controller.admitWithFingerprint(sweepToken, cryostudio::RunLedgerKind::Plate, sweepFp),
        "ledger: admitting the same token twice returns false");
  check(!app.plate.running, "ledger: sweep admission leaves plate.running false");
  check(app.workerStatus() == WorkerStatus::Ready, "ledger: sweep admission claims no job");
  const auto sweepEntry = controller.runLedgerEntry(sweepToken);
  check(sweepEntry.has_value() && sweepEntry->sweep && sweepEntry->fingerprint == sweepFp &&
            sweepEntry->kind == cryostudio::RunLedgerKind::Plate,
        "ledger: the sweep entry is readable through runLedgerEntry");

  // An accepted user plate completion neither drops nor binds the sweep entry.
  auto user = controller.beginPlateRun(app);
  check(user.has_value(), "ledger: a user plate run is admitted beside the sweep entry");
  if (!user.has_value()) return;
  const std::optional<cryostudio::RunLedgerEntry> userEntry = controller.runLedgerEntry(user->token);
  check(controller.runLedgerEntry(sweepToken).has_value(),
        "ledger: a user admission keeps the sweep entry");
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{okPlate(), user->token};
  auto effects = controller.advance(app, std::move(done));
  check(effects.plateResultAccepted, "ledger: the user completion is accepted");
  check(userEntry.has_value() && controller.publishedFingerprint(app.plate.result) ==
                                     std::optional<std::string>(userEntry->fingerprint),
        "ledger: the user result binds the user's fingerprint");
  check(controller.publishedFingerprint(app.plate.result) != std::optional<std::string>(sweepFp),
        "ledger: no owner binds the sweep entry");
  check(controller.runLedgerEntry(sweepToken).has_value(),
        "ledger: the sweep entry survives advance()");
  check(controller.releaseLedgerEntry(sweepToken), "ledger: releaseLedgerEntry removes it");
  check(!controller.runLedgerEntry(sweepToken).has_value(), "ledger: the sweep entry is gone");
  check(!controller.releaseLedgerEntry(sweepToken), "ledger: a second release finds nothing");
}

/// A user admission whose token a sweep entry already holds (a 2E contract violation) keeps the
/// sweep entry, records no second entry under that token, and binds nothing on completion.
void ledgerSweepTokenCollision() {
  AppState app;
  ready(app);
  sampleMesh(app);
  WindowAsyncController controller;
  auto first = controller.beginPlateRun(app);
  check(first.has_value(), "ledger collision: the first user run is admitted");
  if (!first.has_value()) return;
  WindowAsyncEvents firstDone;
  firstDone.plate = WindowPlateCompletion{okPlate(), first->token};
  controller.advance(app, std::move(firstDone));
  const std::optional<std::string> firstFp = controller.publishedFingerprint(app.plate.result);
  check(firstFp.has_value(), "ledger collision: the first run binds its fingerprint");

  // AppState advances the generation by one per admitted job.
  const EngineJobToken collide{EngineJobKind::Plate, first->token.generation + 1};
  const std::string sweepFp = "fnv1a64:00000000000000bb";
  check(controller.admitWithFingerprint(collide, cryostudio::RunLedgerKind::Plate, sweepFp),
        "ledger collision: the sweep entry is admitted");
  auto user = controller.beginPlateRun(app);
  check(user.has_value() && user->token == collide,
        "ledger collision: the next user run mints the sweep entry's token");
  if (!user.has_value() || !(user->token == collide)) return;

  const auto pending = controller.runLedgerEntry(collide);
  check(pending.has_value() && pending->sweep && pending->fingerprint == sweepFp,
        "ledger collision: the sweep entry keeps the token");

  auto solved = okPlate();
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{solved, user->token};
  auto effects = controller.advance(app, std::move(done));
  check(effects.plateResultAccepted, "ledger collision: the user completion is accepted");
  check(!controller.publishedFingerprint(solved).has_value(),
        "ledger collision: the colliding user run binds nothing (its exports stamp unavailable)");
  const auto after = controller.runLedgerEntry(collide);
  check(after.has_value() && after->sweep && after->fingerprint == sweepFp,
        "ledger collision: the sweep entry survives the user completion");
  check(controller.releaseLedgerEntry(collide), "ledger collision: release removes the sweep entry");
  check(!controller.runLedgerEntry(collide).has_value(),
        "ledger collision: no second entry was held under the token");
}

void ledgerCycleAndLoopOwners() {
  {
    AppState app;
    ready(app);
    loadDemoGraph(app);
    WindowAsyncController controller;
    auto submission = controller.beginCycleRun(app, /*stay=*/true, []() {});
    check(submission.has_value(), "ledger: the cycle run is admitted");
    if (submission.has_value()) {
      const auto entry = controller.runLedgerEntry(submission->token);
      check(entry.has_value() && entry->kind == cryostudio::RunLedgerKind::Cycle,
            "ledger: a cycle run gets an entry of kind Cycle");
      auto result = std::make_shared<cryo::SystemResult>();
      result->ok = true;
      WindowAsyncEvents events;
      events.cycle = WindowCycleCompletion{result, {}, submission->token};
      controller.advance(app, std::move(events));
      check(entry.has_value() && controller.publishedFingerprint(app.cycleResult) ==
                                     std::optional<std::string>(entry->fingerprint),
            "ledger: a published cycleResult resolves to its run's fingerprint");
    }
  }
  {
    AppState app;
    ready(app);
    auto mesh = std::make_shared<cryo::TriangleMesh>();
    mesh->positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    app.setPlateMesh(mesh, std::string("plate.stl"));
    cryo::app::PlateLoopUI ui;
    ui.enabled = true;
    ui.branches = 1;
    ui.stationsPerBranch = 1;
    ui.source = cryo::app::LoopInletSource::Manual;
    ui.fluidManual = "R134a";
    ui.phaseManual = cryo::LoopPhase::TwoPhase;
    ui.mdotManual = 0.02;
    ui.pressureManual = 3e5;
    ui.qualityManual = 0.2;
    ui.temperatureManual = 300.0;
    app.plate.loop = ui;
    WindowAsyncController controller;
    auto sub = controller.beginPlateLoopRun(app);
    check(sub.has_value(), "ledger: the loop run is admitted");
    if (!sub.has_value()) return;
    const auto entry = controller.runLedgerEntry(sub->token);
    check(entry.has_value() && entry->kind == cryostudio::RunLedgerKind::PlateLoop,
          "ledger: a loop run gets an entry of kind PlateLoop");
    auto result = std::make_shared<cryo::PlateLoopResult>();
    result->ok = true;
    cryo::PlateLoopBranchResult branch;
    branch.id = "b1";
    cryo::PlateLoopStationResult station;
    station.id = "b1s1";
    station.plate.ok = true;
    branch.stations.push_back(station);
    result->branches.push_back(branch);
    WindowAsyncEvents events;
    events.plateLoop = WindowPlateLoopCompletion{result, sub->token};
    controller.advance(app, std::move(events));
    const std::optional<std::string> fp =
        entry.has_value() ? std::optional<std::string>(entry->fingerprint) : std::nullopt;
    check(fp.has_value() && controller.publishedFingerprint(app.plate.loopResult) == fp,
          "ledger: plate.loopResult resolves to the loop fingerprint");
    check(fp.has_value() && controller.publishedFingerprint(app.plate.result) == fp,
          "ledger: the loop station alias in plate.result resolves by owner equivalence");
  }
}

void ledgerKeepsSixPublishedOwners() {
  AppState app;
  ready(app);
  sampleMesh(app);
  WindowAsyncController controller;
  std::vector<std::shared_ptr<cryo::PlateSimResult>> held;
  for (int i = 0; i < 7; ++i) {
    auto sub = controller.beginPlateRun(app);
    check(sub.has_value(), "ledger: capacity fixture admits a run");
    if (!sub.has_value()) return;
    held.push_back(okPlate());
    WindowAsyncEvents events;
    events.plate = WindowPlateCompletion{held.back(), sub->token};
    controller.advance(app, std::move(events));
  }
  check(!controller.publishedFingerprint(held[0]).has_value(),
        "ledger: the seventh live owner evicts the oldest");
  for (std::size_t i = 1; i < held.size(); ++i) {
    check(controller.publishedFingerprint(held[i]).has_value(),
          "ledger: the six newest owners stay published");
  }
  // Expired owners go first: drop one middle owner, publish one more, the rest survive.
  const std::weak_ptr<cryo::PlateSimResult> expired = held[3];
  held[3].reset();
  check(expired.expired(), "ledger: the dropped owner has expired");
  auto sub = controller.beginPlateRun(app);
  check(sub.has_value(), "ledger: one more run is admitted");
  if (!sub.has_value()) return;
  held.push_back(okPlate());
  WindowAsyncEvents events;
  events.plate = WindowPlateCompletion{held.back(), sub->token};
  controller.advance(app, std::move(events));
  check(controller.publishedFingerprint(held[1]).has_value(),
        "ledger: an expired entry is evicted before the oldest live one");
}

void noticeContract() {
  check(!cryostudio::windowAsyncNoticeIsError(WindowAsyncNotice::DemoRunStarted),
        "started cycle notice is stdout");
  check(cryostudio::windowAsyncNoticeIsError(WindowAsyncNotice::PlateDemoRejected),
        "rejected plate notice is stderr");
  check(std::string(cryostudio::windowAsyncNoticeText(WindowAsyncNotice::PlateDemoStarted)) ==
            "plate-demo: Run fired",
        "notice text remains byte-pinned");
  check(std::string(cryostudio::windowAsyncNoticeText(
            WindowAsyncNotice::PlateLoopCompletionTokenMissing)) ==
            "window async controller: loop completion missing ownership token",
        "the loop token-missing notice text is byte-pinned");
  check(cryostudio::windowAsyncNoticeIsError(WindowAsyncNotice::PlateLoopCompletionTokenMissing),
        "the loop token-missing notice is stderr");
}

// ---- E18 2E.5 sweep routing (spec 2E acceptance test 6, sweep cases) -------------------------

void check(bool condition, const std::string& message) {
  check(condition, message.c_str());
}

/// Everything a sweep must never change: the published results, the revisions, the run flags,
/// compile errors, the backend job model and the view.
struct PublishedState {
  std::shared_ptr<const cryo::PlateSimResult> plateResult;
  std::shared_ptr<const cryo::PlateSimResult> lastCompleted;
  std::shared_ptr<const cryo::SystemResult> cycleResult;
  uint64_t plateInputRevision{0};
  uint64_t cycleInputRevision{0};
  bool plateRunning{false};
  bool plateProgress{false};
  bool cycleStale{false};
  std::vector<std::string> compileErrors;
  bool backendJobState{false};
  std::shared_ptr<const cryo::app::PlateFieldIdentity> backendLastCompleted;
  AppView view{AppView::Builder};

  static PublishedState of(const AppState& app) {
    PublishedState s;
    s.plateResult = app.plate.result;
    s.lastCompleted = app.plate.lastCompletedResult;
    s.cycleResult = app.cycleResult;
    s.plateInputRevision = app.plateInputRevision;
    s.cycleInputRevision = app.cycleInputRevision;
    s.plateRunning = app.plate.running;
    s.plateProgress = app.plate.progress.has_value();
    s.cycleStale = app.cycleStale;
    s.compileErrors = app.compileErrors;
    s.backendJobState = app.plateBackendJob.state().has_value();
    s.backendLastCompleted = app.plateBackendJob.lastCompleted();
    s.view = app.view;
    return s;
  }
  bool operator==(const PublishedState&) const = default;
};

std::shared_ptr<cryo::PlateSimResult> okPlateAt(double tmax) {
  auto r = okPlate();
  r->Tmax = tmax;
  r->TbaseAvg = tmax - 5;
  r->Rjc = 0.05;
  r->totalPower = 400;
  return r;
}

std::shared_ptr<cryo::SystemResult> okCycleAt(double capacity) {
  auto r = std::make_shared<cryo::SystemResult>();
  r->ok = true;
  r->netCapacity = capacity;
  r->systemCOP = 2.5;
  return r;
}

cryostudio::SweepPlan heatLoadPlan(int points) {
  cryostudio::SweepPlan plan;
  plan.field = cryostudio::SweepField::HeatLoad;
  plan.from = 200;
  plan.to = 600;
  plan.points = points;
  return plan;
}

std::string condenserId(const AppState& app) {
  for (const cryo::app::PartNode& n : app.nodes) {
    if (cryo::app::kindOf(n.data) == cryo::app::PartKind::Condenser) return n.id;
  }
  return {};
}

/// A plate state with a published user result, so "never changes" compares real pointers.
void publishUserPlate(AppState& app, WindowAsyncController& controller) {
  auto run = controller.beginPlateRun(app);
  check(run.has_value(), "sweep: the user plate run is admitted");
  if (!run.has_value()) return;
  WindowAsyncEvents done;
  done.plate = WindowPlateCompletion{okPlateAt(330), run->token};
  check(controller.advance(app, std::move(done)).plateResultAccepted,
        "sweep: the user plate result is published");
}

bool noSweepEntries(const WindowAsyncController& controller) {
  if (!controller.sweep().has_value()) return true;
  for (const cryostudio::SweepPoint& p : controller.sweep()->points()) {
    if (p.token.has_value()) {
      const auto e = controller.runLedgerEntry(*p.token);
      if (e.has_value() && e->sweep) return false;
    }
  }
  return true;
}

void sweepPlateRouting() {
  AppState app;
  ready(app);
  sampleMesh(app);
  loadDemoGraph(app);
  WindowAsyncController controller;
  publishUserPlate(app, controller);
  const std::string userFp =
      controller.publishedFingerprint(app.plate.result).value_or(std::string());
  check(!userFp.empty(), "sweep: the user run's fingerprint is published");
  const PublishedState before = PublishedState::of(app);

  cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(3));
  check(begun.refusal.empty(), "sweep: three heat-load points start");
  check(begun.effects.plateSubmission.has_value() && !begun.effects.cycleSubmission.has_value(),
        "sweep: the first point is a plate submission");
  if (!begun.effects.plateSubmission.has_value()) return;
  check(PublishedState::of(app) == before, "sweep: starting changes no published state");

  std::optional<cryostudio::WindowPlateSubmission> submission = begun.effects.plateSubmission;
  std::vector<std::shared_ptr<cryo::PlateSimResult>> results;
  for (std::size_t k = 0; k < 3; ++k) {
    const EngineJobToken token = submission->token;
    check(app.engineCoordinator.active == std::optional<EngineJobToken>(token),
          "sweep: the point owns the coordinator");
    check(!submission->coupledCycleSpec.has_value() && !submission->commandedChargeKg.has_value(),
          "sweep: a point is never coupled");
    const auto entry = controller.runLedgerEntry(token);
    check(entry.has_value() && entry->sweep && entry->kind == cryostudio::RunLedgerKind::Plate,
          "sweep: the point is admitted as a sweep-owned ledger entry");
    const std::string direct = cryostudio::submissionFingerprint(
        submission->input, std::nullopt, std::nullopt, submission->coolantFluid);
    check(entry.has_value() && entry->fingerprint == direct,
          "sweep: the entry is 1C's submissionFingerprint of the point's own inputs");
    check(controller.sweep()->points()[k].fingerprint == direct,
          "sweep: the point keeps the same fingerprint");
    const std::optional<cryostudio::PlateSweepBase> base = cryostudio::plateSweepBase(app);
    check(base.has_value() &&
              cryostudio::canonicalPlateInputJson(submission->input).dump() ==
                  cryostudio::canonicalPlateInputJson(cryostudio::patchPlateInput(
                      *base, cryostudio::SweepField::HeatLoad, 200.0 + 200.0 * k)).dump(),
          "sweep: the submitted input is the patched snapshot");
    if (k == 1) {
      check(direct == userFp, "sweep: the 400 W point (the base load) hashes as the user run");
    }
    check(controller.sweep()->progressText() == "point " + std::to_string(k + 1) + " of 3",
          "sweep: progress reads point k of N");

    results.push_back(okPlateAt(300 + 10.0 * k));
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{results.back(), token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(!effects.plateResultAccepted, "sweep: a point's completion is not a plate publication");
    check(effects.sweepPointsSettled == std::vector<std::size_t>{k},
          "sweep: the completion settles exactly its point");
    check(PublishedState::of(app) == before,
          "sweep: plate.result, lastCompletedResult, cycleResult, revisions, running unchanged");
    check(!controller.runLedgerEntry(token).has_value(),
          "sweep: the completed point's ledger entry is released");
    check(!controller.publishedFingerprint(results.back()).has_value(),
          "sweep: no sweep entry is bound to an owner");
    check(effects.notices.empty(), "sweep: a point's completion raises no notice");
    if (k + 1 < 3) {
      check(app.engineCoordinator.active.has_value(),
            "sweep: the coordinator is claimed after every advance() until the last point");
      check(effects.plateSubmission.has_value() && !(effects.plateSubmission->token == token),
            "sweep: the next point is admitted in the same advance()");
      submission = effects.plateSubmission;
      if (!submission.has_value()) return;
    } else {
      check(!app.engineCoordinator.active.has_value(), "sweep: the last point frees the coordinator");
      check(!effects.plateSubmission.has_value(), "sweep: nothing follows the last point");
    }
  }
  check(controller.sweep()->state() == cryostudio::SweepState::Finished,
        "sweep: all points done reads Finished");
  check(controller.sweep()->settledCount() == 3, "sweep: three points kept");
  for (std::size_t k = 0; k < 3; ++k) {
    const auto& record = controller.sweep()->points()[k].record;
    check(record.has_value() && record->ok && !record->metrics.empty() &&
              record->metrics.front().key == "Tmax" &&
              record->metrics.front().value == results[k]->Tmax &&
              record->inputFp == controller.sweep()->points()[k].fingerprint,
          "sweep: each point keeps its own key results");
  }
  check(noSweepEntries(controller), "sweep: after the sweep no sweep token is in the ledger");

  // A token-missing event during a point releases it without failRunPlate and stops the sweep.
  begun = controller.beginSweep(app, heatLoadPlan(4));
  check(begun.refusal.empty() && begun.effects.plateSubmission.has_value(),
        "sweep: a second sweep starts");
  {
    WindowAsyncEvents lost;
    lost.plateCompletionTokenMissing = true;
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(lost));
    check(hasNotice(effects, WindowAsyncNotice::PlateCompletionTokenMissing),
          "sweep: the token-missing notice is still raised");
    check(PublishedState::of(app) == before,
          "sweep: token-missing on a point calls no failRunPlate (no error result published)");
    check(!app.engineCoordinator.active.has_value(), "sweep: the lost point's claim is released");
    check(controller.sweep()->state() == cryostudio::SweepState::Stopped &&
              controller.sweep()->points()[0].status == cryostudio::SweepPointStatus::Failed,
          "sweep: the lost point is an error row and the sweep stops");
    check(noSweepEntries(controller), "sweep: the lost point's ledger entry is released");
    check(!effects.plateSubmission.has_value(), "sweep: no point follows a lost one");

    // The lost point's real completion arriving later is discarded by the sweep router.
    WindowAsyncEvents late;
    late.plate = WindowPlateCompletion{okPlateAt(399), begun.effects.plateSubmission->token};
    cryostudio::WindowAsyncEffects lateEffects = controller.advance(app, std::move(late));
    check(!lateEffects.plateResultAccepted && lateEffects.notices.empty() &&
              lateEffects.sweepPointsSettled.empty() && PublishedState::of(app) == before &&
              !app.engineCoordinator.active.has_value(),
          "sweep: a lost point's late completion is discarded");
  }

  // Non-sweep runs behave as before beside a stopped sweep: a normal run, a current failure, an
  // obsolete completion, a cycle run and a staged DemoPlate run.
  auto normal = controller.beginPlateRun(app);
  check(normal.has_value(), "after sweep: a normal plate run is admitted");
  if (normal.has_value()) {
    const auto fp = controller.runLedgerEntry(normal->token);
    auto r = okPlateAt(340);
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{r, normal->token};
    check(controller.advance(app, std::move(done)).plateResultAccepted && app.plate.result == r,
          "after sweep: the normal run publishes");
    check(fp.has_value() && !fp->sweep &&
              controller.publishedFingerprint(r) == std::optional<std::string>(fp->fingerprint),
          "after sweep: the normal run binds its ledger entry");
  }
  auto failing = controller.beginPlateRun(app);
  check(failing.has_value(), "after sweep: the failing run is admitted");
  if (failing.has_value()) {
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{nullptr, failing->token};
    controller.advance(app, std::move(done));
    check(app.plate.result && !app.plate.result->ok, "after sweep: a current failure publishes");
  }
  auto obsolete = controller.beginPlateRun(app);
  check(obsolete.has_value(), "after sweep: the obsolete run is admitted");
  if (obsolete.has_value()) {
    app.markPlateInputChanged();
    const auto shown = app.plate.result;
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(350), obsolete->token};
    check(!controller.advance(app, std::move(done)).plateResultAccepted &&
              app.plate.result == shown,
          "after sweep: an obsolete completion publishes nothing");
  }
  auto cycle = controller.beginCycleRun(app, /*stay=*/true, []() {});
  check(cycle.has_value(), "after sweep: a cycle run is admitted");
  if (cycle.has_value()) {
    auto r = okCycleAt(900);
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{r, {}, cycle->token};
    controller.advance(app, std::move(done));
    check(app.cycleResult == r, "after sweep: the cycle run publishes");
  }
  controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
  cryostudio::WindowAsyncEffects staged = controller.advance(app, {});
  check(staged.plateSubmission.has_value() && hasNotice(staged, WindowAsyncNotice::PlateDemoStarted),
        "after sweep: the staged DemoPlate run fires");
  if (staged.plateSubmission.has_value()) {
    auto r = okPlateAt(345);
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{r, staged.plateSubmission->token};
    check(controller.advance(app, std::move(done)).plateResultAccepted && app.plate.result == r,
          "after sweep: the staged run publishes");
  }
}

/// Cancel at the start, in the middle and at the last point: completed points stay, the claim
/// and the ledger entry go at once, and the late completion is discarded.
void sweepCancel() {
  struct Case {
    int points;
    std::size_t cancelAt;
    const char* name;
  };
  for (const Case c : {Case{3, 0, "start"}, Case{4, 2, "middle"}, Case{3, 2, "last point"}}) {
    const std::string at = std::string("cancel at the ") + c.name + ": ";
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    publishUserPlate(app, controller);
    const PublishedState before = PublishedState::of(app);
    cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(c.points));
    std::optional<cryostudio::WindowPlateSubmission> submission = begun.effects.plateSubmission;
    for (std::size_t k = 0; k < c.cancelAt && submission.has_value(); ++k) {
      WindowAsyncEvents done;
      done.plate = WindowPlateCompletion{okPlateAt(300 + 1.0 * k), submission->token};
      submission = controller.advance(app, std::move(done)).plateSubmission;
    }
    check(submission.has_value(), at + "a point is running");
    if (!submission.has_value()) continue;
    const std::optional<EngineJobToken> cancelled = controller.cancelSweep(app);
    check(cancelled == std::optional<EngineJobToken>(submission->token),
          at + "cancel returns the plate token for requestPlateCancel");
    check(!app.engineCoordinator.active.has_value(), at + "the claim is released at once");
    check(noSweepEntries(controller), at + "no sweep ledger entry is left");
    check(controller.sweep()->state() == cryostudio::SweepState::Cancelled,
          at + "the sweep reads Cancelled");
    check(controller.sweep()->settledCount() == c.cancelAt, at + "completed points stay");
    check(!controller.cancelSweep(app).has_value(), at + "a second cancel does nothing");

    // A user run right after the cancel, then the cancelled point's late completion.
    auto user = controller.beginPlateRun(app);
    check(user.has_value(), at + "a user run is admitted after the cancel");
    WindowAsyncEvents late;
    late.plate = WindowPlateCompletion{okPlateAt(999), submission->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(late));
    check(!effects.plateResultAccepted && effects.notices.empty() &&
              effects.sweepPointsSettled.empty(),
          at + "the late completion is discarded");
    check(app.plate.result == before.plateResult, at + "the late completion publishes nothing");
    check(user.has_value() && app.engineCoordinator.active == std::optional<EngineJobToken>(user->token),
          at + "the user run still owns the coordinator");
    check(controller.sweep()->settledCount() == c.cancelAt, at + "the late result is not kept");
    if (user.has_value()) {
      WindowAsyncEvents done;
      auto r = okPlateAt(333);
      done.plate = WindowPlateCompletion{r, user->token};
      check(controller.advance(app, std::move(done)).plateResultAccepted && app.plate.result == r,
            at + "the user run publishes normally");
    }
  }
}

/// A refused admission at the start and in the middle stops with "Engine busy; k of N points
/// kept" and leaves no claim and no sweep ledger entry.
void sweepRefusedAdmission() {
  {
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    auto user = controller.beginPlateRun(app);
    check(user.has_value(), "refused: a user run holds the coordinator");
    cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(3));
    check(begun.refusal == "Engine busy; 0 of 3 points kept",
          "refused at start: 'Engine busy; 0 of 3 points kept' (" + begun.refusal + ")");
    check(!begun.effects.plateSubmission.has_value(), "refused at start: nothing is submitted");
    check(user.has_value() &&
              app.engineCoordinator.active == std::optional<EngineJobToken>(user->token),
          "refused at start: the user run keeps the coordinator");
    check(noSweepEntries(controller), "refused at start: no sweep ledger entry");
    check(app.plate.running, "refused at start: the user run is still running");
  }
  {
    // The next token is already pending in the ledger, so admitWithFingerprint refuses it.
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(3));
    check(begun.refusal.empty() && begun.effects.plateSubmission.has_value(),
          "refused mid-sweep: the sweep starts");
    if (!begun.effects.plateSubmission.has_value()) return;
    const EngineJobToken next{EngineJobKind::Plate, app.engineCoordinator.nextGeneration};
    check(controller.admitWithFingerprint(next, cryostudio::RunLedgerKind::Plate,
                                          "fnv1a64:00000000000000cc"),
          "refused mid-sweep: the next token is taken");
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(310), begun.effects.plateSubmission->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(!effects.plateSubmission.has_value(), "refused mid-sweep: nothing is submitted");
    check(controller.sweep()->state() == cryostudio::SweepState::Stopped &&
              controller.sweep()->stopReason() == "Engine busy; 1 of 3 points kept",
          "refused mid-sweep: 'Engine busy; 1 of 3 points kept'");
    check(!app.engineCoordinator.active.has_value(), "refused mid-sweep: the claim is released");
    check(noSweepEntries(controller), "refused mid-sweep: no sweep ledger entry");
    const auto held = controller.runLedgerEntry(next);
    check(held.has_value() && held->fingerprint == "fnv1a64:00000000000000cc",
          "refused mid-sweep: only the test's own entry is left");
    check(controller.releaseLedgerEntry(next), "refused mid-sweep: release the test's entry");
    check(app.engineCoordinator.nextGeneration > next.generation,
          "refused mid-sweep: the refused token is burned, never reused");
  }
  {
    // The engine fails between points.
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(3));
    if (!begun.effects.plateSubmission.has_value()) return;
    app.engineFailed("worker lost");
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(310), begun.effects.plateSubmission->token};
    controller.advance(app, std::move(done));
    check(controller.sweep()->stopReason() == "Engine busy; 1 of 3 points kept" &&
              !app.engineCoordinator.active.has_value() && noSweepEntries(controller),
          "engine failure mid-sweep: stopped, nothing claimed, no entry left");
  }
  {
    AppState app;
    ready(app);
    sampleMesh(app);
    WindowAsyncController controller;
    cryostudio::WindowSweepBegin first = controller.beginSweep(app, heatLoadPlan(3));
    cryostudio::WindowSweepBegin second = controller.beginSweep(app, heatLoadPlan(3));
    check(first.refusal.empty() && second.refusal == "A sweep is already running." &&
              !second.effects.plateSubmission.has_value(),
          "a second sweep is refused while one runs");
    cryostudio::SweepPlan bad = heatLoadPlan(1);
    (void)controller.cancelSweep(app);
    cryostudio::WindowSweepBegin invalid = controller.beginSweep(app, bad);
    check(!invalid.refusal.empty() && !app.engineCoordinator.active.has_value(),
          "an invalid plan is refused without a claim");
  }
}

void sweepCycleRouting() {
  AppState app;
  ready(app);
  loadDemoGraph(app);
  app.setView(AppView::Builder);
  WindowAsyncController controller;
  auto user = controller.beginCycleRun(app, /*stay=*/true, []() {});
  if (user.has_value()) {
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{okCycleAt(1000), {}, user->token};
    controller.advance(app, std::move(done));
  }
  check(app.cycleResult != nullptr, "cycle sweep: a user cycle result is published");
  const PublishedState before = PublishedState::of(app);

  cryostudio::SweepPlan plan;
  plan.field = cryostudio::SweepField::CondenserInletT;
  plan.from = 288.15;
  plan.to = 308.15;
  plan.points = 3;
  plan.nodeId = condenserId(app);
  int flushes = 0;
  cryostudio::WindowSweepBegin begun =
      controller.beginSweep(app, plan, [&flushes]() { ++flushes; });
  check(begun.refusal.empty() && begun.effects.cycleSubmission.has_value(),
        "cycle sweep: the first point is a cycle submission");
  check(flushes == 1, "cycle sweep: Workshop writes are flushed once");
  std::optional<cryostudio::WindowCycleSubmission> submission = begun.effects.cycleSubmission;
  for (std::size_t k = 0; k < 3 && submission.has_value(); ++k) {
    const EngineJobToken token = submission->token;
    const auto entry = controller.runLedgerEntry(token);
    check(entry.has_value() && entry->sweep && entry->kind == cryostudio::RunLedgerKind::Cycle &&
              entry->fingerprint ==
                  cryostudio::submissionFingerprint(cryo::app::CycleRunRequest{submission->spec, {}}),
          "cycle sweep: the entry hashes the point's SystemSpec (the token is not hashed)");
    const auto patched = cryostudio::patchCycleSpec(cryostudio::cycleSweepBase(app), plan.field,
                                                    plan.nodeId, 288.15 + 10.0 * k);
    check(patched.has_value() && nlohmann::json(*patched).dump() ==
                                     nlohmann::json(submission->spec).dump(),
          "cycle sweep: the submitted spec is the patched graph with ambient");
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{okCycleAt(900 + 10.0 * k), {}, token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(PublishedState::of(app) == before,
          "cycle sweep: cycleResult, revisions, compileErrors and the view unchanged");
    check(!hasNotice(effects, WindowAsyncNotice::CycleCompletionPolicyMissing),
          "cycle sweep: no navigation policy is consulted");
    check(!controller.runLedgerEntry(token).has_value(), "cycle sweep: the entry is released");
    check(app.engineCoordinator.active.has_value() == (k + 1 < 3),
          "cycle sweep: claimed until the last point");
    submission = effects.cycleSubmission;
  }
  check(controller.sweep()->state() == cryostudio::SweepState::Finished &&
            controller.sweep()->settledCount() == 3,
        "cycle sweep: three points kept");
  {
    const auto& record = controller.sweep()->points()[1].record;
    check(record.has_value() && record->kind == cryo::app::RunKind::Cycle &&
              !record->metrics.empty() && record->metrics.front().key == "netCapacity" &&
              record->metrics.front().value == 910,
          "cycle sweep: each point keeps its own key results");
  }

  // Token missing during a cycle point: released without failRunCycle.
  begun = controller.beginSweep(app, plan, []() {});
  check(begun.effects.cycleSubmission.has_value(), "cycle sweep: a second sweep starts");
  {
    WindowAsyncEvents lost;
    lost.cycleCompletionTokenMissing = true;
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(lost));
    check(hasNotice(effects, WindowAsyncNotice::CycleCompletionTokenMissing),
          "cycle sweep: the token-missing notice is raised");
    check(PublishedState::of(app) == before, "cycle sweep: no failRunCycle on a lost point");
    check(!app.engineCoordinator.active.has_value() && noSweepEntries(controller) &&
              controller.sweep()->state() == cryostudio::SweepState::Stopped,
          "cycle sweep: the lost point is released and the sweep stops");
  }

  // Cancel: no requestPlateCancel token, the claim goes at once, the late completion is dropped.
  begun = controller.beginSweep(app, plan, []() {});
  check(begun.effects.cycleSubmission.has_value(), "cycle sweep: a third sweep starts");
  if (begun.effects.cycleSubmission.has_value()) {
    check(!controller.cancelSweep(app).has_value(), "cycle cancel returns no plate token");
    check(!app.engineCoordinator.active.has_value() && noSweepEntries(controller),
          "cycle cancel: claim and entry released");
    WindowAsyncEvents late;
    late.cycle = WindowCycleCompletion{okCycleAt(1), {}, begun.effects.cycleSubmission->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(late));
    check(PublishedState::of(app) == before && effects.notices.empty(),
          "cycle cancel: the late completion is discarded");
  }
}

// ---- E18 2E.3 recording (spec 2E acceptance test 6, recording cases) -------------------------

/// Every record of `effects` with the ledger fingerprint `fp` (taken at admission).
bool allRecordsHaveFp(const cryostudio::WindowAsyncEffects& effects, const std::string& fp) {
  for (const cryo::app::RunRecord& r : effects.recordedRuns) {
    if (r.inputFp != fp || fp.empty()) return false;
  }
  return true;
}

void recordingCases() {
  AppState app;
  ready(app);
  sampleMesh(app);
  loadDemoGraph(app);
  WindowAsyncController controller;
  publishUserPlate(app, controller);
  const PublishedState before = PublishedState::of(app);

  // Three sweep points with completions: one record each, inputFp = the point's ledger entry.
  cryostudio::WindowSweepBegin begun = controller.beginSweep(app, heatLoadPlan(3));
  check(begun.refusal.empty() && begun.effects.plateSubmission.has_value(),
        "record: the sweep starts");
  check(begun.effects.recordedRuns.empty(), "record: starting a sweep records nothing");
  std::optional<cryostudio::WindowPlateSubmission> submission = begun.effects.plateSubmission;
  std::vector<std::shared_ptr<cryo::PlateSimResult>> sweepResults;
  for (std::size_t k = 0; k < 3 && submission.has_value(); ++k) {
    const EngineJobToken token = submission->token;
    const auto entry = controller.runLedgerEntry(token);
    check(entry.has_value() && entry->sweep, "record: the point has a sweep ledger entry");
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    sweepResults.push_back(okPlateAt(300 + 10.0 * k));
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{sweepResults.back(), token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(effects.recordedRuns.size() == 1, "record: a sweep point emits exactly one record");
    check(allRecordsHaveFp(effects, fp), "record: a sweep point's inputFp is its ledger entry's");
    if (effects.recordedRuns.size() == 1) {
      const cryo::app::RunRecord& r = effects.recordedRuns.front();
      check(r.ok && r.kind == cryo::app::RunKind::Plate, "record: the point's record is an ok plate row");
      check(r.sweepId == std::optional<std::string>("sweep-1") &&
                r.sweepField == std::optional<std::string>("heatLoad") &&
                r.sweepValue == std::optional<double>(200.0 + 200.0 * k),
            "record: the point's record names its sweep, field and value");
      check(!r.metrics.empty() && r.metrics.front().key == "Tmax" &&
                r.metrics.front().value == 300 + 10.0 * k,
            "record: the point's record carries its Tmax");
      check(r.id.empty() && r.createdUtc.empty(), "record: id and time are the shell's to fill");
    }
    check(PublishedState::of(app) == before, "record: the sweep changes no published state");
    if (k + 1 < 3) {
      check(app.engineCoordinator.active.has_value(),
            "record: the coordinator is claimed after every advance() until the last point");
    }
    submission = effects.plateSubmission;
  }
  check(controller.sweep().has_value() &&
            controller.sweep()->state() == cryostudio::SweepState::Finished,
        "record: the sweep finished");
  for (const auto& r : sweepResults) {
    check(!controller.publishedFingerprint(r).has_value(), "record: no sweep entry is bound");
  }

  // A token-missing event during a point: the lost point is an error row with its fingerprint.
  begun = controller.beginSweep(app, heatLoadPlan(2));
  check(begun.effects.plateSubmission.has_value(), "record: a second sweep starts");
  if (begun.effects.plateSubmission.has_value()) {
    const EngineJobToken token = begun.effects.plateSubmission->token;
    const auto entry = controller.runLedgerEntry(token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents missing;
    missing.plateCompletionTokenMissing = true;
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(missing));
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp),
          "record: the lost point emits one error record with its ledger fingerprint");
    check(effects.recordedRuns.size() == 1 && !effects.recordedRuns.front().ok &&
              effects.recordedRuns.front().error.has_value() &&
              effects.recordedRuns.front().sweepId == std::optional<std::string>("sweep-2"),
          "record: the lost point's row is an error row of the second sweep");
    check(PublishedState::of(app) == before, "record: the lost point publishes nothing");
    check(!controller.runLedgerEntry(token).has_value(), "record: the lost point's entry is released");
  }

  // A normal plate run: one record from its ledger entry.
  auto normal = controller.beginPlateRun(app);
  check(normal.has_value(), "record: a normal plate run is admitted");
  if (normal.has_value()) {
    const auto entry = controller.runLedgerEntry(normal->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(345), normal->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(effects.plateResultAccepted, "record: the normal run is accepted");
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp),
          "record: the normal run emits exactly one record with its ledger fingerprint");
    check(effects.recordedRuns.size() == 1 && effects.recordedRuns.front().ok &&
              !effects.recordedRuns.front().sweepId.has_value() &&
              effects.recordedRuns.front().engineStamp == cryostudio::engineStamp(*app.plate.result),
          "record: the normal row is ok, not a sweep row, and stamped with engineStamp(result)");
  }

  // A current failRunPlate (no result): the published failure is one error record.
  auto failing = controller.beginPlateRun(app);
  check(failing.has_value(), "record: a failing plate run is admitted");
  if (failing.has_value()) {
    const auto entry = controller.runLedgerEntry(failing->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{nullptr, failing->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(app.plate.result && !app.plate.result->ok, "record: the failure is published");
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp) &&
              !effects.recordedRuns.front().ok,
          "record: the current failure emits exactly one error record");
  }

  // A token-missing plate event on a user run is a current failure too.
  auto lost = controller.beginPlateRun(app);
  if (lost.has_value()) {
    const auto entry = controller.runLedgerEntry(lost->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents missing;
    missing.plateCompletionTokenMissing = true;
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(missing));
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp),
          "record: a token-missing user plate run emits one error record");
  }

  // An obsolete completion (the input changed mid-solve): no record.
  auto obsolete = controller.beginPlateRun(app);
  check(obsolete.has_value(), "record: an obsolete run is admitted");
  if (obsolete.has_value()) {
    app.markPlateInputChanged();
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(350), obsolete->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(!effects.plateResultAccepted && effects.recordedRuns.empty(),
          "record: the obsolete completion emits none");
  }

  // An obsolete failure: failRunPlate after a mid-solve edit publishes nothing, so no record.
  auto obsoleteFail = controller.beginPlateRun(app);
  if (obsoleteFail.has_value()) {
    app.markPlateInputChanged();
    const auto shown = app.plate.result;
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{nullptr, obsoleteFail->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(app.plate.result == shown && shown != nullptr,
          "record: an obsolete failure leaves the shown result in place");
    check(effects.recordedRuns.empty(), "record: an obsolete failure emits none");
  }

  // A cancelled run: no record, for its late result or a late failure.
  auto cancelled = controller.beginPlateRun(app);
  if (cancelled.has_value()) {
    check(app.cancelRunPlate(cancelled->token), "record: the run is cancelled");
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(351), cancelled->token};
    check(controller.advance(app, std::move(done)).recordedRuns.empty(),
          "record: a cancelled run's late completion emits none");
  }

  // A cycle run, and a cycle failure: one record each, from the ledger entry.
  auto cycle = controller.beginCycleRun(app, /*stay=*/true, []() {});
  check(cycle.has_value(), "record: a cycle run is admitted");
  if (cycle.has_value()) {
    const auto entry = controller.runLedgerEntry(cycle->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{okCycleAt(1200), {}, cycle->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp),
          "record: the cycle run emits exactly one record with its ledger fingerprint");
    check(effects.recordedRuns.size() == 1 &&
              effects.recordedRuns.front().kind == cryo::app::RunKind::Cycle &&
              !effects.recordedRuns.front().metrics.empty() &&
              effects.recordedRuns.front().metrics.front().value == 1200,
          "record: the cycle record carries netCapacity");
  }
  auto cycleFail = controller.beginCycleRun(app, /*stay=*/true, []() {});
  if (cycleFail.has_value()) {
    const auto entry = controller.runLedgerEntry(cycleFail->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{nullptr, {}, cycleFail->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp) &&
              !effects.recordedRuns.front().ok,
          "record: a published cycle failure emits one error record");
  }
  // An obsolete cycle completion: no record.
  auto cycleObsolete = controller.beginCycleRun(app, /*stay=*/true, []() {});
  if (cycleObsolete.has_value()) {
    ++app.cycleInputRevision;  // a graph edit mid-solve
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{okCycleAt(1300), {}, cycleObsolete->token};
    check(controller.advance(app, std::move(done)).recordedRuns.empty(),
          "record: an obsolete cycle completion emits none");
  }

  // An obsolete cycle failure: no record.
  auto cycleObsoleteFail = controller.beginCycleRun(app, /*stay=*/true, []() {});
  if (cycleObsoleteFail.has_value()) {
    ++app.cycleInputRevision;
    WindowAsyncEvents done;
    done.cycle = WindowCycleCompletion{nullptr, {}, cycleObsoleteFail->token};
    check(controller.advance(app, std::move(done)).recordedRuns.empty() && app.cycleResult,
          "record: an obsolete cycle failure emits none");
  }

  // A staged DemoPlate run: one record, and its result has a published fingerprint.
  controller.stageStartupRun(cryostudio::WindowStartupRun::DemoPlate);
  cryostudio::WindowAsyncEffects stagedFx = controller.advance(app, {});
  check(stagedFx.plateSubmission.has_value() && stagedFx.recordedRuns.empty(),
        "record: the staged run is admitted and records nothing yet");
  if (stagedFx.plateSubmission.has_value()) {
    const auto entry = controller.runLedgerEntry(stagedFx.plateSubmission->token);
    const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
    WindowAsyncEvents done;
    done.plate = WindowPlateCompletion{okPlateAt(333), stagedFx.plateSubmission->token};
    cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
    check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp),
          "record: the staged run emits exactly one record with its ledger fingerprint");
    check(controller.publishedFingerprint(app.plate.result) == std::optional<std::string>(fp),
          "record: the staged result has a published fingerprint equal to its record's");
  }

  // After all of it: no sweep token is left in the ledger.
  check(noSweepEntries(controller), "record: runLedgerEntry finds no sweep token after the sweeps");
}

void recordingCycleSweepPoint() {
  AppState app;
  ready(app);
  loadDemoGraph(app);
  WindowAsyncController controller;
  cryostudio::SweepPlan plan;
  plan.field = cryostudio::SweepField::CondenserInletT;
  plan.from = 288.15;
  plan.to = 308.15;
  plan.points = 2;
  plan.nodeId = condenserId(app);
  cryostudio::WindowSweepBegin begun = controller.beginSweep(app, plan, []() {});
  check(begun.effects.cycleSubmission.has_value(), "record: a cycle sweep starts");
  if (!begun.effects.cycleSubmission.has_value()) return;
  const EngineJobToken token = begun.effects.cycleSubmission->token;
  const auto entry = controller.runLedgerEntry(token);
  const std::string fp = entry.has_value() ? entry->fingerprint : std::string();
  WindowAsyncEvents done;
  done.cycle = WindowCycleCompletion{okCycleAt(900), {}, token};
  cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
  check(effects.recordedRuns.size() == 1 && allRecordsHaveFp(effects, fp) &&
            effects.recordedRuns.front().kind == cryo::app::RunKind::Cycle &&
            effects.recordedRuns.front().sweepField ==
                std::optional<std::string>("condenserInletT"),
        "record: a cycle sweep point emits one cycle record with its ledger fingerprint");
  check(!app.cycleResult, "record: the cycle point publishes nothing");
}

/// Spec 2E "Out of scope": loop-of-plates, solve-for and coupled runs are not recorded.
void recordingExcludedRuns() {
  // A solve-for plate run: accepted and published, but no record, for a result or a failure.
  {
    AppState app;
    ready(app);
    sampleMesh(app);
    app.plate.tcoolantMode = cryo::app::TcoolantMode::Manual;  // plate-only search on a graphless fixture
    app.plate.solveFor.enabled = true;
    app.plate.solveFor.label = "die";
    app.markPlateInputChanged();
    WindowAsyncController controller;
    auto run = controller.beginPlateRun(app);
    check(run.has_value() && run->input.solveFor.has_value(),
          "record-excl: a solve-for plate run is admitted");
    if (run.has_value()) {
      WindowAsyncEvents done;
      done.plate = WindowPlateCompletion{okPlateAt(340), run->token};
      cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
      check(effects.plateResultAccepted, "record-excl: the solve-for result is accepted");
      check(effects.recordedRuns.empty(), "record-excl: a solve-for run emits no record");
    }
    auto failing = controller.beginPlateRun(app);
    if (failing.has_value()) {
      WindowAsyncEvents done;
      done.plate = WindowPlateCompletion{nullptr, failing->token};
      cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
      check(app.plate.result && !app.plate.result->ok,
            "record-excl: the solve-for failure is published");
      check(effects.recordedRuns.empty(), "record-excl: a solve-for failure emits no record");
    }
    // The same document without solve-for records again.
    app.plate.solveFor.enabled = false;
    app.markPlateInputChanged();
    auto plain = controller.beginPlateRun(app);
    if (plain.has_value()) {
      WindowAsyncEvents done;
      done.plate = WindowPlateCompletion{okPlateAt(341), plain->token};
      check(controller.advance(app, std::move(done)).recordedRuns.size() == 1,
            "record-excl: a plain run after a solve-for run is recorded");
    }
  }
  // A coupled run (From-cycle flooded pool with a compiling graph): no record.
  {
    AppState app;
    ready(app);
    sampleMesh(app);
    loadDemoGraph(app);
    app.plate.wettedMode = cryo::WettedMode::FloodedPool;
    app.plate.channels.source = cryo::app::ChannelsSource::FromCycle;
    auto solved = std::make_shared<cryo::SystemResult>();
    solved->ok = true;
    cryo::LoopResult loop;
    loop.loopId = "loop";
    loop.refrigerant = "R134a";
    loop.Te = 263.15;
    loop.Pe = 2.0e5;
    loop.massFlow = 0.012;
    solved->loops.push_back(loop);
    app.cycleResult = solved;
    app.markPlateInputChanged();
    WindowAsyncController controller;
    auto run = controller.beginPlateRun(app);
    check(run.has_value() && run->coupledCycleSpec.has_value(),
          "record-excl: a From-cycle flooded pool run is admitted as coupled");
    if (run.has_value()) {
      WindowAsyncEvents done;
      done.plate = WindowPlateCompletion{okPlateAt(342), run->token};
      cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(done));
      check(effects.plateResultAccepted, "record-excl: the coupled result is accepted");
      check(effects.recordedRuns.empty(), "record-excl: a coupled run emits no record");
    }
  }
  // A loop-of-plates run: no record for its completion, or for a plate token-missing event on it.
  const auto loopApp = [](AppState& app) {
    ready(app);
    sampleMesh(app);
    cryo::app::PlateLoopUI ui;
    ui.enabled = true;
    ui.branches = 1;
    ui.stationsPerBranch = 1;
    ui.source = cryo::app::LoopInletSource::Manual;
    ui.fluidManual = "R134a";
    ui.phaseManual = cryo::LoopPhase::TwoPhase;
    ui.mdotManual = 0.02;
    ui.pressureManual = 3e5;
    ui.qualityManual = 0.2;
    ui.temperatureManual = 300.0;
    app.plate.loop = ui;
  };
  {
    AppState app;
    loopApp(app);
    WindowAsyncController controller;
    auto sub = controller.beginPlateLoopRun(app);
    check(sub.has_value(), "record-excl: a loop run is admitted");
    if (sub.has_value()) {
      auto result = std::make_shared<cryo::PlateLoopResult>();
      result->ok = true;
      cryo::PlateLoopBranchResult branch;
      branch.id = "b1";
      cryo::PlateLoopStationResult station;
      station.id = "b1s1";
      station.plate.ok = true;
      station.plate.Tmax = 305.0;
      branch.stations.push_back(station);
      result->branches.push_back(branch);
      WindowAsyncEvents events;
      events.plateLoop = WindowPlateLoopCompletion{result, sub->token};
      cryostudio::WindowAsyncEffects effects = controller.advance(app, std::move(events));
      check(effects.plateLoopResultAccepted, "record-excl: the loop result is accepted");
      check(effects.recordedRuns.empty(), "record-excl: a loop run emits no record");
    }
  }
  {
    AppState app;
    loopApp(app);
    WindowAsyncController controller;
    auto sub = controller.beginPlateLoopRun(app);
    if (sub.has_value()) {
      WindowAsyncEvents events;
      events.plateCompletionTokenMissing = true;
      check(controller.advance(app, std::move(events)).recordedRuns.empty(),
            "record-excl: a plate token-missing event on a loop token emits no record");
    }
  }
}

}  // namespace

int main() {
  bootAndStartupCycle();
  startupFailuresAreOneShot();
  plateStartupRunContract();
  cycleNavigationBelongsToInvocation();
  missingNavigationPolicyFailsSafe();
  plateProgressAndRevisionAcceptance();
  missingTransportPayloadsFailOwnedRuns();
  tokenlessCompletionsFailLoudAndReleaseOwnership();
  plateLoopRunContract();
  ledgerStartupAndUserPlateRuns();
  ledgerFailedRunsAndSupersede();
  ledgerSweepPoints();
  ledgerSweepTokenCollision();
  ledgerCycleAndLoopOwners();
  ledgerKeepsSixPublishedOwners();
  noticeContract();
  sweepPlateRouting();
  sweepCancel();
  sweepRefusedAdmission();
  sweepCycleRouting();
  recordingCases();
  recordingCycleSweepPoint();
  recordingExcludedRuns();
  return failures == 0 ? 0 : 1;
}
