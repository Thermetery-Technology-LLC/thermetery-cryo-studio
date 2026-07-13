// ============================================================================================
// window_view_transition_test.cpp — exhaustive view registry and lifecycle policy gate.
// ============================================================================================
#include <array>
#include <cstdio>
#include <optional>
#include <set>
#include <string>

#include "ui/view_registry.hpp"
#include "window_view_transition.hpp"

namespace {

using cryo::app::AppView;
using cryostudio::WindowViewAction;
using cryostudio::WindowViewTransitionPlan;

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

constexpr std::array<AppView, 4> kViews{
    AppView::Builder, AppView::Workshop, AppView::Platelab, AppView::Results};

bool hasAction(const WindowViewTransitionPlan& plan, WindowViewAction wanted) {
  for (std::size_t i = 0; i < plan.actionCount; ++i) {
    if (plan.actions[i] == wanted) return true;
  }
  return false;
}

void registryContract() {
  const auto& registry = cryostudio::ui::viewRegistry();
  check(registry.size() == kViews.size(), "view registry is exhaustive");
  const std::array<const char*, 4> labels{"Builder", "Workshop", "Plate Lab", "Results"};
  std::set<std::string> keys;
  for (std::size_t i = 0; i < registry.size(); ++i) {
    check(registry[i].view == kViews[i], "view registry preserves canonical tab order");
    check(std::string(registry[i].tabLabel) == labels[i],
          "view registry preserves byte-exact tab labels");
    check(std::string(registry[i].stableKey) == cryo::app::toString(registry[i].view),
          "stable dock key matches the AppView serialization key");
    check(std::string(registry[i].windowTitle) == labels[i],
          "dock window title remains byte-pinned");
    keys.insert(registry[i].stableKey);
    check(&cryostudio::ui::viewDescriptor(registry[i].view) == &registry[i],
          "view lookup returns its registry descriptor");
  }
  check(keys.size() == registry.size(), "stable view keys are unique");
}

void firstMountPreservesStaging() {
  for (AppView view : kViews) {
    const WindowViewTransitionPlan plan = cryostudio::planWindowViewTransition(
        std::nullopt, view, /*persistCamera=*/false, /*plateView3d=*/true);
    check(plan.changed, "first sight records the mounted view");
    check(plan.actionCount == 0,
          "first sight preserves startup staging without synthetic lifecycle actions");
  }
}

void transitionMatrix() {
  for (AppView from : kViews) {
    for (AppView to : kViews) {
      for (bool persist : {false, true}) {
        for (bool view3d : {false, true}) {
          const WindowViewTransitionPlan plan =
              cryostudio::planWindowViewTransition(from, to, persist, view3d);
          const bool changed = from != to;
          check(plan.changed == changed, "same-view transition is a no-op");
          check(hasAction(plan, WindowViewAction::UnmountBuilder) ==
                    (changed && from == AppView::Builder),
                "Builder exit policy is exhaustive");
          check(hasAction(plan, WindowViewAction::UnmountPlateLab) ==
                    (changed && from == AppView::Platelab),
                "Plate Lab exit policy is exhaustive");
          check(hasAction(plan, WindowViewAction::UnmountWorkshop) ==
                    (changed && from == AppView::Workshop),
                "Workshop exit policy is exhaustive");
          check(hasAction(plan, WindowViewAction::ResetPlateCamera) ==
                    (changed && to == AppView::Platelab && !persist),
                "Plate Lab entry camera policy is exhaustive");
          check(hasAction(plan, WindowViewAction::RefreshPlateViewport) ==
                    (changed && to == AppView::Platelab && !persist && view3d),
                "Plate viewport refresh is limited to reset 3D entries");
          check(hasAction(plan, WindowViewAction::ResetWorkshopCamera) ==
                    (changed && to == AppView::Workshop && !persist),
                "Workshop entry camera policy is exhaustive");
        }
      }
    }
  }
}

void leaveFirstOrdering() {
  const WindowViewTransitionPlan plan = cryostudio::planWindowViewTransition(
      AppView::Workshop, AppView::Platelab, /*persistCamera=*/false,
      /*plateView3d=*/true);
  check(plan.actionCount == 3, "Workshop to 3D Plate Lab has exactly three lifecycle actions");
  if (plan.actionCount == 3) {
    check(plan.actions[0] == WindowViewAction::UnmountWorkshop,
          "Workshop writeback unmount is first");
    check(plan.actions[1] == WindowViewAction::ResetPlateCamera,
          "Plate camera reset follows the leaving-view flush");
    check(plan.actions[2] == WindowViewAction::RefreshPlateViewport,
          "Plate viewport refresh is last");
  }
}

}  // namespace

int main() {
  registryContract();
  firstMountPreservesStaging();
  transitionMatrix();
  leaveFirstOrdering();
  return failures == 0 ? 0 : 1;
}
