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
};

/// The frame-to-frame rules: the opening delay, the cancelling latch, the stop confirmation and
/// the notice.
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

 private:
  bool tracking_{false};
  double since_{0.0};
  bool cancelling_{false};
  bool waitForStop_{false};
  RunWindowKind cancelKind_{RunWindowKind::None};
};

}  // namespace cryostudio::ui
