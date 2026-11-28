// ============================================================================================
// loop_panel.cpp — E13/P2 "Loop of plates" card + results section (D-E13-17). Widget order
// only: every derived string/threshold/tone comes from loop_panel_model. No web twin —
// D-E13-11. Non-ASCII UI bytes are explicit UTF-8 escapes (the loop_panel_model.cpp idiom), so
// the literals do not depend on the host source encoding.
// ============================================================================================
#include "loop_panel.hpp"

#include "coolant_fluid_editor_model.hpp"  // E18 2F.4: the custom-fluid editor
#include "loop_panel_model.hpp"
#include "plate_panel_model.hpp"    // plateRowCellWidth / plateRowWrapBefore / sourceBodyModeNote
#include "plate_panel_widgets.hpp"  // plateNumberField + the shared card/text idioms
#include "results_panel_model.hpp"  // PlateResultRow / presentPlateApplyStatus

#include "../ui_scale.hpp"

#include <imgui.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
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
                    row.tooltip.has_value() ? row.tooltip->c_str() : nullptr, row.tooltipOnValue);
      continue;
    }
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kMuted);
    ImGui::TextWrapped("%s", row.label.c_str());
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

// --------------------------------------------------------------------------------------------
// E18 2F.3 — the chiller-loop authoring sections (spec 2F, "User interface"). Every label,
// unit, note, issue and visibility decision comes from presentLoopChillerCard; every write goes
// through a loop_panel_model setter (a user mutator: markUserEdit, one plate.loop write, one
// revision bump), so one committed field is one undo step inside the shell's frame transaction,
// and an unchanged or refused value is none. Each section has its own function: 2F.4 adds the
// custom-fluid editor to drawLoopFluidSection, 2F.5 the property preview to it, and 2F.6 the
// results, ΔP bar, curve plot and Apply buttons to drawLoopResultsPanel.
// --------------------------------------------------------------------------------------------

/// Keep a setter's refusal or notice for the card (shown while its revision stands).
void recordCommit(cryo::app::AppState& st, PlateLabUiState& ui, const LoopCommit& commit) {
  recordLoopCommit(ui.loopCardMessage, commit, st.plateInputRevision);
}

/// One loop number field: muted label, text box, unit. The draft lives in the Loop draft domain
/// (plateFieldDraft, as plateNumberField keeps it); the box shows "" for an absent key. Returns
/// the blur verdict on the frame the box loses focus (resolveLoopFieldBlur decides it).
LoopFieldBlur loopNumberField(PlateLabUiState& ui, const char* id, const LoopNumberField& field) {
  panel::mutedText(field.label);
  ImGui::PushID(id);
  const ImGuiID gid = ImGui::GetID("##v");
  PlateFieldDraft& fb = plateFieldDraft(ui, static_cast<std::uint32_t>(gid));
  const std::string shown = loopFieldShownText(field);
  if (!fb.editing) std::snprintf(fb.buf.data(), fb.buf.size(), "%s", shown.c_str());

  const bool haveUnit = !field.unit.empty();
  const float us = cryostudio::ui::uiScale();
  const float unitW = haveUnit ? ImGui::CalcTextSize(field.unit.c_str()).x : 0.0f;
  const float gap = haveUnit ? 6.0f * us : 0.0f;
  float inputW = ImGui::GetContentRegionAvail().x - unitW - gap;
  if (inputW < 24.0f * us) inputW = 24.0f * us;
  ImGui::SetNextItemWidth(inputW);
  ImGui::InputText("##v", fb.buf.data(), fb.buf.size(), ImGuiInputTextFlags_CharsScientific);
  if (ImGui::IsItemActivated()) fb.editing = true;
  LoopFieldBlur out;
  if (ImGui::IsItemDeactivated()) {
    fb.editing = false;
    out = resolveLoopFieldBlur(fb.buf.data(), shown, field);
  }
  if (haveUnit) {
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_Text, panel::kMuted);
    ImGui::TextUnformatted(field.unit.c_str());
    ImGui::PopStyleColor();
  }
  ImGui::PopID();
  return out;
}

