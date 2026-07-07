// ============================================================================================
// ui/platelab/loadmap_editor.hpp — "Heat load map" card: painter + pointer plumbing.
//
// [F]-OWNED CONTRACT (E3/N7.0). The RENDERING half of LoadMapEditor.tsx; ALL editor math
// (drag/snap/clamp, add/dup/remove, preset application, the applyLoadSources store rule)
// lives in cryo/app/loadmap.hpp and is consumed — never re-derived — here.
//
// Draw order (web DOM order): panel head ("Heat load map" + the linked-node chip "→ drives
// Cold plate node ({fmtQ(total)})" when a linkedToPlateLab coldplate exists), the no-mesh
// hint, the SVG canvas, the preset row (combo + power NumberField + Apply + the no-presets
// hint + presetWarn), the source list rows (label text input, power NumberField, dup/×
// buttons, meta line "{w} × {d} @ ({x}, {y}) — {flux} W/cm²"), the footer ("+ Add source"
// + "Total: {fmtQ}").
//
// SVG canvas: LoadMapLayout maps the mm viewBox into the card's available width (height =
// width·(Dmm+6)/(Wmm+6), the web's intrinsic-aspect sizing). Plate outline = rounded rect
// (rx 1 mm), source rects + centered labels, 2×2 mm corner grips. Pointer mechanics mirror
// the SVG handlers with ImGui items: one InvisibleButton per rect and per grip — GRIPS
// SUBMITTED AFTER their rect but hit-tested first (web: the grip is a later sibling —
// ImGui's last-submitted-wins matches this); ImGui's active-id IS the pointer capture
// (setPointerCapture). Drag starts on item-activate (records LoadMapDrag with the mm
// pointer), updates through cryo::app::dragRect → applyLoadSources EVERY moved frame (the
// web fires applySources per pointermove), ends on release. Canvas-background click clears
// the selection (the svg onPointerDown) — rect/grip clicks stopPropagation, i.e. an item
// hit never also clears.
//
// Selection visual: the web .selected class = accent stroke; colors come from the shared
// panel palette (index.css :root values — the N5.3 rule).
// ============================================================================================
#pragma once

#include "cryo/app/app_state.hpp"
#include "plate_panels.hpp"  // PlateLabUiState (owns LoadMapUiState)

namespace cryostudio::ui {

/// Right column, card 1 — the full "Heat load map" card (head, canvas, presets, list,
/// footer) into the current ImGui window/child.
void drawLoadMapEditor(cryo::app::AppState& st, PlateLabUiState& ui);

}  // namespace cryostudio::ui
