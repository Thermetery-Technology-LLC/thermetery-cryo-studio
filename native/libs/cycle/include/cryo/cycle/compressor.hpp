// ============================================================================================
// cryo/cycle/compressor.hpp — 1:1 transliteration of src/engine/cycle/compressor.ts.
//
// Fixed-displacement compressor model (contract, ARCHITECTURE.md):
//   etaVol_eff = clamp(etaVolumetric − etaVolSlope·(PR − 1), 0.05, 1)
//   m_dot     = rho_suction · displacement · speed · etaVol_eff
// Work handling lives in loopModel.ts (h2 = h1 + w_shaft·(1 − heatLossFraction),
// w_shaft = (h2s − h1)/etaIsentropic).
// ============================================================================================
#pragma once

#include "cryo/types.hpp"  // CompressorParams

namespace cryo::cycle {

struct CompressorFlow {
  double pressureRatio{0};
  double etaVolEff{0};
  /** kg/s */
  double mdot{0};
};

CompressorFlow compressorFlow(const cryo::CompressorParams& comp, double Pe, double Pc,
                              double rhoSuction);

}  // namespace cryo::cycle
