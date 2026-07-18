// ============================================================================================
// bath.hpp — E7α bath family (LN2 pot / dry-ice bath) closure. 1:1 transliteration of
// src/engine/plate/bath/{fill,closures,couple,outputs,warnings}.ts (D-E7-1..21).
//
// A CONTROLLED DUPLICATE of the flooded wall-field solve (flooded.hpp, D-E7-2) with the per-face
// closure INJECTED and the liquid level taken from the POURED amount (cavity-restricted fill)
// instead of a user-set level or the charge inverse. The flooded solver is NOT refactored — the
// bath reuses flooded's Robin/level builders (buildFloodedRobin / classifySubmerged /
// floodedZLevel / freeVolumeBelow) READ-ONLY.
//
//   nucleatePool (LN2 pot):     EXACT Cooper closure (cooperPoolH at q=1 for K, then
//                               q = (K·ΔT)^(1/0.33), h = q/ΔT), ω = 0.4. TfluidRef = Tsat.
//   naturalConvection (dry-ice): Churchill-Chu / McAdams closure at the FILM temperature
//                               T_f = (Tw+Tbath)/2, typed per-orientation L_c, ω = 1.0.
//                               TfluidRef = Tbath.
//
// Both share the couple.cpp growth safeguard (2 consecutive ‖f‖∞ growths → 0.25 step), the
// fixed evaluation cap, best-iterate fallback + BATH_OUTER_NOT_CONVERGED, and a final polish
// solve at 1e-6. Determinism: fixed caps, no chrono/rand; tolerance exits data-deterministic.
//
// Warning MESSAGES are byte-copied from bath/warnings.ts (parity compares CODE multisets only,
// but keeping the text verbatim keeps the engines honest); toFixed/toExponential mirror JS.
// ============================================================================================
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"       // ConductionSolution, RobinFace, NeumannSource, ConductionBackend
#include "cryo/plate/bath_outputs.hpp"  // BATH_CHF_WARN_RATIO / BATH_CHF_CRIT_RATIO (shared w/ UI)
#include "cryo/plate/voxelize.hpp"   // VoxelGrid
#include "cryo/types.hpp"            // PlateSimInput, SatTable, SimWarning, BathResult, BathFamily
#include "faces.hpp"                 // cryo::conduction::BoundaryFaces

