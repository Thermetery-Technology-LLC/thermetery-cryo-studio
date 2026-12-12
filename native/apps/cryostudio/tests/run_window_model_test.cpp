// ============================================================================================
// run_window_model_test.cpp — the run window's texts, bar rules and tracker (E19, P5/P6).
// ImGui-free: ui/run_window_model.{hpp,cpp} only.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

#include "ui/run_window_model.hpp"

namespace {

using cryostudio::SolveProgress;
using cryostudio::ui::kRunWindowMaxShownFraction;
using cryostudio::ui::liveRunKind;
using cryostudio::ui::runCancelledNotice;
using cryostudio::ui::RunTrackInput;
using cryostudio::ui::RunTrackOutput;
using cryostudio::ui::RunWindowFacts;
using cryostudio::ui::RunWindowKind;
using cryostudio::ui::RunWindowTracker;
using cryostudio::ui::RunWindowView;
using cryostudio::ui::runWindowView;
using cryostudio::ui::RunShellFrame;
using cryostudio::ui::RunShellInput;
using cryostudio::ui::withdrawCancelNotice;
using cryo::app::EngineJobKind;
using cryo::app::EngineJobToken;

int failures = 0;

void check(bool condition, const std::string& message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message.c_str());
  ++failures;
}

void checkText(const std::string& got, const std::string& want, const std::string& what) {
  check(got == want, what + " — got \"" + got + "\", want \"" + want + "\"");
}

bool closeTo(double a, double b) { return std::fabs(a - b) < 1e-6; }

SolveProgress solve(std::int64_t index, std::int64_t iteration, double fraction, bool single,
                    double residual = 3.2e-4, double tol = 1e-6) {
  SolveProgress s;
  s.solveIndex = index;
  s.iteration = iteration;
  s.residual = residual;
  s.tolerance = tol;
  s.fraction = fraction;
  s.singleSolve = single;
  return s;
}

RunWindowFacts facts(RunWindowKind kind, const std::string& note = {}) {
  RunWindowFacts f;
  f.kind = kind;
  f.note = note;
  return f;
}

// ---- texts -----------------------------------------------------------------------------------

void titlesAndButtons() {
  struct Row {
    RunWindowKind kind;
    const char* title;
    const char* button;
  };
  const Row rows[] = {{RunWindowKind::Plate, "Solving plate", "Cancel plate"},
                      {RunWindowKind::Prepare, "Preparing plate", "Cancel plate"},
                      {RunWindowKind::Loop, "Solving loop", "Cancel loop"},
                      {RunWindowKind::Transient, "Transient march", "Cancel march"},
                      {RunWindowKind::Sweep, "Sweep", "Cancel sweep"}};
  for (const Row& row : rows) {
    RunWindowFacts f = facts(row.kind);
    f.sweepCancelLabel = "Cancel sweep";
    const RunWindowView v = runWindowView(f);
    checkText(v.title, row.title, std::string("title of ") + row.title);
    checkText(v.cancelLabel, row.button, std::string("button of ") + row.title);
    check(v.cancelEnabled, std::string("the button of ") + row.title + " is enabled");
    // After the click: one text, disabled, the ellipsis is U+2026.
    f.cancelling = true;
    const RunWindowView c = runWindowView(f);
    checkText(c.cancelLabel, "Cancelling\xE2\x80\xA6", std::string("cancelling label of ") + row.title);
    check(!c.cancelEnabled, std::string("cancelling disables the button of ") + row.title);
    checkText(c.title, row.title, std::string("cancelling keeps the title of ") + row.title);
  }
  // The sweep's button is whatever sweepCancelText said; a missing label falls back to its text.
  RunWindowFacts s = facts(RunWindowKind::Sweep);
  s.sweepCancelLabel = "Cancel point";
  checkText(runWindowView(s).cancelLabel, "Cancel point", "the sweep button is the label passed");
  s.sweepCancelLabel.clear();
  checkText(runWindowView(s).cancelLabel, "Cancel sweep", "the sweep button falls back");
  // None: nothing to show, nothing to click.
  const RunWindowView none = runWindowView(facts(RunWindowKind::None));
  check(none.title.empty() && none.stage.empty() && !none.fraction && !none.cancelEnabled,
        "kind None gives an empty view with a disabled button");
}

void stageLine() {
  checkText(runWindowView(facts(RunWindowKind::Plate, "voxelizing mesh")).stage, "Voxelizing mesh",
            "stage line upper-cases the first letter");
  checkText(runWindowView(facts(RunWindowKind::Plate, "solving conduction (CG)")).stage,
            "Solving conduction (CG)", "stage line of the CG note");
  checkText(runWindowView(facts(RunWindowKind::Plate, "outer evaluation 3/12")).stage,
            "Outer evaluation 3/12", "stage line of an outer evaluation");
  checkText(runWindowView(facts(RunWindowKind::Loop, "Station A (2/5)")).stage, "Station A (2/5)",
            "stage line keeps a capital");
  checkText(runWindowView(facts(RunWindowKind::Transient, "T = 0.25 s")).stage, "T = 0.25 s",
            "stage line of the transient");
  checkText(runWindowView(facts(RunWindowKind::Plate, "")).stage, "Starting",
            "an empty note gives Starting");
  checkText(runWindowView(facts(RunWindowKind::Prepare, "")).stage, "Starting",
            "an empty note gives Starting (prepare)");
  checkText(runWindowView(facts(RunWindowKind::Transient, "")).stage, "Starting",
            "an empty note gives Starting (transient)");
  RunWindowFacts s = facts(RunWindowKind::Sweep, "ignored note");
  s.sweepHeadline = "Sweeping Heat load: point 2 of 5";
  checkText(runWindowView(s).stage, "Sweeping Heat load: point 2 of 5", "the sweep's headline");
  s.sweepHeadline.clear();
  checkText(runWindowView(s).stage, "Starting", "an empty sweep headline gives Starting");
}

