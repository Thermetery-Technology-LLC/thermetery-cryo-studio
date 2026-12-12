// ============================================================================================
// ui/run_window_model.cpp — see run_window_model.hpp.
// ============================================================================================
#include "ui/run_window_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace cryostudio::ui {

namespace {

// A UTF-8 middle dot is written as \xC2\xB7 and always followed by a space in the formats below,
// so the hex escape cannot swallow a following hex digit.
constexpr const char* kCancelling = "Cancelling\xE2\x80\xA6";

std::string upperFirst(std::string text) {
  if (!text.empty() && text[0] >= 'a' && text[0] <= 'z') {
    text[0] = static_cast<char>(text[0] - 'a' + 'A');
  }
  return text;
}

const char* titleOf(RunWindowKind kind) {
  switch (kind) {
    case RunWindowKind::None: return "";
    case RunWindowKind::Plate: return "Solving plate";
    case RunWindowKind::Prepare: return "Preparing plate";
    case RunWindowKind::Loop: return "Solving loop";
    case RunWindowKind::Transient: return "Transient march";
    case RunWindowKind::Sweep: return "Sweep";
  }
  return "";
}

std::string cancelLabelOf(const RunWindowFacts& facts) {
  switch (facts.kind) {
    case RunWindowKind::None: return "";
    case RunWindowKind::Plate:
    case RunWindowKind::Prepare: return "Cancel plate";
    case RunWindowKind::Loop: return "Cancel loop";
    case RunWindowKind::Transient: return "Cancel march";
    case RunWindowKind::Sweep:
      return facts.sweepCancelLabel.empty() ? std::string("Cancel sweep") : facts.sweepCancelLabel;
  }
  return "";
}

/// floor(100 x) as a whole percent. The 1e-9 keeps 0.29 (100 * 0.29 is 28.999999999999996 in
/// binary) at 29.
int wholePercent(double x) { return static_cast<int>(std::floor(100.0 * x + 1e-9)); }

/// A value in [0, kRunWindowMaxShownFraction]; NaN reads as 0.
double shownFraction(double value) {
  if (!std::isfinite(value)) return 0.0;
  return std::min(std::max(value, 0.0), kRunWindowMaxShownFraction);
}

std::string percentOverlay(double shown) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%d%%", wholePercent(shown));
  return buf;
}

}  // namespace

RunWindowKind liveRunKind(bool plateRunning, bool preparing, bool activeIsLoop, bool sweepActive,
                          bool transientRunning) noexcept {
  if (plateRunning && preparing) return RunWindowKind::Prepare;
  if (plateRunning && activeIsLoop) return RunWindowKind::Loop;
  if (plateRunning) return RunWindowKind::Plate;
  if (sweepActive) return RunWindowKind::Sweep;
  if (transientRunning) return RunWindowKind::Transient;
  return RunWindowKind::None;
}

RunWindowView runWindowView(const RunWindowFacts& facts) {
  RunWindowView view;
  view.title = titleOf(facts.kind);
  view.cancelLabel = cancelLabelOf(facts);
  if (facts.kind == RunWindowKind::None) {
    view.cancelEnabled = false;
    return view;
  }
  if (facts.cancelling) {
    view.cancelLabel = kCancelling;
    view.cancelEnabled = false;
  }

  // Stage line.
  if (facts.kind == RunWindowKind::Sweep) {
    view.stage = facts.sweepHeadline.empty() ? std::string("Starting") : facts.sweepHeadline;
  } else {
    view.stage = facts.note.empty() ? std::string("Starting") : upperFirst(facts.note);
  }

  // Bar and overlay.
  switch (facts.kind) {
    case RunWindowKind::None: break;
    case RunWindowKind::Plate:
    case RunWindowKind::Prepare:
    case RunWindowKind::Loop:
      // The solve in progress, from its first report on. A run with several solves names the
      // solve and starts again with each one; no report, no bar.
      if (facts.solve.has_value()) {
        const double shown = shownFraction(facts.solve->fraction);
        view.fraction = static_cast<float>(shown);
        if (facts.solve->singleSolve) {
          view.overlay = percentOverlay(shown);
        } else {
          char buf[64];
          std::snprintf(buf, sizeof buf, "Solve %lld \xC2\xB7 %d%%",
                        static_cast<long long>(facts.solve->solveIndex), wholePercent(shown));
          view.overlay = buf;
        }
      }
      break;
    case RunWindowKind::Transient:
      if (facts.pct.has_value() && std::isfinite(*facts.pct)) {
        const double shown = shownFraction(*facts.pct / 100.0);
        view.fraction = static_cast<float>(shown);
        view.overlay = percentOverlay(shown);
      }
      break;
    case RunWindowKind::Sweep:
      if (facts.total > 0) {
        const std::size_t settled = std::min(facts.settled, facts.total);
        view.fraction = static_cast<float>(static_cast<double>(settled) /
                                           static_cast<double>(facts.total));
        char buf[64];
        std::snprintf(buf, sizeof buf, "%zu of %zu", settled, facts.total);
        view.overlay = buf;
      }
      break;
  }

  // Detail line: the solve in progress, as measured.
  if (facts.solve.has_value() && std::isfinite(facts.solve->residual)) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "Iteration %lld \xC2\xB7 residual %.1e \xC2\xB7 target %.0e",
                  static_cast<long long>(facts.solve->iteration), facts.solve->residual,
                  facts.solve->tolerance);
    view.detail = buf;
  }
  return view;
}

