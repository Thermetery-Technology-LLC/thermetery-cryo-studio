// ============================================================================================
// window_view_transition.cpp — pure native view enter/exit policy.
// ============================================================================================
#include "window_view_transition.hpp"

namespace cryostudio {

WindowViewTransitionPlan planWindowViewTransition(
    std::optional<cryo::app::AppView> mountedView, cryo::app::AppView requestedView,
    bool persistCamera, bool plateView3d) {
  WindowViewTransitionPlan plan;
  if (!mountedView.has_value()) {
    plan.changed = true;
    return plan;
  }
  if (*mountedView == requestedView) return plan;

  plan.changed = true;
  const auto add = [&plan](WindowViewAction action) {
    plan.actions[plan.actionCount++] = action;
  };

  // Leave-first ordering is part of the policy: Workshop must publish pending route writes
  // before the entering view reads the graph or refreshes derived presentation.
  if (*mountedView == cryo::app::AppView::Workshop) add(WindowViewAction::UnmountWorkshop);
  if (*mountedView == cryo::app::AppView::Builder) add(WindowViewAction::UnmountBuilder);
  if (*mountedView == cryo::app::AppView::Platelab) add(WindowViewAction::UnmountPlateLab);
  if (requestedView == cryo::app::AppView::Platelab && !persistCamera) {
    add(WindowViewAction::ResetPlateCamera);
    if (plateView3d) add(WindowViewAction::RefreshPlateViewport);
  }
  if (requestedView == cryo::app::AppView::Workshop && !persistCamera) {
    add(WindowViewAction::ResetWorkshopCamera);
  }
  return plan;
}

TransientWindowFramePlan planTransientWindowFrame(
    cryo::app::AppView activeView, bool requestedOpen, bool windowWasOpen) {
  if (!requestedOpen) return {};

  if (activeView != cryo::app::AppView::Platelab) {
    // Preserve the logical-open latch, but do not call ImGui::Begin while Plate Lab's dockspace is
    // absent. That leaves the persisted DockId untouched until its owner workspace returns.
    return TransientWindowFramePlan{
        .draw = false,
        .seedDraft = false,
        .windowWasOpenAfterFrame = windowWasOpen,
    };
  }

  return TransientWindowFramePlan{
      .draw = true,
      .seedDraft = !windowWasOpen,
      .windowWasOpenAfterFrame = true,
  };
}

}  // namespace cryostudio
