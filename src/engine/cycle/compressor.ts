/**
 * Fixed-displacement compressor model (contract, ARCHITECTURE.md):
 *   etaVol_eff = clamp(etaVolumetric − etaVolSlope·(PR − 1), 0.05, 1)
 *   m_dot     = rho_suction · displacement · speed · etaVol_eff
 * Work handling lives in loopModel.ts (h2 = h1 + w_shaft·(1 − heatLossFraction),
 * w_shaft = (h2s − h1)/etaIsentropic).
 */
import type { CompressorParams } from '../types';
import { clamp } from './solverUtils';

export interface CompressorFlow {
  pressureRatio: number;
  etaVolEff: number;
  /** kg/s */
  mdot: number;
}

export function compressorFlow(
  comp: CompressorParams,
  Pe: number,
  Pc: number,
  rhoSuction: number,
): CompressorFlow {
  const pressureRatio = Pc / Pe;
  const slope = comp.etaVolSlope ?? 0;
  const etaVolEff = clamp(comp.etaVolumetric - slope * (pressureRatio - 1), 0.05, 1);
  const mdot = rhoSuction * comp.displacement * comp.speed * etaVolEff;
  return { pressureRatio, etaVolEff, mdot };
}
