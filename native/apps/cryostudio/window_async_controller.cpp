// ============================================================================================
// window_async_controller.cpp — testable native window/worker transition controller.
// ============================================================================================
#include "window_async_controller.hpp"

#include <algorithm>
#include <utility>

#include "export_stamp.hpp"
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
  // E18 2E.3: solve-for and coupled runs are not recorded (spec 2E "Out of scope"). A token whose
  // ledger entry is gone (settled or superseded) can no longer be recorded, so it is pruned here.
  std::erase_if(unrecordedPlateTokens_, [&](const cryo::app::EngineJobToken& t) {
    return !runLedgerEntry(t).has_value();
  });
  if (run->input.solveFor.has_value() || run->coupledCycleSpec.has_value()) {
    unrecordedPlateTokens_.push_back(run->token);
  }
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
      if (sweepOwnsToken(*active)) {
        // E18 2E.5: a sweep point is released without failRunPlate.
        loseSweepPoint(app, *active, "plate solve completion missing ownership token", effects);
      } else {
        failPlateRecorded(app, *active, "plate solve completion missing ownership token",
                          effects);
        settle(*active, nullptr);
      }
    }
  }

  // E13/P2: the loop mailbox drains BESIDE the plate one, under the same token policy — both
  // claim EngineJobKind::Plate, so at most one of them can be live in any frame.
  if (events.plateLoopCompletionTokenMissing) {
    effects.notices.push_back(WindowAsyncNotice::PlateLoopCompletionTokenMissing);
    const std::optional<cryo::app::EngineJobToken> active = app.engineCoordinator.active;
    if (active.has_value() && active->kind == cryo::app::EngineJobKind::Plate) {
      if (sweepOwnsToken(*active)) {
        loseSweepPoint(app, *active, "loop solve completion missing ownership token", effects);
      } else {
        app.failRunPlateLoop(*active, "loop solve completion missing ownership token");
        settle(*active, nullptr);
      }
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
    if (sweepOwnsToken(done.token)) {
      // E18 2E.5: routed before any AppState call; admits the next point.
      settleSweepPlate(app, done, effects);
    } else if (takeRetiredSweepToken(done.token)) {
      // The late completion of a cancelled sweep point: discarded.
    } else if (done.result) {
      effects.plateResultAccepted =
          app.finishRunPlate(done.token, std::move(done.result));
      // E18 2E.3: plate acceptance is finishRunPlate's bool.
      if (effects.plateResultAccepted && app.plate.result) {
        recordPlate(done.token, *app.plate.result, effects, done.backend);
      }
      settle(done.token, effects.plateResultAccepted ? std::shared_ptr<const void>(app.plate.result)
                                                     : nullptr);
    } else {
      failPlateRecorded(app, done.token, "plate solve produced no result", effects);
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
      if (sweepOwnsToken(*active)) {
        // E18 2E.5: a sweep point is released without failRunCycle.
        loseSweepPoint(app, *active, "cycle solve completion missing ownership token", effects);
      } else {
        (void)cycleCompletion_.consume(*active);
        failCycleRecorded(app, *active, "cycle solve completion missing ownership token",
                          effects);
        settle(*active, nullptr);
      }
    }
  }

  if (events.cycle.has_value()) {
    WindowCycleCompletion& done = *events.cycle;
    if (sweepOwnsToken(done.token)) {
      // E18 2E.5: routed before the navigation policy and finishRunCycle.
      settleSweepCycle(app, done, effects);
    } else if (takeRetiredSweepToken(done.token)) {
      // The late completion of a cancelled sweep point: discarded.
    } else if (done.result) {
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
      if (published) recordCycle(done.token, *app.cycleResult, effects);  // E18 2E.3
      settle(done.token, published ? std::shared_ptr<const void>(app.cycleResult) : nullptr);
    } else {
      (void)cycleCompletion_.consume(done.token);
      failCycleRecorded(app, done.token, "cycle solve produced no result", effects);
      settle(done.token, nullptr);
    }
  }

  // E18 2E.3: the settled sweep points' records (their ledger entries are already released; each
  // point kept its admission fingerprint).
  recordSettledSweepPoints(effects);

  for (auto& [token, owner] : settled) {
    std::erase(unrecordedPlateTokens_, token);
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

// --------------------------------------------------------------------------------------------
// E18 2E.5 one-input sweep
// --------------------------------------------------------------------------------------------

WindowSweepBegin WindowAsyncController::beginSweep(cryo::app::AppState& app,
                                                   const SweepPlan& plan,
                                                   std::function<void()> beforeCompile) {
  WindowSweepBegin out;
  if (sweep_.has_value() && sweep_->active()) {
    out.refusal = "A sweep is already running.";
    return out;
  }
  // Workshop writes are flushed once, before the cycle snapshot (beginCycleRun's pairing).
  if (sweepFieldTarget(plan.field) == SweepTarget::Cycle && beforeCompile) beforeCompile();
  std::string refusal;
  std::optional<SweepRunner> runner = SweepRunner::create(app, plan, refusal);
  if (!runner.has_value()) {
    out.refusal = std::move(refusal);
    return out;
  }
  sweep_ = std::move(runner);
  sweepId_ = "sweep-" + std::to_string(++sweepsStarted_);
  admitNextSweepPoint(app, out.effects);
  recordSettledSweepPoints(out.effects);  // points that settled without a run
  if (sweep_->state() == SweepState::Stopped) out.refusal = sweep_->stopReason();
  return out;
}

std::optional<cryo::app::EngineJobToken> WindowAsyncController::cancelSweep(
    cryo::app::AppState& app) {
  if (!sweep_.has_value() || !sweep_->active()) return std::nullopt;
  const std::optional<cryo::app::EngineJobToken> token = sweep_->runningToken();
  sweep_->cancel();
  if (!token.has_value()) return std::nullopt;
  (void)releaseLedgerEntry(*token);
  app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, *token);
  retireSweepToken(*token);
  if (token->kind == cryo::app::EngineJobKind::Plate) return token;
  return std::nullopt;
}

bool WindowAsyncController::sweepOwnsToken(const cryo::app::EngineJobToken& token) const {
  return sweep_.has_value() && sweep_->active() && sweep_->runningIndex(token).has_value();
}

void WindowAsyncController::admitNextSweepPoint(cryo::app::AppState& app,
                                                WindowAsyncEffects& effects) {
  SweepRunner& sweep = *sweep_;
  const bool cycle = sweep.target() == SweepTarget::Cycle;
  while (const std::optional<std::size_t> next = sweep.nextPending()) {
    const std::size_t k = *next;
    std::optional<cryo::SystemSpec> spec;
    if (cycle) {
      // A patched graph that does not compile is an error row; no claim, go on to the next.
      std::string error;
      spec = sweep.cycleSpecFor(k, &error);
      if (!spec.has_value()) {
        sweep.markFailed(k, "The graph does not compile at this value: " + error);
        effects.sweepPointsSettled.push_back(k);
        continue;
      }
    }
    const std::optional<cryo::app::StartedEngineJob> started = cryo::app::startEngineJob(
        app.engineCoordinator,
        cycle ? cryo::app::EngineJobKind::Cycle : cryo::app::EngineJobKind::Plate);
    if (!started.has_value()) {
      sweep.stop(sweepEngineBusyText(sweep.settledCount(), sweep.points().size()));
      return;
    }
    app.engineCoordinator = started->coordinator;
    const cryo::app::EngineJobToken token = started->token;
    if (cycle) {
      cryo::app::CycleRunRequest request{std::move(*spec), token};
      std::string fingerprint = submissionFingerprint(request);  // the token is not hashed
      if (!admitWithFingerprint(token, RunLedgerKind::Cycle, fingerprint)) {
        app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, token);
        sweep.stop(sweepEngineBusyText(sweep.settledCount(), sweep.points().size()));
        return;
      }
      sweep.markRunning(k, token, std::move(fingerprint));
      // A sweep point needs no saturation domes (the P-h diagram reads the published result).
      effects.cycleSubmission = WindowCycleSubmission{std::move(request.spec), {}, token};
    } else {
      const PlateSweepBase& base = *sweep.plateBase();
      cryo::PlateSimInput input = sweep.plateInputFor(k);
      std::string fingerprint =
          submissionFingerprint(input, std::nullopt, std::nullopt, base.coolantFluid);
      if (!admitWithFingerprint(token, RunLedgerKind::Plate, fingerprint)) {
        app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, token);
        sweep.stop(sweepEngineBusyText(sweep.settledCount(), sweep.points().size()));
        return;
      }
      sweep.markRunning(k, token, std::move(fingerprint));
      effects.plateSubmission = WindowPlateSubmission{std::move(input), token, std::nullopt,
                                                      std::nullopt, base.coolantFluid};
    }
    return;
  }
  sweep.finishIfDone();
}