namespace cryo::plate {

class TecFold;  // E7γ folded-TEC helper (tec.hpp) — BathArgs holds a pointer (absent ⇒ unchanged).

// --------------------------------------------------------------------------------------------
// closures.ts — subcooled-liquid property source (naturalConvection)
// --------------------------------------------------------------------------------------------

/// Subcooled-liquid state at one temperature (strict SI). Mirror of the web BathLiquidState.
struct BathLiquidState {
  double rho{0};   // kg/m³
  double mu{0};    // Pa·s
  double k{0};     // W/(m·K)
  double cp{0};    // J/(kg·K)
  double beta{0};  // 1/K, volumetric thermal expansion
};

/// Liquid-property source keyed on temperature (the IPA table in bath_ipa_props; a fixture in
/// tests). `inBand` may be empty (⇒ never out of band); the IPA table provides it so the caller
/// can emit BATH_IPA_PROPS_RANGE when a film-T leaves the band. Mirror of the web BathLiquidProps.
struct BathLiquidProps {
  std::function<BathLiquidState(double)> at;
  std::function<bool(double)> inBand;  // optional (empty ⇒ never out of band)
};

/// Natural-convection bootstrap wall superheat seed, K (the ω=1 map is self-contractive).
inline constexpr double BATH_NAT_BOOTSTRAP_DT = 10;

// --------------------------------------------------------------------------------------------
// couple.ts — runBath
// --------------------------------------------------------------------------------------------

/// Outer-evaluation cap (bootstrap counts as evaluation 1), mirrored from flooded.
inline constexpr int BATH_MAX_OUTER = 12;
/// Default open-pot pressure (nucleatePool), Pa — open atmosphere (D-E7-4).
inline constexpr double BATH_DEFAULT_PRESSURE = 101325;
/// Default bath bulk temperature (naturalConvection), K — CO₂ sublimation at 1 atm (D-E7-5).
inline constexpr double BATH_DEFAULT_TBATH = 194.7;

struct BathArgs {
  /// PlateSimInput with `bath` present (caller-checked).
  cryo::PlateSimInput input;
  VoxelGrid grid;
  /// Sealed classification (classifyVoidsSealed with the pot rim seal, D-E7-18).
  std::vector<uint8_t> cls;
  /// Interior-cavity wetted faces (collectBoundaryFaces InternalChannels-style + dir).
  cryo::conduction::BoundaryFaces faces;
  /// Nitrogen SatTable for nucleatePool (prepareBathRun); absent ⇒ BATH_TABLE_MISSING.
  std::optional<cryo::SatTable> table;
  /// IPA liquid props for naturalConvection (bath_ipa_props); absent ⇒ BATH_TABLE_MISSING.
  std::optional<BathLiquidProps> naturalProps;
  /// Neumann loads built by the caller exactly as in the E0 path.
  std::vector<cryo::conduction::NeumannSource> neumann;
  /// Total applied load power, W (bootstrap flux guess).
  double appliedPower{0};
  /// E7γ (D-E7-13): optional folded-TEC helper. When present, the TEC rects' Neumann load is
  /// re-solved from the latest base temps each outer iterate (the fold seam) instead of the fixed
  /// `neumann`. Absent ⇒ `neumann` is used unchanged and the bath solve is byte-identical.
  TecFold* tecFold{nullptr};
  /// Conduction parallel-for width (D-N5); 0 ⇒ the backend default. Result byte-independent of it.
  int threadCount{0};
  /// Conduction engine; null ⇒ a fresh CPU-f64 backend.
  cryo::conduction::ConductionBackend* backend{nullptr};
  std::function<void(std::optional<double>, const std::string&)> onProgress;
};

/// Primary bath readouts the finalize + decoration consume (mirror of the web BathSolveReadouts).
struct BathSolveReadouts {
  cryo::BathFamily family{cryo::BathFamily::NucleatePool};
  double levelFraction{0};
  double levelHeightM{0};
  double submergedArea{0};
  /// Polished pool duty at the converged field, W (QFinal — the boil-off anchor, D-E7-7).
  double poolDuty{0};
  /// Poured mass, kg (boil-off / time-to-dry anchor, D-E7-3).
  double mPoured{0};
  /// Liquid density, kg/m³ (boil-off L/h conversion).
  double rhoLiq{0};
  /// BathSpec.fluid — per-fluid family-caveat label + film-boiling threshold (E7ε).
  std::string fluid;
  std::optional<double> Tsat;               ///< nucleatePool
  std::optional<double> hfg;                ///< nucleatePool
  std::optional<double> peakWallSuperheat;  ///< nucleatePool
  std::optional<double> peakQpp;            ///< nucleatePool
  std::optional<double> qCHF;               ///< nucleatePool
  std::optional<double> pressurePa;         ///< E7ε nucleatePool pool pressure (decoration matrix)
  std::optional<double> pr;                 ///< E7ε nucleatePool reduced pressure (BATH_LOWPR_COOPER)
  bool loopClosed{false};                   ///< E7ε loop === 'closed' (condenser + timeToDry rule)
  std::optional<double> Tbath;              ///< naturalConvection
  /// naturalConvection: a submerged-face film-T left the tabulated IPA band (transient — the
  /// decoration turns it into BATH_IPA_PROPS_RANGE, not a BathResult field).
  bool ipaFilmTOutOfBand{false};
};

struct BathOutcome {
  bool ok{false};
  cryo::conduction::ConductionSolution sol;
  std::vector<cryo::conduction::RobinFace> robin;
  /// Fluid reference temperature for Rjc (Tsat or Tbath), K.
  double TfluidRef{0};
  BathSolveReadouts readouts;
  /// Stamped IFF the bath path ran (engineVersion = E7_BATH_ENGINE_VERSION, D-E7-15).
  cryo::ResultProvenance provenance;
  std::vector<cryo::SimWarning> warnings;
  /// Set iff !ok — no solution to post-process (the caller returns an error result).
  std::string error;
};

/// Run the bath closure. The caller (simulate.cpp) voxelizes, classifies voids (sealed), collects
/// interior-cavity faces, and builds the Neumann loads exactly as E0 does. The returned
/// { sol, robin, TfluidRef } slot into finalizeResult with TfluidRef as the Rjc reference.
BathOutcome runBath(const BathArgs& args);

// --------------------------------------------------------------------------------------------
// outputs.ts — decorateBathResult
// --------------------------------------------------------------------------------------------

// CHF-margin tone thresholds (BATH_CHF_WARN_RATIO / BATH_CHF_CRIT_RATIO) are single-sourced in the
// public cryo/plate/bath_outputs.hpp so the presentation model references the SAME definition (ui F1)
// — NOT re-declared here (bath.hpp includes bath_outputs.hpp; a twin definition would collide).
/// DEFAULT nucleate-boiling validity threshold, K, for an unregistered / fluid-less readout.
/// LN2-calibrated (~10 K); a REGISTERED fluid overrides it via bathFluidEntry's per-fluid superheat
/// (Water ~30, Novec ~25) — the single 10 K constant false-fired on non-LN2 fluids (review physics#2).
inline constexpr double BATH_FILM_BOILING_SUPERHEAT_K = 10;

struct BathDecoration {
  cryo::BathResult result;
  std::vector<cryo::SimWarning> warnings;
};

/// Turn the runBath readouts into the finite-guarded BathResult + family caveat/honesty warnings
/// (D-E7-7 / D-E7-21). The caller post-assigns `result` onto PlateSimResult.bath and appends
/// `warnings`.
BathDecoration decorateBathResult(const BathSolveReadouts& r);

/// BATH_OUTER_NOT_CONVERGED factory (byte-pinned message; the custom toExponential(fNormK,2) mirror
/// of JS Number.toExponential). Exposed so the parity message test can pin it byte-for-byte against
/// the web bath/warnings.ts twin (the flooded floodedOuterNotConverged precedent, review parity#2 /
/// contracts#3). The couple.ts outer loop emits this on a non-converging best-iterate fallback.
cryo::SimWarning bathOuterNotConverged(double fNormK, int iterations);

}  // namespace cryo::plate
