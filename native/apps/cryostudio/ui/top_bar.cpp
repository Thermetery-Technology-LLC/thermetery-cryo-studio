// ============================================================================================
// ui/top_bar.cpp — N5.2 top chrome band. Port of src/ui/layout/TopBar.tsx.
//
// Full-width band via ImGui::BeginViewportSideBar (ImGuiDir_Up) so DockSpaceOverViewport
// (drawn later by the shell) reserves the reduced work area — the ImGui analogue of the web
// flex column (.topbar is `flex: none` above `.app-view`'s `flex: 1 1 auto`).
//
// Layout mirrors TopBar.tsx left-to-right: brand -> view tabs -> right-aligned action cluster
// (transient undo notice, transient load-error banner, Demos dropdown, Save, Load, Run). Colors
// lifted verbatim from src/index.css (--accent #53d7f0, --muted #7e93a9, --danger #ff5c5c) per
// layout.css intent — there is no native stylesheet, so the palette is hand-carried here.
//
// Side effects are exactly: app.setView (tab click), the ChromeActions callbacks (Demos item /
// Save / Load / Run click), and expiring chrome.loadError and chrome.undoNotice once their
// display deadlines pass.
// Everything else (demo popup open/closed, spinner phase) is local ImGui/derived state — never
// written back into AppState/ChromeState beyond that contract.
// ============================================================================================
#include "chrome_state.hpp"
#include "ui_scale.hpp"
#include "view_registry.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // ImGui::BeginViewportSideBar (viewport-docked chrome bands)

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"

namespace cryostudio::ui {

namespace {

// src/index.css custom properties used by TopBar/layout.css — no native stylesheet, so the
// palette is hand-carried here (kept in one place to ease future re-sync with the web source).
constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};   // --accent
constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};   // --muted
constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};  // --danger
constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};    // --text
constexpr ImVec4 kPanel2{0x18 / 255.0f, 0x22 / 255.0f, 0x30 / 255.0f, 1.0f};  // --panel-2

// cb-spin: a 4-phase glyph spinner standing in for the web's rotating CSS ring (display-only;
// GetTime() is UI-thread wall-clock, never solver state).
const char* spinnerGlyph(double t) {
  static const char* kFrames[] = {"|", "/", "-", "\\"};
  int phase = static_cast<int>(std::fmod(t, 4.0 * 0.175) / 0.175);
  if (phase < 0) phase = 0;
  if (phase > 3) phase = 3;
  return kFrames[phase];
}

}  // namespace

