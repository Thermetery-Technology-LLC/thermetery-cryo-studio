// builder_palette.cpp — N6.2 [S] lane: port of src/ui/builder/Palette.tsx (contract in the hpp).
//
// The pane draws itself with ImDrawList (matching builder_canvas.cpp's painting style) rather
// than composing built-in ImGui widgets, so the box model (icon box / text column / wrapped
// description) can match the CSS numbers exactly. Each card is a single InvisibleButton sized to
// its measured content height; ImGui's own hover/click tracking drives the tooltip + add-part
// action. The surrounding builder window pushes ImGuiStyleVar_ItemSpacing to (0,0) (see
// window_app.cpp drawBuilderWindow), so vertical gaps between stacked items are added explicitly here
// via ImGui::Dummy rather than relying on default item spacing.
//
// DEVIATIONS:
//   - "Parts" (h3, text-transform:uppercase) is rendered as the literal rendered bytes "PARTS"
//     — matching what the CSS actually puts on screen, not the JSX source casing.
//   - No small-caps/letter-spacing font variant is wired (same accepted gap as
//     ui/results_view.cpp's cardTitle/sectionTitle) — color + case are the load-bearing match.
//   - The embedded UI asset is regular DejaVu Sans only, so the CSS title/name 650/600 weights
//     remain regular here. Line boxes and wrapping follow device-pixel-aligned CSS geometry.
//   - .palette-card's :active translateY(1px) press nudge is not reproduced (purely decorative).
#include "ui/builder/builder_palette.hpp"

#include "ui/builder/builder_palette_layout.hpp"
#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>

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

constexpr ImU32 kIconBoxBg = IM_COL32(0, 0, 0, 64);  // rgba(0,0,0,0.25)

// Palette.tsx ORDER (PART_KINDS order happens to match; spelled out for contract clarity).
constexpr cryo::app::PartKind kOrder[7] = {
    cryo::app::PartKind::Compressor, cryo::app::PartKind::Condenser,
    cryo::app::PartKind::Evaporator, cryo::app::PartKind::Coldplate,
    cryo::app::PartKind::Txv,        cryo::app::PartKind::Captube,
    cryo::app::PartKind::Cascadehx,
};

// Palette.tsx DESCRIPTIONS, byte-verbatim (\xCE\xB5 = U+03B5 GREEK SMALL LETTER EPSILON,
// \xE2\x80\x94 = U+2014 EM DASH — both are in the embedded UI font's glyph ranges).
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

const char* nextWrappedLineStart(const char* text, const char* end) {
  while (text < end && (*text == ' ' || *text == '\t')) ++text;
  if (text < end && *text == '\r') ++text;
  if (text < end && *text == '\n') ++text;
  return text;
}

template <typename Fn>
void forEachWrappedLine(ImFont* font, float fontSize, float wrapWidth, const char* text, Fn fn) {
  if (font == nullptr || text == nullptr || *text == '\0') return;
  const char* cursor = text;
  const char* end = text + std::strlen(text);
  int line = 0;
  while (cursor < end) {
    const char* lineEnd = font->CalcWordWrapPosition(fontSize, cursor, end, wrapWidth);
    // ImGui guarantees progress even when the width is narrower than one glyph. Retain a local
    // guard because this adapter is the shared measurement/draw boundary.
    if (lineEnd <= cursor) lineEnd = cursor + 1;
    fn(line, cursor, lineEnd);
    ++line;
    cursor = nextWrappedLineStart(lineEnd, end);
  }
}

BuilderPaletteWrappedMetrics measureBuilderPaletteWrappedText(ImFont* font, float fontSize,
                                                               float lineAdvance,
                                                               float wrapWidth,
                                                               const char* text) {
  int lineCount = 0;
  float maxWidth = 0.0f;
  forEachWrappedLine(font, fontSize, std::max(1.0f, wrapWidth), text,
                     [&](int, const char* begin, const char* end) {
                       maxWidth = std::max(
                           maxWidth,
                           font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, begin, end).x);
                       ++lineCount;
                     });
  return builderPaletteWrappedMetrics(lineCount, maxWidth, lineAdvance);
}

