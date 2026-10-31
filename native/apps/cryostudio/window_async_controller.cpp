// ============================================================================================
// window_async_controller.cpp — testable native window/worker transition controller.
// ============================================================================================
#include "window_async_controller.hpp"

#include <utility>

namespace cryostudio {

const char* windowAsyncNoticeText(WindowAsyncNotice notice) {
  switch (notice) {
    case WindowAsyncNotice::DemoRunStarted:
      return "demo-run: Run fired";
    case WindowAsyncNotice::DemoRunRejected:
      return "demo-run: graph did not compile — Run not submitted";
    case WindowAsyncNotice::DemoRunBootFailed:
      return "demo-run: engine boot failed — Run not fired";
    case WindowAsyncNotice::PlateDemoStarted:
      return "plate-demo: Run fired";
    case WindowAsyncNotice::PlateDemoRejected:
      return "plate-demo: plate input unavailable — Run not submitted";
    case WindowAsyncNotice::PlateDemoBootFailed:
      return "plate-demo: engine boot failed — Run not fired";
    case WindowAsyncNotice::CycleCompletionPolicyMissing:
      return "window async controller: cycle completion had no invocation navigation policy";
    case WindowAsyncNotice::PlateCompletionTokenMissing:
      return "window async controller: plate completion missing ownership token";
    case WindowAsyncNotice::PlateLoopCompletionTokenMissing:
      return "window async controller: loop completion missing ownership token";
    case WindowAsyncNotice::CycleCompletionTokenMissing:
      return "window async controller: cycle completion missing ownership token";
  }
  return "window async controller: unknown notice";
}

bool windowAsyncNoticeIsError(WindowAsyncNotice notice) {
  switch (notice) {
    case WindowAsyncNotice::DemoRunStarted:
    case WindowAsyncNotice::PlateDemoStarted:
      return false;
    case WindowAsyncNotice::DemoRunRejected:
    case WindowAsyncNotice::DemoRunBootFailed:
    case WindowAsyncNotice::PlateDemoRejected:
    case WindowAsyncNotice::PlateDemoBootFailed:
    case WindowAsyncNotice::CycleCompletionPolicyMissing:
    case WindowAsyncNotice::PlateCompletionTokenMissing:
    case WindowAsyncNotice::PlateLoopCompletionTokenMissing:
    case WindowAsyncNotice::CycleCompletionTokenMissing:
      return true;
  }
  return true;
}

void WindowAsyncController::stageStartupRun(WindowStartupRun run) {
  startupRun_ = run;
}

std::optional<WindowCycleSubmission> WindowAsyncController::beginCycleRun(
    cryo::app::AppState& app, bool stay, std::function<void()> beforeCompile) {
  if (beforeCompile) beforeCompile();
  std::optional<cryo::app::CycleRunRequest> run = app.beginRunCycle();
  if (!run.has_value()) return std::nullopt;

  std::vector<std::string> domesWanted;
  domesWanted.reserve(run->spec.loops.size());
  for (const cryo::LoopSpec& loop : run->spec.loops) {
    domesWanted.push_back(loop.refrigerant);
  }
  cycleCompletion_.started(run->token, stay);
  return WindowCycleSubmission{std::move(run->spec), std::move(domesWanted), run->token};
}

std::optional<WindowPlateSubmission> WindowAsyncController::beginPlateRun(
    cryo::app::AppState& app) {
  std::optional<cryo::app::PlateRunRequest> run = app.beginRunPlate();
  if (!run.has_value()) return std::nullopt;
  // v0.5 (D-V5-2): carry the coupled routing decision through to the shell submit seam.
  return WindowPlateSubmission{std::move(run->input), run->token,
                               std::move(run->coupledCycleSpec), run->commandedChargeKg,
                               std::move(run->coolantFluid)};
}

std::optional<WindowPlateLoopSubmission> WindowAsyncController::beginPlateLoopRun(
    cryo::app::AppState& app) {
  std::optional<cryo::app::PlateLoopRunRequest> run = app.beginRunPlateLoop();
  if (!run.has_value()) return std::nullopt;
  return WindowPlateLoopSubmission{std::move(run->spec), run->token, std::move(run->cycleSpec)};
}

WindowAsyncEffects WindowAsyncController::advance(
    cryo::app::AppState& app, WindowAsyncEvents events,
    std::function<void()> beforeStartupCycleRun) {
  WindowAsyncEffects effects;

  if (events.plateCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::PlateCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Plate) {
      app.failRunPlate(*active, "plate solve completion missing ownership token");
    }
  }

