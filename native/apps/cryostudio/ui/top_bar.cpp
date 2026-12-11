// The active workspace owns its primary action. File and simulation menus remain in the shell.
#include "chrome_state.hpp"
#include "cryo/discretization.hpp"
#include "view_registry.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // BeginViewportSideBar, RenderTextEllipsis

#include <algorithm>
#include <string>
#include <utility>

namespace cryostudio::ui {
namespace {

using cryo::app::AppView;
using cryo::app::WorkerStatus;

constexpr ImVec4 kAccent{0.33f, 0.84f, 0.94f, 1.0f};
constexpr ImVec4 kTabSelected{0.10f, 0.19f, 0.24f, 1.0f};
constexpr ImVec4 kTabHover{0.13f, 0.24f, 0.30f, 1.0f};

struct RunAction {
  const char* label;
  const std::function<void()>* invoke;
  std::string hint;
};

RunAction workspaceAction(const cryo::app::AppState& app, const ChromeActions& actions) {
  const bool plate = app.view == AppView::Platelab;
  const char* runLabel = plate ? "Run plate" : "Run cycle";
  if (actions.documentBusy) return {runLabel, nullptr, "Finish the current document action."};
  if (plate && app.plate.running && app.engineCoordinator.active &&
      app.engineCoordinator.active->kind == cryo::app::EngineJobKind::Plate) {
    return {"Cancel plate", &actions.onCancelPlate, "Stop the current plate job."};
  }
  if (!plate && app.cycleRunning()) return {"Solving cycle…", nullptr, "The cycle solve is running."};
  if (app.workerStatus() != WorkerStatus::Ready || actions.solverBusy)
    return {runLabel, nullptr, "Wait for the engine to be ready."};
  if (!plate) return {runLabel, &actions.onRunCycle, "Solve the cycle and open Cycle results."};
  if (auto reason = app.emptyPlateImportReason(); !reason.empty())
    return {runLabel, nullptr, std::move(reason)};
  if (!app.plate.mesh) return {runLabel, nullptr, "Import or create a cold plate in Geometry."};
  if (app.plate.discretization) {
    if (auto error = cryo::validateDiscretization(*app.plate.discretization))
      return {runLabel, nullptr, *error};
  }
  if (auto blocker = app.singlePhaseChannelSetupBlocker(false)) return {runLabel, nullptr, *blocker};
  if (auto blocker = app.platePowerSearchBlocker()) return {runLabel, nullptr, *blocker};
  return {runLabel, &actions.onRunPlate, "Solve the active cold plate."};
}

void drawWorkspaces(cryo::app::AppState& app, bool compact, float comboWidth) {
  if (compact) {
    ImGui::SetNextItemWidth(comboWidth);
    if (ImGui::BeginCombo("##workspace", viewDescriptor(app.view).tabLabel)) {
      for (const auto& tab : viewRegistry()) {
        if (ImGui::Selectable(tab.tabLabel, app.view == tab.view)) app.setView(tab.view);
        if (app.view == tab.view) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Switch workspace");
    return;
  }
  bool first = true;
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kTabHover);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, kTabSelected);
  for (const auto& tab : viewRegistry()) {
    if (!first) ImGui::SameLine();
    first = false;
    const bool selected = app.view == tab.view;
    ImGui::PushStyleColor(ImGuiCol_Button, selected ? kTabSelected : ImGui::GetStyleColorVec4(ImGuiCol_WindowBg));
    if (selected) ImGui::PushStyleColor(ImGuiCol_Text, kAccent);
    if (ImGui::Button(tab.tabLabel)) app.setView(tab.view);
    ImGui::PopStyleColor(selected ? 2 : 1);
  }
  ImGui::PopStyleColor(2);
}

void drawDocumentName(const ChromeActions& actions, float width) {
  const float height = ImGui::GetFrameHeight();
  ImGui::Dummy(ImVec2(width, height));
  ImVec2 start = ImGui::GetItemRectMin();
  const ImVec2 end = ImGui::GetItemRectMax();
  start.y += (height - ImGui::GetTextLineHeight()) * 0.5f;
  // Place the dirty marker first so it survives even when a long filename is ellipsized.
  const std::string caption = actions.modified ? "* " + actions.documentName : actions.documentName;
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(
      actions.modified ? ImGuiCol_Text : ImGuiCol_TextDisabled));
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), start, end, end.x,
                            caption.data(), caption.data() + caption.size(), nullptr);
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s%s", actions.documentName.c_str(),
                                                actions.modified ? "\nUnsaved changes" : "");
}

}  // namespace

void drawTopBar(cryo::app::AppState& app, const ChromeActions& actions) {
  const auto& style = ImGui::GetStyle();
  const float frame = ImGui::GetFrameHeight();
  const float gap = style.ItemSpacing.x;
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(gap, style.FramePadding.y));
  const bool open = ImGui::BeginViewportSideBar("##CryoTopBar", ImGui::GetMainViewport(),
      ImGuiDir_Up, frame + 2.0f * style.FramePadding.y, ImGuiWindowFlags_NoDecoration |
      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
  ImGui::PopStyleVar();
  if (open) {
    const float rowWidth = ImGui::GetContentRegionAvail().x;
    const float rightEdge = ImGui::GetCursorPosX() + rowWidth;
    // Reserve enough room for every action, including a view change in this very frame.
    const float runWidth = std::min(rowWidth * 0.55f, ImGui::CalcTextSize("Solving cycle…").x + frame);
    float tabsWidth = -gap;
    for (const auto& tab : viewRegistry())
      tabsWidth += ImGui::CalcTextSize(tab.tabLabel).x + 2 * style.FramePadding.x + gap;
    const float comboWidth = std::max(frame, std::min(ImGui::CalcTextSize("Cycle results").x +
                                                    frame + 2 * style.FramePadding.x,
                                                    rowWidth - runWidth - gap));
    const bool compact = rowWidth < tabsWidth + runWidth + 8 * ImGui::GetFontSize();
    drawWorkspaces(app, compact, comboWidth);

    const float documentStart = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x + gap;
    const float runStart = rightEdge - runWidth;
    if (runStart - gap - documentStart >= ImGui::GetFontSize() * 2) {
      ImGui::SameLine(documentStart);
      drawDocumentName(actions, runStart - gap - documentStart);
    }
    ImGui::SameLine(runStart);
    const RunAction action = workspaceAction(app, actions);
    const bool enabled = action.invoke && *action.invoke;
    ImGui::BeginDisabled(!enabled);
    ImGui::PushStyleColor(ImGuiCol_Button, kAccent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.48f, 0.88f, 0.95f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.23f, 0.74f, 0.84f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.03f, 0.08f, 0.10f, 1.0f));
    if (ImGui::Button(action.label, ImVec2(runWidth, 0)) && enabled) (*action.invoke)();
    ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", action.hint.c_str());
  }
  ImGui::End();
}

}  // namespace cryostudio::ui
