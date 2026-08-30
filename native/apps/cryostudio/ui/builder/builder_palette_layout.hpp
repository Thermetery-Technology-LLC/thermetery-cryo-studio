// builder_palette_layout.hpp — pure, testable CSS geometry for the native Parts palette.
#pragma once

#include <algorithm>
#include <cmath>

namespace cryostudio::ui {

struct BuilderPaletteSize {
  float x{0};
  float y{0};
};

struct BuilderPaletteRect {
  BuilderPaletteSize min{};
  BuilderPaletteSize max{};
};

// CSS values from builder.css/index.css, converted once per frame to physical UI pixels.
// ImGui maps a fractional AddText size onto an integer baked atlas and linearly rescales it.
// Round glyph requests and line boxes independently to device pixels so fractional Windows DPI
// remains crisp; ordinary box geometry retains the exact CSS scale.
struct BuilderPalettePx {
  float titleFont{0};
  float titleLine{0};
  float nameFont{0};
  float nameLine{0};
  float descFont{0};
  float descLine{0};
  float hintFont{0};
  float hintLine{0};
  float iconBox{0};
  float iconGlyph{0};
  float iconRadius{0};
  float cardRadius{0};
  float cardBorder{0};
  float padX{0};
  float padY{0};
  float gap{0};
  float vGap{0};
  float titleMarginBottom{0};
  float hintPadTop{0};
  float panePadX{0};
  float panePadY{0};
  float paneBorderRight{0};
  float tooltipGap{0};
};

inline float builderPaletteSnapPx(float physicalPixels) {
  return std::floor(physicalPixels + 0.5f);
}

inline float builderPaletteRoundedPx(float cssPixels, float scale) {
  return std::max(1.0f, builderPaletteSnapPx(cssPixels * scale));
}

inline float builderPaletteRoundedLinePx(float cssFontPixels, float cssLineHeight,
                                         float scale, float fontPixels) {
  return std::max(fontPixels,
                  builderPaletteSnapPx(cssFontPixels * cssLineHeight * scale));
}

inline BuilderPalettePx builderPalettePx(float scale) {
  const float s = (std::isfinite(scale) && scale > 0.0f) ? scale : 1.0f;
  BuilderPalettePx px;
  px.titleFont = builderPaletteRoundedPx(11.0f, s);
  px.titleLine = builderPaletteRoundedLinePx(11.0f, 1.45f, s, px.titleFont);
  px.nameFont = builderPaletteRoundedPx(13.0f, s);
  px.nameLine = builderPaletteRoundedLinePx(13.0f, 1.45f, s, px.nameFont);
  px.descFont = builderPaletteRoundedPx(11.0f, s);
  px.descLine = builderPaletteRoundedLinePx(11.0f, 1.30f, s, px.descFont);
  px.hintFont = builderPaletteRoundedPx(11.5f, s);
  px.hintLine = builderPaletteRoundedLinePx(11.5f, 1.40f, s, px.hintFont);
  px.iconBox = 32.0f * s;
  px.iconGlyph = 20.0f * s;
  px.iconRadius = 6.0f * s;
  px.cardRadius = 8.0f * s;
  px.cardBorder = 1.0f * s;
  px.padX = 9.0f * s;
  px.padY = 8.0f * s;
  px.gap = 10.0f * s;
  px.vGap = 6.0f * s;
  px.titleMarginBottom = 4.0f * s;
  px.hintPadTop = 10.0f * s;
  px.panePadX = 10.0f * s;
  px.panePadY = 12.0f * s;
  px.paneBorderRight = 1.0f * s;
  px.tooltipGap = 8.0f * s;
  return px;
}

struct BuilderPaletteWrappedMetrics {
  int lineCount{0};
  float width{0};
  float height{0};
};

inline BuilderPaletteWrappedMetrics builderPaletteWrappedMetrics(int lineCount,
                                                                 float maxLineWidth,
                                                                 float lineAdvance) {
  const int lines = std::max(0, lineCount);
  return {lines, std::max(0.0f, maxLineWidth), static_cast<float>(lines) * lineAdvance};
}

struct BuilderPaletteCardMetrics {
  float textColumnWidth{0};
  float nameWidth{0};
  BuilderPaletteWrappedMetrics description{};
  float textBlockHeight{0};
  float rowHeight{0};
  float cardHeight{0};
};

// CSS `box-sizing:border-box`: border + padding + max(icon,text line boxes) + padding + border.
inline BuilderPaletteCardMetrics builderPaletteCardMetrics(
    const BuilderPalettePx& px, float fullWidth, float nameWidth,
    BuilderPaletteWrappedMetrics description) {
  BuilderPaletteCardMetrics result;
  result.textColumnWidth =
      std::max(1.0f, fullWidth - 2.0f * (px.cardBorder + px.padX) - px.iconBox - px.gap);
  result.nameWidth = std::max(0.0f, nameWidth);
  result.description = description;
  result.textBlockHeight = px.nameLine + result.description.height;
  result.rowHeight = std::max(px.iconBox, result.textBlockHeight);
  result.cardHeight = 2.0f * (px.cardBorder + px.padY) + result.rowHeight;
  return result;
}

struct BuilderPaletteTooltipPlacement {
  bool visible{false};
  BuilderPaletteSize pos{};
};

inline bool builderPaletteFitsInside(BuilderPaletteRect outer, BuilderPaletteSize pos,
                                     BuilderPaletteSize size) {
  return pos.x >= outer.min.x && pos.y >= outer.min.y && pos.x + size.x <= outer.max.x &&
         pos.y + size.y <= outer.max.y;
}

// The Builder palette is the left pane, so the canvas side is the one predictable empty direction.
// If a detached/narrow viewport cannot fit the tooltip there, suppress the redundant tooltip
// instead of covering this or another palette card.
inline BuilderPaletteTooltipPlacement placeBuilderPaletteTooltip(
    BuilderPaletteRect card, BuilderPaletteSize tooltipSize, BuilderPaletteRect workArea,
    float gap) {
  tooltipSize.x = std::max(0.0f, tooltipSize.x);
  tooltipSize.y = std::max(0.0f, tooltipSize.y);
  const float y = std::clamp(card.min.y, workArea.min.y,
                             std::max(workArea.min.y, workArea.max.y - tooltipSize.y));

  const BuilderPaletteSize right{card.max.x + gap, y};
  if (builderPaletteFitsInside(workArea, right, tooltipSize)) return {true, right};
  return {};
}

// Web parity: `.builder-palette { overflow-y: auto; }`. window_app.cpp consumes this switch.
inline constexpr bool kBuilderPaletteShowsScrollbarOnOverflow = true;

}  // namespace cryostudio::ui