void drawBuilderPaletteWrappedText(ImDrawList* drawList, ImFont* font, float fontSize,
                                   float lineAdvance, ImVec2 lineBoxTop, ImU32 color,
                                   const char* text, float wrapWidth,
                                   const ImVec4* fineClipRect = nullptr) {
  const float glyphInset = std::max(0.0f, (lineAdvance - fontSize) * 0.5f);
  forEachWrappedLine(font, fontSize, std::max(1.0f, wrapWidth), text,
                     [&](int line, const char* begin, const char* end) {
                       const ImVec2 pos(
                           builderPaletteSnapPx(lineBoxTop.x),
                           builderPaletteSnapPx(lineBoxTop.y + glyphInset + lineAdvance * line));
                       drawList->AddText(font, fontSize, pos, color, begin, end, 0.0f,
                                         fineClipRect);
                     });
}

BuilderPaletteCardMetrics measureBuilderPaletteCard(ImFont* font,
                                                     const BuilderPalettePx& px,
                                                     float fullWidth, const char* name,
                                                     const char* description) {
  const float textColumnWidth =
      std::max(1.0f, fullWidth - 2.0f * (px.cardBorder + px.padX) - px.iconBox - px.gap);
  const float nameWidth = font->CalcTextSizeA(px.nameFont, FLT_MAX, 0.0f, name).x;
  const BuilderPaletteWrappedMetrics desc = measureBuilderPaletteWrappedText(
      font, px.descFont, px.descLine, textColumnWidth, description);
  return builderPaletteCardMetrics(px, fullWidth, nameWidth, desc);
}

// Draws one full-width palette card and returns true iff it was clicked this frame.
bool drawPaletteCard(ImDrawList* dl, ImFont* font, const BuilderPalettePx& px,
                     cryo::app::PartKind kind, float width) {
  const char* label = cryo::app::partLabel(kind);
  const BuilderPaletteCardMetrics m =
      measureBuilderPaletteCard(font, px, width, label, descriptionFor(kind));
  const ImVec2 cardMin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(cryo::app::toString(kind), ImVec2(width, m.cardHeight));
  const bool hovered = ImGui::IsItemHovered();
  const bool clicked = ImGui::IsItemClicked();
  const ImVec2 cardMax(cardMin.x + width, cardMin.y + m.cardHeight);

  // .palette-card (+ :hover border-color/background mixes)
  const ImU32 bg = hovered ? mixColor(kAccent, kPanel2, 0.07f) : kPanel2;
  const ImU32 border = hovered ? mixColor(kAccent, kBorder, 0.45f) : kBorder;
  dl->AddRectFilled(cardMin, cardMax, bg, px.cardRadius);
  const float borderInset = px.cardBorder * 0.5f;
  dl->AddRect(ImVec2(cardMin.x + borderInset, cardMin.y + borderInset),
              ImVec2(cardMax.x - borderInset, cardMax.y - borderInset), border,
              px.cardRadius, 0, px.cardBorder);

  const float rowTop = cardMin.y + px.cardBorder + px.padY;
  const float iconTop = rowTop + (m.rowHeight - px.iconBox) * 0.5f;
  const ImVec2 iconMin(cardMin.x + px.cardBorder + px.padX, iconTop);
  const ImVec2 iconMax(iconMin.x + px.iconBox, iconMin.y + px.iconBox);
  dl->AddRectFilled(iconMin, iconMax, kIconBoxBg, px.iconRadius);
  const ImVec2 iconCenter((iconMin.x + iconMax.x) * 0.5f, (iconMin.y + iconMax.y) * 0.5f);
  drawPartIcon(dl, kind, iconCenter, px.iconGlyph, partKindColor(kind));

  const float textX = iconMax.x + px.gap;
  const float textTop = rowTop + (m.rowHeight - m.textBlockHeight) * 0.5f;
  const ImVec4 textClip(textX, cardMin.y + px.cardBorder,
                        cardMax.x - px.cardBorder - px.padX,
                        cardMax.y - px.cardBorder);
  const float nameGlyphInset = std::max(0.0f, (px.nameLine - px.nameFont) * 0.5f);
  dl->AddText(font, px.nameFont,
              ImVec2(builderPaletteSnapPx(textX),
                     builderPaletteSnapPx(textTop + nameGlyphInset)),
              kText, label, nullptr, 0.0f, &textClip);
  drawBuilderPaletteWrappedText(
      dl, font, px.descFont, px.descLine, ImVec2(textX, textTop + px.nameLine), kMuted,
      descriptionFor(kind), m.textColumnWidth, &textClip);

  // Match browser title-tooltip posture: stationary + short delay, then place the popup outside
  // the card. An immediate mouse-following tooltip can cover the very description it explains.
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
    char tooltip[96];
    std::snprintf(tooltip, sizeof(tooltip), "Add %s", label);
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 textSize = ImGui::CalcTextSize(tooltip);
    const ImVec2 tooltipSize(textSize.x + 2.0f * style.WindowPadding.x,
                             textSize.y + 2.0f * style.WindowPadding.y);
    const ImGuiViewport* viewport = ImGui::GetWindowViewport();
    const BuilderPaletteRect workArea{
        {viewport->WorkPos.x, viewport->WorkPos.y},
        {viewport->WorkPos.x + viewport->WorkSize.x,
         viewport->WorkPos.y + viewport->WorkSize.y}};
    const BuilderPaletteTooltipPlacement placement = placeBuilderPaletteTooltip(
        {{cardMin.x, cardMin.y}, {cardMax.x, cardMax.y}},
        {tooltipSize.x, tooltipSize.y}, workArea, px.tooltipGap);
    if (placement.visible) {
      ImGui::SetNextWindowPos(ImVec2(placement.pos.x, placement.pos.y), ImGuiCond_Always);
      ImGui::SetTooltip("%s", tooltip);
    }
  }

  return clicked;
}

}  // namespace

