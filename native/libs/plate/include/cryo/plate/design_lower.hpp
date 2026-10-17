// ============================================================================================
// design_lower.hpp — lower a parsed Cryo Studio design (DesignFile) into a PlateSimInput.
//
// 1:1 port of the web store→worker lowering: src/store/plateInput.ts
// selectEffectiveTcoolant + selectEffectiveChannelSpec, plus the src/engine/worker
// channelsPrep inlet-quality→enthalpy rule.
//
// The native standalone app has NO cycle solve, so — exactly as the web store degrades when
// `cycleResult` is absent — this lowering:
//   - sets Tcoolant := TcoolantManual (effectiveTcoolant's fallback), and
//   - resolves any `fromCycle`-sourced channels to null ⇒ E0 (effectiveChannelSpec returns null
//     without a low loop). Manual-sourced channels lower to a ChannelFlowSpec with
//     inletEnthalpy = 0 and inletQuality set; the CALLER resolves the enthalpy from a saturation
//     table (prepareChannelsRun/buildSatTable — CoolProp-gated, hence `needsSatTable`).
//
// Mesh geometry is NOT stored in a design file (only meshName; designFile.ts). ONLY the sample
// plate's sentinel name ("Sample cold plate (procedural)") is rebuilt via generateSamplePlate();
// a named STL — or a blank name — is an error (the geometry must be re-imported). The sample is
// never auto-substituted: the web keeps the in-session mesh and only hints a differing file
// meshName, so silently swapping in the sample would risk solving the wrong geometry.
// ============================================================================================
#pragma once

#include <optional>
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
  /// positive mdot/pressure), OR the wetted mode is floodedPool with a resolvable manual pool
  /// source (E4/P2 — input.flooded set). When true the caller MUST build a SatTable before
  /// simulating: for channels, input.channels->inletEnthalpy is still 0 and is resolved from
  /// inletQuality via the table; for floodedPool the table spans the pool pressure (channels
  /// take precedence when both are present, mirroring the web worker's channels-first prep).
  bool needsSatTable{false};
};

/// Lower `design`'s plate section into a PlateSimInput for a standalone (no-cycle) solve.
/// Returns {ok:false,error} when the design carries no plate section, a required field is
/// missing/invalid, or the referenced mesh cannot be rebuilt without an STL re-import.
///
/// `meshOverride` supplies the geometry for a design that references an imported (non-sample)
/// mesh — the app passes a parsed STL here (the design file stores only meshName, not geometry).
/// It is used ONLY when the design does NOT name the procedural sample (the sentinel always wins,
/// so an override can't silently replace the built-in sample).
DesignLowerResult lowerDesign(const cryo::DesignFile& design,
                              std::optional<cryo::TriangleMesh> meshOverride = std::nullopt,
                              const std::vector<cryo::TriangleMesh>* importedComponents = nullptr,
                              const std::vector<int>* hiddenComponents = nullptr);

/// Components are already transformed and retain their original import indices (hidden entries
/// are never erased). Opt-in only: with no tagged bodies, the input mesh is untouched.
void resolveSourceBodyComponents(PlateSimInput& input,
                                 const std::vector<cryo::TriangleMesh>& components,
                                 const std::vector<int>& hiddenComponents = {});

}  // namespace cryo::plate
