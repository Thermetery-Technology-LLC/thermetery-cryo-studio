// ============================================================================================
// window_async_controller.cpp — testable native window/worker transition controller.
// ============================================================================================
#include "window_async_controller.hpp"

#include <algorithm>
#include <utility>

#include "submission_fingerprint.hpp"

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
  // E17 1C.1: fingerprint at admission, before the request is moved into the submission.
  admitUserRun(run->token, RunLedgerKind::Cycle, submissionFingerprint(*run));
  return WindowCycleSubmission{std::move(run->spec), std::move(domesWanted), run->token};
}

std::optional<WindowPlateSubmission> WindowAsyncController::beginPlateRun(
    cryo::app::AppState& app) {
  std::optional<cryo::app::PlateRunRequest> run = app.beginRunPlate();
  if (!run.has_value()) return std::nullopt;
  admitUserRun(run->token, RunLedgerKind::Plate, submissionFingerprint(*run));
  // v0.5 (D-V5-2): carry the coupled routing decision through to the shell submit seam.
  return WindowPlateSubmission{std::move(run->input), run->token,
                               std::move(run->coupledCycleSpec), run->commandedChargeKg,
                               std::move(run->coolantFluid)};
}

std::optional<WindowPlateLoopSubmission> WindowAsyncController::beginPlateLoopRun(
    cryo::app::AppState& app) {
  std::optional<cryo::app::PlateLoopRunRequest> run = app.beginRunPlateLoop();
  if (!run.has_value()) return std::nullopt;
  admitUserRun(run->token, RunLedgerKind::PlateLoop, submissionFingerprint(*run));
  return WindowPlateLoopSubmission{std::move(run->spec), run->token, std::move(run->cycleSpec)};
}

WindowAsyncEffects WindowAsyncController::advance(
    cryo::app::AppState& app, WindowAsyncEvents events,
    std::function<void()> beforeStartupCycleRun) {
  WindowAsyncEffects effects;
  // E17 1C.1: ledger outcomes of the completions this call consumes, applied at the END of the
  // call (null owner ⇒ drop), so every consumed entry stays readable while effects are built.
  std::vector<std::pair<cryo::app::EngineJobToken, std::shared_ptr<const void>>> settled;
  const auto settle = [this, &settled](const cryo::app::EngineJobToken& token,
                                       std::shared_ptr<const void> owner) {
    settled.emplace_back(token, std::move(owner));
    consuming_.push_back(token);
  };

  if (events.plateCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::PlateCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Plate) {
      app.failRunPlate(*active, "plate solve completion missing ownership token");
      settle(*active, nullptr);
    }
  }

  // E13/P2: the loop mailbox drains BESIDE the plate one, under the same token policy — both
  // claim EngineJobKind::Plate, so at most one of them can be live in any frame.
  if (events.plateLoopCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::PlateLoopCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Plate) {
      app.failRunPlateLoop(*active, "loop solve completion missing ownership token");
      settle(*active, nullptr);
    }
  }

  if (events.plateLoop.has_value()) {
    WindowPlateLoopCompletion& doneLoop = *events.plateLoop;
    if (doneLoop.result) {
      effects.plateLoopResultAccepted =
          app.finishRunPlateLoop(doneLoop.token, std::move(doneLoop.result));
      settle(doneLoop.token, effects.plateLoopResultAccepted
                                 ? std::shared_ptr<const void>(app.plate.loopResult)
                                 : nullptr);
    } else {
      app.failRunPlateLoop(doneLoop.token, "loop solve produced no result");
      settle(doneLoop.token, nullptr);
    }
  }

  if (events.plate.has_value()) {
    WindowPlateCompletion& done = *events.plate;
    if (done.result) {
      effects.plateResultAccepted =
          app.finishRunPlate(done.token, std::move(done.result));
      settle(done.token, effects.plateResultAccepted ? std::shared_ptr<const void>(app.plate.result)
                                                     : nullptr);
    } else {
      app.failRunPlate(done.token, "plate solve produced no result");
      settle(done.token, nullptr);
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
      settle(*active, nullptr);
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
      // finishRunCycle reports no acceptance; a changed cycleResult pointer is the publication.
      const std::shared_ptr<const cryo::SystemResult> before = app.cycleResult;
      app.finishRunCycle(done.token, std::move(done.result), std::move(done.domes), stay);
      const bool published = app.cycleResult && app.cycleResult != before;
      settle(done.token, published ? std::shared_ptr<const void>(app.cycleResult) : nullptr);
    } else {
      (void)cycleCompletion_.consume(done.token);
      app.failRunCycle(done.token, "cycle solve produced no result");
      settle(done.token, nullptr);
    }
  }

  for (auto& [token, owner] : settled) {
    if (owner) {
      bindPending(token, std::move(owner));
    } else {
      dropPending(token);
    }
  }
  consuming_.clear();
  return effects;
}

