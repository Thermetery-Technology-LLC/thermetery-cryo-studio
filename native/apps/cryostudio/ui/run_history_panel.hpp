// ============================================================================================
// ui/run_history_panel.hpp — the run-history section (E18 2E.4, spec 2E "Recording and UI").
//
// A collapsing "Run history" section: status chip, label, time, headline metrics, Δ to the
// baseline, and Pin / Unpin, Rename and Delete; a sweep collapses into one group row. Plate Lab
// draws the plate rows below its warning list (ui/platelab/results_panel.cpp) and the Results
// view draws the cycle rows (ui/results_view.cpp). Everything that decides or formats lives in
// run_history_panel_model.hpp; this TU only draws it and forwards the clicked action.
//
// The history belongs to the shell (ShellState::runHistory, 2E.3), not to AppState, so the two
// embedding panels, whose signatures stay as they are, reach it through a binding: the shell
// constructs one RunHistoryPanelBinding for the window's life, and drawRunHistory(app, kind)
// draws nothing when none is bound (headless code never binds one).
//
// No action is a design-document edit: each one writes the '<design>.cryoruns' sidecar through
// RunHistorySession (when the design has a path) and leaves the design, its modified state and
// its undo stack alone. Edit > Undo does not undo a pin, rename or delete.
// ============================================================================================
#pragma once

#include <optional>
#include <set>
#include <string>

#include "cryo/app/run_record.hpp"

namespace cryo::app {
class AppState;
}  // namespace cryo::app

namespace cryostudio {
class RunHistorySession;
class RunFingerprintCache;
}  // namespace cryostudio

namespace cryostudio::ui {

/// Per-panel UI state (one for the plate rows, one for the cycle rows).
struct RunHistoryPanelState {
  std::set<std::string> expandedSweeps;
  std::optional<std::string> renamingId;
  /// Pre-filled through runLabelEditPrefill, so a label longer than the buffer is cut on a
  /// UTF-8 boundary.
  char renameBuffer[512]{};
  bool focusRename{false};
  std::optional<std::string> confirmDeleteId;  ///< A record id or a sweepId.
};

struct RunHistoryPanelContext {
  RunHistorySession& session;
  RunFingerprintCache& fingerprints;
  RunHistoryPanelState& plate;
  RunHistoryPanelState& cycle;
};

/// Draw the history rows of `kind` into the current window, as a collapsing section.
void drawRunHistory(const cryo::app::AppState& app, cryo::app::RunKind kind,
                    RunHistoryPanelContext& context);

/// The same, through the bound context; draws nothing when none is bound.
void drawRunHistory(const cryo::app::AppState& app, cryo::app::RunKind kind);

/// Binds `context` for drawRunHistory(app, kind) while it lives (restores the previous binding
/// when destroyed).
class RunHistoryPanelBinding {
 public:
  explicit RunHistoryPanelBinding(RunHistoryPanelContext& context);
  ~RunHistoryPanelBinding();
  RunHistoryPanelBinding(const RunHistoryPanelBinding&) = delete;
  RunHistoryPanelBinding& operator=(const RunHistoryPanelBinding&) = delete;

 private:
  RunHistoryPanelContext* previous_;
};

}  // namespace cryostudio::ui
