// builder_palette.cpp — N6.2 [S] lane: port of src/ui/builder/Palette.tsx (contract in the hpp).
//
// The pane draws itself with ImDrawList (matching builder_canvas.cpp's painting style) rather
// than composing built-in ImGui widgets, so the box model (icon box / text column / wrapped
// description) can match the CSS numbers exactly. Each card is a single InvisibleButton sized to
// its measured content height; ImGui's own hover/click tracking drives the tooltip + add-part
// action. The surrounding builder window pushes ImGuiStyleVar_ItemSpacing to (0,0) (see
// main.cpp drawBuilderWindow), so vertical gaps between stacked items are added explicitly here
// via ImGui::Dummy rather than relying on default item spacing.
//
// DEVIATIONS:
//   - "Parts" (h3, text-transform:uppercase) is rendered as the literal rendered bytes "PARTS"
//     — matching what the CSS actually puts on screen, not the JSX source casing.
//   - No small-caps/letter-spacing font variant is wired (same accepted gap as
//     ui/results_view.cpp's cardTitle/sectionTitle) — color + case are the load-bearing match.
//   - .palette-card's :active translateY(1px) press nudge is not reproduced (purely decorative).
#include "ui/builder/builder_palette.hpp"

#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>

#include "cryo/app/builder_interaction.hpp"
#include "cryo/app/graph_types.hpp"
#include "ui/builder/part_icons.hpp"

namespace cryostudio::ui {

namespace {

// src/index.css :root palette (hex-verbatim — see ui/ph_diagram.cpp / ui/results_view.cpp for
// the established "these ARE the source of truth, the CSS var() fallbacks are dead" precedent).
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);  // --panel-2 (card bg)
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);  // --border (card border)
constexpr ImU32 kText = IM_COL32(0xd8, 0xe4, 0xef, 255);    // --text (card name)
constexpr ImU32 kMuted = IM_COL32(0x7e, 0x93, 0xa9, 255);   // --muted (title / desc / hint)
constexpr ImU32 kAccent = IM_COL32(0x53, 0xd7, 0xf0, 255);  // --accent (hover mix)

ImU32 mixColor(ImU32 a, ImU32 b, float t) {
  const ImVec4 va = ImGui::ColorConvertU32ToFloat4(a);
  const ImVec4 vb = ImGui::ColorConvertU32ToFloat4(b);
  const ImVec4 r(va.x * t + vb.x * (1.0f - t), va.y * t + vb.y * (1.0f - t),
                 va.z * t + vb.z * (1.0f - t), 1.0f);
  return ImGui::ColorConvertFloat4ToU32(r);
}

// builder.css .palette-card box model (CSS px — the palette pane is never zoomed, but every
// value scales with the session UI scale: explicit-size AddText/CalcTextSizeA bypass
// FontScaleDpi, so these must carry the Windows display scale themselves; the browser gets
// the same effect from devicePixelRatio. Draw, measurement, and the InvisibleButton hit rect
// all derive from ONE snapshot, so text can never overflow its card (fix 2026-07-11).
struct PalettePx {
  float titleFont, nameFont, descFont, hintFont;
  float iconBox, iconGlyph, iconRadius, cardRadius, padX, padY, gap, vGap;
};
PalettePx palettePx() {
  const float s = uiScale();
  PalettePx px;
  px.titleFont = 11.0f * s;
  px.nameFont = 13.0f * s;
  px.descFont = 11.0f * s;
  px.hintFont = 11.5f * s;
  px.iconBox = 32.0f * s;
  px.iconGlyph = 20.0f * s;
  px.iconRadius = 6.0f * s;  // calc(var(--radius) - 2px)
  px.cardRadius = 8.0f * s;  // var(--radius)
  px.padX = 9.0f * s;
  px.padY = 8.0f * s;
  px.gap = 10.0f * s;   // icon <-> text column gap
  px.vGap = 6.0f * s;   // .builder-palette flex gap between cards
  return px;
}
constexpr ImU32 kIconBoxBg = IM_COL32(0, 0, 0, 64);  // rgba(0,0,0,0.25)

// Palette.tsx ORDER (PART_KINDS order happens to match; spelled out for contract clarity).
constexpr cryo::app::PartKind kOrder[7] = {
    cryo::app::PartKind::Compressor, cryo::app::PartKind::Condenser,
    cryo::app::PartKind::Evaporator, cryo::app::PartKind::Coldplate,
    cryo::app::PartKind::Txv,        cryo::app::PartKind::Captube,
    cryo::app::PartKind::Cascadehx,
};

// Palette.tsx DESCRIPTIONS, byte-verbatim (\xCE\xB5 = U+03B5 GREEK SMALL LETTER EPSILON,
// \xE2\x80\x94 = U+2014 EM DASH — both in the embedded font's glyph ranges, main.cpp:1531-1536).
const char* descriptionFor(cryo::app::PartKind kind) {
  using cryo::app::PartKind;
  switch (kind) {
    case PartKind::Compressor: return "Sets refrigerant + mass flow; one per loop";
    case PartKind::Condenser: return "Rejects heat to air or water (\xCE\xB5-NTU)";
    case PartKind::Evaporator: return "Cools a medium stream (chiller / air coil)";
    case PartKind::Coldplate: return "Imposed electronics load in watts";
    case PartKind::Txv: return "Expansion valve holding fixed superheat";
    case PartKind::Captube: return "Capillary tube \xE2\x80\x94 superheat floats";
    case PartKind::Cascadehx: return "Couples the low and high stages of a cascade";
  }
  return "";
}

