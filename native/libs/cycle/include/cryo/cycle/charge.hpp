// ============================================================================================
// cryo/cycle/charge.hpp — 1:1 transliteration of src/engine/cycle/charge.ts.
//
// Refrigerant-charge inventory (v2). Decoration-time only: report.cpp calls computeCharge ONCE at
// the converged cycle state. Sums refrigerant mass over each modelled control volume (line runs,
// evaporator, condenser). No CoolProp imports of its own; every property arrives through PropsAPI.
//
// TS→C++ mapping:
//   SegmentMarches = Partial<Record<LineRole, LineMarchResult>>  -> struct of optional per-role.
//   ChargeItem (contract) reused from cryo/types.hpp.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/cycle/lineSegments.hpp"  // LineMarchResult, LineRole
#include "cryo/props.hpp"               // PropsAPI
#include "cryo/types.hpp"              // ChargeItem, LoopSpec

namespace cryo::cycle {

/**
 * Solved-state inputs for the charge inventory, populated by report.cpp from the converged
 * CycleCore plus the loop LoopSpec. All pressures Pa, temperatures K, enthalpies J/kg,
 * densities kg/m³.
 */
struct ChargeStateInputs {
  double Pe{0};
  double Pc{0};
  double P1{0};
  double P2{0};
  double hEvapOut{0};
  double h1{0};
  double h2{0};
  double T3{0};
  double h3{0};
  double h4{0};
  /** Per-line pressure drops, Pa. 0 when the corresponding line is absent. */
  double dpLiquid{0};
  double dpTwoPhase{0};
};

struct ChargeResult {
  /** Total charge over all counted control volumes, kg. */
  double total{0};
  std::vector<cryo::ChargeItem> items;
};

/**
 * Per-role converged marches (M11) handed in from report.cpp decoration. Present only for roles
 * whose LineSpec carries `segments`; a role present here emits a single `model: 'segmented'`
 * ChargeItem instead of the lumped one. (Partial<Record<LineRole, LineMarchResult>>.)
 */
struct SegmentMarches {
  std::optional<LineMarchResult> suction;
  std::optional<LineMarchResult> discharge;
  std::optional<LineMarchResult> liquid;
  std::optional<LineMarchResult> twoPhase;
  /** Object.keys(marches).length > 0 — any role present. */
  bool any() const {
    return suction.has_value() || discharge.has_value() || liquid.has_value() ||
           twoPhase.has_value();
  }
};

/**
 * Compute the refrigerant-charge inventory at the solved cycle point. `segmentMarches` (optional):
 * a role present emits one `model: 'segmented'` line item (per-segment ρ̄); when ANY role is
 * present every OTHER item in the loop is stamped `model: 'lumped'`. Absent ⇒ no `model` field
 * anywhere (pre-M11 byte-identical output).
 */
ChargeResult computeCharge(cryo::PropsAPI& props, const std::string& fluid,
                           const cryo::LoopSpec& spec, const ChargeStateInputs& state,
                           const std::optional<SegmentMarches>& segmentMarches = std::nullopt);

}  // namespace cryo::cycle
