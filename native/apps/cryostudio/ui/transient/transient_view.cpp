// ============================================================================================
// ui/transient/transient_view.cpp — the "Transient load" window composition + the shared
// transient number field. NATIVE-ONLY (D-E9-12). Lays out the five surfaces + the scrubbed-field
// viewport (the field-agnostic drawPlateViewport, its texture cache shell-owned).
// [QW-1] v0.7.1: window title dropped the internal epic tag ("Transient march (E9α)").
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/transient.hpp"  // TransientResult (the γ film-area series)
#include "ui/platelab/number_field_model.hpp"
#include "ui/transient/tj_chart_model.hpp"  // filmEpisodeSpans (E9/γ)
#include "ui/platelab/plate_panel_widgets.hpp"  // plate_panel_detail palette + text helpers
#include "ui/platelab/plate_viewport.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace panel = plate_panel_detail;

std::optional<double> transientNumberField(TransientUiState& ui, const char* id, double value,
                                           int digits, std::optional<double> minV,
                                           std::optional<double> maxV, const char* suffix,
                                           bool disabled, float inputWidthPx, const char* tooltip) {
  ImGui::PushID(id);
  const ImGuiID imId = ImGui::GetID("##v");
  TransientFieldDraft& fb = ui.fieldDrafts[static_cast<std::uint32_t>(imId)];

  // While NOT active, re-sync the text to the canonical number_field_model spelling each frame.
  if (!fb.editing) fb.text = formatNumberFieldValue(value, digits);

  char buf[64];
  std::snprintf(buf, sizeof(buf), "%s", fb.text.c_str());

  const bool haveSuffix = suffix != nullptr && suffix[0] != '\0';
  const float suffixW = haveSuffix ? ImGui::CalcTextSize(suffix).x : 0.0f;
  const float us = cryostudio::ui::uiScale();
  const float gap = haveSuffix ? 6.0f * us : 0.0f;
  float inputW = inputWidthPx >= 0.0f ? inputWidthPx * us
                                      : ImGui::GetContentRegionAvail().x - suffixW - gap;
  if (inputW < 24.0f * us) inputW = 24.0f * us;
  ImGui::SetNextItemWidth(inputW);

  if (disabled) ImGui::BeginDisabled();
  ImGui::InputText("##v", buf, sizeof(buf), ImGuiInputTextFlags_CharsScientific);
  const bool activated = ImGui::IsItemActivated();
  const bool deactivated = ImGui::IsItemDeactivated();
  if (disabled) ImGui::EndDisabled();
  if (tooltip != nullptr && tooltip[0] != '\0' &&
      ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", tooltip);
  }

  if (activated) fb.editing = true;
  fb.text = buf;  // keep the live edit buffer

  std::optional<double> committed;
  if (deactivated) {
    fb.editing = false;
    const NumberFieldBlurResult result =
        resolveNumberFieldBlur(fb.text, value, NumberFieldRules{digits, minV, maxV});
    if (result.kind == NumberFieldBlurKind::Commit) committed = result.value;
  }

  if (haveSuffix) {
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kMuted);
    ImGui::TextUnformatted(suffix);
    ImGui::PopStyleColor();
  }

  ImGui::PopID();
  return committed;
}