/// A loop number field whose committed or cleared value goes to `set` (a model setter).
template <class Setter>
void loopNumberRow(cryo::app::AppState& st, PlateLabUiState& ui, const char* id,
                   const LoopNumberField& field, Setter&& set) {
  const LoopFieldBlur blur = loopNumberField(ui, id, field);
  if (blur.kind == LoopFieldBlurKind::Commit || blur.kind == LoopFieldBlurKind::Clear)
    recordCommit(st, ui, set(blur.value));
}

/// A combo over `choices`; returns the picked index on the frame a different row is picked.
std::optional<int> loopChoiceCombo(const char* id, const std::vector<std::string>& choices,
                                   int selected) {
  std::optional<int> picked;
  if (choices.empty()) return picked;
  const int shown = selected >= 0 && selected < static_cast<int>(choices.size()) ? selected : 0;
  ImGui::PushID(id);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##combo", choices[static_cast<std::size_t>(shown)].c_str())) {
    for (std::size_t i = 0; i < choices.size(); ++i) {
      const bool isSelected = static_cast<int>(i) == selected;
      if (ImGui::Selectable(choices[i].c_str(), isSelected) && !isSelected)
        picked = static_cast<int>(i);
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  return picked;
}

void loopIssueList(const std::vector<std::string>& issues) {
  for (const std::string& issue : issues) panel::warnText(issue);
}

void loopSectionHeading(const std::string& title) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  ImGui::Separator();
  panel::mutedText(title);
}

/// The "Chiller loop" checkbox (setChillerLoop: enable restores the stash, disable fills it) and,
/// with the chiller off, the note on kept-but-ignored fluid, pump and lines.
void drawLoopChillerToggle(cryo::app::AppState& st, PlateLabUiState& ui,
                           const LoopChillerCardView& view) {
  bool on = view.chillerOn;
  if (panel::checkboxLine("loop-chiller", view.toggleLabel, on, view.toggleTooltip.c_str())) {
    recordCommit(st, ui, setChillerLoop(st, ui.chillerSinkStash, on));
  }
  if (view.ignoredNote.has_value()) panel::hintText(*view.ignoredNote);
}

/// Fluid: the loop's own coolant list (every row an explicit spec), the custom row (2F.4 opens
/// the editor from it), the INCOMP mass fraction, the source hint, the notes and the issues.
/// E18 2F.4: the custom-fluid editor (coolant_fluid_editor_model draws nothing itself): the name,
/// the ten value fields, the span and ceiling lines, the verdict, and Use / Cancel. A field edit
/// changes only the draft; "Use this fluid" is commitCustomFluid (refused while the verdict
/// stands, one undo step otherwise). No CoolProp and no solver-thread call (the preview is 2F.5).
void drawCustomFluidEditor(cryo::app::AppState& st, PlateLabUiState& ui) {
  const CustomFluidEditorView view = presentCustomFluidEditor(*ui.customFluidDraft, *st.plate.loop);
  ImGui::PushID("loop-custom-fluid");
  panel::beginCardGroup();
  panel::mutedText(view.title);
  panel::hintText(view.intro);
  panel::mutedText(view.labelLabel);
  {
    std::array<char, kCustomFluidLabelMaxBytes + 1> buf{};
    std::snprintf(buf.data(), buf.size(), "%s", view.labelText.c_str());
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    if (ImGui::InputText("##cf_label", buf.data(), buf.size()))
      setCustomFluidLabel(*ui.customFluidDraft, buf.data());
  }
  panel::hintText(view.labelHint);
  for (const CustomFluidFieldView& f : view.fields) {
    const LoopFieldBlur blur = loopNumberField(ui, f.id.c_str(), f.number);
    if (blur.kind == LoopFieldBlurKind::Commit || blur.kind == LoopFieldBlurKind::Clear)
      setCustomFluidShown(*ui.customFluidDraft, f.field, blur.value);
  }
  panel::hintText(view.spanText);
  if (!view.verdict.ceilingText.empty()) panel::hintText(view.verdict.ceilingText);
  for (const std::string& note : view.verdict.notes) panel::hintText(note);
  if (view.verdict.message.has_value()) panel::warnText(*view.verdict.message);
  ImGui::BeginDisabled(!view.verdict.canCommit);
  const bool use = ImGui::SmallButton(view.commitButton.c_str());
  ImGui::EndDisabled();
  ImGui::SameLine();
  const bool cancel = ImGui::SmallButton(view.cancelButton.c_str());
  panel::endCardGroup();
  ImGui::PopID();
  if (use) recordCommit(st, ui, commitCustomFluid(st, ui.customFluidDraft));
  else if (cancel) ui.customFluidDraft.reset();
}

