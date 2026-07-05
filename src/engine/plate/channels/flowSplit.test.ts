/**
 * M8.2 flow-split tests. Real-march cases use the same synthetic
 * constant-property interp as march.test.ts; the Ledinegg case injects a
 * crafted N-shaped ΔP(ṁ) directly through the evaluator seam.
 */
import { describe, expect, it } from 'vitest';
import type { ChannelBins } from './geodesic';
import { marchChannel, type MarchResult } from './march';
import type { SatInterp, SatSample } from './satTable';
import { splitFlow } from './flowSplit';

const BASE: SatSample = {
  Tbubble: 250,
  Tdew: 250,
  hF: 200_000,
  hG: 400_000,
  hfg: 200_000,
  rhoF: 1200,
  rhoG: 10,
  muF: 2e-4,
  muG: 1e-5,
  kF: 0.09,
  kG: 0.012,
  cpF: 1400,
  cpG: 900,
  sigma: 0.01,
};
const interp: SatInterp = { at: () => ({ ...BASE }), clampedLow: false, clampedHigh: false };

function uniformBins(nBins: number, ds: number, A: number, Dh: number): ChannelBins {
  const mk = (v: number) => {
    const a = new Float64Array(nBins);
    a.fill(v);
    return a;
  };
  return {
    nBins,
    ds,
    L: nBins * ds,
    sOfCell: new Float64Array(0),
    binOfCell: new Int16Array(0),
    binOfFace: new Int16Array(0),
    A: mk(A),
    Pw: mk((4 * A) / Dh),
    Dh: mk(Dh),
    volume: nBins * ds * A,
    avgDh: Dh,
    branched: false,
  };
}

const A0 = 2e-5;
const DH0 = 4 * A0 / 0.018;

function marchEval(binsList: ChannelBins[], qPerBin: number) {
  return (i: number, mdot: number): MarchResult =>
    marchChannel({
      mdot,
      bins: binsList[i],
      inletP: 300_000,
      inletH: 220_000, // x = 0.1
      Q: new Float64Array(binsList[i].nBins).fill(qPerBin),
      interp,
      pFloor: 50_000,
    });
}

/** Minimal fake MarchResult carrying only dP (the split reads nothing else). */
function fakeResult(dP: number): MarchResult {
  const z = new Float64Array(0);
  return {
    P: z,
    h: z,
    x: z,
    Tf: z,
    G: z,
    exit: { P: 0, h: 0, quality: 0, superheat: 0 },
    dP,
    charge: 0,
    pressureFloored: false,
  };
}

describe('splitFlow', () => {
  it('two identical channels → exact halves, converged immediately', () => {
    const bins = [uniformBins(20, 0.005, A0, DH0), uniformBins(20, 0.005, A0, DH0)];
    const r = splitFlow(0.02, new Float64Array([A0, A0]), marchEval(bins, 5));
    expect(r.converged).toBe(true);
    expect(r.iterations).toBe(1); // symmetric init already satisfies the spread tol
    expect(r.mdot[0]).toBeCloseTo(0.01, 15);
    expect(r.mdot[1]).toBeCloseTo(0.01, 15);
    expect(r.mdot[0] + r.mdot[1]).toBeCloseTo(0.02, 15);
    expect(r.ledinegg).toBe(false);
    expect(r.ratio).toBeCloseTo(1, 12);
  });

  it('three channels of different length → spread < 1e-3, Σṁ exact, shorter gets more flow', () => {
    const bins = [
      uniformBins(20, 0.005, A0, DH0),
      uniformBins(30, 0.005, A0, DH0),
      uniformBins(40, 0.005, A0, DH0),
    ];
    const r = splitFlow(0.03, new Float64Array([A0, A0, A0]), marchEval(bins, 4));
    expect(r.converged).toBe(true);
    expect(r.spread).toBeLessThan(1e-3);
    const sum = r.mdot[0] + r.mdot[1] + r.mdot[2];
    expect(Math.abs(sum - 0.03) / 0.03).toBeLessThan(1e-12);
    expect(r.mdot[0]).toBeGreaterThan(r.mdot[1]);
    expect(r.mdot[1]).toBeGreaterThan(r.mdot[2]);
    // Returned per-channel results are consistent with the returned mdots.
    for (let i = 0; i < 3; i++) expect(r.results[i].dP).toBe(r.dP[i]);
  });

  it('N-shaped ΔP(ṁ) (Ledinegg) → flagged, finite, deterministic, mass conserved', () => {
    // Parabola with its minimum at m = 0.0125: slope d(dP)/dm = −1e7 + 8e8·m is
    // NEGATIVE at the equal-split first iterate m = 0.01 (−2e6), and dP stays
    // positive everywhere (discriminant < 0) — a clean Ledinegg-left-branch.
    const nShape = (m: number): number => 2e5 - 1e7 * m + 4e8 * m * m;
    const evalFn = (i: number, m: number): MarchResult =>
      fakeResult(i === 0 ? nShape(m) : 8e6 * m); // ch1 dips, ch2 monotone linear
    const a = splitFlow(0.02, new Float64Array([A0, A0]), evalFn);
    const b = splitFlow(0.02, new Float64Array([A0, A0]), evalFn);
    expect(a.ledinegg).toBe(true);
    expect(Number.isFinite(a.mdot[0])).toBe(true);
    expect(Number.isFinite(a.mdot[1])).toBe(true);
    expect(a.mdot[0] + a.mdot[1]).toBeCloseTo(0.02, 15);
    // Deterministic repeat — byte-identical.
    expect(Array.from(a.mdot)).toEqual(Array.from(b.mdot));
    expect(a.iterations).toBe(b.iterations);
  });

  it('near-blocked channel → floor respected, Σ exact, ratio large', () => {
    const bins = [uniformBins(20, 0.005, A0, DH0), uniformBins(200, 0.005, A0 / 6, DH0 / 3)];
    const r = splitFlow(0.02, new Float64Array([A0, A0 / 6]), marchEval(bins, 2));
    // The floor applies BEFORE the exact-mass rescale (spec order), so the
    // returned value may sit a fraction of a percent under the nominal floor —
    // its purpose (never collapse to ~0, keep the FD slope meaningful) holds.
    const floor = (0.02 * 0.02) / 2;
    expect(r.mdot[1]).toBeGreaterThanOrEqual(floor * 0.95);
    expect(r.mdot[0] + r.mdot[1]).toBeCloseTo(0.02, 15);
    expect(r.ratio).toBeGreaterThan(2);
  });

  it('single channel: trivial assignment, zero iterations', () => {
    const bins = [uniformBins(20, 0.005, A0, DH0)];
    const r = splitFlow(0.01, new Float64Array([A0]), marchEval(bins, 5));
    expect(r.iterations).toBe(0);
    expect(r.converged).toBe(true);
    expect(r.mdot[0]).toBe(0.01);
  });
});
