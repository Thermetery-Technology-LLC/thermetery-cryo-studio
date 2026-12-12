// ============================================================================================
// ui/run_window_model.hpp — everything the run window decides or formats (E19 run window).
// No ImGui: ui/run_window.cpp only draws what runWindowView returns, so every text, the bar's
// value and the window's opening and stopping rules run in a plain ctest
// (cryostudio::run_window_model).
//
//  - Every number the window shows is measured. The bar is drawn only where a measured fraction
//    exists: the conduction solve in progress (SolveProgress, from the worker), the transient's
//    step k of N, a sweep's settled points. Before the first solve report, for Adaptive runs and
//    for Prepare there is no fraction, so no bar. Nothing here reads a clock but the tracker's
//    `now` argument, and `now` only decides when the window opens, never a fraction.
//  - A bar never shows a full value while the run is going: the shown value is capped at 0.99.
//  - The model takes SolveProgress as data and formats it. The fraction itself is computed in
//    run_progress.cpp (solver knowledge stays out of ui/).
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "cryo/app/engine_coordinator.hpp"
#include "run_progress.hpp"

namespace cryostudio::ui {

/// Longest bar value shown while a run is going (a full bar is the frame the window closes).
inline constexpr double kRunWindowMaxShownFraction = 0.99;
/// A run must have been live this long (seconds, from the caller's `now`) before the window opens.
inline constexpr double kRunWindowOpeningDelayS = 0.5;

enum class RunWindowKind : std::uint8_t { None, Plate, Prepare, Loop, Transient, Sweep };

/// The kind of the run that is live now; the first match wins: preparing (while a plate run is
/// live), a loop (the active plate token is the loop's), a plate run, a sweep, a transient march.
/// `preparing` and `activeIsLoop` only count while `plateRunning`.
RunWindowKind liveRunKind(bool plateRunning, bool preparing, bool activeIsLoop, bool sweepActive,
                          bool transientRunning) noexcept;

/// What the shell knows this frame about the live run. note, pct and solve come from the
/// worker's progress snapshot and only when it belongs to this run's token; a snapshot of another
/// token is passed as empty facts ("Starting", no bar, no detail).
struct RunWindowFacts {
  RunWindowKind kind{RunWindowKind::None};
  bool cancelling{false};
  std::string note;                    ///< matching snapshot note, as the engine wrote it
  std::optional<double> pct;           ///< transient step percent 0..100 from the matching snapshot
  std::optional<SolveProgress> solve;  ///< matching snapshot
  std::size_t settled{0}, total{0};    ///< sweep: points Done, Failed or Cancelled / points
  std::string sweepHeadline;           ///< SweepRunner::progressText
  std::string sweepCancelLabel;        ///< sweepCancelText(target).label
};

struct RunWindowView {
  std::string title, stage, overlay, detail, cancelLabel;
  std::optional<float> fraction;  ///< present only where a measured fraction exists; <= 0.99 (sweep: <= 1)
  bool cancelEnabled{true};
};

/// The value a progress bar may draw: `fraction` clamped to [0, 1], NaN as 0. ImGui animates its
/// cycling (placebo) bar for a negative value, so no bar of the app is ever given one: every bar
/// is drawn through drawMeasuredBar, declared in run_window.hpp, which draws this value.
float measuredBarValue(double fraction) noexcept;

/// The window for `facts`. None gives an empty view with the button disabled.
RunWindowView runWindowView(const RunWindowFacts& facts);

/// The notice the status bar shows once a cancelled run has stopped: "Sweep cancelled." for a
/// sweep, "Run cancelled." for every other kind.
std::string runCancelledNotice(RunWindowKind kind);

struct RunTrackInput {
  RunWindowKind live{RunWindowKind::None};  ///< liveRunKind(...) this frame
  bool stoppingLive{false};                 ///< the cancelled plate job has not yet been dropped by the worker
  double now{0.0};                          ///< seconds, any steady origin; decides the opening only
};
struct RunTrackOutput {
  RunWindowKind kind{RunWindowKind::None};  ///< the kind to build the view for
  bool visible{false};
  bool cancelling{false};
  std::optional<std::string> notice;  ///< set on the one step that confirms a stop
  /// The live run was already live on the step that confirmed the last stop: it is not a run
  /// started after that notice (two runs overlapped), so the notice is not withdrawn for it.
  bool carriedOver{false};
};

/// What the shell knows about the run window this frame. window_app.cpp only reads these facts,
/// calls RunWindowTracker::frame and applies its result; it decides nothing itself.
struct RunShellInput {
  RunWindowKind live{RunWindowKind::None};  ///< liveRunKind(...) this frame
  bool stoppingJobLive{false};  ///< the worker still knows the job of stopping() (plateJobLive)
  bool sessionBusy{false};      ///< a document request or the "Save changes?" prompt is pending
  bool recoveryPending{false};  ///< the "Recover unsaved work?" prompt is up
  bool transientRunning{false};  ///< a transient march is running (live or behind a plate run or a sweep)
  double now{0.0};              ///< as RunTrackInput::now
};
struct RunShellFrame {
  RunTrackOutput track;
  bool hidden{true};  ///< do not open the window: not visible yet, or a document prompt owns popup level 0
};

/// True when the status bar's timed `notice` is a cancel notice of this window and `track` shows
/// a run that started after it (live, not cancelling, not carriedOver): the notice is withdrawn
/// so the status bar shows the new run.
bool withdrawCancelNotice(const RunTrackOutput& track, const std::string& notice);

/// The frame-to-frame rules: the opening delay, the cancelling latch, the stop confirmation and
/// the notice; and the shell's decisions built on them (frame, cancelSent, blocksDocumentKeys).
class RunWindowTracker {
 public:
  /// Call once per frame.
  ///  - Not cancelling: `visible` once a run has been live for kRunWindowOpeningDelayS (the clock
  ///    starts when `live` leaves None and restarts only after it was None again: a change of
  ///    kind inside one run does not close the window); live None gives an invisible window.
  ///  - Cancelling (after cancelDispatched): visible at once, `cancelling` true, until the stop
  ///    is confirmed: with waitForStop when `stoppingLive` is false; without it when `live` is no
  ///    longer the kind that was cancelled. The step that confirms it returns kind None, not
  ///    visible, and `notice` = runCancelledNotice(kind); the next step has no notice.
  RunTrackOutput step(const RunTrackInput& in);

