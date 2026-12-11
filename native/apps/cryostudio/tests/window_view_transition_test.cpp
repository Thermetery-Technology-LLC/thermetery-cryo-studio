// ============================================================================================
// window_view_transition_test.cpp — exhaustive view registry and lifecycle policy gate.
// ============================================================================================
#include <array>
#include <cstdio>
#include <optional>
#include <set>
#include <string>

#include <imgui.h>
#include <imgui_internal.h>

#include "ui/chrome_state.hpp"
#include "ui/view_registry.hpp"
#include "window_view_transition.hpp"

namespace {

using cryo::app::AppView;
using cryostudio::TransientWindowFramePlan;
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
  const std::array<const char*, 4> labels{"Builder", "Workshop", "Plate Lab", "Cycle results"};
  const std::array<const char*, 4> dockTitles{"Builder", "Workshop", "Plate Lab", "Results"};
  std::set<std::string> keys;
  for (std::size_t i = 0; i < registry.size(); ++i) {
    check(registry[i].view == kViews[i], "view registry preserves canonical tab order");
    check(std::string(registry[i].tabLabel) == labels[i],
          "view registry preserves byte-exact tab labels");
    check(std::string(registry[i].stableKey) == cryo::app::toString(registry[i].view),
          "stable dock key matches the AppView serialization key");
    check(std::string(registry[i].windowTitle) == dockTitles[i],
          "dock window title remains byte-pinned");
    keys.insert(registry[i].stableKey);
    check(&cryostudio::ui::viewDescriptor(registry[i].view) == &registry[i],
          "view lookup returns its registry descriptor");
  }
  check(keys.size() == registry.size(), "stable view keys are unique");
}

