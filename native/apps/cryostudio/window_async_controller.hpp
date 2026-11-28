// ============================================================================================
// window_async_controller.hpp — window-side async engine orchestration without GLFW/ImGui/Vulkan.
//
// The native shell polls SolverThread once per frame, but generation/revision acceptance belongs
// to AppState and navigation intent belongs to the run invocation. This controller joins those
// policies behind value-shaped events/effects so the frame loop remains an adapter and the full
// transition order is directly testable without a window or a worker thread.
// ============================================================================================
#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "sweep_runner.hpp"
#include "window_run_policy.hpp"
#include "window_startup_run.hpp"

namespace cryostudio {

struct WindowBootCompletion {
  bool ok{false};
  std::vector<cryo::FluidInfo> fluids;
  std::string error;
};

struct WindowPlateCompletion {
  std::shared_ptr<const cryo::PlateSimResult> result;
  cryo::app::EngineJobToken token;
  std::string backend{};
};

struct WindowPlateProgress {
  std::optional<double> pct;
  std::string note;
  std::optional<cryo::app::EngineJobToken> token;
  std::optional<cryo::app::PlateBackendJobPhase> phase{};
};

/// E13/P2 (D-E13-17): a finished loop-of-plates run, drained beside the plate completion.
struct WindowPlateLoopCompletion {
  std::shared_ptr<const cryo::PlateLoopResult> result;
  cryo::app::EngineJobToken token;
};

struct WindowCycleCompletion {
  std::shared_ptr<const cryo::SystemResult> result;
  std::map<std::string, cryo::SaturationDome> domes;
  cryo::app::EngineJobToken token;
};

/// One ordered UI-frame poll batch across the independently locked worker mailboxes.
struct WindowAsyncEvents {
  std::optional<WindowPlateCompletion> plate;
  std::optional<WindowPlateProgress> plateProgress;
  std::optional<WindowBootCompletion> boot;
  std::optional<WindowCycleCompletion> cycle;
  std::optional<WindowPlateLoopCompletion> plateLoop;
  bool plateCompletionTokenMissing{false};
  bool plateLoopCompletionTokenMissing{false};
  bool cycleCompletionTokenMissing{false};
};

struct WindowCycleSubmission {
  cryo::SystemSpec spec;
  std::vector<std::string> domesWanted;
  cryo::app::EngineJobToken token;
};

struct WindowPlateSubmission {
  cryo::PlateSimInput input;
  cryo::app::EngineJobToken token;
  /// v0.5 coupled solve-for-power (D-V5-2): carried from PlateRunRequest. Present ⇒ the shell routes
  /// this submission to SolverThread::submitPlateCoupled (re-solve the cycle at each candidate
  /// load); absent ⇒ the byte-identical submitPlateAuto path.
  std::optional<cryo::SystemSpec> coupledCycleSpec;
  std::optional<double> commandedChargeKg;
  /// E15/M0: the authored coolant (PlateRunRequest::coolantFluid), handed to submitPlateAuto.
  std::optional<cryo::CoolantFluidSpec> coolantFluid{};
};

/// E13/P2: the loop run's submission — the shell routes it to SolverThread::submitPlateLoop.
struct WindowPlateLoopSubmission {
  cryo::PlateLoopSpec spec;
  cryo::app::EngineJobToken token;
  /// E15/M3: the compiled cycle spec a fromCycle sink carries (PlateLoopRunRequest::cycleSpec).
  std::optional<cryo::SystemSpec> cycleSpec{};
};

enum class WindowAsyncNotice {
  DemoRunStarted,
  DemoRunRejected,
  DemoRunBootFailed,
  PlateDemoStarted,
  PlateDemoRejected,
  PlateDemoBootFailed,
  CycleCompletionPolicyMissing,
  PlateCompletionTokenMissing,
  PlateLoopCompletionTokenMissing,
  CycleCompletionTokenMissing,
};

const char* windowAsyncNoticeText(WindowAsyncNotice notice);
bool windowAsyncNoticeIsError(WindowAsyncNotice notice);

struct WindowAsyncEffects {
  std::optional<WindowCycleSubmission> cycleSubmission;
  std::optional<WindowPlateSubmission> plateSubmission;
  std::optional<WindowPlateLoopSubmission> plateLoopSubmission;
  bool plateResultAccepted{false};
  bool plateLoopResultAccepted{false};
  std::vector<WindowAsyncNotice> notices;
  /// E18 2E.5: indices into sweep()->points() that settled (Done or Failed) during this call, in
  /// order. A sweep point's submission rides plateSubmission / cycleSubmission above, so the
  /// shell submits it through the existing seams.
  std::vector<std::size_t> sweepPointsSettled;
  /// E18 2E.3 (spec 2E "Recording and UI"): one run-history record per run this call settled,
  /// built from the run's ledger entry {kind, fingerprint}: inputFp is the entry's fingerprint and
  /// engineStamp is 1C's engineStamp(result). Emitted for an accepted plate run (finishRunPlate's
  /// bool), a published plate failure, cycle result or cycle failure (a change of the result
  /// pointer), and every settled sweep point (sweepPointRecord, sweepId "sweep-<n>"). Not for an
  /// obsolete or cancelled completion, a loop-of-plates run (D-E18-7), a solve-for or coupled
  /// plate run (spec 2E "Out of scope"), or a run with no ledger entry of its kind. id, label, createdUtc and backend are left empty: the shell's
  /// RunHistorySession::append fills them, then persists.
  std::vector<cryo::app::RunRecord> recordedRuns;
};

/// E18 2E.5: what beginSweep returns. `refusal` is empty when the first point was admitted (or
/// every point settled without a run); `effects` carries the first point's submission.
struct WindowSweepBegin {
  std::string refusal;
  WindowAsyncEffects effects;
};

/// E17 1C.1 run ledger: which run a ledger entry belongs to.
enum class RunLedgerKind { Cycle, Plate, PlateLoop };

/// A pending ledger entry, keyed by the FULL EngineJobToken (plate and loop runs both claim
/// EngineJobKind::Plate, so a per-kind slot would collide). `fingerprint` is the
/// submissionFingerprint() taken at admission ("fnv1a64:<16 hex>"). `sweep` marks an entry 2E's
/// sweep router admitted through admitWithFingerprint: advance() never binds or drops it.
struct RunLedgerEntry {
  cryo::app::EngineJobToken token;
  RunLedgerKind kind{RunLedgerKind::Plate};
  std::string fingerprint;
  bool sweep{false};
};

class WindowAsyncController {
 public:
  /// At most this many published {owner, kind, fingerprint} entries are kept; expired owners are
  /// evicted first, then the oldest.
  static constexpr std::size_t kPublishedLedgerCapacity = 6;

