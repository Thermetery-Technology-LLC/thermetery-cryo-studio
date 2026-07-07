// ============================================================================================
// ui/results_view.hpp — Results view contract (N5.3). [F]-owned.
//
// Port of src/ui/results/{ResultsView,StatePointTable,EnergyBalanceCard,WarningsPanel}.tsx.
// Three data states, exactly the web's top-level switch:
//   app.cycleResult == nullptr → empty state (compile-error card when compileErrors non-empty,
//                                else the "No results yet" hint; "Open builder" → setView)
//   !cycleResult->ok           → stale banner? + solver-failed card (error, iterations,
//                                residual) + warnings panel
//   ok                         → stale banner? + doesn't-compile banner? + KPI strip (net
//                                capacity / system COP / compressor power / cascade HX when
//                                present) + per-loop cards (Te/Tc dew, Pe/Pc, mass flow, PR,
//                                discharge T color-coded >110/135 °C, superheat/subcool, loop
//                                COP) + P-h diagram cards (via drawPhDiagram; cascade passes
//                                the other loop's band) + state-point tables (P bar/T °C/
//                                h kJ/kg/s kJ/kg·K/ρ/x, '—' for non-finite/null quality) +
//                                energy-balance card (W_gas = ṁ·(h2−h1), fallback Qcond−Qevap;
//                                closure % color ≤0.5 ok / ≤2 warn / else danger; solver
//                                iterations · residual) + warnings panel (severity groups
//                                critical/warning/info, source-tagged 'System' or
//                                '<stage label> (<refrigerant>)').
// Stage labels: 2 loops → 'Low stage'/'High stage'; 1 loop → 'Loop'; else 'Loop N'.
//
// The caller (shell) owns the enclosing "Results" ImGui window; drawResultsView draws content
// only. Reads app.cycleResult/cycleStale/domes/compileErrors; the ONLY mutation it may perform
// is app.setView(AppView::Builder) from the empty state's "Open builder" button.
// ============================================================================================
#pragma once

#include "cryo/app/app_state.hpp"

namespace cryostudio::ui {

// Draw the Results view content into the current window. ui/results_view.cpp.
void drawResultsView(cryo::app::AppState& app);

}  // namespace cryostudio::ui
