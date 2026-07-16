// ============================================================================================
// cryo/plate/channels/supercritical/couple.hpp — supercritical (sCO2) orchestrator (E7ζ, [F],
// EXPERIMENTAL).
//
// 1:1 port of src/engine/plate/channels/supercritical/couple.ts (e7-sc-0.1.0). The singlePhase
// orchestrator twin with the WALL-DEPENDENT Jackson h-field: each outer evaluation threads the
// lagged per-face wall-temperature iterate into the h-field (like the two-phase closure lags the
// wall), then conduction returns the next wall field. The boiling closure is NEVER reached.
// Warnings: SC_EXPERIMENTAL always (this path produced a result); SC_PSEUDOCRITICAL_CROSSED when
// any channel's bulk T straddles Tpc; SC_DETERIORATION_RISK when peak SBO = q″_w/(G·i_pc) exceeds
// the published CO2 onset 5.126e-4 (Zhu et al. 2019); SC_LOW_RE on any Re_b < 4000 face;
// SC_PROPS_RANGE (info) when a table lookup clamped. LEDINEGG_RISK is NOT emitted.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"      // ConductionSolution, RobinFace, NeumannSource, ConductionBackend
#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // PlateSimInput, SupercriticalPropTable, PlateChannelsResult, ...

namespace cryo::plate {

struct SupercriticalCoupleArgs {
  cryo::PlateSimInput input;
  VoxelGrid grid;
  cryo::SupercriticalPropTable table;
  std::vector<cryo::conduction::NeumannSource> neumann;
  double appliedPower{0};
  int threadCount{0};
  cryo::conduction::ConductionBackend* backend{nullptr};  ///< null ⇒ fresh CPU-f64 backend.
  std::function<void(std::optional<double>, const std::string&)> onProgress;
};

struct SupercriticalCoupleOutcome {
  bool ok{false};
  cryo::conduction::ConductionSolution sol;
  std::vector<cryo::conduction::RobinFace> robin;
  double wettedArea{0};
  cryo::PlateChannelsResult channels;
  cryo::ResultProvenance provenance;
  std::vector<cryo::SimWarning> warnings;
};

/// Run the coupled supercritical solve. Fatal geometry/spec problems return ok=false; the caller
/// degrades to the E0 uniform-h solve (warnings carry the reason).
SupercriticalCoupleOutcome runSupercriticalChannels(const SupercriticalCoupleArgs& args);

}  // namespace cryo::plate
