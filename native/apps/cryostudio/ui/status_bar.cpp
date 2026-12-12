// Session feedback and solver status share one footer across workspaces.
#include "chrome_state.hpp"
#include "ui_scale.hpp"

#include <imgui.h>
#include <imgui_internal.h>  // BeginViewportSideBar (menu-bar-family helper, not in the public API)

#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "cryo/app/units.hpp"  // fmtQ, fmtCOP

namespace cryostudio::ui {

namespace {

// layout.css :root theme colors touched by the status bar (hex-verbatim from src/index.css).
constexpr ImU32 kPanelBg = IM_COL32(0x11, 0x18, 0x23, 255);   // --panel
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);    // --border
constexpr ImU32 kText = IM_COL32(0xd8, 0xe4, 0xef, 255);      // --text
constexpr ImU32 kMuted = IM_COL32(0x7e, 0x93, 0xa9, 255);     // --muted
constexpr ImU32 kAccent = IM_COL32(0x53, 0xd7, 0xf0, 255);    // --accent
constexpr ImU32 kOk = IM_COL32(0x43, 0xd1, 0x8a, 255);        // --ok
constexpr ImU32 kWarn = IM_COL32(0xf0, 0xb4, 0x29, 255);      // --warn
constexpr ImU32 kDanger = IM_COL32(0xff, 0x5c, 0x5c, 255);    // --danger

// STATUS_LABEL (StatusBar.tsx:8-13) — byte-verbatim, including the U+2026 ellipses.
const char* statusLabel(cryo::app::WorkerStatus status) {
  switch (status) {
    case cryo::app::WorkerStatus::Booting: return "engine booting\xE2\x80\xA6";
    case cryo::app::WorkerStatus::Ready: return "engine ready";
    case cryo::app::WorkerStatus::Busy: return "solving\xE2\x80\xA6";
    case cryo::app::WorkerStatus::Error: return "engine error";
  }
  return "engine booting\xE2\x80\xA6";
}

// .status-dot.<class> (layout.css:279-304). Booting/busy pulse via a sine breathe on
// ImGui::GetTime() (display-only timing, matches the CSS cb-pulse keyframes' feel); ready/error
// are steady (the web's box-shadow glow has no cheap ImDrawList equivalent, so we skip it —
// color match is the load-bearing part of the port).
ImU32 statusDotColor(cryo::app::WorkerStatus status) {
  switch (status) {
    case cryo::app::WorkerStatus::Booting: return kAccent;
    case cryo::app::WorkerStatus::Ready: return kOk;
    case cryo::app::WorkerStatus::Busy: return kWarn;
    case cryo::app::WorkerStatus::Error: return kDanger;
  }
  return kAccent;
}

bool statusDotPulses(cryo::app::WorkerStatus status) {
  return status == cryo::app::WorkerStatus::Booting ||
         status == cryo::app::WorkerStatus::Busy;
}

// cb-pulse: opacity 1 -> 0.35 -> 1 over the period (1.1s booting / 0.8s busy), ease-in-out.
// Approximated with a cosine (matches the keyframe's symmetric ease well enough for a 9px dot).
float pulseAlpha(double periodSec) {
  const double t = ImGui::GetTime();
  const double phase = std::fmod(t, periodSec) / periodSec;  // 0..1
  const double wave = 0.5 - 0.5 * std::cos(phase * 2.0 * 3.14159265358979323846);  // 0..1..0
  return static_cast<float>(1.0 - wave * 0.65);  // 1.0 .. 0.35 .. 1.0
}

ImU32 withAlpha(ImU32 col, float alpha) {
  ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
  v.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(v);
}

// A small colored dot drawn at the current cursor position, then advances the cursor past it —
// mirrors .status-dot's 9x9 circle sitting inline with the label text.
void drawStatusDot(cryo::app::WorkerStatus status) {
  const float kDiameter = 9.0f * uiScale();
  const ImVec2 p = ImGui::GetCursorScreenPos();
  const float radius = kDiameter * 0.5f;
  const ImVec2 center(p.x + radius, p.y + ImGui::GetTextLineHeight() * 0.5f);
  ImU32 col = statusDotColor(status);
  if (statusDotPulses(status)) {
    const double period = status == cryo::app::WorkerStatus::Booting ? 1.1 : 0.8;
    col = withAlpha(col, pulseAlpha(period));
  }
  ImGui::GetWindowDrawList()->AddCircleFilled(center, radius, col);
  ImGui::Dummy(ImVec2(kDiameter, ImGui::GetTextLineHeight()));
}

// title=... tooltip on hover of the immediately-preceding item (web `title` attribute analogue).
void hoverTooltip(const std::string& text) {
  if (!text.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text.c_str());
}

}  // namespace