  // E13/P2: the loop mailbox drains BESIDE the plate one, under the same token policy — both
  // claim EngineJobKind::Plate, so at most one of them can be live in any frame.
  if (events.plateLoopCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::PlateLoopCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Plate) {
      app.failRunPlateLoop(*active, "loop solve completion missing ownership token");
    }
  }

  if (events.plateLoop.has_value()) {
    WindowPlateLoopCompletion& doneLoop = *events.plateLoop;
    if (doneLoop.result) {
      effects.plateLoopResultAccepted =
          app.finishRunPlateLoop(doneLoop.token, std::move(doneLoop.result));
    } else {
      app.failRunPlateLoop(doneLoop.token, "loop solve produced no result");
    }
  }

  if (events.plate.has_value()) {
    WindowPlateCompletion& done = *events.plate;
    if (done.result) {
      effects.plateResultAccepted =
          app.finishRunPlate(done.token, std::move(done.result));
    } else {
      app.failRunPlate(done.token, "plate solve produced no result");
    }
  }

  // Completion above may have released the plate claim. Do not publish the worker's final stale
  // progress snapshot after a completion accepted or invalidated that generation.
  if (app.plate.running && events.plateProgress.has_value() &&
      events.plateProgress->token.has_value()) {
    app.setPlateProgress(*events.plateProgress->token, events.plateProgress->pct,
                         events.plateProgress->note, events.plateProgress->phase);
  }

  if (events.boot.has_value()) {
    if (events.boot->ok) {
      app.engineReady(std::move(events.boot->fluids));
    } else {
      app.engineFailed(events.boot->error);
    }
  }

  if (startupRun_ == WindowStartupRun::DemoCycle) {
    const cryo::app::WorkerStatus status = app.workerStatus();
    if (status == cryo::app::WorkerStatus::Ready) {
      startupRun_ = WindowStartupRun::None;
      effects.cycleSubmission =
          beginCycleRun(app, /*stay=*/false, std::move(beforeStartupCycleRun));
      effects.notices.push_back(effects.cycleSubmission.has_value()
                                    ? WindowAsyncNotice::DemoRunStarted
                                    : WindowAsyncNotice::DemoRunRejected);
    } else if (status == cryo::app::WorkerStatus::Error) {
      startupRun_ = WindowStartupRun::None;
      effects.notices.push_back(WindowAsyncNotice::DemoRunBootFailed);
    }
  }

  if (startupRun_ == WindowStartupRun::DemoPlate) {
    const cryo::app::WorkerStatus status = app.workerStatus();
    if (status == cryo::app::WorkerStatus::Ready) {
      startupRun_ = WindowStartupRun::None;
      effects.plateSubmission = beginPlateRun(app);
      effects.notices.push_back(effects.plateSubmission.has_value()
                                    ? WindowAsyncNotice::PlateDemoStarted
                                    : WindowAsyncNotice::PlateDemoRejected);
    } else if (status == cryo::app::WorkerStatus::Error) {
      startupRun_ = WindowStartupRun::None;
      effects.notices.push_back(WindowAsyncNotice::PlateDemoBootFailed);
    }
  }

  if (events.cycleCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::CycleCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Cycle) {
      (void)cycleCompletion_.consume(*active);
      app.failRunCycle(*active, "cycle solve completion missing ownership token");
    }
  }

  if (events.cycle.has_value()) {
    WindowCycleCompletion& done = *events.cycle;
    if (done.result) {
      const std::optional<bool> invocationStay = cycleCompletion_.consume(done.token);
      const bool ownsCompletion =
          cryo::app::ownsEngineJob(app.engineCoordinator, done.token);
      if (ownsCompletion && !invocationStay.has_value()) {
        effects.notices.push_back(WindowAsyncNotice::CycleCompletionPolicyMissing);
      }
      // Missing sidecar state is an internal invariant breach. Fail safe by retaining the current
      // view instead of silently adopting the TopBar's navigate-to-Results policy.
      const bool stay = invocationStay.value_or(true);
      app.finishRunCycle(done.token, std::move(done.result), std::move(done.domes), stay);
    } else {
      (void)cycleCompletion_.consume(done.token);
      app.failRunCycle(done.token, "cycle solve produced no result");
    }
  }

  return effects;
}

}  // namespace cryostudio
