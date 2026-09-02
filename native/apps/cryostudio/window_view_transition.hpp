// ============================================================================================
// window_view_transition.hpp — pure component-lifecycle plan for native view changes.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <optional>

#include "cryo/app/app_state.hpp"

namespace cryostudio {

enum class WindowViewAction {
  UnmountWorkshop,
  UnmountBuilder,
  UnmountPlateLab,
  ResetPlateCamera,
  RefreshPlateViewport,
  ResetWorkshopCamera,
};

struct WindowViewTransitionPlan {
  bool changed{false};
  std::array<WindowViewAction, 6> actions{};
  std::size_t actionCount{0};
};

/// Per-frame visibility/lifecycle policy for the Transient Load auxiliary window. It belongs to
/// Plate Lab's dockspace even though its open bit is session-global. While another workspace is
/// active the window must not be submitted to Dear ImGui: submitting it without its owner
/// dockspace causes ImGui to detach it and surface it as a floating window.
struct TransientWindowFramePlan {
  bool draw{false};
  bool seedDraft{false};
  bool windowWasOpenAfterFrame{false};
};

/// First sight of a view is a mount, not a synthetic transition from Builder. This distinction
/// preserves startup staging such as `--cam`; subsequent real entries apply camera policy.
WindowViewTransitionPlan planWindowViewTransition(
    std::optional<cryo::app::AppView> mountedView, cryo::app::AppView requestedView,
    bool persistCamera, bool plateView3d);

/// Keep the logical-open latch alive while Plate Lab is hidden so returning to Plate Lab resumes
/// the same docked window without treating the workspace round-trip as a close/reopen cycle.
TransientWindowFramePlan planTransientWindowFrame(
    cryo::app::AppView activeView, bool requestedOpen, bool windowWasOpen);

}  // namespace cryostudio