void drawStatusBar(cryo::app::AppState& app, ChromeState& chrome,
                   const std::optional<std::string>& engineText) {
  const double now = ImGui::GetTime();
  if (now >= chrome.loadErrorUntil) chrome.loadError.clear();
  if (now >= chrome.undoNoticeUntil) chrome.undoNotice.clear();
  const cryo::app::WorkerStatus workerStatus = app.workerStatus();
  // E19: a given engine text replaces the worker's label and is drawn with the busy dot.
  const cryo::app::WorkerStatus dotStatus =
      engineText.has_value() ? cryo::app::WorkerStatus::Busy : workerStatus;
  const std::string engineLabel =
      engineText.has_value() ? *engineText : std::string(statusLabel(workerStatus));
  const std::string workerError = app.workerError.value_or("");
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  const float height = ImGui::GetFrameHeight();
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollWithMouse;

  ImGui::PushStyleColor(ImGuiCol_WindowBg, kPanelBg);
  ImGui::PushStyleColor(ImGuiCol_Border, kBorder);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImGui::GetStyle().FramePadding);
  const bool open = ImGui::BeginViewportSideBar("##CryoStatusBar", viewport, ImGuiDir_Down, height, flags);
  ImGui::PopStyleVar();
  if (open) {
    // --- 1. engine status: dot + label (StatusBar.tsx:25-28) ---
    drawStatusDot(dotStatus);
    ImGui::SameLine(0.0f, 7.0f * uiScale());
    ImGui::TextUnformatted(engineLabel.c_str());
    // title={workerError ?? STATUS_LABEL[workerStatus]} spans the whole .status-worker group;
    // approximated here as a tooltip on the label (the dot already carries its own Dummy item).
    hoverTooltip(!workerError.empty() ? workerError : engineLabel);

    // --- 2. error text when Error and workerError set (StatusBar.tsx:30-34) ---
    if (workerStatus == cryo::app::WorkerStatus::Error && !workerError.empty()) {
      ImGui::SameLine(0.0f, 14.0f * uiScale());
      ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
      ImGui::TextUnformatted(workerError.c_str());
      ImGui::PopStyleColor();
      hoverTooltip(workerError);
    }

    const bool hasNotice = !chrome.loadError.empty() || !chrome.undoNotice.empty();
    if (hasNotice) {
      const bool error = !chrome.loadError.empty();
      const std::string& notice = error ? chrome.loadError : chrome.undoNotice;
      ImGui::SameLine(0.0f, 14.0f * uiScale());
      ImGui::PushStyleColor(ImGuiCol_Text, error ? kDanger : kAccent);
      ImGui::TextUnformatted(notice.c_str());
      ImGui::PopStyleColor();
      hoverTooltip(notice);
    }
    if (!hasNotice && !app.compileErrors.empty()) {
      ImGui::SameLine(0.0f, 14.0f * uiScale());
      const std::size_t n = app.compileErrors.size();
      const std::string label =
          std::to_string(n) + " compile " + (n == 1 ? "error" : "errors");
      ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
      ImGui::PushStyleColor(ImGuiCol_Button, withAlpha(kDanger, 0.12f));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, withAlpha(kDanger, 0.20f));
      ImGui::PushStyleColor(ImGuiCol_ButtonActive, withAlpha(kDanger, 0.20f));
      if (ImGui::SmallButton(label.c_str())) app.setView(cryo::app::AppView::Builder);
      ImGui::PopStyleColor(4);
      std::string joined;
      for (std::size_t i = 0; i < n; ++i) {
        if (i) joined += '\n';
        joined += app.compileErrors[i];
      }
      hoverTooltip(joined);
    }

    // --- 4/5. solve-failed text (mutually exclusive with the KPI chips, StatusBar.tsx:47-77) ---
    const std::shared_ptr<const cryo::SystemResult> result = app.cycleResult;
    if (!hasNotice && app.plate.running) {
      // E19: the stage note only; the run window shows the measured progress.
      std::string progress = app.plate.preparing ? "Preparing plate" : "Solving plate";
      if (app.plate.progress && !app.plate.progress->note.empty())
        progress += "  " + app.plate.progress->note;
      ImGui::SameLine(0.0f, 14.0f * uiScale());
      ImGui::TextUnformatted(progress.c_str());
      hoverTooltip(progress);
    } else if (!hasNotice && result && !result->ok && result->error.has_value()) {
      ImGui::SameLine(0.0f, 14.0f * uiScale());
      ImGui::PushStyleColor(ImGuiCol_Text, kDanger);
      const std::string text = "Cycle solve failed: " + *result->error;
      ImGui::TextUnformatted(text.c_str());
      ImGui::PopStyleColor();
      hoverTooltip(text);
    } else if (!hasNotice && result && result->ok && app.view != cryo::app::AppView::Platelab) {
      // status-kpis is margin-left: auto (pushed to the far right of the bar).
      const bool stale = app.cycleStale;
      const std::string netCapText = cryo::app::fmtQ(result->netCapacity) + (stale ? "*" : "");
      const std::string copText = cryo::app::fmtCOP(result->systemCOP) + (stale ? "*" : "");

      // Measure the chip group so it can be right-aligned like `margin-left: auto`.
      const float labelNetW = ImGui::CalcTextSize("net capacity").x;
      const float valueNetW = ImGui::CalcTextSize(netCapText.c_str()).x;
      const float labelCopW = ImGui::CalcTextSize("system COP").x;
      const float valueCopW = ImGui::CalcTextSize(copText.c_str()).x;
      const float kKpiInnerGap = 6.0f * uiScale();   // .status-kpi gap
      const float kKpiOuterGap = 16.0f * uiScale();  // .status-kpis gap
      const float groupWidth = labelNetW + kKpiInnerGap + valueNetW + kKpiOuterGap + labelCopW +
                                kKpiInnerGap + valueCopW;
      // Right-edge X in the same window-local coordinate space GetCursorPosX() reports (avail is
      // relative to the current cursor, so avail.x + current X == the window's right edge).
      const float rightEdgeX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
      const float targetX = rightEdgeX - groupWidth;
      if (targetX > ImGui::GetCursorPosX()) ImGui::SetCursorPosX(targetX);
      else ImGui::SameLine(0.0f, 14.0f * uiScale());

      const float dimAlpha = stale ? 0.55f : 1.0f;  // .status-kpis.stale { opacity: 0.55 }

      ImGui::BeginGroup();
      ImGui::PushStyleColor(ImGuiCol_Text, withAlpha(kMuted, dimAlpha));
      ImGui::TextUnformatted("net capacity");
      ImGui::PopStyleColor();
      ImGui::SameLine(0.0f, kKpiInnerGap);
      ImGui::PushStyleColor(ImGuiCol_Text, withAlpha(kAccent, dimAlpha));  // .status-kpi-value.cold
      ImGui::TextUnformatted(netCapText.c_str());
      ImGui::PopStyleColor();

      ImGui::SameLine(0.0f, kKpiOuterGap);
      ImGui::PushStyleColor(ImGuiCol_Text, withAlpha(kMuted, dimAlpha));
      ImGui::TextUnformatted("system COP");
      ImGui::PopStyleColor();
      ImGui::SameLine(0.0f, kKpiInnerGap);
      ImGui::PushStyleColor(ImGuiCol_Text, withAlpha(kText, dimAlpha));
      ImGui::TextUnformatted(copText.c_str());
      ImGui::PopStyleColor();
      ImGui::EndGroup();

      if (stale) hoverTooltip("Design changed since the last cycle solve. Choose Run cycle to update.");
    }
  }
  ImGui::End();
  ImGui::PopStyleColor(3);
}

}  // namespace cryostudio::ui
