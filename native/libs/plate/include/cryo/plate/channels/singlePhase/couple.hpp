// ============================================================================================
// cryo/plate/channels/singlePhase/couple.hpp — single-phase (waterblock) orchestrator (N/E7β, [F]).
//
// 1:1 port of src/engine/plate/channels/singlePhase/couple.ts (version: E7_SP_ENGINE_VERSION_NATIVE
// below). Reuses the sealed-port classification, geodesic binning, the conduction solve and the
// damped-Picard outer loop; SWAPS the sensible-enthalpy march + single-phase liquid h-field for the
// two-phase closure. The boiling closure is NEVER reached. The single-phase h is wall-independent,
// so the outer loop's real fixed point is the duty (Q → split/march → Tf → Robin → conduction →
// extractDuty → Q); the wall field is carried as the convergence gauge exactly as the two-phase
// loop does. LEDINEGG_RISK is NOT emitted. SP_BOILING_ONSET when peak T_w > Tsat; SP_HIGH_EXIT_DT
// on a large exit ΔT.
//
// The parallel-channel split is the specialized singlePhase/flowSplit (recorded deviation vs the
// web generic — see that header). Conduction goes through the ConductionBackend, byte-identical
// per backend on rerun.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"      // ConductionSolution, RobinFace, NeumannSource, ConductionBackend
#include "cryo/plate/voxelize.hpp"  // VoxelGrid
#include "cryo/types.hpp"           // PlateSimInput, LiquidPropTable, PlateChannelsResult, ...

namespace cryo::plate {

class TecFold;

/// E7β single-phase engine semver, stamped present-IFF-sp. E18 2B.1: an ALIAS of
/// cryo::E7_SP_ENGINE_VERSION (types.hpp) with no literal of its own, so each stamped version string
/// has one definition and a types.hpp bump reaches the native single-phase stamp.
inline constexpr const char* E7_SP_ENGINE_VERSION_NATIVE = cryo::E7_SP_ENGINE_VERSION;

struct SinglePhaseCoupleArgs {
  cryo::PlateSimInput input;
  VoxelGrid grid;
  cryo::LiquidPropTable table;
  std::vector<cryo::conduction::NeumannSource> neumann;
  double appliedPower{0};
  int threadCount{0};                              ///< 0 ⇒ hardware_concurrency (byte-invariant).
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

  // New physical combinations require all three closures (water, solid, active modules)
  // to converge. A step keeps the same previous solid field throughout the water iteration.
  TecFold* tecFold{nullptr};
  bool requireConvergence{false};
  double rhoCp{0};
  double dt{0};
  std::shared_ptr<const std::vector<double>> prevT{};
  std::shared_ptr<const std::vector<std::uint8_t>> solidMask{};
  std::function<bool()> cancelled{};
};

struct SinglePhaseCoupleOutcome {
  bool ok{false};
  cryo::conduction::ConductionSolution sol;
  std::vector<cryo::conduction::RobinFace> robin;
  double wettedArea{0};
  cryo::PlateChannelsResult channels;
  cryo::ResultProvenance provenance;
  std::vector<cryo::SimWarning> warnings;
  std::vector<cryo::TecStageResult> tecStages{};
  std::vector<double> depositedStageWatts{};  ///< In TEC track order, from the accepted solid RHS.
  std::map<const cryo::HeatSourceRect*, double> coldByRect{};
  double appliedPower{0};  ///< Ordinary loads plus the hot-side watts actually deposited.
};

/// Fatal geometry/spec problems return ok=false with warnings. A caller requesting
/// TEC or transient water must propagate that refusal. Legacy steady water alone
/// can still take its uniform-convection fallback.
SinglePhaseCoupleOutcome runSinglePhaseChannels(const SinglePhaseCoupleArgs& args);

}  // namespace cryo::plate