void workspaceHeaderContract() {
  using cryo::app::EngineAvailability;
  using cryo::app::EngineJobKind;
  using cryo::app::EngineJobToken;
  cryo::app::AppState app;
  app.engineCoordinator.availability = EngineAvailability::Ready;
  cryostudio::ui::ChromeActions actions;
  actions.documentName = std::string(200, 'A');
  actions.modified = true;
  std::string invoked;
  actions.onRunPlate = [&] { invoked += "plate"; };
  actions.onRunCycle = [&] { invoked += "cycle"; };
  actions.onCancelPlate = [&] { invoked += "cancel"; };

  // Render the actual header with ImGui's in-memory input queue. No OS window, GPU or solver.
  ImGui::CreateContext();
  auto& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = ImVec2(1280, 800);
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
  const auto frame = [&] {
    ImGui::NewFrame();
    cryostudio::ui::drawTopBar(app, actions);
    ImGui::Render();
  };
  const auto click = [&](ImVec2 point) {
    invoked.clear();
    io.AddMousePosEvent(point.x, point.y);
    frame();
    io.AddMouseButtonEvent(0, true);
    frame();
    io.AddMouseButtonEvent(0, false);
    frame();
  };
  frame();
  frame();
  ImGuiWindow* header = ImGui::FindWindowByName("##CryoTopBar");
  const auto clickPrimary = [&] {
    click(ImVec2(header->InnerRect.Max.x - 24, header->InnerRect.GetCenter().y));
  };

  for (AppView workspace : {AppView::Builder, AppView::Workshop, AppView::Results}) {
    app.setView(workspace);
    clickPrimary();
    check(invoked == "cycle", "cycle workspace Run dispatches exactly one cycle solve");
  }
  app.setView(AppView::Platelab);
  clickPrimary();
  check(invoked.empty(), "Plate Lab without a mesh never dispatches a cycle or plate solve");
  app.plate.mesh = std::make_shared<cryo::TriangleMesh>();
  clickPrimary();
  check(invoked == "plate", "Plate Lab Run dispatches exactly one plate solve");
  app.plate.geometryUnresolvedBindings.push_back({"", "prior-assembly", "Revised visibility"});
  check(!app.beginRunPlate(), "an assembly awaiting visibility review cannot start a solve");
  clickPrimary();
  check(invoked.empty(), "a loaded mesh awaiting geometry review disables the header Run plate");
  app.resolveGeometryBinding("");
  clickPrimary();
  check(invoked == "plate", "resolving the assembly review re-enables Run plate");
  app.plate.discretization.emplace().version = 99;
  clickPrimary();
  check(invoked.empty(), "Plate Lab refuses an unsupported discretization policy");
  app.plate.discretization.reset();
  app.plate.tcoolantMode = cryo::app::TcoolantMode::FromCycle;
  app.plate.solveFor = {true, "die", 358.15};
  clickPrimary();
  check(invoked.empty(), "a cycle-backed power search requires an eligible refrigeration graph");
  app.plate.tcoolantMode = cryo::app::TcoolantMode::Manual;
  clickPrimary();
  check(invoked == "plate", "explicitly manual cooling enables a plate-only power search");
  app.plate.solveFor.enabled = false;
  actions.documentBusy = true;
  clickPrimary();
  check(invoked.empty(), "a pending document action disables Run");
  actions.documentBusy = false;
  actions.solverBusy = true;
  clickPrimary();
  check(invoked.empty(), "a draining solver disables Run");
  app.engineCoordinator.active = EngineJobToken{EngineJobKind::Plate, 7};
  clickPrimary();
  check(invoked.empty(), "Plate Lab cannot cancel a plate token owned by a sweep");
  app.plate.running = true;
  clickPrimary();
  check(invoked == "cancel", "a running Plate Lab job dispatches cancellation");
  app.engineCoordinator.active = EngineJobToken{EngineJobKind::Cycle, 8};
  clickPrimary();
  check(invoked.empty(), "a stale plate running flag cannot cancel another job kind");
  app.engineCoordinator.active = EngineJobToken{EngineJobKind::Plate, 9};
  app.setView(AppView::Builder);
  clickPrimary();
  check(invoked.empty(), "switching to Builder cannot cancel the active plate job");
  app.engineCoordinator.active.reset();
  app.plate.running = false;
  actions.solverBusy = false;

  io.DisplaySize = ImVec2(380, 720);
  ImGui::GetStyle().FontScaleMain = 1.5f;
  app.setView(AppView::Platelab);
  frame();
  frame();
  clickPrimary();
  check(invoked == "plate", "Run plate stays clickable at compact width and 150% font scale");
  click(ImVec2(header->InnerRect.Min.x + 24, header->InnerRect.GetCenter().y));
  const auto& popups = ImGui::GetCurrentContext()->OpenPopupStack;
  check(popups.Size == 1 && popups[0].Window, "compact header opens the workspace chooser");
  if (popups.Size == 1 && popups[0].Window) {
    const auto& popup = *popups[0].Window;
    click(ImVec2(popup.InnerRect.Min.x + 32, popup.InnerRect.Min.y + 15));
    check(app.view == AppView::Builder, "compact chooser selects Builder");
    clickPrimary();
    check(invoked == "cycle", "compact header follows the newly selected workspace");
  }
  ImGui::DestroyContext();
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

void transientWindowStaysOwnedByPlateLab() {
  // First display in Plate Lab is a real open transition and seeds the persisted draft once.
  TransientWindowFramePlan frame = cryostudio::planTransientWindowFrame(
      AppView::Platelab, /*requestedOpen=*/true, /*windowWasOpen=*/false);
  check(frame.draw && frame.seedDraft && frame.windowWasOpenAfterFrame,
        "first Plate Lab display draws and seeds the transient window");

  // Reproduce issue #63's Builder -> Run -> Results route. The logical open state survives both
  // workspaces, but neither frame submits ImGui::Begin without the owning Plate Lab dockspace.
  for (AppView hiddenView : {AppView::Builder, AppView::Results}) {
    frame = cryostudio::planTransientWindowFrame(
        hiddenView, /*requestedOpen=*/true, frame.windowWasOpenAfterFrame);
    check(!frame.draw && !frame.seedDraft && frame.windowWasOpenAfterFrame,
          "open transient window remains hidden and latched outside Plate Lab");
  }

  // Returning to Plate Lab submits the same logical window. No synthetic reopen means no draft
  // reseed and, critically, Dear ImGui can resolve the existing DockId against its owner again.
  frame = cryostudio::planTransientWindowFrame(
      AppView::Platelab, /*requestedOpen=*/true, frame.windowWasOpenAfterFrame);
  check(frame.draw && !frame.seedDraft && frame.windowWasOpenAfterFrame,
        "returning to Plate Lab restores the existing transient window without reseeding");
}

void transientWindowOpenAndCloseEdges() {
  for (AppView hiddenView : {AppView::Builder, AppView::Workshop, AppView::Results}) {
    const TransientWindowFramePlan notYetShown = cryostudio::planTransientWindowFrame(
        hiddenView, /*requestedOpen=*/true, /*windowWasOpen=*/false);
    check(!notYetShown.draw && !notYetShown.seedDraft &&
              !notYetShown.windowWasOpenAfterFrame,
          "opening outside Plate Lab defers first display and draft seeding");
  }

  const TransientWindowFramePlan closed = cryostudio::planTransientWindowFrame(
      AppView::Results, /*requestedOpen=*/false, /*windowWasOpen=*/true);
  check(!closed.draw && !closed.seedDraft && !closed.windowWasOpenAfterFrame,
        "closing while hidden clears the logical-open latch");
}

}  // namespace

int main() {
  registryContract();
  workspaceHeaderContract();
  firstMountPreservesStaging();
  transitionMatrix();
  leaveFirstOrdering();
  transientWindowStaysOwnedByPlateLab();
  transientWindowOpenAndCloseEdges();
  return failures == 0 ? 0 : 1;
}
