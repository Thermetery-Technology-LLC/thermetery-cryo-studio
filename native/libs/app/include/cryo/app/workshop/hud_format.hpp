// ============================================================================================
// cryo/app/workshop/hud_format.hpp — 1:1 mirror of src/ui/workshop/hud/hudFormat.ts (49
// lines) + the TubeInspector display strings (TubeInspector.tsx). N8.0 [F] contract; lane
// U1a implements src/workshop/hud_format.cpp; U1b consumes the strings verbatim.
//
// hudFormat pins:
//   stageLabels(result): 2 loops → {"Low stage", "High stage"}; else per loop
//     "Loop N" (1-based) when > 1 loop, "Loop" when exactly one.
//   lineDropChips: role order suction/discharge/liquid/twoPhase with labels "Suction ΔP" /
//     "Discharge ΔP" / "Liquid ΔP" / "2-phase ΔP"; a chip ONLY for finite drops > 0; value
//     via fmtDeltaP (cryo/app/units.hpp — already ported).
//   chargeTotalLabel: non-finite/absent → nullopt; kg ≥ 1 → "{kg.toFixed(2)} kg" else
//     "{(kg·1000).toFixed(0)} g" — RAW JS toFixed semantics (trailing zeros kept, never
//     grouped: 2.1 → "2.10 kg"), NOT the Intl-parity fmt (gate adjudication of the U1a
//     stuck-report: the original fmt pin here contradicted hudFormat.ts and web parity won).
//
// TubeInspector strings (verbatim, byte-pinned for U1b):
//   SEGMENT_LABEL: suction "Suction line" · discharge "Discharge line" · liquid
//     "Liquid line" · twoPhase "Two-phase line".
//   Readout rows: "Inner ⌀" · "Min bend R" · "Developed length" · "Bends"
//     ("{bendCount} ({deg}°)", deg = fmt(totalBendAngle·180/π, 0)) · "Waypoints" ·
//     "Routing" ("auto"/"manual").
//   Live rows: "Temperature" (fmtT(tPoint) when tStart == tEnd else
//     "{fmtT(tStart)} → {fmtT(tEnd)}") · "Pressure" (fmtP) · "Line ΔP"
//     ("{fmt(Pa/1000, 2)} kPa", only when pressureDrop present) · "Mass flow" (fmtMdot);
//     stale badge "stale"; stale hint "Design changed since the last solve — values are
//     stale; re-run."
//   Violations: "Start lead-out" (idx < 0) / "End lead-out" (idx ≥ waypoints) /
//     "Waypoint {i+1}"; ": radius {fmtMm(achieved)} < required {fmtMm(required)}"; ok line
//     "No min-bend violations."; unplaced hint "Tube endpoints are not placed yet."; hint
//     "Bends tighter than the gauge minimum are painted red. They don't block simulation
//     but aren't physically bendable at this radius."
//   Collisions: part → "Passes through {name} — move the part or reroute"; tube →
//     "Crosses another tube — offset a waypoint or change decks".
//   Delete button "Delete tube"; empty state "Select a tube to inspect it."; run header
//     "{sourceName} → {targetName}" (partName fallback: the raw id).
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/types.hpp"  // SystemResult, LineDrops

namespace cryo::app::workshop {

std::vector<std::string> stageLabels(const SystemResult& result);

enum class LineDropKey : uint8_t { Suction, Discharge, Liquid, TwoPhase };

struct LineDropChip {
  LineDropKey key{LineDropKey::Suction};
  std::string label;
  std::string value;
};

std::vector<LineDropChip> lineDropChips(const std::optional<LineDrops>& lineDrops);

/// Total charge label, or nullopt when the loop reports none.
std::optional<std::string> chargeTotalLabel(std::optional<double> totalKg);

}  // namespace cryo::app::workshop
