// ============================================================================================
// cryo/plate/channels/singlePhase/march.hpp — single-channel SENSIBLE (single-phase) march
// (E7β port of src/engine/plate/channels/singlePhase/march.ts; momentum rewritten natively in
// E18 spec 2D, step 2D.2, under D-E18-6 — the web march keeps the round-pipe friction).
//
// One fixed forward pass. Energy is the state: h_{j+1} = h_j + Q_j/ṁ; local T resolved FROM
// enthalpy (T = T(h_j) via the inverted h column), props AT that T; dT = q/(ṁ·cp) a DIAGNOSTIC
// only (review physics#8; no quality). The LiquidPropTable is at one operating pressure, so the
// marched P does not feed back into the property lookups (liquid props ~P-independent).
//
// Momentum (native, spec 2D "Momentum"), three parts (friction and ports ≥ 0, accel signed):
//   friction  bin j between its edges x_a = j·ds and x_b = (j+1)·ds, with the bin's own G_j, ρ_j,
//             Re_j = G_j·Dh_j/μ_j and Dh_j: (F(x_b) − F(x_a))·G_j²/(2·ρ_j·Dh_j), F(x) = x·f_app
//             from the duct shape (ductApparentFrictionProduct; developing flow + Jones f_fd);
//   ports     a plenum at each port, referenced to G_c = ṁ/A_c of the channel's shape:
//             K_in·G_c²/(2ρ_in), charged in bin 0's step, and K_out·G_c²/(2ρ_out) after the last
//             bin (kPortKEntrance 0.5, kPortKExit 1.0; fixed K, spec 2D open question 3);
//   accel     mid-flux, ½(G_a + G_b)(G_b/ρ_b − G_a/ρ_a) from bin start j to bin start j+1 (the
//             last bin keeps its own area), which is Bernoulli at an area step and
//             G²(1/ρ_b − 1/ρ_a) at constant area.
// channelFlux (E18 2D.8, Uniform): G_j = G_c in every bin for all three parts, so the acceleration
// sums to G_c²(1/ρ_out − 1/ρ_in) and is exactly 0 on an adiabatic channel.
// The pressure floor is applied after every bin step and after the outlet port. dpFriction,
// dpPorts and dpAccel are the parts as charged; they sum to dP whenever nothing was floored.
// Per-bin A, Dh, G and Re are the binned values (G and Re at G_c under channelFlux); only the shape
// (A_c, f·Re) is channel-wide. The charge always reads the binned A (volume bookkeeping).
// Turn, header, contraction and expansion losses are not charged (follow-up 2D-B, D-E18-5).
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                 // ChannelBins
#include "cryo/plate/channels/singlePhase/duct.hpp"         // DuctShape
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp

namespace cryo::plate {

struct SinglePhaseMarchInput {
  double mdot{0};                     ///< Mass flow through THIS channel, kg/s.
  const ChannelBins* bins{nullptr};   ///< Channel geometry (borrowed).
  double inletP{0};                   ///< Inlet pressure, Pa.
  double inletH{0};                   ///< Inlet enthalpy, J/kg (worker resolved from inletTemperature).
  std::vector<double> Q;              ///< Prescribed per-bin duty, W; length bins->nBins.
  LiquidInterp* interp{nullptr};      ///< Liquid-property interpolator (SHARED, mutating clamp flags).
  double pFloor{0};                   ///< Numerical pressure floor, Pa.
  /// The channel's duct shape (borrowed), built once per channel by the orchestrator.
  /// nullptr ⇒ the march uses ductShapeFromBins(*bins, 0). Trailing, so the existing aggregate
  /// initialisers stay valid.
  const DuctShape* duct{nullptr};
  /// E18 2D.8 ([F] ruling 44): true ⇒ every bin is marched at the channel flux G_c = ṁ/A_c of
  /// the shape (Re, friction, acceleration and the reported G), so the binned areas, which carry
  /// layer-count artifacts on the voxel grid, never set a flux; the acceleration is then
  /// G_c²(1/ρ_out − 1/ρ_in). The Uniform couple sets it. false ⇒ the per-bin flux ṁ/A_j (Adaptive,
  /// whose bin areas are CAD sections, and synthetic bins). Trailing, default false.
  bool channelFlux{false};
};

struct SinglePhaseMarchExit {
  double P{0};
  double h{0};
  double T{0};
};

struct SinglePhaseMarchResult {
  std::vector<double> P;       ///< Bin-START pressures, Pa; length nBins.
  std::vector<double> h;       ///< Bin-START enthalpies, J/kg.
  std::vector<double> T;       ///< Bin fluid temperature (= T(h_j)), K.
  std::vector<double> G;       ///< Per-bin mass flux ṁ/A_j (G_c under channelFlux), kg/(m²·s).
  std::vector<double> dTdiag;  ///< DIAGNOSTIC per-bin Q_j/(ṁ·cp_j), K — never a state.
  SinglePhaseMarchExit exit;
  double dP{0};                ///< Total inlet→outlet pressure drop, Pa (≥ 0 even when floored).
  double dpFriction{0};        ///< Apparent (developing + fully developed) friction, Pa.
  double dpPorts{0};           ///< Inlet + outlet plenum port losses, Pa.
  double dpAccel{0};           ///< Mid-flux acceleration, Pa (signed; < 0 if the fluid densifies).
  double charge{0};            ///< Liquid mass in the channel, kg.
  bool pressureFloored{false};
};

SinglePhaseMarchResult marchSinglePhaseChannel(const SinglePhaseMarchInput& inp);

}  // namespace cryo::plate
