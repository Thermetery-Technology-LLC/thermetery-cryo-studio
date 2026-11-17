// ============================================================================================
// window_async_controller_test.cpp — window/worker orchestration without a live worker or GPU.
// ============================================================================================
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/demos.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "submission_fingerprint.hpp"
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
  return failures == 0 ? 0 : 1;
}
