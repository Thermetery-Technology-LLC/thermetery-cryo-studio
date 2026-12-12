// ============================================================================================
// ui/run_window.cpp — see run_window.hpp.
// ============================================================================================
#include "ui/run_window.hpp"

#include <algorithm>

#include <imgui.h>

#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace {

// The title varies; the ID after ### does not, so the popup keeps its identity across titles.
constexpr const char* kIdSuffix = "###RunWindow";

}  // namespace

void drawMeasuredBar(double fraction, float width, const char* overlay) {
  ImGui::ProgressBar(measuredBarValue(fraction), ImVec2(width, 0.0f), overlay);
}

bool drawRunWindow(const RunWindowView& view, bool hidden) {
  const std::string name = view.title + kIdSuffix;
  // Hidden: nothing is submitted. A window that was open is dropped by ImGui at the end of this
  // frame (a popup that is not submitted is closed), and nothing here can displace a prompt.
  if (hidden) return false;
  if (!ImGui::IsPopupOpen(name.c_str())) ImGui::OpenPopup(name.c_str());
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(name.c_str(), nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                  ImGuiWindowFlags_NoCollapse)) {
    return false;
  }
  const ImGuiStyle& style = ImGui::GetStyle();
  // 420 px at the session's UI scale, but never wider than the display allows (a narrow window).
  const float room = vp->Size.x - 2.0f * style.WindowPadding.x - 2.0f * style.WindowBorderSize -
                     2.0f * style.ItemSpacing.x;
  const float width = std::max(120.0f, std::min(420.0f * uiScale(), room));

  ImGui::Dummy(ImVec2(width, 0.0f));  // fixes the content width; the text wraps inside it
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
  ImGui::TextUnformatted(view.stage.c_str());
  ImGui::PopTextWrapPos();
  if (view.fraction.has_value()) {
    drawMeasuredBar(*view.fraction, width, view.overlay.c_str());
  }
  if (!view.detail.empty()) {
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    ImGui::TextDisabled("%s", view.detail.c_str());
    ImGui::PopTextWrapPos();
  }
  ImGui::Spacing();

  const ImVec2 labelSize = ImGui::CalcTextSize(view.cancelLabel.c_str());
  const float buttonWidth = labelSize.x + 2.0f * style.FramePadding.x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, width - buttonWidth));
  bool clicked = false;
  ImGui::BeginDisabled(!view.cancelEnabled);
  if (ImGui::Button(view.cancelLabel.c_str())) clicked = true;
  ImGui::EndDisabled();
  ImGui::EndPopup();
  return clicked && view.cancelEnabled;
}

}  // namespace cryostudio::ui