void WindowAsyncController::settleSweepPlate(cryo::app::AppState& app,
                                             WindowPlateCompletion& done,
                                             WindowAsyncEffects& effects) {
  SweepRunner& sweep = *sweep_;
  const std::size_t k = *sweep.runningIndex(done.token);
  const std::optional<RunLedgerEntry> entry = runLedgerEntry(done.token);
  std::string fingerprint = entry.has_value() ? entry->fingerprint : sweep.points()[k].fingerprint;
  if (done.result) {
    sweep.completePlate(k, std::move(done.result), std::move(fingerprint), std::move(done.backend));
  } else {
    sweep.markFailed(k, "plate solve produced no result");
  }
  (void)releaseLedgerEntry(done.token);
  app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, done.token);
  effects.sweepPointsSettled.push_back(k);
  admitNextSweepPoint(app, effects);
}

void WindowAsyncController::settleSweepCycle(cryo::app::AppState& app,
                                             WindowCycleCompletion& done,
                                             WindowAsyncEffects& effects) {
  SweepRunner& sweep = *sweep_;
  const std::size_t k = *sweep.runningIndex(done.token);
  const std::optional<RunLedgerEntry> entry = runLedgerEntry(done.token);
  std::string fingerprint = entry.has_value() ? entry->fingerprint : sweep.points()[k].fingerprint;
  if (done.result) {
    sweep.completeCycle(k, std::move(done.result), std::move(fingerprint));
  } else {
    sweep.markFailed(k, "cycle solve produced no result");
  }
  (void)releaseLedgerEntry(done.token);
  app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, done.token);
  effects.sweepPointsSettled.push_back(k);
  admitNextSweepPoint(app, effects);
}