void detailLine() {
  RunWindowFacts f = facts(RunWindowKind::Plate, "solving conduction (CG)");
  check(runWindowView(f).detail.empty(), "no solve, no detail");
  f.solve = solve(1, 812, 0.5, true, 3.2e-4, 1e-6);
  checkText(runWindowView(f).detail, "Iteration 812 \xC2\xB7 residual 3.2e-04 \xC2\xB7 target 1e-06",
            "detail line format");
  f.solve = solve(2, 7, 0.1, false, 1.5e-2, 1e-8);
  checkText(runWindowView(f).detail, "Iteration 7 \xC2\xB7 residual 1.5e-02 \xC2\xB7 target 1e-08",
            "detail line of a later solve");
  f.solve = solve(1, 7, 0.1, true, std::numeric_limits<double>::quiet_NaN(), 1e-6);
  check(runWindowView(f).detail.empty(), "a solve whose residual is not finite has no detail");
  // The detail needs no bar and a bar needs no detail line text: both come from the solve.
  f.kind = RunWindowKind::Loop;
  f.solve = solve(3, 40, 0.2, false);
  checkText(runWindowView(f).detail, "Iteration 40 \xC2\xB7 residual 3.2e-04 \xC2\xB7 target 1e-06",
            "a loop station's solve has a detail line (E19 P7: the loop lane publishes it)");
  // E19 P8: the transient lane publishes each step's solve (solve k of the march, not single).
  f = facts(RunWindowKind::Transient, "t = 1 s");
  f.pct = 20.0;
  f.solve = solve(3, 12, 0.4, false, 2.5e-3, 1e-6);
  const RunWindowView march = runWindowView(f);
  checkText(march.detail, "Iteration 12 \xC2\xB7 residual 2.5e-03 \xC2\xB7 target 1e-06",
            "a march step's solve has a detail line");
  checkText(march.overlay, "20%", "the march's overlay stays its step percent beside the detail");
}

// ---- bar -------------------------------------------------------------------------------------

void planBar() {
  RunWindowFacts f = facts(RunWindowKind::Plate, "solving conduction (CG)");
  RunWindowView v = runWindowView(f);
  check(!v.fraction.has_value(), "without a solve report there is no fraction");
  check(v.overlay.empty(), "without a solve report there is no overlay");

  // Not a single solve, still no report: no fraction (ruling 15: nullopt, not 0).
  f.solve.reset();
  check(!runWindowView(f).fraction.has_value(), "no solve: still no fraction");

  f.solve = solve(1, 100, 0.634, true);
  v = runWindowView(f);
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.634), "single solve at 0.634 shows 0.634");
  checkText(v.overlay, "63%", "single solve overlay at 0.634");

  f.solve = solve(1, 900, 1.0, true);
  v = runWindowView(f);
  check(v.fraction.has_value() && closeTo(*v.fraction, kRunWindowMaxShownFraction),
        "a single solve at 1.0 shows 0.99, never a full bar");
  checkText(v.overlay, "99%", "single solve overlay at 1.0");

  f.solve = solve(1, 0, 0.0, true);
  v = runWindowView(f);
  check(v.fraction.has_value() && *v.fraction == 0.0f, "a solve at fraction 0 shows an empty bar");
  checkText(v.overlay, "0%", "single solve overlay at 0");

  // 0.29 * 100 is 28.999999999999996 in binary: the shown whole percent is still 29.
  f.solve = solve(1, 10, 0.29, true);
  checkText(runWindowView(f).overlay, "29%", "0.29 reads 29%");
  f.solve = solve(1, 10, 0.57, true);
  checkText(runWindowView(f).overlay, "57%", "0.57 reads 57%");
  f.solve = solve(1, 10, 0.999, true);
  checkText(runWindowView(f).overlay, "99%", "0.999 reads 99% (capped)");

  // A report with a fraction that is not a number does not draw a NaN bar.
  f.solve = solve(1, 10, std::numeric_limits<double>::quiet_NaN(), true);
  v = runWindowView(f);
  check(v.fraction.has_value() && *v.fraction == 0.0f, "a NaN fraction shows an empty bar");
  f.solve = solve(1, 10, -0.5, true);
  check(runWindowView(f).fraction.value_or(1.0f) == 0.0f, "a negative fraction shows an empty bar");
  f.solve = solve(1, 10, 7.0, true);
  check(closeTo(runWindowView(f).fraction.value_or(0.0f), kRunWindowMaxShownFraction),
        "a fraction above 1 is capped at 0.99");
}

void multiSolveBar() {
  RunWindowFacts f = facts(RunWindowKind::Plate, "outer evaluation 3/12");
  f.solve = solve(3, 200, 0.634, false);
  RunWindowView v = runWindowView(f);
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.634),
        "a run with several solves shows the fraction of the solve in progress");
  checkText(v.overlay, "Solve 3 \xC2\xB7 63%", "multi-solve overlay names the solve");

  f.solve = solve(2, 900, 1.0, false);
  v = runWindowView(f);
  check(v.fraction.has_value() && closeTo(*v.fraction, kRunWindowMaxShownFraction),
        "a multi-solve bar is capped at 0.99 too");
  checkText(v.overlay, "Solve 2 \xC2\xB7 99%", "multi-solve overlay at the cap");

  // Within one solve the shown value never decreases; a new solve may start lower.
  double last = -1.0;
  const double within[] = {0.0, 0.05, 0.05, 0.4, 0.71, 0.99, 1.0};
  for (double fr : within) {
    f.solve = solve(4, 1, fr, false);
    const double shown = runWindowView(f).fraction.value_or(-2.0f);
    check(shown >= last, "the shown fraction of solve 4 never decreases");
    last = shown;
  }
  f.solve = solve(5, 0, 0.0, false);
  v = runWindowView(f);
  check(v.fraction.has_value() && *v.fraction < last, "solve 5 starts lower than solve 4 ended");
  checkText(v.overlay, "Solve 5 \xC2\xB7 0%", "multi-solve overlay at the start of solve 5");

  // Prepare and Loop read the same rule.
  for (RunWindowKind kind : {RunWindowKind::Prepare, RunWindowKind::Loop}) {
    f.kind = kind;
    f.solve = solve(1, 3, 0.25, true);
    checkText(runWindowView(f).overlay, "25%", "single-solve overlay of prepare and loop");
    f.solve = solve(6, 3, 0.25, false);
    checkText(runWindowView(f).overlay, "Solve 6 \xC2\xB7 25%", "multi-solve overlay of prepare and loop");
  }
}

