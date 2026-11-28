// ============================================================================================
// ResultsPanel.tsx native adapter. All formatting/threshold/provenance policy lives in
// results_panel_model; this TU owns ImGui layout and component-local Apply feedback only.
// ============================================================================================
#include "plate_panels.hpp"

#include "plate_panel_widgets.hpp"
#include "results_panel_model.hpp"

#include "../ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cryostudio::ui {

namespace {

namespace panel = plate_panel_detail;

void chipBadge(const char* text, ImVec4 color) {
  const float us = cryostudio::ui::uiScale();
  const ImVec2 pad(8.0f * us, 2.0f * us);
  const ImVec2 textSize = ImGui::CalcTextSize(text);
  if (textSize.x + 2.0f * pad.x > ImGui::GetContentRegionAvail().x) {
    panel::styledWrapped(text, color);
    return;
  }
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 size(textSize.x + pad.x * 2.0f, textSize.y + pad.y * 2.0f);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const ImU32 col = ImGui::ColorConvertFloat4ToU32(color);
  dl->AddRect(p0, ImVec2(p0.x + size.x, p0.y + size.y), col, size.y * 0.5f);
  dl->AddText(ImVec2(p0.x + pad.x, p0.y + pad.y), col, text);
  ImGui::Dummy(size);
}

ImVec4 resultToneColor(PlateResultTone tone) {
  switch (tone) {
    case PlateResultTone::Hot: return panel::kHot;
    case PlateResultTone::Ok: return panel::kOk;
    case PlateResultTone::Warning: return panel::kWarn;
    case PlateResultTone::Critical: return panel::kDanger;
    case PlateResultTone::Default: return panel::kText;
  }
  return panel::kText;
}

void drawResultRows(const std::vector<PlateResultRow>& rows) {
  // Auto-proportional sizing lets a single long pressure/flow description crowd out
  // every label. Give both sides a predictable share; text wraps within each cell.
  ImGui::TableSetupColumn("Metric", ImGuiTableColumnFlags_WidthStretch, 0.48f);
  ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 0.52f);
  for (const PlateResultRow& row : rows) {
    if (!row.chip) {
      panel::resRow(row.label, row.value, resultToneColor(row.tone),
                    row.tooltip.has_value() ? row.tooltip->c_str() : nullptr,
                    row.tooltipOnValue);
      continue;
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kMuted);
    ImGui::TextWrapped("%s", row.label.c_str());
    ImGui::PopStyleColor();
    ImGui::TableNextColumn();
    chipBadge(row.value.c_str(), resultToneColor(row.tone));
  }
}