void WindowAsyncController::loseSweepPoint(cryo::app::AppState& app,
                                           const cryo::app::EngineJobToken& token,
                                           const std::string& message,
                                           WindowAsyncEffects& effects) {
  SweepRunner& sweep = *sweep_;
  const std::size_t k = *sweep.runningIndex(token);
  sweep.markFailed(k, message);
  (void)releaseLedgerEntry(token);
  app.engineCoordinator = cryo::app::finishEngineJob(app.engineCoordinator, token);
  // A late real completion of the lost point is discarded by the sweep router, as a cancelled
  // point's is, rather than reaching AppState's finish / fail guards.
  retireSweepToken(token);
  effects.sweepPointsSettled.push_back(k);
  // The worker lost track of this point; the sweep stops rather than run on past it.
  sweep.stop("Stopped: " + message + "; " + std::to_string(sweep.settledCount()) + " of " +
             std::to_string(sweep.points().size()) + " points kept");
}

void WindowAsyncController::retireSweepToken(const cryo::app::EngineJobToken& token) {
  retiredSweepTokens_.push_back(token);
  if (retiredSweepTokens_.size() > kRetiredSweepTokenCapacity) {
    retiredSweepTokens_.erase(retiredSweepTokens_.begin());
  }
}

// --------------------------------------------------------------------------------------------
// E18 2E.3 recording (spec 2E "Recording and UI")
// --------------------------------------------------------------------------------------------

void WindowAsyncController::recordPlate(const cryo::app::EngineJobToken& token,
                                        const cryo::PlateSimResult& result,
                                        WindowAsyncEffects& effects, const std::string& backend) const {
  // The record is built from the token's ledger entry. A run with no Plate entry (a loop run, or
  // the collision admitUserRun refuses to record) has no fingerprint to validate a row by.
  const std::optional<RunLedgerEntry> entry = runLedgerEntry(token);
  if (!entry.has_value() || entry->sweep || entry->kind != RunLedgerKind::Plate) return;
  // A solve-for or coupled run: out of scope for the history (spec 2E), so no record.
  if (std::find(unrecordedPlateTokens_.begin(), unrecordedPlateTokens_.end(), token) !=
      unrecordedPlateTokens_.end()) {
    return;
  }
  cryo::app::RunRecordMeta meta;
  meta.inputFp = entry->fingerprint;
  meta.engineStamp = engineStamp(result);
  meta.backend = backend;
  effects.recordedRuns.push_back(cryo::app::recordFromPlate(result, meta));
}

void WindowAsyncController::recordCycle(const cryo::app::EngineJobToken& token,
                                        const cryo::SystemResult& result,
                                        WindowAsyncEffects& effects) const {
  const std::optional<RunLedgerEntry> entry = runLedgerEntry(token);
  if (!entry.has_value() || entry->sweep || entry->kind != RunLedgerKind::Cycle) return;
  cryo::app::RunRecordMeta meta;
  meta.inputFp = entry->fingerprint;
  meta.engineStamp = engineStamp(result);
  effects.recordedRuns.push_back(cryo::app::recordFromCycle(result, meta));
}

void WindowAsyncController::failPlateRecorded(cryo::app::AppState& app,
                                              const cryo::app::EngineJobToken& token,
                                              const std::string& message,
                                              WindowAsyncEffects& effects) {
  const std::shared_ptr<const cryo::PlateSimResult> before = app.plate.result;
  app.failRunPlate(token, message);
  // failRunPlate reports nothing; a changed plate.result is the publication of the failure.
  if (app.plate.result && app.plate.result != before) recordPlate(token, *app.plate.result, effects);
}

void WindowAsyncController::failCycleRecorded(cryo::app::AppState& app,
                                              const cryo::app::EngineJobToken& token,
                                              const std::string& message,
                                              WindowAsyncEffects& effects) {
  const std::shared_ptr<const cryo::SystemResult> before = app.cycleResult;
  app.failRunCycle(token, message);
  if (app.cycleResult && app.cycleResult != before) recordCycle(token, *app.cycleResult, effects);
}

void WindowAsyncController::recordSettledSweepPoints(WindowAsyncEffects& effects) const {
  if (!sweep_.has_value()) return;
  for (std::size_t i = 0; i < effects.sweepPointsSettled.size(); ++i) {
    effects.recordedRuns.push_back(
        sweepPointRecord(*sweep_, effects.sweepPointsSettled[i], {}, sweepId_));
  }
}

bool WindowAsyncController::takeRetiredSweepToken(const cryo::app::EngineJobToken& token) {
  auto it = std::find(retiredSweepTokens_.begin(), retiredSweepTokens_.end(), token);
  if (it == retiredSweepTokens_.end()) return false;
  retiredSweepTokens_.erase(it);
  return true;
}

}  // namespace cryostudio
