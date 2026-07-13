// ============================================================================================
// Shared Workshop panel ImGui primitives. Mirrors the recurring workshop.css panel idioms.
// ============================================================================================
#include "ui/workshop/workshop_panel_widgets.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <vector>

#include "ui/ui_scale.hpp"

namespace cryostudio::ui::workshop_panel_detail {

void mutedText(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextUnformatted(text);
  ImGui::PopStyleColor();
}

void mutedTextWrapped(const char* text) {
  ImGui::PushStyleColor(ImGuiCol_Text, kMuted);
  ImGui::TextWrapped("%s", text);
  ImGui::PopStyleColor();
}

void pillChip(const char* label, const char* value, ImU32 borderColor, ImU32 backgroundColor,
              ImU32 labelColor, ImU32 valueColor) {
  const float padX = 8.0f * uiScale();
  const float padY = 3.0f * uiScale();
  const float gap = 5.0f * uiScale();
  const bool hasLabel = label != nullptr && label[0] != '\0';
  const bool hasValue = value != nullptr && value[0] != '\0';
  const ImVec2 labelSize = hasLabel ? ImGui::CalcTextSize(label) : ImVec2(0, 0);
  const ImVec2 valueSize = hasValue ? ImGui::CalcTextSize(value) : ImVec2(0, 0);
  const float innerWidth =
      labelSize.x + ((hasLabel && hasValue) ? gap : 0.0f) + valueSize.x;
  const ImVec2 size(padX * 2.0f + innerWidth,
                    padY * 2.0f + std::max(labelSize.y, valueSize.y));
  const ImVec2 position = ImGui::GetCursorScreenPos();
  ImGui::Dummy(size);
  ImDrawList* drawList = ImGui::GetWindowDrawList();
  const float rounding = size.y * 0.5f;
  drawList->AddRectFilled(position, ImVec2(position.x + size.x, position.y + size.y),
                          backgroundColor, rounding);
  drawList->AddRect(position, ImVec2(position.x + size.x, position.y + size.y), borderColor,
                    rounding);
  float x = position.x + padX;
  if (hasLabel) {
    drawList->AddText(ImVec2(x, position.y + padY), labelColor, label);
    x += labelSize.x + gap;
  }
  if (hasValue) drawList->AddText(ImVec2(x, position.y + padY), valueColor, value);
}

float pillChipWidth(const char* label, const char* value) {
  const bool hasLabel = label != nullptr && label[0] != '\0';
  const bool hasValue = value != nullptr && value[0] != '\0';
  float width = 16.0f * uiScale();
  if (hasLabel) width += ImGui::CalcTextSize(label).x;
  if (hasLabel && hasValue) width += 5.0f * uiScale();
  if (hasValue) width += ImGui::CalcTextSize(value).x;
  return width;
}

void chipSameLineWrap(float nextWidth) {
  ImGui::SameLine(0.0f, 6.0f * uiScale());
  if (ImGui::GetContentRegionAvail().x < nextWidth) ImGui::NewLine();
}

void fluidChip(const std::string& refrigerant) {
  pillChip(nullptr, refrigerant.c_str(), kBorder, kPanel2, kMutedU32, kAccentU32);
}

void staleBadge(StaleBadgeStyle style, const char* text) {
  if (style == StaleBadgeStyle::Filled) {
    // .ws-tube-stale-badge: 9px/700 uppercase, .08em tracking, 1px 6px padding,
    // warning fill, and no outline. DejaVu Sans ships as one weight, so the second draw is a
    // small native approximation of CSS font-weight:700 rather than falling back to pillChip's
    // normal-size outlined geometry.
    std::string upper = text != nullptr ? text : "";
    for (char& ch : upper) {
      if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - ('a' - 'A'));
    }

    const float scale = uiScale();
    const float fontSize = 9.0f * scale;
    const float tracking = fontSize * 0.08f;
    const float padX = 6.0f * scale;
    const float padY = 1.0f * scale;
    ImFont* const font = ImGui::GetFont();
    std::vector<float> advances;
    advances.reserve(upper.size());
    float textWidth = 0.0f;
    float textHeight = 0.0f;
    for (const char ch : upper) {
      const char glyph[2] = {ch, '\0'};
      const ImVec2 size = font->CalcTextSizeA(
          fontSize, std::numeric_limits<float>::max(), 0.0f, glyph);
      advances.push_back(size.x);
      textWidth += size.x;
      textHeight = std::max(textHeight, size.y);
    }
    if (advances.size() > 1) {
      textWidth += tracking * static_cast<float>(advances.size() - 1);
    }

    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 size(textWidth + padX * 2.0f, textHeight + padY * 2.0f);
    ImGui::Dummy(size);
    ImDrawList* const drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(position,
                            ImVec2(position.x + size.x, position.y + size.y),
                            kWarnU32, size.y * 0.5f);
    float x = position.x + padX;
    for (std::size_t i = 0; i < upper.size(); ++i) {
      const char glyph[2] = {upper[i], '\0'};
      const ImVec2 glyphPosition(x, position.y + padY);
      drawList->AddText(font, fontSize, glyphPosition, kBg, glyph);
      drawList->AddText(font, fontSize,
                        ImVec2(glyphPosition.x + 0.35f * scale, glyphPosition.y),
                        kBg, glyph);
      x += advances[i] + tracking;
    }
    return;
  }
  pillChip(nullptr, text, kWarnU32, kPanel2, kWarnU32, kWarnU32);
}

void readoutRow(const std::string& label, const std::string& value) {
  const float startX = ImGui::GetCursorPosX();
  const float rowWidth = ImGui::GetContentRegionAvail().x;
  mutedText(label.c_str());
  const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
  ImGui::SameLine(std::max(startX, startX + rowWidth - valueWidth));
  ImGui::TextUnformatted(value.c_str());
}

}  // namespace cryostudio::ui::workshop_panel_detail
