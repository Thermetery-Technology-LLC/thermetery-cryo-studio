// ============================================================================================
// cryo/plate/channels/singlePhase/march.hpp — single-channel SENSIBLE (single-phase) march
// (1:1 port of src/engine/plate/channels/singlePhase/march.ts — E7β, D-E7-8).
//
// One fixed forward pass. Energy is the state: h_{j+1} = h_j + Q_j/ṁ; local T resolved FROM
// enthalpy (T = T(h_j) via the inverted h column), props AT that T; dT = q/(ṁ·cp) a DIAGNOSTIC
// only (review physics#8; no quality). Momentum: single-phase liquid friction + G²/ρ
// acceleration, pressure floor. The LiquidPropTable is at one operating pressure, so the marched P
// does not feed back into the property lookups (liquid props ~P-independent).
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                 // ChannelBins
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
  std::vector<double> G;       ///< Per-bin mass flux ṁ/A_j, kg/(m²·s).
  std::vector<double> dTdiag;  ///< DIAGNOSTIC per-bin Q_j/(ṁ·cp_j), K — never a state.
  SinglePhaseMarchExit exit;
  double dP{0};                ///< Total inlet→outlet pressure drop, Pa (≥ 0 even when floored).
  double charge{0};            ///< Liquid mass in the channel, kg.
  bool pressureFloored{false};
};

SinglePhaseMarchResult marchSinglePhaseChannel(const SinglePhaseMarchInput& inp);

}  // namespace cryo::plate
