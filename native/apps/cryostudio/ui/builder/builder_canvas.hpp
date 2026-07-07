// builder_canvas.hpp — the hand-rolled Builder node canvas painter (E3/N6.2, D-E3-1).
//
// [F] CONTRACT (impl: N6.2 [S] lane). drawBuilderCanvas owns the center pane: an
// InvisibleButton over the remaining child region; ImGui IO is translated into the
// cryo::app::builder_interaction calls (which own ALL interaction decisions) and the graph is
// painted from cryo::app::layoutGraph output (which owns ALL geometry). Painter-only file.
//
// Paint order (web DOM/SVG order, builder.css values — index.css :root palette):
//   1. dots background   gap 22 * zoom, dot radius 0.7 * zoom, rgba(126,163,201,0.28),
//                        phase-locked to the view transform (dots move with the graph)
//   2. edges             smoothStepPolyline, stroke #3E8EA5 1.8 (color-mix accent 55% border)
//                        * zoom; SELECTED edge --accent #53d7f0, 2.2 * zoom
//   3. in-flight wire    origin pin -> wire.flowPos, --accent, dashed 5-4 (* zoom)
//   4. nodes (array order; selected node last=on top): rounded card r=8*zoom, fill --panel-2
//      #182230 (web: vertical gradient --panel-2 -> --panel #111823; ACCEPTED DEVIATION —
//      AddRectFilledMultiColor cannot round corners, and the dark-on-dark gradient is nearly
//      invisible, so the rounded silhouette wins), border
//      --border #24344a (selected: --accent + 1px glow ring); head icon (partKindColor) +
//      title --text #d8e4ef; body per NodeVisual (chip pill accent-tinted, figs --muted
//      #7e93a9 mono, figHot --hot #ff8a3d, linked chip --accent, hx rows HOT/--hot arrows +
//      COLD/--accent per nodes.tsx); pins: 10px*zoom circle, fill --accent (.port--cold) or
//      --hot (.port--hot), 2px*zoom ring of --bg #0b0f14
//   5. overlays (screen-fixed): empty hint (nodes.empty(): BuilderView EmptyHint strings
//      verbatim, centered, --muted, loop line --accent mono); compile-issues strip
//      (compileErrors non-empty: bottom, danger-tinted panel, "N issue[s]" title + list —
//      byte-verbatim strings); Controls (bottom-left: + / − / fit buttons -> zoomStep 1.2,
//      1/1.2, needFitView=true); MiniMap (bottom-right, kMiniMapW x kMiniMapH, panel bg +
//      border, nodes filled partMiniMapColor, mask rgba(11,15,20,0.72) outside the viewport
//      rect, drag -> miniMapDrag)
//
// Keys (when the canvas item is hovered or active): Delete/Backspace -> deleteKey; Escape ->
// escapeKey. Wheel over the canvas -> wheelZoom at the cursor.
#pragma once

#include "cryo/app/app_state.hpp"
#include "cryo/app/builder_interaction.hpp"

namespace cryostudio::ui {

/// Canvas state that outlives the frame, owned by the shell (ShellState). canvasSizeScreen is
/// written by drawBuilderCanvas each frame and read by the palette's add-at-center math.
struct BuilderUiState {
  cryo::app::CanvasState canvas;
  cryo::app::Vec2 canvasSizeScreen{0, 0};
};

/// Draw the canvas pane into the CURRENT child region (caller wraps in a child window).
void drawBuilderCanvas(cryo::app::AppState& app, BuilderUiState& ui);

}  // namespace cryostudio::ui
