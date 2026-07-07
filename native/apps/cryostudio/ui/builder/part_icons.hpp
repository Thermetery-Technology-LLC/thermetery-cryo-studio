// part_icons.hpp — per-kind icon painter + kind color helpers (E3/N6.2).
//
// [F] CONTRACT (impl: N6.2 [S] lane). Transliterates src/ui/builder/icons.tsx: each icon is a
// set of strokes in a 24x24 viewBox, stroke width 1.7, round caps/joins, drawn in `color`
// (the web's currentColor). Scale strokes by size/24 about `center`; fill: none.
//
// Kind colors (builder.css + BuilderView.tsx MINIMAP_COLORS — the same palette, index.css
// :root values): compressor --accent #53d7f0; condenser --hot #ff8a3d; evaporator/coldplate
// --ok #43d18a; txv/captube --muted #7e93a9; cascadehx #b78cf5.
#pragma once

#include <imgui.h>

#include "cryo/app/graph_types.hpp"

namespace cryostudio::ui {

/// The web currentColor for a kind's icon (palette card, node head, inspector title).
ImU32 partKindColor(cryo::app::PartKind kind);

/// Minimap node fill — identical values to partKindColor (MINIMAP_COLORS), separate entry
/// point so a future divergence stays contract-visible.
ImU32 partMiniMapColor(cryo::app::PartKind kind);

/// Draw the kind's icon centered at `center`, `size` px square (web default 18, palette 20).
void drawPartIcon(ImDrawList* dl, cryo::app::PartKind kind, ImVec2 center, float size,
                  ImU32 color);

}  // namespace cryostudio::ui