// Lead ruling 49: once a multi-solve job moves to its next stage, station or step, the worker
// drops the finished solve from the snapshot, and the window shows the stage alone: the new note,
// no bar or overlay from a solve and no detail line. A transient keeps its step bar.
void stageAloneWithoutSolve() {
  for (RunWindowKind kind : {RunWindowKind::Plate, RunWindowKind::Loop, RunWindowKind::Prepare}) {
    RunWindowFacts f = facts(kind, "station b1s2 (2/2)");
    f.solve = solve(1, 300, 1.0, false, 9.0e-7, 1e-6);
    const RunWindowView before = runWindowView(f);
    checkText(before.overlay, "Solve 1 \xC2\xB7 99%", "the finished solve under its own note");
    f.solve.reset();  // the worker's snapshot after the note change
    const RunWindowView v = runWindowView(f);
    checkText(v.stage, "Station b1s2 (2/2)", "the stage alone: the new note");
    check(!v.fraction.has_value() && v.overlay.empty(), "the stage alone: no bar and no overlay");
    check(v.detail.empty(), "the stage alone: no detail line");
    checkText(v.cancelLabel, before.cancelLabel, "the stage alone keeps the button");
  }
  RunWindowFacts t = facts(RunWindowKind::Transient, "t = 2 s");
  t.pct = 40.0;
  t.solve = solve(3, 12, 1.0, false, 9.0e-7, 1e-6);
  t.solve.reset();
  const RunWindowView v = runWindowView(t);
  checkText(v.stage, "T = 2 s", "a march between steps shows its step note");
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.40) && v.overlay == "40%",
        "a march between steps keeps its step bar");
  check(v.detail.empty(), "a march between steps has no detail line");
}

void transientAndSweepBar() {
  RunWindowFacts t = facts(RunWindowKind::Transient, "T = 0.25 s");
  check(!runWindowView(t).fraction.has_value(), "a transient with no step percent has no bar");
  t.pct = 25.0;
  RunWindowView v = runWindowView(t);
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.25), "transient pct 25 gives 0.25");
  checkText(v.overlay, "25%", "transient overlay");
  t.pct = 57.0;
  checkText(runWindowView(t).overlay, "57%", "transient pct 57 reads 57%");
  t.pct = 100.0;
  v = runWindowView(t);
  check(v.fraction.has_value() && closeTo(*v.fraction, kRunWindowMaxShownFraction),
        "transient pct 100 shows 0.99");
  checkText(v.overlay, "99%", "transient overlay at 100");
  t.pct = std::numeric_limits<double>::quiet_NaN();
  check(!runWindowView(t).fraction.has_value(), "a NaN pct draws no bar");
  // A solve in the facts of a transient does not move the transient's bar.
  t.pct = 10.0;
  t.solve = solve(1, 5, 0.9, true);
  check(closeTo(runWindowView(t).fraction.value_or(0.0f), 0.10), "the transient's bar is its step pct");

  RunWindowFacts s = facts(RunWindowKind::Sweep);
  s.sweepHeadline = "Sweeping Heat load: point 3 of 5";
  s.settled = 2;
  s.total = 5;
  v = runWindowView(s);
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.4), "sweep 2 of 5 gives 0.4");
  checkText(v.overlay, "2 of 5", "sweep overlay");
  s.settled = 0;
  v = runWindowView(s);
  check(v.fraction.has_value() && *v.fraction == 0.0f, "sweep 0 of 5 gives an empty bar");
  checkText(v.overlay, "0 of 5", "sweep overlay at 0");
  s.total = 0;
  v = runWindowView(s);
  check(!v.fraction.has_value() && v.overlay.empty(), "a sweep of no points draws no bar");
  // A plate point's solve does not move the sweep's bar, but it gives the detail line.
  s.settled = 1;
  s.total = 4;
  s.solve = solve(1, 30, 0.9, false);
  v = runWindowView(s);
  check(closeTo(v.fraction.value_or(0.0f), 0.25), "the sweep's bar is settled over total");
  check(!v.detail.empty(), "a plate point's solve gives the sweep a detail line");
}

// Every bar of the app draws measuredBarValue: never negative (ImGui's cycling bar), never past 1.
void measuredBar() {
  using cryostudio::ui::measuredBarValue;
  check(measuredBarValue(-1.0) == 0.0f, "bar: a negative fraction draws 0, never the cycling bar");
  check(measuredBarValue(-1e-12) == 0.0f, "bar: a tiny negative fraction draws 0");
  check(measuredBarValue(std::nan("")) == 0.0f, "bar: NaN draws 0");
  check(measuredBarValue(-std::numeric_limits<double>::infinity()) == 0.0f, "bar: -inf draws 0");
  check(measuredBarValue(std::numeric_limits<double>::infinity()) == 1.0f, "bar: +inf draws 1");
  check(measuredBarValue(1.5) == 1.0f, "bar: past 1 draws 1");
  check(measuredBarValue(0.0) == 0.0f && measuredBarValue(1.0) == 1.0f, "bar: the ends are kept");
  check(closeTo(measuredBarValue(0.42), 0.42), "bar: a measured fraction is drawn as it is");
}

void cancellingKeepsFacts() {
  RunWindowFacts f = facts(RunWindowKind::Plate, "solving conduction (CG)");
  f.solve = solve(1, 100, 0.5, true);
  f.cancelling = true;
  const RunWindowView v = runWindowView(f);
  check(v.fraction.has_value() && closeTo(*v.fraction, 0.5), "cancelling keeps the measured bar");
  checkText(v.stage, "Solving conduction (CG)", "cancelling keeps the stage line");
}

// ---- notices and liveRunKind -----------------------------------------------------------------

