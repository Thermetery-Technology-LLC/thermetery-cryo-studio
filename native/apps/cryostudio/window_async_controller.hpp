// ============================================================================================
// window_async_controller.hpp — window-side async engine orchestration without GLFW/ImGui/Vulkan.
//
// The native shell polls SolverThread once per frame, but generation/revision acceptance belongs
// to AppState and navigation intent belongs to the run invocation. This controller joins those
// policies behind value-shaped events/effects so the frame loop remains an adapter and the full
// transition order is directly testable without a window or a worker thread.
// ============================================================================================
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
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
};

class WindowAsyncController {
 public:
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
  WindowAsyncEffects advance(
      cryo::app::AppState& app, WindowAsyncEvents events,
      std::function<void()> beforeStartupCycleRun = {});

 private:
  CycleCompletionPolicy cycleCompletion_;
  WindowStartupRun startupRun_{WindowStartupRun::None};
};

}  // namespace cryostudio