// --------------------------------------------------------------------------------------------
// E17 1C.1 run ledger
// --------------------------------------------------------------------------------------------

void WindowAsyncController::admitUserRun(const cryo::app::EngineJobToken& token,
                                         RunLedgerKind kind, std::string fingerprint) {
  // A new admission supersedes any older non-sweep pending entry of the same JOB kind (plate and
  // loop share EngineJobKind::Plate). An entry whose completion the current advance() call is
  // consuming stays until that call settles it. The token itself is replaced, never duplicated.
  // A sweep-owned entry is never touched here: 2E must draw sweep tokens that AppState never mints.
  // If one does collide anyway (in any build type), the sweep entry keeps the token and this user
  // run is not recorded, so it binds nothing and its exports stamp "unavailable" rather than the
  // pending_ list holding two entries under one token.
  const bool sweepHoldsToken =
      std::any_of(pending_.begin(), pending_.end(),
                  [&](const RunLedgerEntry& e) { return e.sweep && e.token == token; });
  std::erase_if(pending_, [&](const RunLedgerEntry& e) {
    if (e.token == token) return !e.sweep;
    if (e.sweep || e.token.kind != token.kind) return false;
    return std::find(consuming_.begin(), consuming_.end(), e.token) == consuming_.end();
  });
  if (sweepHoldsToken) return;
  pending_.push_back(RunLedgerEntry{token, kind, std::move(fingerprint), /*sweep=*/false});
}

void WindowAsyncController::bindPending(const cryo::app::EngineJobToken& token,
                                        std::shared_ptr<const void> owner) {
  auto it = std::find_if(pending_.begin(), pending_.end(), [&](const RunLedgerEntry& e) {
    return e.token == token && !e.sweep;
  });
  if (it == pending_.end()) return;
  PublishedLedgerEntry entry{owner, it->kind, std::move(it->fingerprint)};
  pending_.erase(it);
  // One entry per owner: a re-publication of the same owner replaces its entry.
  std::erase_if(published_, [&](const PublishedLedgerEntry& e) {
    return !e.owner.owner_before(owner) && !owner.owner_before(e.owner);
  });
  published_.push_back(std::move(entry));
  while (published_.size() > kPublishedLedgerCapacity) {
    auto expired = std::find_if(published_.begin(), published_.end(),
                                [](const PublishedLedgerEntry& e) { return e.owner.expired(); });
    published_.erase(expired != published_.end() ? expired : published_.begin());
  }
}

void WindowAsyncController::dropPending(const cryo::app::EngineJobToken& token) {
  std::erase_if(pending_,
                [&](const RunLedgerEntry& e) { return e.token == token && !e.sweep; });
}

std::optional<std::string> WindowAsyncController::publishedFingerprint(
    const std::shared_ptr<const void>& owner) const {
  if (!owner) return std::nullopt;
  for (auto it = published_.rbegin(); it != published_.rend(); ++it) {
    if (it->owner.expired()) continue;
    if (!it->owner.owner_before(owner) && !owner.owner_before(it->owner)) return it->fingerprint;
  }
  return std::nullopt;
}

std::optional<RunLedgerEntry> WindowAsyncController::runLedgerEntry(
    const cryo::app::EngineJobToken& token) const {
  for (const RunLedgerEntry& e : pending_) {
    if (e.token == token) return e;
  }
  return std::nullopt;
}

bool WindowAsyncController::admitWithFingerprint(const cryo::app::EngineJobToken& token,
                                                 RunLedgerKind kind, std::string fingerprint) {
  if (runLedgerEntry(token).has_value()) return false;
  pending_.push_back(RunLedgerEntry{token, kind, std::move(fingerprint), /*sweep=*/true});
  return true;
}

bool WindowAsyncController::releaseLedgerEntry(const cryo::app::EngineJobToken& token) {
  return std::erase_if(pending_, [&](const RunLedgerEntry& e) { return e.token == token; }) > 0;
}

}  // namespace cryostudio