/// E18 2F.5: the property preview under the Fluid section (presentLoopCoolantPreview decides
/// every string, the advisory and whether numbers are shown). The shell's per-frame poll
/// (window_app.cpp pollCoolantPreview) fills ui.coolantPreview; nothing here calls CoolProp or
/// the solver thread, and nothing here writes the document.
void drawLoopCoolantPreview(const cryo::app::AppState& st, const PlateLabUiState& ui) {
  const LoopCoolantPreviewView view =
      presentLoopCoolantPreview(coolantPreviewRequest(st), ui.coolantPreview);
  if (!view.show) return;
  ImGui::PushID("loop-coolant-preview");
  panel::mutedText(view.title);
  panel::hintText(view.anchorLine);
  if (view.anchorNote.has_value()) panel::hintText(*view.anchorNote);
  if (view.pendingNote.has_value()) panel::hintText(*view.pendingNote);
  for (const LoopCoolantPreviewRow& row : view.rows) {
    panel::mutedText(row.label);
    ImGui::SameLine();
    ImGui::TextUnformatted(row.value.c_str());
  }
  if (view.advisory.has_value()) {
    panel::styledWrapped(*view.advisory, view.advisoryCritical ? panel::kDanger : panel::kWarn);
  }
  for (const std::string& message : view.messages) panel::warnText(message);
  ImGui::PopID();
}

void drawLoopFluidSection(cryo::app::AppState& st, PlateLabUiState& ui,
                          const LoopFluidSectionView& view) {
  loopSectionHeading(view.title);
  ImGui::PushID("loop-sec-fluid");
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (ImGui::BeginCombo("##loop_coolant", view.comboLabel.c_str())) {
    const std::vector<LoopCoolantOption> options = loopCoolantOptions();
    for (std::size_t i = 0; i < options.size(); ++i) {
      const bool isSelected = static_cast<int>(i) == view.selected;
      if (ImGui::Selectable(options[i].label.c_str(), isSelected) && !isSelected)
        recordCommit(st, ui, selectLoopCoolant(st, options[i]));
    }
    // E18 2F.4: "Custom…" opens the custom-fluid editor on the current fluid (a custom fluid's
    // values, else an empty draft). Nothing is written until the editor commits.
    if (ImGui::Selectable(view.customRow.c_str(), false))
      openCustomFluidEditor(st, ui.customFluidDraft);
    ImGui::EndCombo();
  }
  if (ui.customFluidDraft.has_value() && st.plate.loop.has_value())
    drawCustomFluidEditor(st, ui);
  if (view.showMassFraction) {
    loopNumberRow(st, ui, "loop_mass_fraction", view.massFraction,
                  [&](std::optional<double> v) {
                    return v.has_value() ? setLoopCoolantMassFraction(st, *v) : LoopCommit{};
                  });
  }
  panel::hintText(view.hint);
  for (const std::string& note : view.notes) panel::hintText(note);
  loopIssueList(view.issues);
  drawLoopCoolantPreview(st, ui);
  ImGui::PopID();
}