void notices() {
  for (RunWindowKind k : {RunWindowKind::None, RunWindowKind::Plate, RunWindowKind::Prepare,
                          RunWindowKind::Loop, RunWindowKind::Transient})
    checkText(runCancelledNotice(k), "Run cancelled.", "the notice of a run");
  checkText(runCancelledNotice(RunWindowKind::Sweep), "Sweep cancelled.", "the notice of a sweep");
}

void liveKind() {
  // preparing wins over loop
  check(liveRunKind(true, true, true, false, false) == RunWindowKind::Prepare, "preparing wins over loop");
  check(liveRunKind(true, true, false, false, false) == RunWindowKind::Prepare, "preparing alone");
  // loop wins over plate
  check(liveRunKind(true, false, true, false, false) == RunWindowKind::Loop, "loop wins over plate");
  check(liveRunKind(true, false, false, false, false) == RunWindowKind::Plate, "plate");
  // plate wins over sweep
  check(liveRunKind(true, false, false, true, false) == RunWindowKind::Plate, "plate wins over sweep");
  check(liveRunKind(true, false, false, true, true) == RunWindowKind::Plate, "plate wins over sweep and transient");
  // sweep wins over transient
  check(liveRunKind(false, false, false, true, true) == RunWindowKind::Sweep, "sweep wins over transient");
  check(liveRunKind(false, false, false, false, true) == RunWindowKind::Transient, "transient");
  check(liveRunKind(false, false, false, false, false) == RunWindowKind::None, "nothing live");
  // preparing and loop count only while a plate run is live
  check(liveRunKind(false, true, true, false, false) == RunWindowKind::None, "preparing without a plate run");
  check(liveRunKind(false, true, true, true, false) == RunWindowKind::Sweep, "preparing without a plate run: the sweep");
}

// ---- tracker ---------------------------------------------------------------------------------

RunTrackOutput step(RunWindowTracker& t, RunWindowKind live, double now, bool stoppingLive = false) {
  RunTrackInput in;
  in.live = live;
  in.now = now;
  in.stoppingLive = stoppingLive;
  return t.step(in);
}

void trackerOpening() {
  RunWindowTracker t;
  RunTrackOutput o = step(t, RunWindowKind::None, 10.0);
  check(!o.visible && !o.cancelling && !o.notice && o.kind == RunWindowKind::None,
        "nothing live: invisible, no notice");
  o = step(t, RunWindowKind::Plate, 100.0);
  check(!o.visible && o.kind == RunWindowKind::Plate, "just started: not visible, the kind is reported");
  o = step(t, RunWindowKind::Plate, 100.4);
  check(!o.visible, "not visible at 0.4 s");
  o = step(t, RunWindowKind::Plate, 100.5);
  check(o.visible && o.kind == RunWindowKind::Plate && !o.cancelling, "visible at 0.5 s");
  o = step(t, RunWindowKind::Plate, 160.0);
  check(o.visible, "stays visible");
  // The run ends: no window, no notice for a normal end.
  o = step(t, RunWindowKind::None, 161.0);
  check(!o.visible && !o.notice, "no notice on a normal end");
  // A new run starts its own 0.5 s.
  o = step(t, RunWindowKind::Plate, 170.0);
  check(!o.visible, "a second run is not visible at its start");
  o = step(t, RunWindowKind::Plate, 170.49);
  check(!o.visible, "a second run is not visible at 0.49 s");
  o = step(t, RunWindowKind::Plate, 170.5);
  check(o.visible, "a second run is visible at 0.5 s");
  // A run that ends before 0.5 s never shows.
  RunWindowTracker u;
  (void)step(u, RunWindowKind::Plate, 0.0);
  o = step(u, RunWindowKind::Plate, 0.3);
  check(!o.visible, "a short run: not visible");
  o = step(u, RunWindowKind::None, 0.4);
  check(!o.visible && !o.notice, "a short run: no window and no notice");
  // A change of kind inside one run keeps the window (the clock does not restart).
  RunWindowTracker k;
  (void)step(k, RunWindowKind::Prepare, 0.0);
  o = step(k, RunWindowKind::Prepare, 0.6);
  check(o.visible, "prepare visible at 0.6 s");
  o = step(k, RunWindowKind::Plate, 0.7);
  check(o.visible && o.kind == RunWindowKind::Plate, "prepare turning into plate keeps the window");
}

void trackerPlateCancel() {
  RunWindowTracker t;
  (void)step(t, RunWindowKind::Plate, 0.0);
  RunTrackOutput o = step(t, RunWindowKind::Plate, 0.2);
  check(!o.visible, "cancel before the window opened: not yet visible");
  t.cancelDispatched(RunWindowKind::Plate, /*waitForStop=*/true);
  o = step(t, RunWindowKind::Plate, 0.25, /*stoppingLive=*/true);
  check(o.visible && o.cancelling && o.kind == RunWindowKind::Plate && !o.notice,
        "a cancel shows the window at once, as cancelling");
  // The claim is released at the click, so live may already be None: the latch still holds.
  for (int i = 0; i < 5; ++i) {
    o = step(t, RunWindowKind::None, 0.3 + i, /*stoppingLive=*/true);
    check(o.visible && o.cancelling && o.kind == RunWindowKind::Plate && !o.notice,
          "cancelling holds while the job is still live");
  }
  o = step(t, RunWindowKind::None, 9.0, /*stoppingLive=*/false);
  check(!o.visible && !o.cancelling && o.kind == RunWindowKind::None, "the stop closes the window");
  check(o.notice.has_value() && *o.notice == "Run cancelled.", "the stop gives one notice \"Run cancelled.\"");
  o = step(t, RunWindowKind::None, 9.1);
  check(!o.visible && !o.cancelling && !o.notice, "the notice comes once");
  o = step(t, RunWindowKind::None, 9.2);
  check(!o.notice, "and not again");

  // A refused cancel (the job is already gone): the next step confirms it at once.
  RunWindowTracker r;
  (void)step(r, RunWindowKind::Plate, 0.0);
  r.cancelDispatched(RunWindowKind::Plate, true);
  o = step(r, RunWindowKind::Plate, 1.0, /*stoppingLive=*/false);
  check(!o.visible && o.notice.has_value() && *o.notice == "Run cancelled.",
        "a cancel with no live job gives the notice in the next step");

  // A new run begun while the old stop is confirmed waits for its own 0.5 s.
  RunWindowTracker n;
  (void)step(n, RunWindowKind::Plate, 0.0);
  n.cancelDispatched(RunWindowKind::Plate, true);
  o = step(n, RunWindowKind::Plate, 5.0, false);
  check(!o.visible && o.notice.has_value(), "the stop step is invisible and carries the notice");
  o = step(n, RunWindowKind::Plate, 5.2);
  check(!o.visible && !o.notice, "a live run after a stop is not visible at 0.2 s");
  o = step(n, RunWindowKind::Plate, 5.5);
  check(o.visible, "a live run after a stop is visible at 0.5 s");

  // Cancel dispatched for no kind does nothing.
  RunWindowTracker z;
  z.cancelDispatched(RunWindowKind::None, true);
  o = step(z, RunWindowKind::None, 1.0);
  check(!o.visible && !o.cancelling && !o.notice, "cancelDispatched(None) is ignored");
}