  /// Arm the one legal review-staging run selected by stageWindowStartup().
  void stageStartupRun(WindowStartupRun run);

  /// Admit a user-initiated cycle/plate run and retain any invocation-owned completion policy.
  /// `beforeCompile` structurally pairs the required Workshop-write flush with cycle admission;
  /// the caller remains responsible only for sending the returned value to SolverThread.
  std::optional<WindowCycleSubmission> beginCycleRun(
      cryo::app::AppState& app, bool stay, std::function<void()> beforeCompile);
  std::optional<WindowPlateSubmission> beginPlateRun(cryo::app::AppState& app);
  /// E13/P2: the Loop card's own Run. nullopt when AppState::beginRunPlateLoop refuses (no loop
  /// block, a blocker, or the coordinator already owns the Plate slot).
  std::optional<WindowPlateLoopSubmission> beginPlateLoopRun(cryo::app::AppState& app);

  /// Apply one frame's worker events in the historical order: plate completion, plate progress,
  /// boot, startup latches, then cycle completion. `beforeStartupCycleRun` flushes debounced
  /// Workshop writes only when a staged cycle is actually about to compile.
  ///
  /// E17 1C.1 ledger: each begin*Run above fingerprints the request at admission, before it is
  /// moved into the submission, and a user or startup-staged admission drops any older non-sweep
  /// pending entry of the same job kind. advance() binds an accepted completion's entry to the
  /// owner it published (plate.result, plate.loopResult, or cycleResult when its pointer
  /// changed) and drops a failed or rejected one. Binding and dropping run at the END of the
  /// advance() call, so an entry stays readable through runLedgerEntry() while that call builds
  /// its effects.
  WindowAsyncEffects advance(
      cryo::app::AppState& app, WindowAsyncEvents events,
      std::function<void()> beforeStartupCycleRun = {});

