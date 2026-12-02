// ============================================================================================
// Shared ImGui primitives plus the Plate Lab NumberField adapter.
// ============================================================================================
#include "plate_panel_widgets.hpp"

#include "number_field_model.hpp"
#include "plate_lab_view_model.hpp"

#include "../ui_scale.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>

namespace cryostudio::ui::plate_panel_detail {

// pl-panel: a bordered card. Same BeginGroup/EndGroup + manual AddRect technique as
// ui/results_view.cpp's beginCardGroup/endCardGroup (ImGui child auto-sizing needs a fixed
// height up front, which variable card content doesn't have).
void beginCardGroup() { ImGui::BeginGroup(); }

void endCardGroup(ImU32 borderColor) {
  ImGui::EndGroup();
  const ImVec2 mn = ImGui::GetItemRectMin();
  const ImVec2 mx = ImGui::GetItemRectMax();
  const bool standardBorder = borderColor == kBorder;
  const float us = cryostudio::ui::uiScale();
  ImGui::GetWindowDrawList()->AddRect(mn, mx,
      standardBorder ? IM_COL32(0x4f, 0x6c, 0x88, 255) : borderColor,
      6.0f * us, 0, (standardBorder ? 1.25f : 1.0f) * us);
}

ObjectCard::ObjectCard(const char* id, const std::string& title, bool nested) : nested_(nested) {
  const float us = cryostudio::ui::uiScale();
  ImGui::Dummy(ImVec2(0, (nested ? 3.0f : 6.0f) * us));
  ImGui::BeginGroup();
  ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2((nested ? 8.0f : 10.0f) * us, 7.0f * us));
  const ImU32 body = nested ? IM_COL32(0x19, 0x27, 0x36, 255) : IM_COL32(0x15, 0x20, 0x2d, 255);
  ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, nested ? IM_COL32(0x2c, 0x42, 0x55, 255) : IM_COL32(0x2a, 0x46, 0x60, 255));
  ImGui::PushStyleColor(ImGuiCol_TableBorderStrong, IM_COL32(0x64, 0x8b, 0xa7, 255));
  ImGui::PushStyleColor(ImGuiCol_TableBorderLight, IM_COL32(0x42, 0x5f, 0x77, 255));
  ImGui::PushStyleColor(ImGuiCol_TableRowBg, body);
  ImGui::PushStyleColor(ImGuiCol_TableRowBgAlt, body);
  tableOpen_ = ImGui::BeginTable(id, 1, ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg |
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings);
  if (tableOpen_) {
    ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
    ImGui::TableNextColumn();
    ImGui::PushStyleColor(ImGuiCol_Text, kText);
    ImGui::TextWrapped("%s", title.c_str());
    ImGui::PopStyleColor();
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
  }
}

ObjectCard::~ObjectCard() {
  if (tableOpen_) ImGui::EndTable();
  ImGui::EndGroup();
  const ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
  const float us = cryostudio::ui::uiScale();
  if (tableOpen_) {
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRect(mn, mx, IM_COL32(0x64, 0x8b, 0xa7, 255), 3.0f * us, 0, 1.5f * us);
    draw->AddLine(ImVec2(mn.x + 1.5f * us, mn.y + 2.0f * us),
        ImVec2(mn.x + 1.5f * us, mx.y - 2.0f * us),
        nested_ ? IM_COL32(0x82, 0xa6, 0xc0, 255) : IM_COL32(0x53, 0xd7, 0xf0, 255), 3.0f * us);
  }
  ImGui::PopStyleColor(5);
  ImGui::PopStyleVar();
  ImGui::Dummy(ImVec2(0, (nested_ ? 5.0f : 9.0f) * us));
}

// .pl-panel h3 / .pl-field > label: both render as small muted text (11-12px --muted in the
// web; no distinct heading font is wired here, matching the rest of this codebase).
void mutedText(const std::string& s) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(s.c_str());
  ImGui::PopStyleColor();
}

void styledWrapped(const std::string& s, ImVec4 color) {
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextWrapped("%s", s.c_str());
  ImGui::PopStyleColor();
}

void hintText(const std::string& s) { styledWrapped(s, kMuted); }
void warnText(const std::string& s) { styledWrapped(s, kWarn); }
void errorText(const std::string& s) { styledWrapped(s, kDanger); }