  /// The user clicked Cancel on a run of `kind`. waitForStop: the stop is confirmed by
  /// RunTrackInput::stoppingLive turning false (a plate job, a sweep's plate point; also right
  /// away when the cancel was refused: stoppingLive false in the next step). Without it: the stop
  /// is confirmed when `live` stops being `kind` (a transient march; a sweep's cycle point).
  /// kind None is ignored.
  void cancelDispatched(RunWindowKind kind, bool waitForStop);

  /// One frame of the shell: step() with stoppingLive = stopping() is held and its job is still
  /// live (in.stoppingJobLive), and a held token whose job is gone is dropped. The window is
  /// hidden while it is not visible or while a document prompt is up (sessionBusy,
  /// recoveryPending), and shows again on the next frame after the prompt. A transient cancel
  /// sent while the march was not the live kind (cancelSent) takes effect on the first frame on
  /// which it is, and is forgotten once no march runs (in.transientRunning false). A run that
  /// outranks the march and becomes live while a cancelled march is still running (lead ruling
  /// 53: the startup plate demo) ends the march's "Cancelling…": the window follows that run
  /// (its opening delay starts then, as after a confirmed stop), and the march's notice comes on
  /// the frame on which no march runs any more.
  RunShellFrame frame(const RunShellInput& in);

  /// The user's Cancel of a run of `kind` reached the worker. `acceptedToken` is the job's token
  /// when the worker accepted the cancel of a plate-family job (Plate, Prepare, Loop, a sweep's
  /// plate point; requestPlateCancel returned true), else nullopt. An accepted job is held as
  /// stopping() and the window says "Cancelling…" until the worker drops it. A refused plate
  /// cancel confirms on the next frame. A sweep with no accepted point (a cycle point) and a
  /// transient march (its token is ignored) confirm once `live` is no longer that kind. A
  /// transient cancel is always sent here, whatever is live: it is held until the next frame()
  /// on which the march is the live kind (a plate run or a sweep outranks it), so the window
  /// then says "Cancelling…" for that march.
  void cancelSent(RunWindowKind kind, std::optional<cryo::app::EngineJobToken> acceptedToken);

  /// The cancelled job the window waits for, until a frame sees the worker has dropped it.
  const std::optional<cryo::app::EngineJobToken>& stopping() const noexcept { return stopping_; }

  /// Ctrl+N, Ctrl+O, Ctrl+Z and Ctrl+Y are ignored while a run is live or a cancelled job is
  /// still held as stopping(); Ctrl+S is not affected.
  bool blocksDocumentKeys(RunWindowKind live) const noexcept;

  /// The status bar's engine segment (lead ruling 42b): "Cancelling…", the run window button's
  /// text, from the Cancel until the frame that confirms the stop; nullopt otherwise, and the
  /// status bar then shows the worker's own status. A plate cancel releases the engine claim at
  /// the click, so without this the segment would say "engine ready" while the worker is still
  /// stopping the job. It reads the tracker as it is now: a Cancel sent earlier in the frame
  /// shows at once. A refused plate cancel (nothing held) and a transient cancel held behind
  /// another kind never show it, as the window does not.
  std::optional<std::string> engineStatusOverride() const;

 private:
  bool tracking_{false};
  double since_{0.0};
  bool cancelling_{false};
  bool waitForStop_{false};
  RunWindowKind cancelKind_{RunWindowKind::None};
  std::optional<cryo::app::EngineJobToken> stopping_;
  bool carriedOver_{false};
  bool transientCancelPending_{false};
  bool transientNoticeHeld_{false};  // a displaced march cancel: its notice waits for the march's stop
};

}  // namespace cryostudio::ui