void trackerTransientAndSweep() {
  RunWindowTracker t;
  (void)step(t, RunWindowKind::Transient, 0.0);
  (void)step(t, RunWindowKind::Transient, 1.0);
  t.cancelDispatched(RunWindowKind::Transient, /*waitForStop=*/false);
  RunTrackOutput o = step(t, RunWindowKind::Transient, 1.1);
  check(o.visible && o.cancelling && o.kind == RunWindowKind::Transient && !o.notice,
        "a transient cancel holds while the march is still running");
  // stoppingLive is not consulted without waitForStop.
  o = step(t, RunWindowKind::Transient, 1.2, /*stoppingLive=*/false);
  check(o.visible && o.cancelling, "a transient cancel ignores stoppingLive");
  o = step(t, RunWindowKind::None, 1.3);
  check(!o.visible && o.notice.has_value() && *o.notice == "Run cancelled.",
        "a transient cancel ends when live is no longer Transient: \"Run cancelled.\"");
  o = step(t, RunWindowKind::None, 1.4);
  check(!o.notice, "the transient notice comes once");

  RunWindowTracker s;
  (void)step(s, RunWindowKind::Sweep, 0.0);
  (void)step(s, RunWindowKind::Sweep, 2.0);
  s.cancelDispatched(RunWindowKind::Sweep, /*waitForStop=*/true);
  o = step(s, RunWindowKind::Sweep, 2.1, /*stoppingLive=*/true);
  check(o.visible && o.cancelling && o.kind == RunWindowKind::Sweep, "a sweep cancel holds");
  o = step(s, RunWindowKind::None, 2.2, /*stoppingLive=*/false);
  check(o.notice.has_value() && *o.notice == "Sweep cancelled.", "a sweep gives \"Sweep cancelled.\"");

  // A sweep's cycle point is not waited for: the window closes when the sweep is no longer live.
  RunWindowTracker c;
  (void)step(c, RunWindowKind::Sweep, 0.0);
  (void)step(c, RunWindowKind::Sweep, 2.0);
  c.cancelDispatched(RunWindowKind::Sweep, /*waitForStop=*/false);
  o = step(c, RunWindowKind::None, 2.1, /*stoppingLive=*/false);
  check(!o.visible && o.notice.has_value() && *o.notice == "Sweep cancelled.",
        "a cycle point's cancel closes the window at once with the sweep notice");
}

// ---- The shell's decisions (RunWindowTracker::frame / cancelSent / blocksDocumentKeys) -------

RunShellInput shellIn(RunWindowKind live, double now, bool jobLive = false, bool busy = false,
                      bool recovery = false) {
  RunShellInput in;
  in.live = live;
  in.transientRunning = live == RunWindowKind::Transient;
  in.now = now;
  in.stoppingJobLive = jobLive;
  in.sessionBusy = busy;
  in.recoveryPending = recovery;
  return in;
}

// A document prompt owns popup level 0: the window is hidden while one is up, even when the
// tracker says visible, and shows again on the next frame without it.
void shellHiddenWhilePrompt() {
  RunWindowTracker t;
  RunShellFrame f = t.frame(shellIn(RunWindowKind::Plate, 0.0));
  check(f.hidden && !f.track.visible, "shell: hidden before the opening delay");
  f = t.frame(shellIn(RunWindowKind::Plate, 0.6, false, /*busy=*/true));
  check(f.track.visible && f.hidden, "shell: hidden while the save prompt (session busy) is up");
  f = t.frame(shellIn(RunWindowKind::Plate, 0.7, false, false, /*recovery=*/true));
  check(f.track.visible && f.hidden, "shell: hidden while the recovery prompt is up");
  f = t.frame(shellIn(RunWindowKind::Plate, 0.8));
  check(f.track.visible && !f.hidden, "shell: shown again once no prompt is up");
  // Cancelling, a prompt still hides it.
  t.cancelSent(RunWindowKind::Plate, EngineJobToken{EngineJobKind::Plate, 7});
  f = t.frame(shellIn(RunWindowKind::None, 0.9, /*jobLive=*/true, /*busy=*/true));
  check(f.track.cancelling && f.hidden, "shell: a cancelling window is hidden behind a prompt too");
}