void warnList(const std::vector<cryo::SimWarning>& warnings) {
  for (const cryo::SimWarning& warning : warnings) {
    ImVec4 color(0.70f, 0.70f, 0.72f, 1.0f);
    if (warning.severity == cryo::WarningSeverity::Warning)
      color = ImVec4(1.0f, 0.80f, 0.20f, 1.0f);
    else if (warning.severity == cryo::WarningSeverity::Critical)
      color = ImVec4(1.0f, 0.35f, 0.30f, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextWrapped("▸ %s", warning.message.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", warning.code.c_str());
  }
}

void drawChannelsResults(cryo::app::AppState& state, PlateLabUiState& ui,
                         const PlateChannelsView& channels, bool readOnly) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText("Refrigerant channels");

  if (ImGui::BeginTable("##res-ch-main", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(channels.rows);
    ImGui::EndTable();
  }

  if (channels.txvLine.has_value()) {
    panel::hintText(channels.txvLine->text);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
      ImGui::SetTooltip("%s", channels.txvLine->tooltip.value_or("").c_str());
    }
  }

  const float tableHeight = ImGui::GetFrameHeightWithSpacing() *
      static_cast<float>(std::min<std::size_t>(channels.table.size(), 8) + 1) + ImGui::GetStyle().ScrollbarSize;
  if (!channels.table.empty() && ImGui::BeginTable("##res-ch-table", 7,
          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
          ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY, ImVec2(0.0f, tableHeight))) {
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ṁ (g/s)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("ΔP", ImGuiTableColumnFlags_WidthFixed);  // unit in each cell (2D.7)
    ImGui::TableSetupColumn("exit", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("dryout", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("h̄", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("charge (g)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();

    for (const PlateChannelTableRow& channel : channels.table) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.id.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.mdotGs.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.deltaP.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.exit.c_str());
      ImGui::TableNextColumn();
      if (channel.dryoutChip)
        chipBadge(channel.dryout.c_str(), resultToneColor(channel.dryoutTone));
      else
        ImGui::TextUnformatted(channel.dryout.c_str());
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", channel.dryoutTooltip.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.hMean.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(channel.chargeG.c_str());
    }
    ImGui::EndTable();
  }

  if (channels.accuracy.chip)
    chipBadge(channels.accuracy.text.c_str(), panel::kMuted);
  else
    panel::hintText(channels.accuracy.text);
  if (ImGui::IsItemHovered() && channels.accuracy.tooltip.has_value()) {
    panel::wrappedTooltip(*channels.accuracy.tooltip);  // 2D.7: the duct-model text is long
  }

  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  ImGui::BeginDisabled(readOnly);
  if (ImGui::Button("Apply duty + ΔP to loop",
                    ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
    ui.applyStatus = state.applyPlateToLoop();
  }
  ImGui::EndDisabled();
  if (readOnly && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    panel::wrappedTooltip("Run the current plate before applying its duty and pressure drop.");
  if (const auto status = presentPlateApplyStatus(ui.applyStatus); !readOnly && status.has_value()) {
    panel::styledWrapped(status->text, resultToneColor(status->tone));
  }
}

void drawFloodedResults(const PlateResultsReadyView& results) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText("Flooded level (from charge)");
  if (ImGui::BeginTable("##res-flooded", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(results.flooded->rows);
    ImGui::EndTable();
  }
  if (results.flooded->hint.has_value()) panel::hintText(*results.flooded->hint);
}

// E12β jet-impingement CHF readout — the effective ceiling + the applied/dropped/capped/floored
// state, drawn immediately after the flooded block so it sits with the CHF-margin surface.
void drawJetChfResults(const PlateResultsReadyView& results) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText("Jet CHF");
  if (ImGui::BeginTable("##res-jetchf", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(results.jetChf->rows);
    ImGui::EndTable();
  }
  if (results.jetChf->hint.has_value()) panel::hintText(*results.jetChf->hint);
}

void drawBathResults(const PlateResultsReadyView& results) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText(results.bath->title.c_str());
  if (ImGui::BeginTable("##res-bath", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(results.bath->rows);
    ImGui::EndTable();
  }
}

// E7γ TEC stage results. On thermal runaway `stages` is empty and `note` frames the degraded field
// as "TEC removed — no steady state" (the critical warning also surfaces in the warning list).
void drawTecResults(const PlateResultsReadyView& results) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText("TEC stage");
  if (results.tec->note.has_value()) panel::styledWrapped(*results.tec->note, panel::kDanger);
  for (std::size_t s = 0; s < results.tec->stages.size(); ++s) {
    const PlateTecStageView& stage = results.tec->stages[s];
    if (results.tec->stages.size() > 1) panel::hintText(stage.title);
    if (ImGui::BeginTable(("##res-tec" + std::to_string(s)).c_str(), 2,
                          ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(stage.rows);
      ImGui::EndTable();
    }
  }
}

// The results inspector returns early for the empty and failed states.
void drawPlateResultsBody(cryo::app::AppState& state, PlateLabUiState& ui) {
  const auto& plate = state.plate;
  // A failed current solve owns its diagnostic. An edit/undo can instead release the
  // current publication while its successful capture and its exact input snapshot survive.
  const bool retained = !plate.result && plate.lastCompletedResult && plate.lastCompletedResult->ok;
  const auto& result = retained ? plate.lastCompletedResult : plate.result;
  const auto& snapshot = retained ? plate.lastCompletedProvenance : plate.resultPresentationProvenance;
  const auto* provenance = snapshot ? &*snapshot : nullptr;
  const bool readOnly = retained || !state.plateResultCurrent();
  if (result && result->ok && readOnly)
    panel::hintText("Showing the last completed plate run (read-only). Choose Run plate to update these results.");
  const std::string noPlateReason = state.emptyPlateImportReason();
  const PlateResultsView& presentation = presentPlateResultsCached(
      ui.resultsPresentation, result, state.plate.running, provenance, noPlateReason);
  const auto* ready = std::get_if<PlateResultsReadyView>(&presentation);
  setPlateChannelsResultsMounted(ui, ready != nullptr && ready->channels.has_value());

  if (const auto* empty = std::get_if<PlateResultsEmptyView>(&presentation)) {
    panel::hintText(empty->message);
    return;
  }

  if (const auto* failed = std::get_if<PlateResultsFailedView>(&presentation)) {
    panel::beginCardGroup();
    panel::styledWrapped("Plate solve failed", panel::kDanger);
    panel::styledWrapped(failed->error, panel::kText);
    panel::endCardGroup(ImGui::ColorConvertFloat4ToU32(panel::kDanger));
    if (!failed->warnings.empty()) warnList(failed->warnings);
    return;
  }

  if (ready == nullptr) return;

  // D-V6-5: a non-fatal critical-warning banner above the T max headline — the failure-card visual
  // reused so a critical caveat is never buried below the fold on an otherwise successful result.
  if (!ready->criticalBanner.empty()) {
    panel::beginCardGroup();
    panel::styledWrapped("Critical warnings", panel::kDanger);
    for (const cryo::SimWarning& warning : ready->criticalBanner) {
      panel::styledWrapped(warning.message, panel::kText);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", warning.code.c_str());
    }
    panel::endCardGroup(ImGui::ColorConvertFloat4ToU32(panel::kDanger));
  }

  if (ImGui::BeginTable("##res-main", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(ready->main);
    ImGui::EndTable();
  }
  if (ready->resolutionNote) panel::warnText(*ready->resolutionNote);

  // D-V6-2/D-V6-3: the coupled-forward loop section — the honest floated operating point, headed with
  // its load qualifier ("Pool state (at N W)").
  if (ready->forwardLoop.has_value()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText(ready->forwardLoop->title.c_str());
    if (ImGui::BeginTable("##res-fwdloop", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(ready->forwardLoop->rows);
      ImGui::EndTable();
    }
  }

  if (ready->solveFor.has_value()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText("Solve for power");
    if (ImGui::BeginTable("##res-solvefor", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(ready->solveFor->rows);
      ImGui::EndTable();
    }
    if (ready->solveFor->note.has_value()) panel::styledWrapped(*ready->solveFor->note, panel::kWarn);
    if (ready->solveFor->advisory.has_value())
      panel::styledWrapped(*ready->solveFor->advisory, panel::kWarn);
  }

  if (!ready->junctions.empty()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText("Junction estimate");
    if (ImGui::BeginTable("##res-junc", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(ready->junctions);
      ImGui::EndTable();
    }
  }

  if (ready->contacts.has_value()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText("Contact stack (junction)");
    if (ImGui::BeginTable("##res-contact", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(*ready->contacts);
      ImGui::EndTable();
    }
  }

  // E13/P2 (D-E13-18): the 3-D source bodies, right after the (lumped) contact stack they are
  // the meshed alternative to.
  if (ready->sourceBodies.has_value()) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText("Source bodies");
    if (ImGui::BeginTable("##res-bodies", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(*ready->sourceBodies);
      ImGui::EndTable();
    }
  }

  if (ready->loadPlacements) {
    ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
    panel::mutedText("Load placements");
    if (ImGui::BeginTable("##res-placements", 2, ImGuiTableFlags_SizingStretchProp)) {
      drawResultRows(*ready->loadPlacements);
      ImGui::EndTable();
    }
  }
  if (ready->channels.has_value()) drawChannelsResults(state, ui, *ready->channels, readOnly);
  if (ready->flooded.has_value()) drawFloodedResults(*ready);
  if (ready->jetChf.has_value()) drawJetChfResults(*ready);
  if (ready->bath.has_value()) drawBathResults(*ready);
  if (ready->tec.has_value()) drawTecResults(*ready);
  if (!ready->warnings.empty()) warnList(ready->warnings);
}

}  // namespace

void drawPlateResultsPanel(cryo::app::AppState& state, PlateLabUiState& ui) {
  panel::beginCardGroup();
  panel::mutedText("Results");
  drawPlateResultsBody(state, ui);
  panel::endCardGroup();
}

}  // namespace cryostudio::ui
