/**
 * Pure analysis of the energy terms already carried by a LoopResult.
 *
 * This belongs to the cycle domain, not the Results renderer: reconstructing
 * compressor gas work and suction-line heat gain depends on the state-point
 * meanings pinned by buildStatePoints(). No property calls or solver work are
 * performed here.
 */
import type { LoopResult } from '../types';

export interface LoopEnergyAnalysis {
  /** True when state points 1, 2 and 4 plus all required loop totals were finite. */
  available: boolean;
  /** Compressor work delivered to the refrigerant gas, W: m_dot * (h2 - h1). */
  gasWork: number;
  /** Heat picked up between evaporator outlet and compressor inlet, W. */
  suctionHeatGain: number;
  /** Qevap + gasWork + suctionHeatGain, W. */
  accountedInput: number;
  /** (accountedInput - Qcond) / |Qcond| * 100; NaN when unavailable or Qcond is zero. */
  closurePct: number;
}

const unavailable = (): LoopEnergyAnalysis => ({
  available: false,
  gasWork: Number.NaN,
  suctionHeatGain: Number.NaN,
  accountedInput: Number.NaN,
  closurePct: Number.NaN,
});

/**
 * Reconstruct a loop's first-law terms from its public result only.
 *
 * Qevap = m_dot * (h_evapOut - h4), therefore
 * suctionHeatGain = m_dot * (h1 - h_evapOut)
 *                 = m_dot * (h1 - h4) - Qevap.
 */
export function analyzeLoopEnergy(loop: LoopResult): LoopEnergyAnalysis {
  const h1 = loop.statePoints.find((p) => p.id === '1')?.h;
  const h2 = loop.statePoints.find((p) => p.id === '2')?.h;
  const h4 = loop.statePoints.find((p) => p.id === '4')?.h;
  if (
    h1 === undefined ||
    h2 === undefined ||
    h4 === undefined ||
    !Number.isFinite(h1) ||
    !Number.isFinite(h2) ||
    !Number.isFinite(h4) ||
    !Number.isFinite(loop.massFlow) ||
    !Number.isFinite(loop.Qevap) ||
    !Number.isFinite(loop.Qcond)
  ) {
    return unavailable();
  }

  const gasWork = loop.massFlow * (h2 - h1);
  const suctionHeatGain = loop.massFlow * (h1 - h4) - loop.Qevap;
  const accountedInput = loop.Qevap + gasWork + suctionHeatGain;
  if (
    !Number.isFinite(gasWork) ||
    !Number.isFinite(suctionHeatGain) ||
    !Number.isFinite(accountedInput)
  ) {
    return unavailable();
  }

  let closurePct = Number.NaN;
  if (loop.Qcond !== 0) {
    const candidate = ((accountedInput - loop.Qcond) / Math.abs(loop.Qcond)) * 100;
    if (Number.isFinite(candidate)) closurePct = candidate;
  }

  return { available: true, gasWork, suctionHeatGain, accountedInput, closurePct };
}
