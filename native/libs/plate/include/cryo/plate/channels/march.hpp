// ============================================================================================
// cryo/plate/channels/march.hpp — single-channel forward two-phase march
// (1:1 port of src/engine/plate/channels/march.ts).
//
// One fixed forward pass over the channel bins (a discretization, NOT an iteration). Verbatim-
// carry (golden profiles ≤ 1e-11 rel; dP ≤ 1e-10; charge ≤ 1e-11; pressureFloored exact): exact
// energy update, lagged-P sat sample, bin-mean quality friction, homogeneous acceleration
// A[min(j+1,n−1)], pressure floor, Zivi charge, exit-state rules.
// ============================================================================================
#pragma once

#include <optional>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"  // ChannelBins
#include "cryo/plate/channels/satTable.hpp"  // SatInterp

namespace cryo::plate {

struct MarchInput {
  double mdot{0};                ///< Mass flow through THIS channel, kg/s.
  const ChannelBins* bins{nullptr};  ///< Channel geometry (borrowed).
  double inletP{0};              ///< Inlet pressure, Pa.
  double inletH{0};              ///< Inlet enthalpy, J/kg.
  std::vector<double> Q;         ///< Prescribed per-bin duty, W; length bins->nBins.
  /// Saturation interpolator (abstract — production SatInterp or a test fake), SHARED and
  /// mutating (sticky clamp flags aggregate across every channel + hField, exactly as couple.ts
  /// shares one makeSatInterp(table)).
  ISatInterp* interp{nullptr};
  double pFloor{0};              ///< Lowest valid table pressure, Pa — the march's hard floor.
};

struct MarchExit {
  double P{0};
  double h{0};
  std::optional<double> quality;  ///< null (nullopt) when superheated at exit.
  double superheat{0};            ///< K; 0 while two-phase/subcooled.
};

struct MarchResult {
  std::vector<double> P;   ///< Bin-START pressures, Pa; length nBins.
  std::vector<double> h;   ///< Bin-START enthalpies, J/kg.
  std::vector<double> x;   ///< Bin-START qualities (h − hF)/hfg — UNCLAMPED.
  std::vector<double> Tf;  ///< Bin fluid temperature at the start state, K.
  std::vector<double> G;   ///< Per-bin mass flux ṁ/A_j, kg/(m²·s).
  MarchExit exit;
  double dP{0};            ///< Total inlet→outlet pressure drop, Pa (≥ 0 even when floored).
  double charge{0};        ///< Refrigerant mass in the channel, kg.
  bool pressureFloored{false};
};

MarchResult marchChannel(const MarchInput& inp);

}  // namespace cryo::plate