void drawTopBar(cryo::app::AppState& app, ChromeState& chrome, const ChromeActions& actions) {
  const float bandHeight = 2.2f * ImGui::GetFrameHeight();
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  if (!ImGui::BeginViewportSideBar("##CryoTopBar", viewport, ImGuiDir_Up, bandHeight,
                                    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoDocking |
                                        ImGuiWindowFlags_NoScrollbar)) {
    ImGui::End();
    return;
  }

  // ---- brand: snowflake + "CryoStudio" (accent "Cryo") + dimmed tagline -------------------
  ImGui::TextUnformatted("❄");  // snowflake glyph (brand-icon)
  ImGui::SameLine();
  ImGui::TextColored(kAccent, "Cryo");
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::TextColored(kText, "Studio");
  ImGui::SameLine();
  ImGui::TextColored(kMuted, "design it cold, before you braze it");

  // ---- view tabs (segmented control) --------------------------------------------------------
  ImGui::SameLine();
  ImGui::Dummy(ImVec2(18.0f * uiScale(), 1.0f));
  ImGui::SameLine();
  for (const ViewDescriptor& tab : viewRegistry()) {
    const bool active = app.view == tab.view;
    if (active) {
      ImGui::PushStyleColor(ImGuiCol_Button, static_cast<ImVec4>(kPanel2));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, static_cast<ImVec4>(kPanel2));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, static_cast<ImVec4>(kPanel2));
      ImGui::PushStyleColor(ImGuiCol_Text, static_cast<ImVec4>(kAccent));
    }
    if (ImGui::Button(tab.tabLabel)) {
      app.setView(tab.view);
    }
    if (active) {
      ImGui::PopStyleColor(4);
    }
    ImGui::SameLine();
  }

  // ---- right-aligned action cluster ----------------------------------------------------------
  // Expire the transient load-error banner once its display deadline passes (the shell owns
  // setting loadError/loadErrorUntil; this is the one place that clears it back out).
  if (!chrome.loadError.empty() && ImGui::GetTime() >= chrome.loadErrorUntil) {
    chrome.loadError.clear();
  }
  // E17 1B.5: the same for the undo notice (4 s, set by the shell's restore).
  if (!chrome.undoNotice.empty() && ImGui::GetTime() >= chrome.undoNoticeUntil) {
    chrome.undoNotice.clear();
  }

  const bool haveDemos = !cryo::app::demos().empty();
  const char* kRunLabelIdle = "▶ Run";

  // Compute the action cluster's total width up front so it can be right-aligned in one pass
  // (mirrors .topbar-actions { margin-left: auto }) without a second frame's lag.
  const ImGuiStyle& style = ImGui::GetStyle();
  float clusterWidth = 0.0f;
  std::string errorText;
  if (!chrome.undoNotice.empty()) {
    clusterWidth += ImGui::CalcTextSize(chrome.undoNotice.c_str()).x + style.ItemSpacing.x;
  }
  if (!chrome.loadError.empty()) {
    errorText = "load failed: " + chrome.loadError;
    clusterWidth += ImGui::CalcTextSize(errorText.c_str()).x + style.FramePadding.x * 2.0f +
                    style.ItemSpacing.x;
  }
  clusterWidth += ImGui::CalcTextSize("Demos").x + style.FramePadding.x * 2.0f +
                  ImGui::CalcTextSize("▾").x + style.ItemSpacing.x * 2.0f;
  // E17 1A.2: 'Save*' while modified. The '###save' id keeps the button's identity stable, and
  // CalcTextSize stops at '##', so the width counts exactly the visible label.
  const char* saveLabel = actions.modified ? "Save*###save" : "Save###save";
  clusterWidth += ImGui::CalcTextSize(saveLabel, nullptr, true).x + style.FramePadding.x * 2.0f +
                  style.ItemSpacing.x;
  clusterWidth += ImGui::CalcTextSize("Load").x + style.FramePadding.x * 2.0f + style.ItemSpacing.x;
  const float runLabelWidth =
      app.cycleRunning()
          ? ImGui::CalcTextSize("Solving").x + ImGui::CalcTextSize("X ").x
          : ImGui::CalcTextSize(kRunLabelIdle).x;
  const float runWidth =
      std::max(104.0f * uiScale(), runLabelWidth + style.FramePadding.x * 2.0f);
  clusterWidth += runWidth;

  const float avail = ImGui::GetContentRegionAvail().x;
  if (avail > clusterWidth) {
    ImGui::SameLine(0.0f, avail - clusterWidth);
  } else {
    ImGui::SameLine();
  }

  if (!chrome.undoNotice.empty()) {
    ImGui::TextColored(kAccent, "%s", chrome.undoNotice.c_str());
    ImGui::SameLine();
  }
  if (!chrome.loadError.empty()) {
    ImGui::TextColored(kDanger, "%s", errorText.c_str());
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s", chrome.loadError.c_str());
    }
    ImGui::SameLine();
  }

  // ---- Demos dropdown --------------------------------------------------------------------
  if (ImGui::Button("Demos")) {
    ImGui::OpenPopup("##DemosMenu");
  }
  ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
  ImGui::TextColored(kMuted, "▾");
  ImGui::SameLine();
  if (ImGui::BeginPopup("##DemosMenu")) {
    const std::vector<cryo::app::DemoDesign>& demoList = cryo::app::demos();
    if (!haveDemos) {
      ImGui::TextColored(kMuted, "(no demos)");
    }
    for (std::size_t i = 0; i < demoList.size(); ++i) {
      const cryo::app::DemoDesign& demo = demoList[i];
      if (ImGui::Selectable(demo.name.c_str())) {
        if (actions.onLoadDemo) actions.onLoadDemo(demo.id);
        ImGui::CloseCurrentPopup();
      }
      // No dedicated "smaller" font is wired for this build; the dimmed color stands in for
      // the web's .demo-item-desc size/opacity treatment.
      ImGui::PushStyleColor(ImGuiCol_Text, static_cast<ImVec4>(kMuted));
      ImGui::TextWrapped("%s", demo.description.c_str());
      ImGui::PopStyleColor();
      if (i + 1 != demoList.size()) ImGui::Separator();
    }
    ImGui::EndPopup();
  }

  // ---- Save / Load -------------------------------------------------------------------------
  if (ImGui::Button(saveLabel)) {
    if (actions.onSaveDesign) actions.onSaveDesign();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip(actions.modified
                          ? "Save the current design as a .cryostudio.json file (unsaved changes)"
                          : "Save the current design as a .cryostudio.json file");
  }
  ImGui::SameLine();

  if (ImGui::Button("Load")) {
    if (actions.onLoadDesign) actions.onLoadDesign();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Load a .cryostudio.json design file");
  }
  ImGui::SameLine();

  // ---- Run (primary) -------------------------------------------------------------------------
  const cryo::app::WorkerStatus workerStatus = app.workerStatus();
  const bool runDisabled = workerStatus != cryo::app::WorkerStatus::Ready || app.cycleRunning();
  ImGui::PushStyleColor(ImGuiCol_Button, static_cast<ImVec4>(kAccent));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, static_cast<ImVec4>(kAccent));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, static_cast<ImVec4>(kAccent));
  ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.02f, 0.05f, 0.07f, 1.0f));
  if (runDisabled) ImGui::BeginDisabled();
  char runLabel[64];
  if (app.cycleRunning()) {
    std::snprintf(runLabel, sizeof(runLabel), "%s Solving", spinnerGlyph(ImGui::GetTime()));
  } else {
    std::snprintf(runLabel, sizeof(runLabel), "%s", kRunLabelIdle);
  }
  if (ImGui::Button(runLabel, ImVec2(runWidth, 0.0f))) {
    if (actions.onRun) actions.onRun();
  }
  // ImGuiHoveredFlags_AllowWhenDisabled: disabled items don't hover by default, but the web
  // button keeps its title tooltip even while disabled — Engine-not-ready is exactly when the
  // tooltip matters most.
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", workerStatus != cryo::app::WorkerStatus::Ready
                                ? "Engine is not ready"
                                : "Compile the graph and solve the cycle");
  }
  if (runDisabled) ImGui::EndDisabled();
  ImGui::PopStyleColor(4);

  ImGui::End();
}

}  // namespace cryostudio::ui
