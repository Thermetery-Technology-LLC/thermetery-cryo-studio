// ============================================================================================
// design_lower.hpp — lower a parsed Cryo Studio design (DesignFile) into a PlateSimInput.
//
// 1:1 port of the web store→worker lowering: src/store/appStore.ts effectiveTcoolant +
// effectiveChannelSpec, plus the src/engine/worker channelsPrep inlet-quality→enthalpy rule.
//
// The native standalone app has NO cycle solve, so — exactly as the web store degrades when
// `cycleResult` is absent — this lowering:
//   - sets Tcoolant := TcoolantManual (effectiveTcoolant's fallback), and
//   - resolves any `fromCycle`-sourced channels to null ⇒ E0 (effectiveChannelSpec returns null
//     without a low loop). Manual-sourced channels lower to a ChannelFlowSpec with
//     inletEnthalpy = 0 and inletQuality set; the CALLER resolves the enthalpy from a saturation
//     table (prepareChannelsRun/buildSatTable — CoolProp-gated, hence `needsSatTable`).
//
// Mesh geometry is NOT stored in a design file (only meshName; appStore.ts:753). The procedural
// sample plate ("Sample cold plate (procedural)") is rebuilt via generateSamplePlate(); any
// other mesh name errors here — the STL must be re-imported to supply the geometry.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/types.hpp"

namespace cryo {
class DesignFile;
}  // namespace cryo

namespace cryo::plate {

/// The meshName the web writes for the procedural sample plate (MeshPanel.tsx setPlateMesh).
/// Recognized by lowerDesign() to rebuild the geometry via generateSamplePlate().
inline constexpr const char* kSampleMeshName = "Sample cold plate (procedural)";

/// Outcome of lowering a design's plate section to a PlateSimInput.
struct DesignLowerResult {
  bool ok{false};
  std::string error;    ///< human-readable reason, set iff !ok.
  PlateSimInput input;  ///< valid iff ok.
  /// True iff channels were enabled AND resolvable (manual source with a refrigerant and
  /// positive mdot/pressure). When true the caller MUST build a SatTable before simulating:
  /// input.channels->inletEnthalpy is still 0 and is resolved from inletQuality via the table.
  bool needsSatTable{false};
};

/// Lower `design`'s plate section into a PlateSimInput for a standalone (no-cycle) solve.
/// Returns {ok:false,error} when the design carries no plate section, a required field is
/// missing/invalid, or the referenced mesh cannot be rebuilt without an STL re-import.
DesignLowerResult lowerDesign(const cryo::DesignFile& design);

}  // namespace cryo::plate
