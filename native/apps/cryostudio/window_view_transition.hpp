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

/// First sight of a view is a mount, not a synthetic transition from Builder. This distinction
/// preserves startup staging such as `--cam`; subsequent real entries apply camera policy.
WindowViewTransitionPlan planWindowViewTransition(
    std::optional<cryo::app::AppView> mountedView, cryo::app::AppView requestedView,
    bool persistCamera, bool plateView3d);

}  // namespace cryostudio