struct CardMetrics {
  float textColW{0};
  ImVec2 nameSz{0, 0};
  ImVec2 descSz{0, 0};  // .y is the WRAPPED height at textColW
  float rowH{0};        // max(icon box, name+desc column)
  float cardH{0};
};

CardMetrics measureCard(ImFont* font, const PalettePx& px, cryo::app::PartKind kind,
                        float fullWidth) {
  CardMetrics m;
  m.textColW = std::max(0.0f, fullWidth - 2.0f * px.padX - px.iconBox - px.gap);
  m.nameSz = font->CalcTextSizeA(px.nameFont, FLT_MAX, 0.0f, cryo::app::partLabel(kind));
  m.descSz = font->CalcTextSizeA(px.descFont, FLT_MAX, m.textColW, descriptionFor(kind));
  const float textColH = m.nameSz.y + m.descSz.y;
  m.rowH = std::max(px.iconBox, textColH);
  m.cardH = 2.0f * px.padY + m.rowH;
  return m;
}

// Draws one full-width palette card and returns true iff it was clicked this frame.
bool drawPaletteCard(ImDrawList* dl, ImFont* font, const PalettePx& px,
                     cryo::app::PartKind kind, float width) {
  const CardMetrics m = measureCard(font, px, kind, width);
  const ImVec2 cardMin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(cryo::app::toString(kind), ImVec2(width, m.cardH));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  if (hovered) ImGui::SetTooltip("Add %s", cryo::app::partLabel(kind));
  const ImVec2 cardMax(cardMin.x + width, cardMin.y + m.cardH);

  // .palette-card (+ :hover border-color/background mixes)
  const ImU32 bg = hovered ? mixColor(kAccent, kPanel2, 0.07f) : kPanel2;
  const ImU32 border = hovered ? mixColor(kAccent, kBorder, 0.45f) : kBorder;
  dl->AddRectFilled(cardMin, cardMax, bg, px.cardRadius);
  dl->AddRect(cardMin, cardMax, border, px.cardRadius, 1.0f);

  const float rowTop = cardMin.y + px.padY;
  const float iconTop = rowTop + (m.rowH - px.iconBox) * 0.5f;
  const ImVec2 iconMin(cardMin.x + px.padX, iconTop);
  const ImVec2 iconMax(iconMin.x + px.iconBox, iconMin.y + px.iconBox);
  dl->AddRectFilled(iconMin, iconMax, kIconBoxBg, px.iconRadius);
  const ImVec2 iconCenter((iconMin.x + iconMax.x) * 0.5f, (iconMin.y + iconMax.y) * 0.5f);
  drawPartIcon(dl, kind, iconCenter, px.iconGlyph, partKindColor(kind));

  const float textX = iconMax.x + px.gap;
  const float textTop = rowTop + (m.rowH - (m.nameSz.y + m.descSz.y)) * 0.5f;
  dl->AddText(font, px.nameFont, ImVec2(textX, textTop), kText, cryo::app::partLabel(kind));
  dl->AddText(font, px.descFont, ImVec2(textX, textTop + m.nameSz.y), kMuted,
              descriptionFor(kind), nullptr, m.textColW);

  return clicked;
}

}  // namespace

void drawBuilderPalette(cryo::app::AppState& app, BuilderUiState& ui) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* font = ImGui::GetFont();
  const PalettePx px = palettePx();
  const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);

  // .palette-title: "Parts" + text-transform:uppercase -> the literal rendered bytes "PARTS".
  {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    dl->AddText(font, px.titleFont, pos, kMuted, "PARTS");
    const float titleH = font->CalcTextSizeA(px.titleFont, FLT_MAX, 0.0f, "PARTS").y;
    ImGui::Dummy(ImVec2(width, titleH));
  }
  ImGui::Dummy(ImVec2(width, px.vGap + 4.0f * uiScale()));  // flex gap(6) + h3 margin-bottom(4)

  for (cryo::app::PartKind kind : kOrder) {
    if (drawPaletteCard(dl, font, px, kind, width)) {
      cryo::app::addPartFromPalette(ui.canvas, app, kind, ui.canvasSizeScreen);
    }
    ImGui::Dummy(ImVec2(width, px.vGap));
  }

  // .palette-hint (margin-top:auto pins it to the pane's bottom edge) — byte-verbatim.
  const char* hint =
      "Wire parts left \xE2\x86\x92 right following the refrigerant flow, back into the "
      "compressor suction.";
  const ImVec2 hintSz = font->CalcTextSizeA(px.hintFont, FLT_MAX, width, hint);
  const float remaining = ImGui::GetContentRegionAvail().y;
  if (remaining > hintSz.y) ImGui::Dummy(ImVec2(width, remaining - hintSz.y));
  const ImVec2 hintPos = ImGui::GetCursorScreenPos();
  dl->AddText(font, px.hintFont, hintPos, kMuted, hint, nullptr, width);
  ImGui::Dummy(ImVec2(width, hintSz.y));
}

}  // namespace cryostudio::ui
