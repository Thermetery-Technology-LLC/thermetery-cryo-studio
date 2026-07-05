// ============================================================================================
// compressor.cpp — 1:1 transliteration of src/engine/cycle/compressor.ts.
//
// clamp comes from solverUtils (same as TS `import { clamp } from './solverUtils'`); arithmetic
// association preserved verbatim.
// ============================================================================================
#include "cryo/cycle/compressor.hpp"

#include "cryo/cycle/solverUtils.hpp"  // clamp

namespace cryo::cycle {

// compressor.ts:18-29
CompressorFlow compressorFlow(const cryo::CompressorParams& comp, double Pe, double Pc,
                              double rhoSuction) {
  const double pressureRatio = Pc / Pe;
  const double slope = comp.etaVolSlope.value_or(0);  // comp.etaVolSlope ?? 0
  const double etaVolEff = clamp(comp.etaVolumetric - slope * (pressureRatio - 1), 0.05, 1);
  const double mdot = rhoSuction * comp.displacement * comp.speed * etaVolEff;
  return CompressorFlow{pressureRatio, etaVolEff, mdot};
}

}  // namespace cryo::cycle