void drawTransientWindow(cryo::app::AppState& st, TransientUiState& ui,
                         const TransientController& controller, const TransientLiveData& live,
                         const PlateViewportGeometry& geometry, PlateViewportCache& viewportCache,
                         const PlateViewportDeps& deps, double materialK) {
  const float us = cryostudio::ui::uiScale();
  ImGui::SetNextWindowSize(ImVec2(980.0f * us, 680.0f * us), ImGuiCond_FirstUseEver);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * us, 10.0f * us));
  const bool open = ImGui::Begin("Transient load", &ui.open);
  ImGui::PopStyleVar();
  if (open) {
    // D-E9-9 frozen-pool caveat — the α scope the UI must state plainly.
    panel::hintText(
        "\xCE\xB1 scope: the plate marches against the pool/coolant state frozen at t = 0 "
        "(boil-off + loop dynamics are staged \xCE\xB2/\xCE\xB3). Backward-Euler, lumped thermal "
        "mass from the material density \xC3\x97 cp.");
    ImGui::Separator();

    // Top band: controls (spec + Run/CANCEL + progress).
    drawTransientControls(st, ui, controller, live);
    ImGui::Separator();

    // Two columns: left = profile editor + results; right = chart + viewport + scrubber.
    const float leftW = std::min(400.0f * us, ImGui::GetContentRegionAvail().x * 0.42f);
    if (ImGui::BeginChild("transient-left", ImVec2(leftW, 0))) {
      drawTransientProfileEditor(st, ui, controller);
      ImGui::Separator();
      drawTransientResultsSection(live, controller);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    if (ImGui::BeginChild("transient-right", ImVec2(0, 0))) {
      // Chart with an optional highlight at the scrubbed time.
      std::optional<double> highlightTimeS;
      if (ui.scrubber.shownStep >= 0 &&
          ui.scrubber.shownStep < static_cast<int>(live.timeS.size())) {
        highlightTimeS = live.timeS[static_cast<std::size_t>(ui.scrubber.shownStep)];
      }
      // E9/γ (D-E9γ-7): film-boiling episode bands from the γ film-area series (empty vector —
      // and so no bands — for every non-γ march; read from the shared result handle).
      std::vector<std::pair<double, double>> filmEpisodes;
      if (live.result != nullptr && !live.result->gammaFilmAreaFrac.empty())
        filmEpisodes = filmEpisodeSpans(live.result->timeS, live.result->gammaFilmAreaFrac);
      // [QW-3] stale marker above the chart — the plotted series predate the current inputs.
      if (live.stale)
        panel::warnText("stale* \xE2\x80\x94 inputs changed since this march");

      // Layout fix (D-E9-14, the wide-"Transient load"-tab preview squeeze): drawTjChart paints
      // its viewBox at a FIXED aspect ratio, so a chart width that simply tracks
      // GetContentRegionAvail().x also drags the chart's HEIGHT up on a wide tab — eating the
      // vertical room the section-preview viewport + its temperature-gradient legend + the scrub
      // timeline need, even though they are stacked BELOW the chart in this SAME column rather
      // than competing with it for width. Reserve that footprint FIRST — the same 180*us floor +
      // 96*us scrubber estimate the viewport sizing below already treats as its minimum — then
      // draw the chart inside a fixed-size wrapper child capped to whatever width leaves the
      // reserve intact (drawTjChart itself just reads GetContentRegionAvail().x, so a wrapper is
      // the only way to hand it a smaller budget). maxTjChartWidthForReserve / fitTjChart
      // (tj_chart_model.hpp, ctest-pinned) are the SAME clamp tj_chart.cpp applies internally, so
      // the two can never drift apart. On a narrow tab the chart was already smaller than this
      // cap, so the reserve is never binding there — the min() below is a no-op and narrow-tab
      // layout is BYTE-IDENTICAL to before this fix; only a wide tab is actually clamped.
      //
      // D-E9-15 (proportional sharing, e9438ed follow-up): the reserve above only guarantees a
      // FIXED minimum stays below the chart — on a tall/wide window (4K full-width) the chart is
      // still free to grow all the way to its own kTjChartMaxWidthPx ceiling (H ~1214px at a
      // 2000px-wide chart), leaving the preview pinned at its floor rather than sharing the extra
      // room. maxTjChartWidthForColumnHeight adds a SECOND cap — the chart's height may never
      // exceed kTjChartMaxHeightShareOfColumn (45%) of the column's available height, measured
      // ONCE here (columnAvailH), the same stable snapshot the reserve cap already uses — and the
      // two are combined by taking the SMALLER resulting width, so neither guard regresses the
      // other. On a short window the reserve cap is the tighter of the two (this one is a no-op,
      // pinned by tj_chart_model_test); on a tall window the share cap is tighter, and the
      // now-smaller chart leaves its unused height for the preview below (drawn via
      // GetContentRegionAvail().y AFTER the chart, so it grows into whatever the chart didn't
      // take — no separate change needed there).
      const float sepSlack = ImGui::GetStyle().ItemSpacing.y * 2.0f + 1.0f;  // a Separator's footprint
      const float minBelowChartH = 180.0f * us + 96.0f * us;  // == the vpH floor + scrubber estimate
      const float columnAvailH = ImGui::GetContentRegionAvail().y;
      const float maxChartWReserve = static_cast<float>(
          maxTjChartWidthForReserve(columnAvailH - sepSlack, minBelowChartH, us));
      const float maxChartWShare = static_cast<float>(maxTjChartWidthForColumnHeight(
          columnAvailH, kTjChartMaxHeightShareOfColumn, us));
      const float maxChartW = std::min(maxChartWReserve, maxChartWShare);
      const TjChartFit fit =
          fitTjChart(std::min(ImGui::GetContentRegionAvail().x, maxChartW), us);
      if (ImGui::BeginChild("tj-chart-wrap",
                            ImVec2(static_cast<float>(fit.width), static_cast<float>(fit.height)),
                            ImGuiChildFlags_None,
                            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        drawTjChart(live.timeS, live.series, live.junctionLimitK, highlightTimeS, filmEpisodes);
      }
      ImGui::EndChild();
      ImGui::Separator();

      // Scrubbed-field viewport (the existing field-agnostic viz). AlwaysVerticalScrollbar (bug
      // fix, matching platelab-center in window_app.cpp): drawPlateViewport fits its field image
      // to GetContentRegionAvail() at a fixed aspect ratio, and a plain scrolling child's
      // vertical-scrollbar visibility lags one frame behind its own content height (Dear ImGui
      // core; ScrollbarY has no anti-oscillation guard, unlike ScrollbarX — imgui.cpp
      // ~8456-8469). Without a stable reservation, a borderline-tall render here could flip the
      // scrollbar on/off every frame — narrower avail -> a shorter aspect-locked image -> content
      // fits -> scrollbar hidden -> wider avail -> a taller image -> overflow again — moving the
      // image, and drawPlateLegend's corner-pinned legend, by the scrollbar's width each frame
      // (the reported doubled/ghosted legend, invisible in any single screenshot).
      const float vpH = std::max(180.0f * us, ImGui::GetContentRegionAvail().y - 96.0f * us);
      if (ImGui::BeginChild("transient-viewport", ImVec2(0, vpH), ImGuiChildFlags_None,
                            ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
        if (live.scrubbedResult) {
          drawPlateViewport(live.scrubbedResult, geometry, ui.viewport, viewportCache, deps,
                            materialK);
        } else {
          panel::hintText(
              "Run a march, then scrub the timeline below to inspect the field at any step.");
        }
      }
      ImGui::EndChild();

      drawTransientScrubber(ui, controller, live);
    }
    ImGui::EndChild();
  }
  ImGui::End();
}

}  // namespace cryostudio::ui
