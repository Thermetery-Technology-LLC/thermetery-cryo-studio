// ============================================================================================
// cryo/plate/channels/supercritical/couple.hpp — supercritical (sCO2) orchestrator (E7ζ, [F],
// EXPERIMENTAL).
//
// 1:1 port of src/engine/plate/channels/supercritical/couple.ts (version:
// cryo::E7_SC_ENGINE_VERSION). The singlePhase orchestrator twin with the WALL-DEPENDENT Jackson
// h-field: each outer evaluation threads the lagged per-face wall-temperature iterate into the
// h-field (like the two-phase closure lags the wall), then conduction returns the next wall field.
// The boiling closure is NEVER reached. Warnings: SC_EXPERIMENTAL always (this path produced a
// result); SC_PSEUDOCRITICAL_CROSSED when any channel's bulk T straddles Tpc; SC_DETERIORATION_RISK
// when peak SBO = q″_w/(G·i_pc) exceeds the published CO2 onset 5.126e-4 (Zhu et al. 2019);
// SC_LOW_RE on any Re_b < 4000 face; SC_PROPS_RANGE (info) when a table lookup clamped.
// LEDINEGG_RISK is NOT emitted.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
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

  // --- E14/M0 (D-E13-21): source bodies under channels — the CoupleArgs trio, same contract.
  //     DEFAULTED and LAST (E5α arity), fed only when `prep.bodiesActive`.

  /// `collectBoundaryFaces` baseLayers (D-E8γ-1): body-augment layers below the plate's bottom
  /// bbox plane; every face there is load-face-excluded (adiabatic). 0 ⇒ byte-identical.
  int64_t addedLayers{0};
  /// Optional PER-CELL conductivity (D-E13-6/7). ABSENT ⇒ the scalar `input.material.k` operator.
  std::shared_ptr<const std::vector<double>> cellK;
  /// Contact interfaces placed IN the matrix (D-E13-4). Empty ⇒ untouched.
  std::vector<cryo::conduction::InterfaceFace> interfaces;
  /// E14/M2: borrowed per-(cell,dir) load exclusion; null preserves the shipped face set.
  const std::vector<std::uint8_t>* loadFaceMask{nullptr};
  /// E14/M4: exclusive upper plate layer for the port seal and leak checks. Set whenever bodies
  /// are placed (== nz unless a component added rows above); absent without bodies.
  std::optional<int64_t> plateTopLayer{};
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
