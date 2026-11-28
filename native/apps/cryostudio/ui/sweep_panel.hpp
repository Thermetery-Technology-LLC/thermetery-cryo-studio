// ============================================================================================
// ui/sweep_panel.hpp — the Sweep window (E18 2E.6, spec 2E build step 6), opened from
// Simulate > Sweep…: the form with the node picker, the progress with Cancel, the table, the
// plot and Export CSV.
//
// Drawing only. Every decision and every text comes from ui/sweep_panel_model.hpp (ctest
// cryostudio::sweep_panel_model). The window never runs a point itself: Run, Cancel and Export
// are the shell's actions, which call WindowAsyncController::beginSweep / cancelSweep and write
// the model's CSV (window_app.cpp).
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>

#include "sweep_panel_model.hpp"

namespace cryo::app {
class AppState;
}  // namespace cryo::app

namespace cryostudio::ui {

struct SweepWindowState {
  bool open{false};
  bool seeded{false};  ///< the form was filled from the design (first open)
  SweepForm form;
  SweepRefusalCache refusals;
  std::string plotMetric;
  /// The refusal the last Run got from beginSweep (empty once a sweep started).
  std::string runRefusal;
};

struct SweepWindowActions {
  std::function<void(const SweepPlan&)> run;
  std::function<void()> cancel;
  std::function<void()> exportCsv;
};

/// Draw the window while state.open. `sweep` is the controller's current or last sweep.
void drawSweepWindow(const cryo::app::AppState& app, const std::optional<SweepRunner>& sweep,
                     SweepWindowState& state, const SweepWindowActions& actions);

}  // namespace cryostudio::ui
