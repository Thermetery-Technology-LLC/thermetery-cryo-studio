// ============================================================================================
// ui/ph_diagram.hpp — P-h diagram painter contract (N5.3). [F]-owned.
//
// Port of src/ui/results/PhDiagram.tsx: x = specific enthalpy, y = log10(P); saturation dome
// (fill + outline), cycle overlay 1→2→3→4→1 with point labels, optional cascade pressure band,
// bar-denominated 1-2-5 pressure ticks, kJ/kg enthalpy ticks, axis labels, and the
// "No saturation dome — showing cycle only" fallback note.
//
// D-E3-6 (amends the E3 plan's "ImPlot" line): the painter is hand-rolled on ImDrawList over
// the ALREADY-PORTED cryo::app ph_scale math (computePhDomain / makePhScale / pressureTicksBar /
// enthalpyTicks / domePressureFloor / filterDomeToFloor / domeOutlinePoints — the exact same
// functions PhDiagram.tsx composes). ImPlot's axis/fill model cannot represent the parametric
// dome outline without dropping to its raw draw list, so it would add a context + lifecycle
// wiring while the geometry still got hand-rolled. This keeps {ph_scale + painter} a 1:1 mirror
// of the web's {phScale.ts + SVG}. implot stays built at the root for potential N8 HUD use.
//
// The caller owns the enclosing ImGui window/card; drawPhDiagram draws into the current window
// at the cursor, sized to the available content width preserving the web's 560x420 viewBox
// aspect (the SVG scales the same way inside .rv-diagram-card). Pure display: reads its
// arguments only, never touches AppState or solver state.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/props.hpp"  // cryo::SaturationDome (pure contract header — no CoolProp linkage)
#include "cryo/types.hpp"  // cryo::LoopResult, cryo::StatePoint

namespace cryostudio::ui {

/// Cascade only: the other loop's Pe–Pc band, drawn faintly across the plot (PhDiagram.tsx
/// OtherLoopBand). Label e.g. "High stage Pe–Pc (R744)".
struct OtherLoopBand {
  std::string label;
  double Pe{0};  ///< Pa
  double Pc{0};  ///< Pa
};

// Draw one loop's P-h diagram at the current cursor position. `dome` and `otherBand` may be
// null (dome null ⇒ cycle-only rendering with the fallback note). ui/ph_diagram.cpp.
void drawPhDiagram(const cryo::LoopResult& loop, const cryo::SaturationDome* dome,
                   const OtherLoopBand* otherBand);

}  // namespace cryostudio::ui