// An accepted plate cancel holds the job's token until the worker drops it; the window says
// "Cancelling…" until then even though the claim (live) is already gone, and the document keys
// stay blocked. Then one notice, the token is dropped, the keys work again.
void shellStoppingHeldUntilDropped() {
  RunWindowTracker t;
  const EngineJobToken job{EngineJobKind::Plate, 11};
  (void)t.frame(shellIn(RunWindowKind::Plate, 0.0));
  (void)t.frame(shellIn(RunWindowKind::Plate, 0.6));
  t.cancelSent(RunWindowKind::Plate, job);
  check(t.stopping() == std::optional<EngineJobToken>(job), "shell: an accepted cancel holds the token");
  for (int i = 0; i < 3; ++i) {
    const RunShellFrame f = t.frame(shellIn(RunWindowKind::None, 0.7 + 0.1 * i, /*jobLive=*/true));
    check(f.track.visible && f.track.cancelling && !f.hidden && !f.track.notice.has_value(),
          "shell: \"Cancelling…\" while the worker still knows the job");
    check(t.stopping() == std::optional<EngineJobToken>(job), "shell: the token is kept while the job is live");
    check(t.blocksDocumentKeys(RunWindowKind::None), "shell: document keys stay blocked while stopping");
    RunWindowFacts facts;
    facts.kind = f.track.kind;
    facts.cancelling = f.track.cancelling;
    const RunWindowView v = runWindowView(facts);
    checkText(v.cancelLabel, "Cancelling\xE2\x80\xA6", "shell: the button while stopping");
    check(!v.cancelEnabled, "shell: the button is disabled while stopping");
  }
  const RunShellFrame done = t.frame(shellIn(RunWindowKind::None, 1.1, /*jobLive=*/false));
  check(!done.track.visible && done.hidden && done.track.notice == std::optional<std::string>("Run cancelled."),
        "shell: the worker dropped the job: window gone, one notice");
  check(!t.stopping().has_value(), "shell: the token is dropped with the job");
  check(!t.blocksDocumentKeys(RunWindowKind::None), "shell: document keys work again");
  const RunShellFrame after = t.frame(shellIn(RunWindowKind::None, 1.2));
  check(!after.track.notice.has_value(), "shell: no second notice");
}

// A refused plate cancel (the worker no longer knows the job) holds nothing: the notice comes on
// the next frame. A sweep's accepted plate point waits like a plate job; a sweep with no accepted
// point (a cycle point) confirms once the sweep is no longer live.
void shellRefusedAndSweep() {
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Plate, 0.0));
    t.cancelSent(RunWindowKind::Plate, std::nullopt);
    check(!t.stopping().has_value(), "shell: a refused cancel holds no token");
    const RunShellFrame f = t.frame(shellIn(RunWindowKind::None, 0.1, /*jobLive=*/true));
    check(f.track.notice == std::optional<std::string>("Run cancelled."),
          "shell: a refused plate cancel gives its notice on the next frame");
  }
  {
    RunWindowTracker t;
    const EngineJobToken point{EngineJobKind::Plate, 21};
    (void)t.frame(shellIn(RunWindowKind::Sweep, 0.0));
    t.cancelSent(RunWindowKind::Sweep, point);
    RunShellFrame f = t.frame(shellIn(RunWindowKind::None, 0.1, /*jobLive=*/true));
    check(f.track.cancelling && f.track.kind == RunWindowKind::Sweep && !f.track.notice.has_value(),
          "shell: a sweep's accepted plate point waits for the worker");
    check(t.blocksDocumentKeys(RunWindowKind::None), "shell: keys blocked while the sweep point unwinds");
    f = t.frame(shellIn(RunWindowKind::None, 0.2, /*jobLive=*/false));
    check(f.track.notice == std::optional<std::string>("Sweep cancelled."), "shell: then the sweep notice");
  }
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Sweep, 0.0));
    t.cancelSent(RunWindowKind::Sweep, std::nullopt);
    const RunShellFrame f = t.frame(shellIn(RunWindowKind::None, 0.1));
    check(f.track.notice == std::optional<std::string>("Sweep cancelled."),
          "shell: a cycle point's cancel closes the window at once with the sweep notice");
  }
}

// The transient window's own CANCEL goes through the same path as the run window's button: if it
// is clicked before the window opens, the window opens already cancelling, disabled.
void shellTransientPanelCancel() {
  RunWindowTracker t;
  (void)t.frame(shellIn(RunWindowKind::Transient, 0.0));
  (void)t.frame(shellIn(RunWindowKind::Transient, 0.2));
  t.cancelSent(RunWindowKind::Transient, EngineJobToken{EngineJobKind::Plate, 31});
  check(!t.stopping().has_value(), "shell: a transient cancel holds no plate token");
  RunShellFrame f = t.frame(shellIn(RunWindowKind::Transient, 0.3));
  check(f.track.visible && f.track.cancelling && !f.hidden, "shell: the transient window opens cancelling");
  RunWindowFacts facts;
  facts.kind = f.track.kind;
  facts.cancelling = f.track.cancelling;
  facts.pct = 40.0;
  const RunWindowView v = runWindowView(facts);
  checkText(v.cancelLabel, "Cancelling\xE2\x80\xA6", "shell: transient button after the panel's CANCEL");
  check(!v.cancelEnabled, "shell: the transient button is disabled after the panel's CANCEL");
  check(t.blocksDocumentKeys(RunWindowKind::Transient), "shell: keys blocked while the march runs");
  f = t.frame(shellIn(RunWindowKind::None, 2.0));
  check(f.track.notice == std::optional<std::string>("Run cancelled."), "shell: the march stopped: notice");
}

// A march submitted behind a live plate run (the transient gate does not refuse it; the plate
// kind outranks it) and cancelled from its panel while the plate is still the live kind: the
// cancel is held, and once the plate run ends the window shows the march already cancelling,
// with its button disabled, and its stop gives the notice. A march that is no longer running
// drops the held cancel, so a later march is not shown cancelling.
void shellTransientCancelBehindPlate() {
  RunShellInput behind = shellIn(RunWindowKind::Plate, 0.0);
  behind.transientRunning = true;
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Plate, 0.0));
    (void)t.frame(behind);
    t.cancelSent(RunWindowKind::Transient, std::nullopt);
    behind.now = 0.3;
    RunShellFrame f = t.frame(behind);
    check(f.track.kind == RunWindowKind::Plate && !f.track.cancelling && !f.track.notice.has_value(),
          "shell: a march's cancel behind a live plate run leaves the plate run as it is");
    f = t.frame(shellIn(RunWindowKind::Transient, 0.7));
    RunWindowFacts facts;
    facts.kind = f.track.kind;
    facts.cancelling = f.track.cancelling;
    const RunWindowView v = runWindowView(facts);
    check(f.track.kind == RunWindowKind::Transient && f.track.cancelling && f.track.visible,
          "shell: the plate run ends: the march shows cancelling, its cancel already sent");
    check(!v.cancelEnabled, "shell: the march's button is disabled after its earlier cancel");
    f = t.frame(shellIn(RunWindowKind::Transient, 0.8));
    check(f.track.cancelling, "shell: still cancelling while the march winds down");
    f = t.frame(shellIn(RunWindowKind::None, 0.9));
    check(f.track.notice == std::optional<std::string>("Run cancelled."),
          "shell: the cancelled march stops: \"Run cancelled.\"");
  }
  {
    RunWindowTracker t;
    behind.now = 0.0;
    (void)t.frame(behind);
    t.cancelSent(RunWindowKind::Transient, std::nullopt);
    (void)t.frame(shellIn(RunWindowKind::Plate, 0.2));  // the march stopped behind the plate run
    RunShellInput again = shellIn(RunWindowKind::Plate, 0.3);
    again.transientRunning = true;  // a new march, submitted behind the same plate run
    (void)t.frame(again);
    const RunShellFrame f = t.frame(shellIn(RunWindowKind::Transient, 0.7));
    check(!f.track.cancelling, "shell: a held transient cancel is dropped once that march stopped");
  }
}

