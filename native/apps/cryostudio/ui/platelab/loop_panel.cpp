// ============================================================================================
// loop_panel.cpp — E13/P2 "Loop of plates" card + results section (D-E13-17). Widget order
// only: every derived string/threshold/tone comes from loop_panel_model. No web twin —
// D-E13-11. Non-ASCII UI bytes are explicit UTF-8 escapes (the loop_panel_model.cpp idiom), so
// the literals do not depend on the host source encoding.
// ============================================================================================
#include "loop_panel.hpp"

#include "loop_panel_model.hpp"
#include "plate_panel_model.hpp"    // plateRowCellWidth / plateRowWrapBefore / sourceBodyModeNote
#include "plate_panel_widgets.hpp"  // plateNumberField + the shared card/text idioms
#include "results_panel_model.hpp"  // PlateResultRow / presentPlateApplyStatus

#include "../ui_scale.hpp"

#include <imgui.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/plate_loop_config.hpp"
#include "cryo/app/units.hpp"

namespace cryostudio::ui {

namespace {

namespace panel = plate_panel_detail;

using cryo::app::LoopInletSource;
using cryo::app::PlateLoopUI;

// --------------------------------------------------------------------------------------------
// Small ImGui idioms duplicated from results_panel.cpp's anonymous namespace (chipBadge /
// resultToneColor / drawResultRows / warnList). They are file-local there and results_panel.cpp
// is not this package's file (WP-D owns loop_panel.* only), so hoisting them into
// plate_panel_widgets.cpp would edit a neighbouring package's TU for a pure refactor. Kept
// byte-identical in behaviour; the only change is that the non-ASCII bullet is written as its
// UTF-8 escape here (house rule) instead of raw.
// --------------------------------------------------------------------------------------------

void chipBadge(const char* text, ImVec4 color) {
  const float us = cryostudio::ui::uiScale();
  const ImVec2 pad(8.0f * us, 2.0f * us);
  const ImVec2 textSize = ImGui::CalcTextSize(text);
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
  for (const PlateResultRow& row : rows) {
    if (!row.chip) {
      panel::resRow(row.label, row.value, resultToneColor(row.tone),
                    row.tooltip.has_value() ? row.tooltip->c_str() : nullptr, row.tooltipOnValue);
      continue;
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kMuted);
    ImGui::TextUnformatted(row.label.c_str());
    ImGui::PopStyleColor();
    if (row.tooltip.has_value() && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", row.tooltip->c_str());
    ImGui::TableNextColumn();
    chipBadge(row.value.c_str(), resultToneColor(row.tone));
    if (row.tooltip.has_value() && ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", row.tooltip->c_str());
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
    ImGui::TextWrapped("\xE2\x96\xB8 %s", warning.message.c_str());
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", warning.code.c_str());
  }
}

// The E5beta responsive row wrap + cell measurement (loadmap_editor.cpp's sameLineWrap /
// numberCellWidth, same reason they are file-local there: the decision itself lives in the pure
// plate_panel_model).
void sameLineWrap(float nextCellW) {
  ImGui::SameLine();
  if (plateRowWrapBefore(ImGui::GetContentRegionAvail().x, nextCellW)) ImGui::NewLine();
}

float numberCellWidth(const char* lbl, const char* suffix) {
  const float us = cryostudio::ui::uiScale();
  const bool haveSuffix = suffix != nullptr && suffix[0] != '\0';
  return plateRowCellWidth(ImGui::CalcTextSize(lbl).x, ImGui::GetStyle().ItemSpacing.x,
                           kLoadMapFieldWidthPx * us, haveSuffix ? 6.0f * us : 0.0f,
                           haveSuffix ? ImGui::CalcTextSize(suffix).x : 0.0f);
}

/// The phase the results section formats with: the resolved engine-facing inlet when it exists
/// (FromCycle is always the evaporator's two-phase leg), else the authored manual phase.
cryo::LoopPhase effectiveLoopPhase(const cryo::app::AppState& st) {
  if (const std::optional<cryo::PlateLoopInlet> inlet = st.effectiveLoopInlet())
    return inlet->phase;
  if (st.plate.loop.has_value()) return st.plate.loop->phaseManual;
  return cryo::LoopPhase::TwoPhase;
}

/// Write one per-station scale: expand the canonical (possibly empty) vector to the full
/// branch-major list, set the cell, then canonicalize back (all-ones ⇒ empty).
void writePowerScale(cryo::app::AppState& st, PlateLoopUI& loop, int branch1, int station1,
                     double value) {
  const int B = loop.branches;
  const int S = loop.stationsPerBranch;
  std::vector<double> scales;
  scales.reserve(static_cast<std::size_t>(B) * static_cast<std::size_t>(S));
  for (int b = 1; b <= B; ++b) {
    for (int s = 1; s <= S; ++s) scales.push_back(cryo::app::powerScaleAt(loop, b, s));
  }
  const std::size_t flat =
      static_cast<std::size_t>(branch1 - 1) * static_cast<std::size_t>(S) +
      static_cast<std::size_t>(station1 - 1);
  if (flat >= scales.size()) return;
  scales[flat] = value;
  loop.powerScales = cryo::app::canonicalPowerScales(std::move(scales));
  st.markPlateInputChanged();
}

}  // namespace

void drawLoopPanel(cryo::app::AppState& st, PlateLabUiState& ui, const PlateLabActions& actions) {
  panel::beginCardGroup();
  panel::mutedText("Loop of plates");

  bool enabled = st.plate.loop.has_value() && st.plate.loop->enabled;
  if (panel::checkboxLine(
          "loop-enable", "Enable loop of plates", enabled,
          "Solve N copies of this plate as stations on one coolant loop (native-only, E13/P2): "
          "each branch is a series chain, and branches split the flow until every branch sees "
          "the same \xCE\x94P.")) {
    if (!st.plate.loop.has_value()) {
      if (enabled) st.plate.loop = PlateLoopUI{};
    } else {
      st.plate.loop->enabled = enabled;
    }
    st.markPlateInputChanged();
  }

  if (!st.plate.loop.has_value()) {
    panel::endCardGroup();
    return;
  }

  PlateLoopUI& loop = *st.plate.loop;
  beginPlateDraftDomain(ui, PlateDraftDomain::Loop);
  ImGui::PushID("loop-generation");
  ImGui::PushID(static_cast<int>(plateDraftGeneration(ui, PlateDraftDomain::Loop)));

  // ---- topology: branches x stations per branch ----
  {
    const int oldB = loop.branches;
    const int oldS = loop.stationsPerBranch;
    bool shapeChanged = false;

    panel::mutedText("branches");
    ImGui::SameLine();
    if (const auto v = plateNumberField(ui, "##loop_b", static_cast<double>(loop.branches), 0,
                                        1.0, static_cast<double>(cryo::app::kLoopMaxBranches),
                                        nullptr, false, kLoadMapFieldWidthPx)) {
      const int next = static_cast<int>(*v);
      if (next != loop.branches) {
        loop.branches = next;
        shapeChanged = true;
      }
    }
    sameLineWrap(numberCellWidth("stations per branch", nullptr));
    panel::mutedText("stations per branch");
    ImGui::SameLine();
    if (const auto v =
            plateNumberField(ui, "##loop_s", static_cast<double>(loop.stationsPerBranch), 0, 1.0,
                             static_cast<double>(cryo::app::kLoopMaxStationsPerBranch), nullptr,
                             false, kLoadMapFieldWidthPx)) {
      const int next = static_cast<int>(*v);
      if (next != loop.stationsPerBranch) {
        loop.stationsPerBranch = next;
        shapeChanged = true;
      }
    }
    if (shapeChanged) {
      loop.powerScales = cryo::app::canonicalPowerScales(cryo::app::resizedPowerScales(
          loop.powerScales, oldB, oldS, loop.branches, loop.stationsPerBranch));
      st.markPlateInputChanged();
      invalidatePlateDraftDomain(ui, PlateDraftDomain::Loop);
    }
  }
  panel::mutedText(loopTopologyLabel(loop.branches, loop.stationsPerBranch));

  // ---- inlet ----
  panel::mutedText("Inlet");
  ImGui::PushID("loop-inlet");
  if (ImGui::RadioButton("from cycle result", loop.source == LoopInletSource::FromCycle) &&
      loop.source != LoopInletSource::FromCycle) {
    loop.source = LoopInletSource::FromCycle;
    st.markPlateInputChanged();
  }
  if (ImGui::RadioButton("manual", loop.source == LoopInletSource::Manual) &&
      loop.source != LoopInletSource::Manual) {
    loop.source = LoopInletSource::Manual;
    st.markPlateInputChanged();
  }
  ImGui::PopID();

  if (const std::optional<std::string> readout = loopInletReadout(st, loop.source)) {
    // The model returns the advisory in the same slot as the readout; the "No solved cycle …"
    // opening is its discriminator (loop_panel_model.cpp).
    const bool advisory = readout->rfind("No solved cycle", 0) == 0;
    panel::styledWrapped(*readout, advisory ? panel::kWarn : panel::kText);
  }

  if (loop.source == LoopInletSource::Manual) {
    panel::mutedText("Fluid");
    ImGui::PushID("loop-fluid");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::BeginCombo("##loop_fluid", loop.fluidManual.c_str())) {
      for (const cryo::FluidInfo& fluid : st.fluids) {
        const bool selected = fluid.name == loop.fluidManual;
        if (ImGui::Selectable(fluid.name.c_str(), selected) && !selected) {
          loop.fluidManual = fluid.name;
          st.markPlateInputChanged();
        }
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();

    panel::mutedText("Phase");
    ImGui::PushID("loop-phase");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const bool twoPhaseNow = loop.phaseManual == cryo::LoopPhase::TwoPhase;
    if (ImGui::BeginCombo("##loop_phase",
                          twoPhaseNow ? "two-phase" : "single-phase (liquid)")) {
      if (ImGui::Selectable("two-phase", twoPhaseNow) && !twoPhaseNow) {
        loop.phaseManual = cryo::LoopPhase::TwoPhase;
        st.markPlateInputChanged();
      }
      if (ImGui::Selectable("single-phase (liquid)", !twoPhaseNow) && twoPhaseNow) {
        loop.phaseManual = cryo::LoopPhase::SinglePhase;
        st.markPlateInputChanged();
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();

    panel::mutedText("Loop mass flow");
    if (const auto v = plateNumberField(ui, "Loop mass flow", cryo::app::toGs(loop.mdotManual), 2,
                                        0.01, std::nullopt, "g/s")) {
      loop.mdotManual = *v / 1e3;
      st.markPlateInputChanged();
    }
    panel::mutedText("Loop inlet pressure");
    if (const auto v = plateNumberField(ui, "Loop inlet pressure",
                                        cryo::app::toBar(loop.pressureManual), 3, 0.05,
                                        std::nullopt, "bar")) {
      loop.pressureManual = cryo::app::fromBar(*v);
      st.markPlateInputChanged();
    }
    if (loop.phaseManual == cryo::LoopPhase::TwoPhase) {
      panel::mutedText("Loop inlet quality");
      if (const auto v = plateNumberField(ui, "Loop inlet quality", loop.qualityManual, 2, 0.0,
                                          1.0, nullptr)) {
        loop.qualityManual = *v;
        st.markPlateInputChanged();
      }
    } else {
      panel::mutedText("Loop inlet temperature");
      if (const auto v = plateNumberField(ui, "Loop inlet temperature",
                                          cryo::app::toC(loop.temperatureManual), 1, -200.0,
                                          400.0, "\xC2\xB0" "C")) {
        loop.temperatureManual = cryo::app::fromC(*v);
        st.markPlateInputChanged();
      }
    }
  }

  // ---- E0 station coolant reference ----
  {
    bool mean = loop.e0Reference == cryo::E0Reference::Mean;
    if (panel::checkboxLine(
            "loop-e0", "Station coolant at mean enthalpy", mean,
            "Off: a uniform-h station sees its inlet coolant temperature (N = 1 reproduces the "
            "single plate exactly). On: the mid-rise temperature (T_in + T_out)/2.")) {
      loop.e0Reference = mean ? cryo::E0Reference::Mean : cryo::E0Reference::Inlet;
      st.markPlateInputChanged();
    }
  }
  panel::hintText(
      "Stations reuse this plate's coolant mode: with channels enabled each station marches the "
      "carried (\xE1\xB9\x81, P, h); without channels each station is a uniform-h plate at its "
      "station coolant temperature \xE2\x80\x94 a two-phase coolant then sits at Tsat(P) with no "
      "rise.");

  // ---- per-station power scale ----
  panel::mutedText("Per-station power scale");
  if (ImGui::BeginTable("##loop_scales", 2, ImGuiTableFlags_SizingStretchProp)) {
    int row = 0;
    for (int b = 1; b <= loop.branches; ++b) {
      for (int s = 1; s <= loop.stationsPerBranch; ++s) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        panel::mutedText(cryo::app::loopStationId(b, s));
        ImGui::TableNextColumn();
        ImGui::PushID(row);
        if (const auto v = plateNumberField(ui, "##loop_scale",
                                            cryo::app::powerScaleAt(loop, b, s), 2, 0.01, 10.0,
                                            "\xC3\x97", false, kLoadMapFieldWidthPx)) {
          writePowerScale(st, loop, b, s, *v);
        }
        ImGui::PopID();
        ++row;
      }
    }
    ImGui::EndTable();
  }
  if (ImGui::SmallButton("Reset scales")) {
    loop.powerScales.clear();
    st.markPlateInputChanged();
    invalidatePlateDraftDomain(ui, PlateDraftDomain::Loop);
  }

  // ---- advisories (predictions, never gates — the loadmap_editor advisory rule) ----
  if (const std::optional<std::string> blocker = st.loopRunBlocker()) panel::warnText(*blocker);
  if (const std::optional<std::string> modeNote = sourceBodyModeNote(st.plate))
    panel::warnText(*modeNote);
  if (const std::optional<std::string> cost =
          loopCostNote(loop.branches, loop.stationsPerBranch)) {
    panel::hintText(*cost);
  }

  // ---- Run loop + progress ----
  {
    const bool canRun = st.plate.mesh != nullptr &&
                        st.workerStatus() == cryo::app::WorkerStatus::Ready && !st.plate.running;
    if (!canRun) ImGui::BeginDisabled();
    if (ImGui::Button(st.plate.running ? "Solving\xE2\x80\xA6" : "Run loop",
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
      if (actions.runPlateLoop) actions.runPlateLoop();
    }
    if (!st.plate.mesh && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      panel::wrappedTooltip(noPlateTooltip(st));
    if (!canRun) ImGui::EndDisabled();

    if (st.plate.running) {
      const std::optional<double> pct =
          st.plate.progress.has_value() ? st.plate.progress->pct : std::nullopt;
      const float frac = pct.has_value() ? static_cast<float>(*pct / 100.0)
                                         : static_cast<float>(-1.0 * ImGui::GetTime());
      ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), "");
      std::string line =
          st.plate.progress.has_value() ? st.plate.progress->note : std::string("working");
      if (pct.has_value()) line += " \xE2\x80\x94 " + cryo::app::fmt(*pct, 0) + "%";
      panel::hintText(line);
    }
  }

  ImGui::PopID();
  ImGui::PopID();
  endPlateDraftDomain(ui, PlateDraftDomain::Loop);
  panel::endCardGroup();
}

void drawLoopResultsPanel(cryo::app::AppState& st, PlateLabUiState& ui) {
  if (!st.plate.loopResult) return;

  const LoopResultsView view = presentLoopResults(*st.plate.loopResult,
                                                  st.plate.loopStationSelected,
                                                  effectiveLoopPhase(st));

  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText(view.title);

  if (view.error.has_value()) panel::errorText(*view.error);

  if (!view.rows.empty() &&
      ImGui::BeginTable("##res-loop-main", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(view.rows);
    ImGui::EndTable();
  }

  if (!view.table.empty() &&
      ImGui::BeginTable("##res-loop", 7,
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingStretchProp)) {
    ImGui::TableSetupColumn("station", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("\xE1\xB9\x81 (g/s)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("T in", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("T out", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("\xCE\x94P (kPa)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("duty (W)", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableSetupColumn("T max", ImGuiTableColumnFlags_WidthFixed);
    ImGui::TableHeadersRow();
    for (const LoopStationRow& station : view.table) {
      const ImVec4 color = resultToneColor(station.tone);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::PushStyleColor(ImGuiCol_Text, color);
      ImGui::TextUnformatted(station.id.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.mdotGs.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.tIn.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.tOut.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.deltaPKpa.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.dutyW.c_str());
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(station.tMax.c_str());
      ImGui::PopStyleColor();
    }
    ImGui::EndTable();
  }

  if (!view.stationChoices.empty()) {
    panel::mutedText("Show station");
    ImGui::PushID("loop-station");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const std::size_t sel = static_cast<std::size_t>(view.selected);
    if (ImGui::BeginCombo("##loop_station", view.stationChoices[sel].c_str())) {
      for (std::size_t i = 0; i < view.stationChoices.size(); ++i) {
        const bool selected = i == sel;
        if (ImGui::Selectable(view.stationChoices[i].c_str(), selected) && !selected)
          st.selectLoopStation(static_cast<int>(i));
      }
      ImGui::EndCombo();
    }
    ImGui::PopID();
    panel::hintText(
        "The 3-D view and the rows above show the selected station; the loop rows describe the "
        "whole loop.");
  }

  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  if (ImGui::Button("Apply loop duty + \xCE\x94P to loop",
                    ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
    ui.loopApplyStatus = st.applyPlateLoopToLoop();
  }
  if (const auto status = presentPlateApplyStatus(ui.loopApplyStatus); status.has_value())
    panel::styledWrapped(status->text, resultToneColor(status->tone));

  if (!view.warnings.empty()) warnList(view.warnings);
}

}  // namespace cryostudio::ui
