// ============================================================================================
// cryo/plate/channels/supercritical/march.hpp — single-channel supercritical (sCO2) march
// (1:1 port of src/engine/plate/channels/supercritical/march.ts — E7ζ, D-E7-27, EXPERIMENTAL).
//
// The singlePhase march twin over the SupercriticalInterp. Energy is the state: h_{j+1} =
// h_j + Q_j/ṁ; local T = T(h_j); props at that T. Momentum: single-phase Churchill friction at
// the local ρ/μ + the Δ(G²/ρ) acceleration term (LARGE for sCO2 — density can halve across the
// pseudo-critical line; same form as the E1/β marches, verified reusable at ζ.0). Additionally
// reports Tmin/Tmax over the marched bins + exit (pseudo-critical crossing detection) and the
// acceleration share dPacc of the total ΔP.
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                    // ChannelBins
#include "cryo/plate/channels/supercritical/scTable.hpp"       // SupercriticalInterp

namespace cryo::plate {

struct SupercriticalMarchInput {
  double mdot{0};                          ///< Mass flow through THIS channel, kg/s.
  const ChannelBins* bins{nullptr};        ///< Channel geometry (borrowed).
  double inletP{0};                        ///< Inlet pressure, Pa.
  double inletH{0};                        ///< Inlet enthalpy, J/kg.
  std::vector<double> Q;                   ///< Prescribed per-bin duty, W; length bins->nBins.
  SupercriticalInterp* interp{nullptr};    ///< SHARED interpolator (mutating clamp flags).
  double pFloor{0};                        ///< Numerical pressure floor, Pa.
};

struct SupercriticalMarchExit {
  double P{0};
  double h{0};
  double T{0};
};

struct SupercriticalMarchResult {
  std::vector<double> P;       ///< Bin-START pressures, Pa; length nBins.
  std::vector<double> h;       ///< Bin-START enthalpies, J/kg.
  std::vector<double> T;       ///< Bin fluid temperature (= T(h_j)), K.
  std::vector<double> G;       ///< Per-bin mass flux ṁ/A_j, kg/(m²·s).
  std::vector<double> dTdiag;  ///< DIAGNOSTIC per-bin Q_j/(ṁ·cp_j), K — never a state.
  SupercriticalMarchExit exit;
  double dP{0};                ///< Total inlet→outlet pressure drop, Pa (≥ 0 even when floored).
  double charge{0};            ///< Fluid mass in the channel, kg.
  double Tmin{0};              ///< Min bulk T over bins + exit, K (crossing detection).
  double Tmax{0};              ///< Max bulk T over bins + exit, K.
  double dPacc{0};             ///< Acceleration share of ΔP, Pa (Σ Δ(G²/ρ) over REALIZED bins —
                               ///< accumulation stops once the pressure floors; review physics#8).
  bool pressureFloored{false};
};

SupercriticalMarchResult marchSupercriticalChannel(const SupercriticalMarchInput& inp);

}  // namespace cryo::plate