// Lead ruling 53: the one run that can become live while a cancelled march is still stopping is
// the startup plate demo (it starts on the first frame the engine is ready, with no window or
// worker gate). The window then follows the plate run, which is not stopping (its own Cancel, its
// opening delay starting then), the status bar shows the worker's own status, and "Run
// cancelled." comes only once the march has stopped, once.
void shellMarchCancelDisplacedByPlate() {
  RunWindowTracker t;
  (void)t.frame(shellIn(RunWindowKind::Transient, 0.0));
  (void)t.frame(shellIn(RunWindowKind::Transient, 0.6));
  t.cancelSent(RunWindowKind::Transient, std::nullopt);
  RunShellFrame f = t.frame(shellIn(RunWindowKind::Transient, 0.7));
  check(f.track.cancelling && f.track.kind == RunWindowKind::Transient, "ruling 53: the march is cancelling");
  RunShellInput plate = shellIn(RunWindowKind::Plate, 0.8);
  plate.transientRunning = true;  // the cancelled march has not stopped yet
  f = t.frame(plate);
  check(f.track.kind == RunWindowKind::Plate && !f.track.cancelling && !f.track.notice.has_value(),
        "ruling 53: the plate run is shown, not cancelling, and no notice while the march still runs");
  check(!t.engineStatusOverride().has_value(),
        "ruling 53: the status bar shows the worker's status, not Cancelling…, for the plate run");
  check(!f.track.visible && f.hidden, "ruling 53: the plate run's opening delay starts when it is shown");
  plate.now = 1.3;
  f = t.frame(plate);
  check(f.track.visible && !f.hidden && !f.track.notice.has_value(), "ruling 53: the plate run shows after 0.5 s");
  RunWindowFacts facts;
  facts.kind = f.track.kind;
  facts.cancelling = f.track.cancelling;
  const RunWindowView v = runWindowView(facts);
  check(v.cancelEnabled && v.cancelLabel == "Cancel plate", "ruling 53: the plate run keeps its own Cancel");
  RunShellInput stopped = shellIn(RunWindowKind::Plate, 1.4);  // the march published its partial
  f = t.frame(stopped);
  check(f.track.notice == std::optional<std::string>("Run cancelled."),
        "ruling 53: \"Run cancelled.\" once the march has stopped");
  check(f.track.kind == RunWindowKind::Plate && f.track.visible && !f.track.cancelling,
        "ruling 53: the plate run stays shown with the notice");
  check(!withdrawCancelNotice(f.track, "Run cancelled."),
        "ruling 53: the notice is not withdrawn for the plate run that was live before it");
  f = t.frame(shellIn(RunWindowKind::Plate, 1.5));
  check(!f.track.notice.has_value(), "ruling 53: the march's notice comes once");
}

void shellDocumentKeys() {
  RunWindowTracker t;
  check(!t.blocksDocumentKeys(RunWindowKind::None), "keys: idle, nothing held: not blocked");
  for (const RunWindowKind k : {RunWindowKind::Plate, RunWindowKind::Prepare, RunWindowKind::Loop,
                                RunWindowKind::Transient, RunWindowKind::Sweep})
    check(t.blocksDocumentKeys(k), "keys: blocked while a run is live, from its first frame");
}