/// Pump: "Add pump" when none is authored, else the kind, the flow (L/min or g/s), the curve
/// coefficients and efficiency, heat to the fluid, the notes and the issues.
void drawLoopPumpSection(cryo::app::AppState& st, PlateLabUiState& ui,
                         const LoopPumpSectionView& view) {
  loopSectionHeading(view.title);
  ImGui::PushID("loop-sec-pump");
  if (!view.present) {
    if (view.absentNote.has_value()) panel::hintText(*view.absentNote);
    if (ImGui::SmallButton(view.addButton.c_str())) recordCommit(st, ui, addLoopPump(st));
    loopIssueList(view.issues);
    ImGui::PopID();
    return;
  }
  if (const std::optional<int> kind = loopChoiceCombo("loop_pump_kind", view.kindChoices,
                                                       view.kindSelected)) {
    recordCommit(st, ui, setLoopPumpKind(st, loopPumpKindAt(*kind)));
  }
  loopNumberRow(st, ui, "loop_pump_vflow", view.volumeFlow, [&](std::optional<double> v) {
    return setLoopPumpNumber(st, LoopPumpField::VolumeFlow, v);
  });
  loopNumberRow(st, ui, "loop_pump_mdot", view.mdot, [&](std::optional<double> v) {
    return setLoopPumpNumber(st, LoopPumpField::Mdot, v);
  });
  panel::hintText(view.flowNote);
  if (view.showCurve) {
    loopNumberRow(st, ui, "loop_pump_a0", view.a0, [&](std::optional<double> v) {
      return setLoopPumpNumber(st, LoopPumpField::A0, v);
    });
    loopNumberRow(st, ui, "loop_pump_a1", view.a1, [&](std::optional<double> v) {
      return setLoopPumpNumber(st, LoopPumpField::A1, v);
    });
    loopNumberRow(st, ui, "loop_pump_a2", view.a2, [&](std::optional<double> v) {
      return setLoopPumpNumber(st, LoopPumpField::A2, v);
    });
    loopNumberRow(st, ui, "loop_pump_eff", view.efficiency, [&](std::optional<double> v) {
      return setLoopPumpNumber(st, LoopPumpField::Efficiency, v);
    });
    panel::hintText(view.curveNote);
  }
  if (view.showHeatToFluid) {
    bool heat = view.heatToFluid;
    if (panel::checkboxLine("loop-pump-heat", view.heatToFluidLabel, heat))
      recordCommit(st, ui, setLoopPumpHeatToFluid(st, heat));
  }
  loopIssueList(view.issues);
  ImGui::PopID();
}

/// One line of the Lines section: add it, or its numbers and a remove button.
void drawLoopLine(cryo::app::AppState& st, PlateLabUiState& ui, const LoopLineView& view,
                  LoopLineEnd end) {
  ImGui::PushID(end == LoopLineEnd::Supply ? "loop-line-supply" : "loop-line-return");
  panel::mutedText(view.title);
  if (!view.present) {
    if (ImGui::SmallButton(view.addButton.c_str())) recordCommit(st, ui, addLoopLine(st, end));
    ImGui::PopID();
    return;
  }
  const auto row = [&](const char* id, const LoopNumberField& field, LoopLineField which) {
    loopNumberRow(st, ui, id, field, [&](std::optional<double> v) {
      return setLoopLineNumber(st, end, which, v);
    });
  };
  row("length", view.length, LoopLineField::Length);
  row("bore", view.innerDiameter, LoopLineField::InnerDiameter);
  row("bends", view.bends, LoopLineField::Bends);
  row("heat_gain", view.heatGain, LoopLineField::HeatGain);
  row("ambient_t", view.ambientT, LoopLineField::AmbientT);
  row("ambient_ua", view.ambientUA, LoopLineField::AmbientUA);
  if (ImGui::SmallButton(view.removeButton.c_str())) recordCommit(st, ui, removeLoopLine(st, end));
  ImGui::PopID();
}

/// Lines: the supply and return lines, the hint and the issues.
void drawLoopLinesSection(cryo::app::AppState& st, PlateLabUiState& ui,
                          const LoopLinesSectionView& view) {
  loopSectionHeading(view.title);
  ImGui::PushID("loop-sec-lines");
  drawLoopLine(st, ui, view.supply, LoopLineEnd::Supply);
  drawLoopLine(st, ui, view.ret, LoopLineEnd::Return);
  panel::hintText(view.hint);
  loopIssueList(view.issues);
  ImGui::PopID();
}