float measuredBarValue(double fraction) noexcept {
  if (std::isnan(fraction)) return 0.0f;
  return static_cast<float>(std::min(std::max(fraction, 0.0), 1.0));
}

std::string runCancelledNotice(RunWindowKind kind) {
  return kind == RunWindowKind::Sweep ? "Sweep cancelled." : "Run cancelled.";
}

void RunWindowTracker::cancelDispatched(RunWindowKind kind, bool waitForStop) {
  if (kind == RunWindowKind::None) return;
  cancelling_ = true;
  cancelKind_ = kind;
  waitForStop_ = waitForStop;
}

RunTrackOutput RunWindowTracker::step(const RunTrackInput& in) {
  RunTrackOutput out;
  if (cancelling_) {
    const bool stopped = waitForStop_ ? !in.stoppingLive : in.live != cancelKind_;
    if (!stopped) {
      out.kind = cancelKind_;
      out.visible = true;
      out.cancelling = true;
      return out;
    }
    out.notice = runCancelledNotice(cancelKind_);
    cancelling_ = false;
    waitForStop_ = false;
    cancelKind_ = RunWindowKind::None;
    // Whatever is live now is a run the window has not shown: its delay starts here. It was
    // live before this notice, so the notice is not withdrawn for it.
    tracking_ = in.live != RunWindowKind::None;
    carriedOver_ = tracking_;
    since_ = in.now;
    return out;
  }
  if (in.live == RunWindowKind::None) {
    tracking_ = false;
    carriedOver_ = false;
    return out;
  }
  if (!tracking_) {
    tracking_ = true;
    since_ = in.now;
  }
  out.kind = in.live;
  out.visible = in.now - since_ >= kRunWindowOpeningDelayS;
  out.carriedOver = carriedOver_;
  return out;
}

RunShellFrame RunWindowTracker::frame(const RunShellInput& in) {
  const bool stoppingLive = stopping_.has_value() && in.stoppingJobLive;
  if (!in.transientRunning) {
    transientCancelPending_ = false;
  } else if (transientCancelPending_ && in.live == RunWindowKind::Transient && !cancelling_) {
    transientCancelPending_ = false;
    cancelDispatched(RunWindowKind::Transient, /*waitForStop=*/false);
  }
  // Lead ruling 53: a run that outranks the march (the startup plate demo, which starts on the
  // first frame the engine is ready) became live while a cancelled march is still running. That
  // run is not stopping: the window follows it, with its own Cancel and its own opening delay
  // (it was live before any notice), and "Run cancelled." waits until the march has stopped.
  if (cancelling_ && cancelKind_ == RunWindowKind::Transient && in.transientRunning &&
      in.live != RunWindowKind::None && in.live != RunWindowKind::Transient) {
    cancelling_ = false;
    waitForStop_ = false;
    cancelKind_ = RunWindowKind::None;
    transientNoticeHeld_ = true;
    tracking_ = true;
    carriedOver_ = true;
    since_ = in.now;
  }
  RunShellFrame out;
  out.track = step({in.live, stoppingLive, in.now});
  if (transientNoticeHeld_ && !in.transientRunning) {
    transientNoticeHeld_ = false;
    if (!out.track.notice.has_value()) out.track.notice = runCancelledNotice(RunWindowKind::Transient);
  }
  if (!stoppingLive) stopping_.reset();
  out.hidden = !out.track.visible || in.sessionBusy || in.recoveryPending;
  return out;
}

void RunWindowTracker::cancelSent(RunWindowKind kind,
                                  std::optional<cryo::app::EngineJobToken> acceptedToken) {
  switch (kind) {
    case RunWindowKind::None:
      return;
    case RunWindowKind::Plate:
    case RunWindowKind::Prepare:
    case RunWindowKind::Loop:
      stopping_ = acceptedToken;
      cancelDispatched(kind, /*waitForStop=*/true);
      return;
    case RunWindowKind::Sweep:
      stopping_ = acceptedToken;
      cancelDispatched(kind, /*waitForStop=*/acceptedToken.has_value());
      return;
    case RunWindowKind::Transient:
      // Taken by the next frame() on which the march is the live kind.
      if (!(cancelling_ && cancelKind_ == RunWindowKind::Transient)) transientCancelPending_ = true;
      return;
  }
}

bool RunWindowTracker::blocksDocumentKeys(RunWindowKind live) const noexcept {
  return live != RunWindowKind::None || stopping_.has_value();
}

std::optional<std::string> RunWindowTracker::engineStatusOverride() const {
  if (!cancelling_) return std::nullopt;
  // A refused plate-family cancel holds nothing and is confirmed on the next frame.
  if (waitForStop_ && !stopping_.has_value()) return std::nullopt;
  return std::string(kCancelling);
}

bool withdrawCancelNotice(const RunTrackOutput& track, const std::string& notice) {
  return track.kind != RunWindowKind::None && !track.cancelling && !track.carriedOver &&
         (notice == runCancelledNotice(RunWindowKind::Plate) ||
          notice == runCancelledNotice(RunWindowKind::Sweep));
}

}  // namespace cryostudio::ui