// Lead ruling 42(b): while a cancelled run stops, the status bar's engine segment says
// "Cancelling…" (the button's text), not the worker's "engine ready"; after the stop it is the
// worker's own status again. On every frame it is shown exactly when the window is cancelling.
void engineSegmentWhileStopping() {
  const std::optional<std::string> cancelling("Cancelling\xE2\x80\xA6");
  {
    RunWindowTracker t;
    check(!t.engineStatusOverride().has_value(), "engine: idle: the worker's status");
    RunShellFrame f = t.frame(shellIn(RunWindowKind::Plate, 0.0));
    f = t.frame(shellIn(RunWindowKind::Plate, 0.6));
    check(!t.engineStatusOverride().has_value(), "engine: a live run: the worker's status");
    t.cancelSent(RunWindowKind::Plate, EngineJobToken{EngineJobKind::Plate, 41});
    check(t.engineStatusOverride() == cancelling,
          "engine: \"Cancelling…\" from the accepted Cancel on, before the next frame");
    for (int i = 0; i < 3; ++i) {
      f = t.frame(shellIn(RunWindowKind::None, 0.7 + 0.1 * i, /*jobLive=*/true));
      check(f.track.cancelling && t.engineStatusOverride() == cancelling,
            "engine: \"Cancelling…\" while the worker still knows the job (the claim is gone)");
    }
    f = t.frame(shellIn(RunWindowKind::None, 1.1, /*jobLive=*/false));
    check(f.track.notice.has_value() && !t.engineStatusOverride().has_value(),
          "engine: the stop is confirmed: the worker's status again");
  }
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Plate, 0.0));
    t.cancelSent(RunWindowKind::Plate, std::nullopt);
    check(!t.engineStatusOverride().has_value(), "engine: a refused plate cancel never says Cancelling");
    (void)t.frame(shellIn(RunWindowKind::None, 0.1));
    check(!t.engineStatusOverride().has_value(), "engine: nor after its notice");
  }
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Sweep, 0.0));
    t.cancelSent(RunWindowKind::Sweep, EngineJobToken{EngineJobKind::Plate, 42});
    RunShellFrame f = t.frame(shellIn(RunWindowKind::None, 0.1, /*jobLive=*/true));
    check(f.track.cancelling && t.engineStatusOverride() == cancelling,
          "engine: a sweep's plate point unwinding says Cancelling");
    f = t.frame(shellIn(RunWindowKind::None, 0.2, /*jobLive=*/false));
    check(!t.engineStatusOverride().has_value(), "engine: the sweep point dropped: the worker's status");
  }
  {
    RunWindowTracker t;
    (void)t.frame(shellIn(RunWindowKind::Transient, 0.0));
    t.cancelSent(RunWindowKind::Transient, std::nullopt);
    RunShellFrame f = t.frame(shellIn(RunWindowKind::Transient, 0.1));
    check(f.track.cancelling && t.engineStatusOverride() == cancelling,
          "engine: a cancelled march still running says Cancelling");
    f = t.frame(shellIn(RunWindowKind::None, 0.2));
    check(f.track.notice.has_value() && !t.engineStatusOverride().has_value(),
          "engine: the march stopped: the worker's status");
  }
  {
    RunWindowTracker t;
    RunShellInput behind = shellIn(RunWindowKind::Plate, 0.0);
    behind.transientRunning = true;
    (void)t.frame(behind);
    t.cancelSent(RunWindowKind::Transient, std::nullopt);
    behind.now = 0.1;
    const RunShellFrame f = t.frame(behind);
    check(!f.track.cancelling && !t.engineStatusOverride().has_value(),
          "engine: a march's cancel held behind a live plate run does not say Cancelling");
  }
}

// A cancel notice gives way to a new run: the status bar shows the run, not the old cancel.
void shellNoticeWithdrawn() {
  RunTrackOutput live;
  live.kind = RunWindowKind::Plate;
  check(withdrawCancelNotice(live, "Run cancelled."), "notice: a live run withdraws \"Run cancelled.\"");
  check(withdrawCancelNotice(live, "Sweep cancelled."), "notice: a live run withdraws \"Sweep cancelled.\"");
  check(!withdrawCancelNotice(live, "Undid Delete condenser in Builder"),
        "notice: another notice is left alone");
  check(!withdrawCancelNotice(live, ""), "notice: nothing to withdraw");
  RunTrackOutput idle;
  check(!withdrawCancelNotice(idle, "Run cancelled."), "notice: kept while nothing is live");
  RunTrackOutput cancelling = live;
  cancelling.cancelling = true;
  check(!withdrawCancelNotice(cancelling, "Run cancelled."), "notice: kept while cancelling");
  // Through the tracker: cancel, the notice, an idle frame keeps it, the next run withdraws it.
  RunWindowTracker t;
  (void)t.frame(shellIn(RunWindowKind::Plate, 0.0));
  t.cancelSent(RunWindowKind::Plate, std::nullopt);
  const RunShellFrame confirm = t.frame(shellIn(RunWindowKind::None, 0.1));
  const std::string notice = confirm.track.notice.value_or("");
  check(!withdrawCancelNotice(confirm.track, notice), "notice: not withdrawn on the frame it is posted");
  check(!withdrawCancelNotice(t.frame(shellIn(RunWindowKind::None, 0.2)).track, notice),
        "notice: not withdrawn while idle");
  check(withdrawCancelNotice(t.frame(shellIn(RunWindowKind::Plate, 0.3)).track, notice),
        "notice: withdrawn on the first frame of the next run (before its window opens)");
  // Two runs overlap: a march is live behind the plate run when the plate's stop is confirmed.
  // The notice stays: the march was live before it, so it is not the next run.
  RunWindowTracker overlap;
  const EngineJobToken plate{EngineJobKind::Plate, 41};
  (void)overlap.frame(shellIn(RunWindowKind::Plate, 0.0));
  (void)overlap.frame(shellIn(RunWindowKind::Plate, 0.5));
  overlap.cancelSent(RunWindowKind::Plate, plate);
  RunShellInput march = shellIn(RunWindowKind::Transient, 0.7, /*jobLive=*/false);
  const RunShellFrame posted = overlap.frame(march);
  check(posted.track.notice == std::optional<std::string>("Run cancelled."),
        "notice: the plate stop is confirmed while a march is live");
  march.now = 0.8;
  check(!withdrawCancelNotice(overlap.frame(march).track, "Run cancelled."),
        "notice: kept on the next frame while the march that was already live runs on");
  (void)overlap.frame(shellIn(RunWindowKind::None, 1.0));
  check(withdrawCancelNotice(overlap.frame(shellIn(RunWindowKind::Plate, 1.1)).track, "Run cancelled."),
        "notice: withdrawn for a run started after the overlap ended");
}

}  // namespace

int main() {
  titlesAndButtons();
  stageLine();
  detailLine();
  planBar();
  multiSolveBar();
  stageAloneWithoutSolve();  // lead ruling 49
  transientAndSweepBar();
  measuredBar();
  cancellingKeepsFacts();
  notices();
  liveKind();
  trackerOpening();
  trackerPlateCancel();
  trackerTransientAndSweep();
  shellHiddenWhilePrompt();
  shellStoppingHeldUntilDropped();
  shellRefusedAndSweep();
  shellTransientPanelCancel();
  shellTransientCancelBehindPlate();
  shellMarchCancelDisplacedByPlate();  // lead ruling 53
  shellDocumentKeys();
  shellNoticeWithdrawn();
  engineSegmentWhileStopping();
  if (failures != 0) {
    std::fprintf(stderr, "run_window_model_test: %d failure(s)\n", failures);
    return 1;
  }
  std::printf("run_window_model_test: ok\n");
  return 0;
}