/// Chiller: the sink kind, its numbers (setpoint supply T, or evaporator UA and Tsat), the
/// fromCycle note and the issues.
void drawLoopChillerSection(cryo::app::AppState& st, PlateLabUiState& ui,
                            const LoopChillerSectionView& view) {
  loopSectionHeading(view.title);
  ImGui::PushID("loop-sec-chiller");
  if (const std::optional<int> kind = loopChoiceCombo("loop_sink_kind", view.kindChoices,
                                                       view.kindSelected)) {
    recordCommit(st, ui, setLoopSinkKind(st, loopSinkKindAt(*kind)));
  }
  if (view.showSupplyT) {
    loopNumberRow(st, ui, "loop_sink_supply", view.supplyT, [&](std::optional<double> v) {
      return setLoopSinkNumber(st, LoopSinkField::SupplyT, v);
    });
  }
  if (view.showUA) {
    loopNumberRow(st, ui, "loop_sink_ua", view.UA, [&](std::optional<double> v) {
      return setLoopSinkNumber(st, LoopSinkField::UA, v);
    });
    loopNumberRow(st, ui, "loop_sink_tsat", view.Tsat, [&](std::optional<double> v) {
      return setLoopSinkNumber(st, LoopSinkField::Tsat, v);
    });
  }
  if (view.fromCycleNote.has_value()) panel::hintText(*view.fromCycleNote);
  loopIssueList(view.issues);
  ImGui::PopID();
}