  /// The admission fingerprint of the run that published `owner`, matched by owner equivalence
  /// (std::owner_less), so a loop station alias and a retained lastCompletedResult both resolve.
  /// nullopt when no published entry holds that owner (exports then write "unavailable").
  std::optional<std::string> publishedFingerprint(const std::shared_ptr<const void>& owner) const;

  /// The pending entry for `token` (user, startup-staged or sweep), if any.
  std::optional<RunLedgerEntry> runLedgerEntry(const cryo::app::EngineJobToken& token) const;

  /// Spec 2E's sweep points: add a sweep-owned pending entry without touching AppState (no
  /// begin*Run, so plate.running stays false). Returns false when `token` is already pending.
  /// The entry is never bound to an owner; 2E removes it through releaseLedgerEntry().
  bool admitWithFingerprint(const cryo::app::EngineJobToken& token, RunLedgerKind kind,
                            std::string fingerprint);

  /// Remove the pending entry for `token`. Returns whether one existed.
  bool releaseLedgerEntry(const cryo::app::EngineJobToken& token);

  // ---- E18 2E.5 one-input sweep (spec 2E "Sweep control flow", "Failure handling") ----------
  //
  // A sweep owns its points' tokens. Each point claims the Engine Coordinator directly
  // (startEngineJob on app.engineCoordinator, never beginRunPlate / beginRunCycle), is admitted
  // to the run ledger through admitWithFingerprint with 1C's submissionFingerprint of the point's
  // own inputs, and is submitted through effects.plateSubmission / cycleSubmission. advance()
  // routes a sweep-owned completion BEFORE any AppState finish or fail call: it reads the ledger
  // entry (runLedgerEntry), hands the result to the SweepRunner, removes the entry
  // (releaseLedgerEntry), releases the claim (finishEngineJob) and admits the next point in the
  // same call, so the coordinator stays claimed from the first point to the last. A point never
  // sets plate.result, lastCompletedResult, cycleResult, a revision, plate.running, progress,
  // compileErrors or plateBackendJob. A token-missing event while a sweep point owns the
  // coordinator releases that point and stops the sweep without failRunPlate / failRunCycle /
  // failRunPlateLoop. Every non-sweep run takes the paths above unchanged.

  /// Start a sweep. A cycle sweep calls `beforeCompile` (the Workshop-write flush) once, before
  /// the snapshot. Refused (no state change, no claim) when a sweep is running, the plan is
  /// invalid or the input cannot be swept; stopped with "Engine busy; 0 of N points kept" when
  /// the coordinator refuses the first point.
  WindowSweepBegin beginSweep(cryo::app::AppState& app, const SweepPlan& plan,
                              std::function<void()> beforeCompile = {});
  /// Cancel the running sweep: the running point is released (claim and ledger entry) at once,
  /// its late completion is discarded, and the settled points stay. Returns the plate point's
  /// token for SolverThread::requestPlateCancel (a cycle point cannot stop mid-solve, so nullopt:
  /// the worker finishes it and its result is dropped). No-op when no sweep is running.
  std::optional<cryo::app::EngineJobToken> cancelSweep(cryo::app::AppState& app);
  /// The current or last sweep (nullopt before the first).
  const std::optional<SweepRunner>& sweep() const { return sweep_; }
  /// `token` is a running sweep point's.
  bool sweepOwnsToken(const cryo::app::EngineJobToken& token) const;