void wrappedTooltip(const std::string& s) {
  ImGui::BeginTooltip();
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
  ImGui::TextUnformatted(s.c_str());
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

// .pl-check / .vp-check: a checkbox with its label on the same line, optional tooltip on
// either the box or the label (title attribute on the wrapping <label>).
bool checkboxLine(const char* imguiId, const std::string& text, bool& value,
                  const char* tooltip) {
  ImGui::PushID(imguiId);
  const bool changed = ImGui::Checkbox("##cb", &value);
  bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
  ImGui::SameLine();
  ImGui::TextUnformatted(text.c_str());
  hovered = hovered || ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
  ImGui::PopID();
  if (hovered && tooltip != nullptr) ImGui::SetTooltip("%s", tooltip);
  return changed;
}

// .res-grid: a 2-column (label muted left / value right-aligned) row -- same idiom as
// ui/results_view.cpp's statRow. `tooltip` attaches to the label side by default (dt title=)
// or the value side when `tooltipOnValue` (dd title=).
void resRow(const std::string& label, const std::string& value, ImVec4 color,
            const char* tooltip, bool tooltipOnValue) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextWrapped("%s", label.c_str());
  ImGui::PopStyleColor();
  const bool labelHovered = !tooltipOnValue && tooltip != nullptr && ImGui::IsItemHovered();
  ImGui::TableNextColumn();
  const float w = ImGui::CalcTextSize(value.c_str()).x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                        std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextWrapped("%s", value.c_str());
  ImGui::PopStyleColor();
  const bool valueHovered = tooltipOnValue && tooltip != nullptr && ImGui::IsItemHovered();
  if (labelHovered || valueHovered) ImGui::SetTooltip("%s", tooltip);
}

}  // namespace cryostudio::ui::plate_panel_detail

namespace cryostudio::ui {

std::optional<double> plateNumberField(PlateLabUiState& ui, const char* label, double value,
                                       int digits,
                                       std::optional<double> min, std::optional<double> max,
                                       const char* suffix, bool disabled, float inputWidthPx,
                                       const char* title) {
  ImGui::PushID(label);
  const ImGuiID id = ImGui::GetID("##v");
  PlateFieldDraft& fb = plateFieldDraft(ui, static_cast<std::uint32_t>(id));

  // While NOT active, the text re-syncs to the canonical web spelling every frame.
  if (!fb.editing) {
    const std::string storeText = formatNumberFieldValue(value, digits);
    std::snprintf(fb.buf.data(), fb.buf.size(), "%s", storeText.c_str());
  }

  const bool haveSuffix = suffix != nullptr && suffix[0] != '\0';
  const float suffixW = haveSuffix ? ImGui::CalcTextSize(suffix).x : 0.0f;
  // Fixed widths are CSS-px mirrors -- scale by the session UI scale so web parity holds under
  // the Windows display scaler (the browser scales its px by devicePixelRatio for free).
  const float us = cryostudio::ui::uiScale();
  const float gap = haveSuffix ? 6.0f * us : 0.0f;
  float inputW = inputWidthPx >= 0.0f ? inputWidthPx * us
                                      : ImGui::GetContentRegionAvail().x - suffixW - gap;
  if (inputW < 24.0f * us) inputW = 24.0f * us;
  ImGui::SetNextItemWidth(inputW);

  if (disabled) ImGui::BeginDisabled();
  ImGui::InputText("##v", fb.buf.data(), fb.buf.size(), ImGuiInputTextFlags_CharsScientific);
  const bool activated = ImGui::IsItemActivated();
  const bool deactivated = ImGui::IsItemDeactivated();
  if (disabled) ImGui::EndDisabled();
  if (title != nullptr && title[0] != '\0' &&
      ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("%s", title);
  }

  if (activated) fb.editing = true;

  // Resolve against the canonical value computed AT DEACTIVATE (not a snapshot from activation
  // -- an external value change while focused is picked up here, same as the web blur check).
  std::optional<double> committed;
  if (deactivated) {
    fb.editing = false;
    const std::string cur = fb.buf.data();
    const NumberFieldBlurResult result =
        resolveNumberFieldBlur(cur, value, NumberFieldRules{digits, min, max});
    if (result.kind == NumberFieldBlurKind::Commit) committed = result.value;
  }

  if (haveSuffix) {
    ImGui::SameLine(0.0f, gap);
    ImGui::PushStyleColor(ImGuiCol_Text, plate_panel_detail::kMuted);
    ImGui::TextUnformatted(suffix);
    ImGui::PopStyleColor();
  }

  ImGui::PopID();
  return committed;
}

}  // namespace cryostudio::ui
