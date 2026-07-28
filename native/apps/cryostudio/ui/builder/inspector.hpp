// inspector.hpp — the right-hand part inspector pane (E3/N6.3).
//
// [F] CONTRACT (impl: N6.3 [O] lane). Port of src/ui/builder/Inspector.tsx. Store values are
// STRICT SI; every field converts via cryo/app/units.hpp at this presentation boundary —
// labels/units/digits/step/min/max/tooltips byte-verbatim from the TSX.
//
// NumberField semantics (Inspector.tsx NumRow — the behavioral contract):
//   - display text = jsNumberString(jsRoundTo(toDisplay(si), digits)) while NOT editing
//     (non-finite display -> empty field);
//   - editing buffers a local draft (the store text is snapshotted on activation) —
//     per-keystroke commits are forbidden (clamp-under-cursor bug, Inspector.tsx:62-65);
//   - deactivation commits ONLY when the draft differs from the snapshot (an untouched
//     focus+blur must NOT re-commit — it would mark results stale); parse = strtod
//     (parseFloat), non-finite -> keep store value; clamp into [min,max] in DISPLAY units,
//     then fromDisplay -> SI -> updateNodeData (single-field patch on a copy of the data);
//   - Enter commits (deactivates); Escape reverts (ImGui reverts the buffer natively —
//     accepted deviation: the web stays focused after Escape, ImGui deactivates).
//
// Panel states:
//   - nothing selected: "Inspector" title, EnvironmentCard (Ambient T °C [-40,60] step 0.5
//     digits 1; Rel. humidity % [0,100] step 5 digits 0 — SI is a 0..1 fraction), dew-point
//     note from cycleResult->ambient.dewPoint (fmtT) + " (stale — re-run)" when cycleStale,
//     else the run-prompt sentence; then the select-a-part hint paragraph (byte-verbatim);
//   - node selected: icon (partKindColor) + partName(node) title, kind label subtitle,
//     per-kind editors (Compressor: refrigerant combo from app.fluids — current value
//     injected when missing, label shown = FluidInfo.label; Displacement cm³/rev; Speed rpm;
//     η volumetric; η-vol slope /PR; η isentropic; Heat loss frac. Condenser: UA; Medium
//     inlet °C; Fixed-T reservoir checkbox (on: capacity=+inf, airflow=0; off: capacity=500,
//     airflow=0);
//     non-fixedT: Medium air/water select (fan-driven keeps capacity derived), Fan / pump
//     flow m³/h (positive flow derives capacity; zero enters manual mode without creating an
//     invalid zero capacity), Medium ṁ·cp W/K (manual entry zeroes airflow), fan-driven note
//     "ṁ·cp = <medium> × <flow toFixed(0)> m³/h"; Subcooling K. Evaporator: UA, Medium inlet,
//     Medium ṁ·cp. ColdPlate: Link to Plate Lab checkbox (link sets Q=totalLoad()), Imposed
//     load W (disabled when linked, tooltip), linked note "Q follows the Plate Lab load map
//     (<fmtQ>)". TXV: Superheat K. CapTube: Inner ⌀ mm, Length m, Heat exchange length m
//     (native-only, 0 clears). CascadeHX: UA.);
//     "Delete part" danger button -> app.deleteNode.
#pragma once

#include "cryo/app/app_state.hpp"
#include "ui/builder/builder_view_model.hpp"

namespace cryostudio::ui {

/// Draw the inspector into the CURRENT child region (caller wraps in a child window).
void drawInspector(cryo::app::AppState& app, InspectorUiState& ui);

}  // namespace cryostudio::ui