/// The four sections, in the spec's order, and the card message (a refusal or the disable
/// notice) while its revision stands.
void drawLoopChillerSections(cryo::app::AppState& st, PlateLabUiState& ui,
                             const LoopChillerCardView& view) {
  if (view.chillerOn) {
    drawLoopFluidSection(st, ui, view.fluid);
    drawLoopPumpSection(st, ui, view.pump);
    drawLoopLinesSection(st, ui, view.lines);
    drawLoopChillerSection(st, ui, view.chiller);
    ImGui::Separator();
  }
  if (const std::optional<LoopCardMessage> message =
          visibleLoopCardMessage(ui.loopCardMessage, st.plateInputRevision)) {
    panel::styledWrapped(message->text, message->refusal ? panel::kWarn : panel::kText);
  }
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

  // ---- E18 2F.3: the chiller-loop toggle. The view is taken once, before any section writes;
  // a write this frame shows from the next frame on (the immediate-mode norm).
  const LoopChillerCardView chillerView = presentLoopChillerCard(st);
  drawLoopChillerToggle(st, ui, chillerView);

  // ---- inlet ----
  // With the chiller loop on, the source radio, refrigerant, phase, mass flow and inlet
  // temperature/quality are hidden (the loop does not use them; D-E15-11) and the pressure is
  // drawn alone under the model's label ("Pump discharge pressure") with the datum note.
  if (chillerView.hideInletFields) {
    panel::mutedText(chillerView.pressureLabel);
    if (const auto v = plateNumberField(ui, chillerView.pressureLabel.c_str(),
                                        cryo::app::toBar(loop.pressureManual), 3, 0.05,
                                        std::nullopt, "bar")) {
      loop.pressureManual = cryo::app::fromBar(*v);
      st.markPlateInputChanged();
    }
    if (chillerView.datumNote.has_value()) panel::hintText(*chillerView.datumNote);
  } else {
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
      panel::mutedText(chillerView.pressureLabel);
      if (const auto v = plateNumberField(ui, chillerView.pressureLabel.c_str(),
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
  }  // chiller loop off: the refrigerant inlet fields

  // ---- E18 2F.3: Fluid, Pump, Lines and Chiller (chiller loop on) + the card message ----
  drawLoopChillerSections(st, ui, chillerView);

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
    const std::string geometryReason = st.emptyPlateImportReason();
    const bool canRun = st.plate.mesh != nullptr && geometryReason.empty() &&
                        st.workerStatus() == cryo::app::WorkerStatus::Ready && !st.plate.running;
    if (!canRun) ImGui::BeginDisabled();
    if (ImGui::Button(st.plate.running ? "Solving\xE2\x80\xA6" : "Run loop",
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
      if (actions.runPlateLoop) actions.runPlateLoop();
    }
    if ((!geometryReason.empty() || !st.plate.mesh) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      panel::wrappedTooltip(geometryReason.empty() ? noPlateTooltip(st) : geometryReason);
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

namespace {

// --------------------------------------------------------------------------------------------
// E18 2F.6: the chiller loop's results. Every string, share, sample and bound comes from
// presentLoopSecondaryResults; these functions map them into pixels only.
// --------------------------------------------------------------------------------------------

/// The stacked pressure-drop bar: one rectangle per segment, widths by share, then a legend row
/// per segment in the same colour.
void drawLoopDpBar(const LoopDpBarView& bar) {
  const float us = cryostudio::ui::uiScale();
  panel::mutedText(bar.title);
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bar.tooltip.c_str());
  static constexpr std::array<ImVec4, 3> kSegmentColors = {panel::kAccent, panel::kHot, panel::kOk};
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = 12.0f * us;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList* dl = ImGui::GetWindowDrawList();
  float x = origin.x;
  for (std::size_t i = 0; i < bar.segments.size(); ++i) {
    const float w = static_cast<float>(bar.segments[i].share) * width;
    const float x1 = i + 1 == bar.segments.size() ? origin.x + width : x + w;
    if (x1 > x) {
      dl->AddRectFilled(ImVec2(x, origin.y), ImVec2(x1, origin.y + height),
                        ImGui::ColorConvertFloat4ToU32(kSegmentColors[i % kSegmentColors.size()]));
    }
    x = x1;
  }
  dl->AddRect(origin, ImVec2(origin.x + width, origin.y + height), panel::kBorder);
  ImGui::Dummy(ImVec2(width, height));
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", bar.tooltip.c_str());
  if (ImGui::BeginTable("##res-loop-dp", 2, ImGuiTableFlags_SizingStretchProp)) {
    for (std::size_t i = 0; i < bar.segments.size(); ++i) {
      panel::resRow(bar.segments[i].label, bar.segments[i].value,
                    kSegmentColors[i % kSegmentColors.size()]);
    }
    ImGui::EndTable();
  }
}

/// The pump-curve plot: the sampled curve as a polyline, the operating point as a dot and the
/// system ΔP at that flow as a cross, inside a framed rectangle labelled at its edges.
void drawLoopPumpCurve(const LoopPumpCurvePlot& plot) {
  const float us = cryostudio::ui::uiScale();
  panel::mutedText(plot.title);
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = 120.0f * us;
  const ImVec2 p0 = ImGui::GetCursorScreenPos();
  const ImVec2 p1(p0.x + width, p0.y + height);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRect(p0, p1, panel::kBorder);
  if (plot.xMax > 0 && plot.yMax > 0 && plot.mdotKgS.size() == plot.dpPa.size()) {
    const auto map = [&](double m, double dp) {
      return ImVec2(p0.x + static_cast<float>(m / plot.xMax) * width,
                    p1.y - static_cast<float>(dp / plot.yMax) * height);
    };
    std::vector<ImVec2> points;
    points.reserve(plot.mdotKgS.size());
    for (std::size_t i = 0; i < plot.mdotKgS.size(); ++i)
      points.push_back(map(plot.mdotKgS[i], plot.dpPa[i]));
    dl->PushClipRect(p0, p1, true);
    if (points.size() >= 2) {
      dl->AddPolyline(points.data(), static_cast<int>(points.size()),
                      ImGui::ColorConvertFloat4ToU32(panel::kAccent), ImDrawFlags_None, 2.0f * us);
    }
    const ImVec2 sys = map(plot.operatingMdot, plot.systemDp);
    const float c = 4.0f * us;
    const ImU32 muted = ImGui::ColorConvertFloat4ToU32(panel::kMuted);
    dl->AddLine(ImVec2(sys.x - c, sys.y - c), ImVec2(sys.x + c, sys.y + c), muted, 1.5f * us);
    dl->AddLine(ImVec2(sys.x - c, sys.y + c), ImVec2(sys.x + c, sys.y - c), muted, 1.5f * us);
    dl->AddCircleFilled(map(plot.operatingMdot, plot.operatingDp), 4.0f * us,
                        ImGui::ColorConvertFloat4ToU32(panel::kHot));
    dl->PopClipRect();
  }
  ImGui::Dummy(ImVec2(width, height));
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", plot.caption.c_str());
  panel::mutedText(plot.yLabel + " top " + plot.yMaxLabel + "   " + plot.xLabel + " right " +
                   plot.xMaxLabel);
  panel::hintText(plot.operatingLabel);
}

void drawLoopSecondaryResults(const LoopSecondaryResultsView& view) {
  ImGui::Dummy(ImVec2(0.0f, 4.0f * cryostudio::ui::uiScale()));
  panel::mutedText(view.title);
  if (!view.rows.empty() &&
      ImGui::BeginTable("##res-loop-secondary", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(view.rows);
    ImGui::EndTable();
  }
  if (view.dpBar.has_value()) drawLoopDpBar(*view.dpBar);
  if (!view.curveRows.empty() &&
      ImGui::BeginTable("##res-loop-curve", 2, ImGuiTableFlags_SizingStretchProp)) {
    drawResultRows(view.curveRows);
    ImGui::EndTable();
  }
  if (view.curvePlot.has_value()) drawLoopPumpCurve(*view.curvePlot);
  if (view.curvePlotNote.has_value()) panel::hintText(*view.curvePlotNote);
}

}  // namespace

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

  const float tableHeight = ImGui::GetFrameHeightWithSpacing() *
      static_cast<float>(std::min<std::size_t>(view.table.size(), 8) + 1) + ImGui::GetStyle().ScrollbarSize;
  if (!view.table.empty() && ImGui::BeginTable("##res-loop", 7,
          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
          ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY, ImVec2(0.0f, tableHeight))) {
    ImGui::TableSetupScrollFreeze(0, 1);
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

  // E18 2F.6: the chiller loop's own results (D-E15-13), the ΔP bar and the pump-curve plot.
  const std::optional<cryo::PumpSpec> pump =
      st.plate.loop.has_value() ? st.plate.loop->pump : std::nullopt;
  if (const auto secondary = presentLoopSecondaryResults(*st.plate.loopResult, pump,
                                                         st.plateLoopResultCurrent());
      secondary.has_value()) {
    drawLoopSecondaryResults(*secondary);
  }

  // E18 2F.6: the button switch (presentLoopApplyButtons). With a sink the DX button is hidden;
  // the Evaporator button shows for evaporator-UA and fromCycle sinks, and its press is applied
  // by the shell (window_app.cpp takes the request after every column has drawn).
  const LoopApplyButtonsView buttons = presentLoopApplyButtons(st.plate.loop);
  ImGui::Dummy(ImVec2(0.0f, 6.0f * cryostudio::ui::uiScale()));
  const bool loopReadOnly = !st.plateLoopResultCurrent();
  if (loopReadOnly && (buttons.showDxApply || buttons.showEvaporatorApply))
    panel::hintText("Run the current loop before applying these results.");
  ImGui::BeginDisabled(loopReadOnly);
  if (buttons.showDxApply) {
    if (ImGui::Button(buttons.dxApplyLabel.c_str(),
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
      ui.loopApplyStatus = st.applyPlateLoopToLoop();
    }
    if (const auto status = presentPlateApplyStatus(ui.loopApplyStatus); !loopReadOnly && status.has_value())
      panel::styledWrapped(status->text, resultToneColor(status->tone));
  }
  if (buttons.showEvaporatorApply) {
    if (ImGui::Button(buttons.evaporatorApplyLabel.c_str(),
                      ImVec2(ImGui::GetContentRegionAvail().x, 0.0f))) {
      requestEvaporatorApply(ui);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", buttons.evaporatorApplyTooltip.c_str());
    if (const auto status = presentEvaporatorApplyStatus(ui.evaporatorApplyStatus);
        !loopReadOnly && status.has_value())
      panel::styledWrapped(status->text, resultToneColor(status->tone));
  }

  ImGui::EndDisabled();

  if (!view.warnings.empty()) warnList(view.warnings);
}

}  // namespace cryostudio::ui
