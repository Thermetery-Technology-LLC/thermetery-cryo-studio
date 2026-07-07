// builder_palette.hpp — the Parts palette pane (E3/N6.2).
//
// [F] CONTRACT (impl: N6.2 [S] lane). Port of src/ui/builder/Palette.tsx: "Parts" title
// (11px caps --muted), one card per kind in Palette.tsx ORDER (compressor, condenser,
// evaporator, coldplate, txv, captube, cascadehx) — icon box 32px (rgba(0,0,0,0.25) bg,
// partKindColor icon at 20px) + name (13px --text) + description (11px --muted, wrap;
// DESCRIPTIONS strings byte-verbatim) — hover accent-tints the card border/bg, tooltip
// "Add <label>"; click -> cryo::app::addPartFromPalette(kind) using the CURRENT canvas size
// from BuilderUiState. Bottom-anchored hint paragraph byte-verbatim:
// "Wire parts left → right following the refrigerant flow, back into the compressor suction."
#pragma once

#include "cryo/app/app_state.hpp"
#include "ui/builder/builder_canvas.hpp"

namespace cryostudio::ui {

/// Draw the palette into the CURRENT child region (caller wraps in a child window).
void drawBuilderPalette(cryo::app::AppState& app, BuilderUiState& ui);

}  // namespace cryostudio::ui
