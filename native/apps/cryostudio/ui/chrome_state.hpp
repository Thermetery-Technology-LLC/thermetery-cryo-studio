// ============================================================================================
// ui/chrome_state.hpp — shell-chrome contract (N5.2). [F]-owned.
//
// Shared state + action surface between the shell (window_app.cpp) and the chrome bars
// (ui/top_bar.*, ui/status_bar.*). Mirrors the web chrome's store slice:
//
//   Worker status/error come directly from AppState's EngineCoordinator, matching web
//   selectWorkerStatus + workerError. ChromeState owns presentation-transient state only.
//
//   ChromeState.loadError/loadErrorUntil <-> TopBar's transient load-error banner: shown
//   until ImGui::GetTime() passes loadErrorUntil (the web auto-dismisses after 6 s). Display
//   timing only — never feeds solver state (determinism policy is untouched).
//
//   ChromeState.undoNotice/undoNoticeUntil <-> TopBar's transient undo notice (E17 1B.5): "Undid
//   <step> in <view>" shown beside the loadError banner when an undo or redo acted on a step made
//   in another view, until ImGui::GetTime() passes undoNoticeUntil (4 s). Same rule: display
//   timing only, never read by AppState, the history or the solver.
//
// The bars READ cryo::app::AppState (view / derived cycleRunning() / cycleStale / compileErrors /
// cycleResult / fluids) and WRITE only through it (setView) or through ChromeActions — all
// solve/save/load side effects stay in the shell, exactly like the web components dispatch
// store actions. The bars never touch SolverThread or the filesystem directly.
// ============================================================================================
#pragma once

#include <functional>
#include <string>

#include "cryo/app/app_state.hpp"  // cryo::app::AppState (the store mirror the bars read)

namespace cryostudio::ui {

/// Transient chrome state owned by the shell's ShellState; mutated by the bars.
struct ChromeState {
  std::string loadError;       ///< TopBar banner text; empty = no banner
  double loadErrorUntil{0.0};  ///< ImGui::GetTime() deadline for the 6 s auto-dismiss
  std::string undoNotice;       ///< TopBar undo notice text; empty = none (E17 1B.5)
  double undoNoticeUntil{0.0};  ///< ImGui::GetTime() deadline for the 4 s auto-dismiss
};

/// Shell-provided actions the top bar invokes (web: store actions / file input handlers).
struct ChromeActions {
  std::function<void()> onRun;         ///< runCycle analogue (disabled unless Ready && !running)
  std::function<void()> onSaveDesign;  ///< Save: the current path, else the save dialog
  std::function<void()> onLoadDesign;  ///< Open: queues PendingAction::Open (prompt, then dialog)
  std::function<void(const std::string& demoId)> onLoadDemo;  ///< TopBar.loadDemo(demoId)
  // E17 1A.2 (spec 1A): the File menu's document actions and the modified marker.
  std::function<void()> onNewDesign;     ///< New: queues PendingAction::New
  std::function<void()> onSaveDesignAs;  ///< Save As: always the save dialog
  std::function<void(const std::string& path)> onOpenRecent;  ///< queues OpenRecent (1A.3 menu)
  bool modified{false};  ///< unsaved changes: the top bar shows 'Save*'
};

// Draw the top chrome band (brand, view tabs, Demos dropdown, Save/Load, Run + spinner,
// transient load-error banner). Mutates app.view on tab click. ui/top_bar.cpp.
void drawTopBar(cryo::app::AppState& app, ChromeState& chrome, const ChromeActions& actions);

// Draw the bottom status band (engine dot + label, compile-error count that jumps to Builder,
// solve-failed text, KPI chips with the stale asterisk). ui/status_bar.cpp.
void drawStatusBar(cryo::app::AppState& app);

}  // namespace cryostudio::ui
