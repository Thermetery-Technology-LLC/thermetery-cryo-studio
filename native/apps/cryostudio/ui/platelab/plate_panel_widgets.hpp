// ============================================================================================
// Shared ImGui primitives for the native Plate Lab panel renderers.
//
// This is an implementation header, not the public panel facade. Public entry points remain in
// plate_panels.hpp; the named detail namespace gives the split renderer TUs one definition of
// the palette/layout idioms that previously lived in plate_panels.cpp's anonymous namespace.
// ============================================================================================
#pragma once

#include <imgui.h>

#include <optional>
#include <string>

namespace cryostudio::ui {

struct PlateLabUiState;

/// Shared Plate Lab NumberField adapter. Returns a committed value in display units only on
/// the frame where editing commits; draft lifetime and parsing are owned by the view model.
std::optional<double> plateNumberField(PlateLabUiState& ui, const char* label, double value,
                                       int digits,
                                       std::optional<double> min, std::optional<double> max,
                                       const char* suffix, bool disabled = false,
                                       float inputWidthPx = -1.0f,
                                       const char* title = nullptr);

namespace plate_panel_detail {

// index.css :root theme values (hex-verbatim -- same source of truth as ui/results_view.cpp /
// ui/builder/inspector.cpp).
inline constexpr ImVec4 kText{0xd8 / 255.0f, 0xe4 / 255.0f, 0xef / 255.0f, 1.0f};
inline constexpr ImVec4 kMuted{0x7e / 255.0f, 0x93 / 255.0f, 0xa9 / 255.0f, 1.0f};
inline constexpr ImVec4 kAccent{0x53 / 255.0f, 0xd7 / 255.0f, 0xf0 / 255.0f, 1.0f};
inline constexpr ImVec4 kHot{0xff / 255.0f, 0x8a / 255.0f, 0x3d / 255.0f, 1.0f};
inline constexpr ImVec4 kOk{0x43 / 255.0f, 0xd1 / 255.0f, 0x8a / 255.0f, 1.0f};
inline constexpr ImVec4 kWarn{0xf0 / 255.0f, 0xb4 / 255.0f, 0x29 / 255.0f, 1.0f};
inline constexpr ImVec4 kDanger{0xff / 255.0f, 0x5c / 255.0f, 0x5c / 255.0f, 1.0f};
inline constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);

void beginCardGroup();
void endCardGroup(ImU32 borderColor = kBorder);

/// Variable-height editor card. A single-column table provides background/padding without
/// introducing a child scroll area. IDs must be stable when the editable title changes.
class ObjectCard {
 public:
  ObjectCard(const char* id, const std::string& title, bool nested = false);
  ~ObjectCard();
  ObjectCard(const ObjectCard&) = delete;
  ObjectCard& operator=(const ObjectCard&) = delete;
 private:
  bool tableOpen_{false};
  bool nested_{false};
};

void mutedText(const std::string& s);
void styledWrapped(const std::string& s, ImVec4 color);
void hintText(const std::string& s);
void warnText(const std::string& s);
void errorText(const std::string& s);

/// A sentence-length tooltip: ImGui::SetTooltip never wraps, so a long reason runs off-screen.
void wrappedTooltip(const std::string& s);

bool checkboxLine(const char* imguiId, const std::string& text, bool& value,
                  const char* tooltip = nullptr);

void resRow(const std::string& label, const std::string& value, ImVec4 color = kText,
            const char* tooltip = nullptr, bool tooltipOnValue = false);

}  // namespace plate_panel_detail

}  // namespace cryostudio::ui
