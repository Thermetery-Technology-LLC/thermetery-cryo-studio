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
  ImGui::GetWindowDrawList()->AddRect(mn, mx, borderColor, 6.0f * cryostudio::ui::uiScale());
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
  ImGui::TextUnformatted(label.c_str());
  ImGui::PopStyleColor();
  const bool labelHovered = !tooltipOnValue && tooltip != nullptr && ImGui::IsItemHovered();
  ImGui::TableNextColumn();
  const float w = ImGui::CalcTextSize(value.c_str()).x;
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                        std::max(0.0f, ImGui::GetContentRegionAvail().x - w));
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  ImGui::TextUnformatted(value.c_str());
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
