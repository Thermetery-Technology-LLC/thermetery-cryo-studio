// ============================================================================================
// Shared ImGui primitives and palette for the native Workshop panel adapters.
// Presentation models own strings and policy; these helpers own only recurring layout/style.
// ============================================================================================
#pragma once

#include <imgui.h>

#include <string>

namespace cryostudio::ui::workshop_panel_detail {

inline constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};
inline constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};
inline constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};
inline constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};

inline constexpr ImU32 kBg = IM_COL32(0x0b, 0x0f, 0x14, 0xff);
inline constexpr ImU32 kPanel = IM_COL32(0x11, 0x18, 0x23, 0xff);
inline constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 0xff);
inline constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 0xff);
inline constexpr ImU32 kTextU32 = IM_COL32(0xd8, 0xe4, 0xef, 0xff);
inline constexpr ImU32 kMutedU32 = IM_COL32(0x7e, 0x93, 0xa9, 0xff);
inline constexpr ImU32 kAccentU32 = IM_COL32(0x53, 0xd7, 0xf0, 0xff);
inline constexpr ImU32 kWarnU32 = IM_COL32(0xf0, 0xb4, 0x29, 0xff);
inline constexpr ImU32 kHudBg = IM_COL32(0x11, 0x18, 0x23, 0xe0);
inline constexpr ImU32 kDangerBg12 = IM_COL32(0xff, 0x5c, 0x5c, 0x1f);
inline constexpr ImU32 kAccentBg6 = IM_COL32(0x53, 0xd7, 0xf0, 0x0f);

void mutedText(const char* text);
void mutedTextWrapped(const char* text);

void pillChip(const char* label, const char* value, ImU32 borderColor, ImU32 backgroundColor,
              ImU32 labelColor, ImU32 valueColor);
float pillChipWidth(const char* label, const char* value);
void chipSameLineWrap(float nextWidth);
void fluidChip(const std::string& refrigerant);

enum class StaleBadgeStyle { Outline, Filled };
void staleBadge(StaleBadgeStyle style = StaleBadgeStyle::Outline,
                const char* text = "stale");

void readoutRow(const std::string& label, const std::string& value);

}  // namespace cryostudio::ui::workshop_panel_detail
