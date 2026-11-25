// ============================================================================================
// cryo/plate/channels/couple.hpp — E1 outer coupling orchestrator (N4.3, [F]).
//
// 1:1 port of src/engine/plate/channels/couple.ts (version: E1_ENGINE_VERSION below). The outer
// problem is the fixed point G: T_w → T_w′ on the wall-temperature field at the fed wetted faces.
// Scheme (frozen, binding): damped Picard on the wall field with the GW E/S factors frozen at the
// LAGGED bin flux, full ω = 1 steps (map self-contractive, gain 0.6–0.83), growth safeguard (2
// consecutive ‖f‖∞ increases → one 0.25·f step), duty under-relax ω = 0.5 with the E/S lag reading
// the RAW previous extraction, gates walls < 0.05 K AND per-channel duty totals < 1%. Anderson(3)
// is a flag-gated experiment only (off by default, excluded from every gate). See couple.ts header
// and docs/PLAN-E1-native.md Amendments 1–2.
//
// Determinism: fixed safeguard rule, fixed evaluation cap min(30, max(2, spec.maxOuter ?? 12)),
// tolerance exits are data-deterministic (nothing finite-differences through this loop). The
// per-outer onOuterEvaluation hook emits {evalIndex, fNorm, qRes, cgIterations} — the strongest
// drift detector, gated by native/tests/fixtures/modules/couple/.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"        // ConductionSolution, RobinFace, NeumannSource, ConductionBackend
#include "cryo/plate/voxelize.hpp"    // VoxelGrid
#include "cryo/types.hpp"             // PlateSimInput, SatTable, PlateChannelsResult, ResultProvenance, SimWarning

namespace cryo::plate {

/// E1 (plate per-channel) engine semver — also read by the golden ledger (algorithm identity).
/// e1-0.3.0 (E18 2B.1): ports resolve in the plate-local frame (resolveChannelPorts).
inline constexpr const char* E1_ENGINE_VERSION = "e1-0.3.0";

/// One per-outer-evaluation observation (the golden-gated trajectory triple).
struct OuterEvaluationStep {
  int evalIndex{0};
  double fNorm{0};
  double qRes{0};
  int cgIterations{0};
};

struct CoupleArgs {
  /// PlateSimInput with `channels` present (caller-checked). Owned/borrowed by the caller for
  /// the duration of the call.
  cryo::PlateSimInput input;
  VoxelGrid grid;
  cryo::SatTable table;
  /// Neumann loads built by the caller exactly as in the E0 path.
  std::vector<cryo::conduction::NeumannSource> neumann;
  /// Total applied load power, W (duty⁰ + residual floors).
  double appliedPower{0};

  /// Conduction parallel-for width (D-N5). The coupled result is byte-identical regardless of
  /// this value; it exists only so the gate can re-derive thread-invariance of the WHOLE outer
  /// loop (1-thread vs N-thread), not just the bare conduction solve. 0 ⇒ hardware_concurrency.
  int threadCount{0};

  /// Conduction engine (CPU-f64 or GPU-f64 behind the same interface). When null the port uses
  /// a fresh CPU backend (the N4.3(a) build order — CPU first, trajectory goldens gate here).
  cryo::conduction::ConductionBackend* backend{nullptr};

  /// Progress callback (pct may be null ⇒ indeterminate). No effect on solver math.
  std::function<void(std::optional<double>, const std::string&)> onProgress;
  /// Per-outer-evaluation hook (incl. the bootstrap, evalIndex 0). Never called during the
  /// final polish solve. No effect on solver math — purely the golden observation seam.
  std::function<void(const OuterEvaluationStep&)> onOuterEvaluation;

  // --- E14/M0 (D-E13-21): source bodies under channels. All three are DEFAULTED and declared
  //     LAST (the E5α arity rule), and all three are fed only when `prep.bodiesActive`, so an
  //     unchanged caller keeps the shipped values and this orchestrator is byte-identical.

  /// `collectBoundaryFaces` baseLayers (D-E8γ-1): the number of body-augment layers below the
  /// plate's bottom bbox plane. Every face at k < addedLayers, plus the −z face at
  /// k == addedLayers, is LOAD-FACE-EXCLUDED — never wetted, never ambient. 0 ⇒ byte-identically
  /// the shipped isBottomPlane rule (WITHOUT it a body's side/bottom faces and the lifted plate
  /// bottom take the ambient Robin and the die is cooled by room air).
  int64_t addedLayers{0};
  /// Optional PER-CELL conductivity (D-E13-6/7), forwarded verbatim to every ConductionProblem
  /// this orchestrator builds. ABSENT (null or empty) ⇒ the uniform `input.material.k` and the
  /// scalar-G operator, byte-identical.
  std::shared_ptr<const std::vector<double>> cellK;
  /// Contact interfaces placed IN the matrix (D-E13-4), forwarded verbatim. Empty ⇒ untouched.
  std::vector<cryo::conduction::InterfaceFace> interfaces;
  /// E14/M2: borrowed per-(cell,dir) load exclusion, valid for this synchronous call.
  /// Null when no non-default face was authored; preserves the shipped face collection.
  const std::vector<std::uint8_t>* loadFaceMask{nullptr};
  /// E14/M4: exclusive upper plate layer for the port seal and leak checks. Set whenever bodies
  /// are placed (== nz unless a component added rows above); absent without bodies.
  std::optional<int64_t> plateTopLayer{};
};

struct CoupleOutcome {
  bool ok{false};
  /// Final conduction solution (tol 1e-6, accepted robin set). Valid iff ok.
  cryo::conduction::ConductionSolution sol;
  /// Robin faces of the accepted iterate (for energy balance / Rjc). Valid iff ok.
  std::vector<cryo::conduction::RobinFace> robin;
  double wettedArea{0};
  cryo::PlateChannelsResult channels;
  cryo::ResultProvenance provenance;
  std::vector<cryo::SimWarning> warnings;
};

/// Run the coupled steady-CHT solve. Fatal geometry/spec problems return ok=false and the
/// caller degrades to the E0 uniform-h solve (warnings carry the reason).
CoupleOutcome runCoupledChannels(const CoupleArgs& args);

}  // namespace cryo::plate
