// ============================================================================================
// ui/transient/profile_editor.cpp — Surface 1: per-source power-profile editor (NATIVE-ONLY).
// PWL breakpoint table (sorted-by-t, non-negative — invariants in transient_view_model), preset
// generators (params here → Lane B's generator via the controller seam), and CSV import (file
// dialog + Lane B's canonical resample via the seam; the raw CSV is never stored). Sources
// without a profile show their static-power passthrough. See transient_panels.hpp.
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "ui/platelab/plate_panel_widgets.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace {
namespace panel = plate_panel_detail;
namespace ca = cryo::app;

std::string sourceName(const cryo::HeatSourceRect& s, std::size_t index) {
  if (s.label.has_value() && !s.label->empty()) return *s.label;
  return "src " + std::to_string(index + 1);
}
}  // namespace

void drawTransientProfileEditor(cryo::app::AppState& st, TransientUiState& ui,
                                const TransientController& controller) {
  const float us = cryostudio::ui::uiScale();
  const std::vector<cryo::HeatSourceRect>& sources = st.plate.load.sources;

  ImGui::PushStyleColor(ImGuiCol_Text, panel::kText);
  ImGui::TextUnformatted("Power profiles");
  ImGui::PopStyleColor();

  if (sources.empty()) {
    panel::hintText("No heat sources — add sources in the Plate Lab load map first.");
    return;
  }

  // Keep the selected source in range.
  if (ui.selectedSource < 0) ui.selectedSource = 0;
  if (ui.selectedSource >= static_cast<int>(sources.size()))
    ui.selectedSource = static_cast<int>(sources.size()) - 1;

  // --- source picker -----------------------------------------------------------------------
  const std::size_t sel = static_cast<std::size_t>(ui.selectedSource);
  const std::string preview = sourceName(sources[sel], sel);
  ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 160.0f * us));
  if (ImGui::BeginCombo("##transient_source", preview.c_str())) {
    for (std::size_t i = 0; i < sources.size(); ++i) {
      const bool selected = static_cast<int>(i) == ui.selectedSource;
      std::string label = sourceName(sources[i], i);
      if (hasTransientProfile(ui, static_cast<int>(i))) label += "  \xE2\x97\x8F";  // ● has profile
      if (ImGui::Selectable(label.c_str(), selected)) ui.selectedSource = static_cast<int>(i);
    }
    ImGui::EndCombo();
  }

  const int srcIdx = ui.selectedSource;
  const double staticW = sources[sel].power;

  // Lane B binds profiles to sources BY LABEL (SourceProfile{label, profile}); an unlabeled
  // source cannot bind (TRANSIENT_PROFILE_UNMATCHED) and would hold its static power. Warn early.
  if (!sources[sel].label.has_value() || sources[sel].label->empty()) {
    panel::warnText(
        "This source has no label — profiles bind by label, so give it a label in the Plate Lab "
        "load map for its profile to apply.");
  }

  // --- static passthrough vs. active profile -----------------------------------------------
  if (!hasTransientProfile(ui, srcIdx)) {
    panel::hintText("Static power (no profile): " + ca::fmtQ(staticW) +
                    " held for the whole march.");
    if (ImGui::Button("Add profile from static power")) {
      setTransientProfile(ui, srcIdx, TransientProfile{{0.0, staticW}, {ui.spec.durationS, staticW}});
    }
  } else {
    if (ImGui::SmallButton("Clear profile")) clearTransientProfile(ui, srcIdx);
    ImGui::SameLine();
    panel::hintText("This source overrides its static power with the PWL profile below.");

    // --- PWL breakpoint table -----------------------------------------------------------------
    TransientProfile profile = *transientProfileFor(ui, srcIdx);  // copy for edits
    bool dirty = false;

    if (ImGui::BeginTable("##pwl", 3,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_SizingStretchProp)) {
      ImGui::TableSetupColumn("t (s)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("power (W)", ImGuiTableColumnFlags_WidthStretch);
      ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 28.0f * us);
      ImGui::TableHeadersRow();

      std::optional<std::size_t> removeRow;
      for (std::size_t r = 0; r < profile.size(); ++r) {
        ImGui::TableNextRow();
        ImGui::PushID(static_cast<int>(r));

        ImGui::TableNextColumn();
        std::optional<double> tv =
            transientNumberField(ui, "##t", profile[r].t, 3, 0.0, ui.spec.durationS, nullptr, false,
                                 -1.0f, "Breakpoint time (clamped to the march duration)");
        if (tv.has_value()) {
          profile = setBreakpointTime(std::move(profile), r, *tv);
          dirty = true;
        }

        ImGui::TableNextColumn();
        // Re-fetch the row: setBreakpointTime above may have re-sorted (only fires on commit, so
        // within a frame at most one of the two cells commits — the other reads the fresh copy).
        const double powerNow = r < profile.size() ? profile[r].powerW : 0.0;
        std::optional<double> pv = transientNumberField(ui, "##p", powerNow, 1, 0.0, 100000.0, "W",
                                                        false, -1.0f, "Power at this breakpoint");
        if (pv.has_value()) {
          profile = setBreakpointPower(std::move(profile), r, *pv);
          dirty = true;
        }

        ImGui::TableNextColumn();
        if (ImGui::SmallButton("\xC3\x97")) removeRow = r;  // ×
        ImGui::PopID();
      }
      ImGui::EndTable();

      if (removeRow.has_value()) {
        profile = removeProfileBreakpoint(std::move(profile), *removeRow);
        dirty = true;
      }
    }

    if (ImGui::Button("+ Add breakpoint")) {
      const double lastT = profile.empty() ? 0.0 : profile.back().t;
      const double lastP = profile.empty() ? staticW : profile.back().powerW;
      const double nextT = std::min(lastT + ui.spec.durationS * 0.1, ui.spec.durationS);
      profile = addProfileBreakpoint(std::move(profile), nextT, lastP);
      dirty = true;
    }

    if (dirty) setTransientProfile(ui, srcIdx, std::move(profile));
  }

  ImGui::Dummy(ImVec2(0.0f, 4.0f * us));

  // --- preset row ---------------------------------------------------------------------------
  panel::mutedText("Preset");
  ImGui::SetNextItemWidth(std::max(1.0f, ImGui::GetContentRegionAvail().x - 160.0f * us));
  if (ImGui::BeginCombo("##transient_preset", transientPresetLabel(ui.presetKind))) {
    const TransientPresetKind kinds[] = {TransientPresetKind::Constant, TransientPresetKind::Step,
                                         TransientPresetKind::Pl1Pl2,
                                         TransientPresetKind::PulseTrain};
    for (TransientPresetKind k : kinds) {
      if (ImGui::Selectable(transientPresetLabel(k), k == ui.presetKind)) ui.presetKind = k;
    }
    ImGui::EndCombo();
  }

  const TransientPresetFieldMask mask = transientPresetFieldMask(ui.presetKind);
  TransientPresetParams& p = ui.presetParams;
  const float fieldW = 100.0f;
  const auto pField = [&](bool show, const char* id, const char* label, double& value, int digits,
                          double minV, std::optional<double> maxV, const char* suffix) {
    if (!show) return;
    panel::mutedText(label);
    ImGui::SameLine();
    std::optional<double> v =
        transientNumberField(ui, id, value, digits, minV, maxV, suffix, false, fieldW);
    if (v.has_value()) value = *v;
  };
  pField(mask.constantW, "##pc", "power", p.constantW, 1, 0.0, 100000.0, "W");
  pField(mask.step0W, "##ps0", "before", p.step0W, 1, 0.0, 100000.0, "W");
  pField(mask.step1W, "##ps1", "after", p.step1W, 1, 0.0, 100000.0, "W");
  pField(mask.stepTimeS, "##pst", "at t", p.stepTimeS, 2, 0.0, ui.spec.durationS, "s");
  pField(mask.pl2W, "##ppl2", "PL2", p.pl2W, 1, 0.0, 100000.0, "W");
  pField(mask.pl1W, "##ppl1", "PL1", p.pl1W, 1, 0.0, 100000.0, "W");
  pField(mask.tauS, "##ptau", "Tau", p.tauS, 2, 0.0, ui.spec.durationS, "s");
  pField(mask.pulseHighW, "##pph", "high", p.pulseHighW, 1, 0.0, 100000.0, "W");
  pField(mask.pulseLowW, "##ppl", "low", p.pulseLowW, 1, 0.0, 100000.0, "W");
  pField(mask.pulsePeriodS, "##ppp", "period", p.pulsePeriodS, 2, 0.0, std::nullopt, "s");
  pField(mask.pulseDuty, "##ppd", "duty", p.pulseDuty, 2, 0.0, 1.0, nullptr);

  const TransientPresetValidation valid =
      validatePresetParams(ui.presetKind, p, ui.spec.durationS);
  for (const std::string& problem : valid.problems) panel::warnText(problem);

  ImGui::BeginDisabled(!valid.ok);
  if (ImGui::Button("Compile preset to profile")) {
    const TransientPresetParams norm =
        normalizePresetParams(ui.presetKind, p, ui.spec.durationS);
    TransientProfile compiled =
        controller.compilePreset
            ? controller.compilePreset(ui.presetKind, norm, ui.spec.durationS)
            : compilePresetProfileFallback(ui.presetKind, norm, ui.spec.durationS);
    setTransientProfile(ui, srcIdx, std::move(compiled));
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Replace this source's profile with the compiled preset.");

  // --- CSV import --------------------------------------------------------------------------
  if (controller.importCsv) {
    ImGui::SameLine();
    if (ImGui::Button("Import CSV…")) {
      std::optional<TransientProfile> imported = controller.importCsv();
      if (imported.has_value()) setTransientProfile(ui, srcIdx, std::move(*imported));
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(
          "Load a t,power CSV; it is parsed and canonically resampled onto the schedule (the "
          "resampled PWL replaces the table — the raw CSV is never stored).");
  }
}

}  // namespace cryostudio::ui