 private:
  struct PublishedLedgerEntry {
    std::weak_ptr<const void> owner;
    RunLedgerKind kind{RunLedgerKind::Plate};
    std::string fingerprint;
  };

  void admitUserRun(const cryo::app::EngineJobToken& token, RunLedgerKind kind,
                    std::string fingerprint);
  void bindPending(const cryo::app::EngineJobToken& token, std::shared_ptr<const void> owner);
  void dropPending(const cryo::app::EngineJobToken& token);

  // E18 2E.5 sweep internals.
  void admitNextSweepPoint(cryo::app::AppState& app, WindowAsyncEffects& effects);
  void settleSweepPlate(cryo::app::AppState& app, WindowPlateCompletion& done,
                        WindowAsyncEffects& effects);
  void settleSweepCycle(cryo::app::AppState& app, WindowCycleCompletion& done,
                        WindowAsyncEffects& effects);
  /// A token-missing event while `token` (a running sweep point) owns the coordinator.
  void loseSweepPoint(cryo::app::AppState& app, const cryo::app::EngineJobToken& token,
                      const std::string& message, WindowAsyncEffects& effects);
  void retireSweepToken(const cryo::app::EngineJobToken& token);
  // E18 2E.3 recording.
  void recordPlate(const cryo::app::EngineJobToken& token, const cryo::PlateSimResult& result,
                   WindowAsyncEffects& effects, const std::string& backend = {}) const;
  void recordCycle(const cryo::app::EngineJobToken& token, const cryo::SystemResult& result,
                   WindowAsyncEffects& effects) const;
  /// failRunPlate on `token`, and a record when it published (plate.result changed).
  void failPlateRecorded(cryo::app::AppState& app, const cryo::app::EngineJobToken& token,
                         const std::string& message, WindowAsyncEffects& effects);
  /// failRunCycle on `token`, and a record when it published (cycleResult changed).
  void failCycleRecorded(cryo::app::AppState& app, const cryo::app::EngineJobToken& token,
                         const std::string& message, WindowAsyncEffects& effects);
  /// One record per index in effects.sweepPointsSettled.
  void recordSettledSweepPoints(WindowAsyncEffects& effects) const;
  /// Consumes `token` from the retired list; true when it was there.
  bool takeRetiredSweepToken(const cryo::app::EngineJobToken& token);

  CycleCompletionPolicy cycleCompletion_;
  WindowStartupRun startupRun_{WindowStartupRun::None};
  std::vector<RunLedgerEntry> pending_;
  std::vector<PublishedLedgerEntry> published_;  ///< oldest first
  /// Tokens whose completion the running advance() call consumes (cleared when it returns).
  std::vector<cryo::app::EngineJobToken> consuming_;
  std::optional<SweepRunner> sweep_;
  /// E18 2E.3: the sweepId of the current or last sweep's records ("sweep-<n>", n counting the
  /// sweeps this controller started from 1). The history session makes it unique per session.
  std::string sweepId_;
  std::size_t sweepsStarted_{0};
  /// E18 2E.3: plate tokens admitted as a solve-for run (input.solveFor) or a coupled run
  /// (coupledCycleSpec present). Spec 2E puts recording them out of scope, so they emit no
  /// record. Pruned at each beginPlateRun to tokens that still have a ledger entry, and a token
  /// leaves when its completion settles.
  std::vector<cryo::app::EngineJobToken> unrecordedPlateTokens_;
  /// Sweep tokens released before their completion arrived (cancel); their completion is
  /// discarded. Bounded: the oldest go first.
  static constexpr std::size_t kRetiredSweepTokenCapacity = 16;
  std::vector<cryo::app::EngineJobToken> retiredSweepTokens_;
};

}  // namespace cryostudio