void drawBuilderPalette(cryo::app::AppState& app, BuilderUiState& ui) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImFont* font = ImGui::GetFont();
  const BuilderPalettePx px = builderPalettePx(uiScale());
  // ImGui's symmetric child padding has already been removed from this region. Reserve the
  // remaining CSS border-right so the 216px border-box yields the web's exact card width.
  const float width =
      std::max(1.0f, ImGui::GetContentRegionAvail().x - px.paneBorderRight);

  // .palette-title: "Parts" + text-transform:uppercase -> the literal rendered bytes "PARTS".
  {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float glyphInset = std::max(0.0f, (px.titleLine - px.titleFont) * 0.5f);
    dl->AddText(font, px.titleFont,
                ImVec2(builderPaletteSnapPx(pos.x),
                       builderPaletteSnapPx(pos.y + glyphInset)),
                kMuted, "PARTS");
    ImGui::Dummy(ImVec2(width, px.titleLine));
  }
  ImGui::Dummy(ImVec2(width, px.vGap + px.titleMarginBottom));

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
  const BuilderPaletteWrappedMetrics hintMetrics = measureBuilderPaletteWrappedText(
      font, px.hintFont, px.hintLine, width, hint);
  const float hintBlockHeight = px.hintPadTop + hintMetrics.height;
  const float remaining = ImGui::GetContentRegionAvail().y;
  if (remaining > hintBlockHeight) ImGui::Dummy(ImVec2(width, remaining - hintBlockHeight));
  ImGui::Dummy(ImVec2(width, px.hintPadTop));
  const ImVec2 hintPos = ImGui::GetCursorScreenPos();
  drawBuilderPaletteWrappedText(dl, font, px.hintFont, px.hintLine, hintPos, kMuted, hint,
                                width);
  ImGui::Dummy(ImVec2(width, hintMetrics.height));

  // CSS .builder-palette owns an opaque border-right. Paint it last in the CHILD draw list so
  // the child background cannot cover it; expand the clip from the content rect to the full pane.
  const ImVec2 paneMin = ImGui::GetWindowPos();
  const ImVec2 paneMax(paneMin.x + ImGui::GetWindowSize().x,
                       paneMin.y + ImGui::GetWindowSize().y);
  const float borderX = paneMax.x - px.paneBorderRight * 0.5f;
  dl->PushClipRect(paneMin, paneMax, false);
  dl->AddLine(ImVec2(borderX, paneMin.y), ImVec2(borderX, paneMax.y), kBorder,
              px.paneBorderRight);
  dl->PopClipRect();
}

}  // namespace cryostudio::ui
