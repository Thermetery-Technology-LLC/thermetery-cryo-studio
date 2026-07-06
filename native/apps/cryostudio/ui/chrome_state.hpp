// ============================================================================================
// ui/chrome_state.hpp — shell-chrome contract (N5.2). [F]-owned.
//
// Shared state + action surface between the shell (main.cpp) and the chrome bars
// (ui/top_bar.*, ui/status_bar.*). Mirrors the web chrome's store slice:
//
//   EngineStatus <-> appStore.workerStatus ('booting' | 'ready' | 'busy' | 'error') — the
//   native mapping is: Booting = submitBoot() issued, takeFluids() not yet returned;
//   Ready = BootDone.ok; Busy = a solve is in flight (SolverThread::busy() or
//   AppState.cycleRunning); Error = BootDone !ok (incl. the COOLPROP-off build's
//   "rebuild with CRYO_BUILD_COOLPROP=ON" message in engineError).
//
//   ChromeState.loadError/loadErrorUntil <-> TopBar's transient load-error banner: shown
//   until ImGui::GetTime() passes loadErrorUntil (the web auto-dismisses after 6 s). Display
//   timing only — never feeds solver state (determinism policy is untouched).
//
// The bars READ cryo::app::AppState (view / cycleRunning / cycleStale / compileErrors /
// cycleResult / fluids) and WRITE only through it (setView) or through ChromeActions — all
// solve/save/load side effects stay in the shell, exactly like the web components dispatch
// store actions. The bars never touch SolverThread or the filesystem directly.
// ============================================================================================
#pragma once

#include <functional>
#include <string>

#include "cryo/app/app_state.hpp"  // cryo::app::AppState (the store mirror the bars read)

namespace cryostudio::ui {

/// appStore.workerStatus mirror. Labels (status_bar): "engine booting…" / "engine ready" /
/// "solving…" / "engine error" — byte-for-byte the web STATUS_LABEL strings.
enum class EngineStatus { Booting, Ready, Busy, Error };

/// Transient chrome state owned by the shell's ShellState; mutated by the bars.
struct ChromeState {
  EngineStatus engineStatus{EngineStatus::Booting};
  std::string engineError;     ///< workerError analogue; shown by status_bar when Error
  std::string loadError;       ///< TopBar banner text; empty = no banner
  double loadErrorUntil{0.0};  ///< ImGui::GetTime() deadline for the 6 s auto-dismiss
};

/// Shell-provided actions the top bar invokes (web: store actions / file input handlers).
struct ChromeActions {
  std::function<void()> onRun;         ///< runCycle analogue (disabled unless Ready && !running)
  std::function<void()> onSaveDesign;  ///< native save dialog + AppState::serializeDesign
  std::function<void()> onLoadDesign;  ///< native open dialog + AppState::loadDesign
  std::function<void(const std::string& demoId)> onLoadDemo;  ///< TopBar.loadDemo(demoId)
};

// Draw the top chrome band (brand, view tabs, Demos dropdown, Save/Load, Run + spinner,
// transient load-error banner). Mutates app.view on tab click. ui/top_bar.cpp.
void drawTopBar(cryo::app::AppState& app, ChromeState& chrome, const ChromeActions& actions);

// Draw the bottom status band (engine dot + label, compile-error count that jumps to Builder,
// solve-failed text, KPI chips with the stale asterisk). ui/status_bar.cpp.
void drawStatusBar(cryo::app::AppState& app, ChromeState& chrome);

}  // namespace cryostudio::ui
