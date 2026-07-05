/**
 * M7.3 wall-flux bisection closure ([F]). Pure — no CoolProp.
 * The GW-1 canon state (docs/PLAN-E1-native.md anchor vectors) is reused so the
 * closure is pinned to the same blind-verified chain as correlations.test.ts.
 */
import { describe, expect, it } from 'vitest';
import { gungorWinterton } from './correlations';
import { Q_HARD_CAP, solveWallFlux, type WallFluxInput } from './wallFlux';

/** GW-1 frozen state (R134a-like), vertical — no Froude correction. */
const GW1_STATE = {
  G: 300,
  x: 0.2,
  Dh: 0.005,
  rhoF: 1295,
  rhoG: 14.4,
  muF: 2.67e-4,
  muG: 1.07e-5,
  kF: 0.092,
  PrF: 3.8,
  hfg: 1.986e5,
  pr: 0.072,
  mGramsPerMol: 102,
  horizontal: false,
} as const;

function input(Tw: number, Tf: number, sigma = 0.0106): WallFluxInput {
  return { Tw, Tf, state: { ...GW1_STATE }, sigma };
}

describe('solveWallFlux', () => {
  it('root satisfies q = h_GW(q)·ΔT (self-consistency ≤ 1e-6 rel)', () => {
    const r = solveWallFlux(input(253.15 + 4, 253.15));
    expect(r.chf).toBe(false);
    const hAtQ = gungorWinterton({ ...GW1_STATE, qpp: r.qpp }).h;
    expect(Math.abs(r.qpp - hAtQ * 4) / r.qpp).toBeLessThan(1e-6);
    // Returned h is exactly q/ΔT (Robin-consistency contract).
    expect(r.h).toBeCloseTo(r.qpp / 4, 10);
  });

  it('pins to the GW-1 canon vector: ΔT chosen so q″ = 20 kW/m² is the root', () => {
    // h(20000) from the implementation ⇒ ΔT = 20000/h makes 20000 the fixed point.
    const href = gungorWinterton({ ...GW1_STATE, qpp: 20000 }).h; // ≈ 5090 (anchored)
    const dT = 20000 / href;
    const r = solveWallFlux(input(300 + dT, 300));
    expect(r.chf).toBe(false);
    expect(Math.abs(r.qpp - 20000) / 20000).toBeLessThan(1e-3);
  });

  it('ΔT ≤ 0 ⇒ q″ = 0 with the Bo = 0 convective coefficient, no NaN', () => {
    const expected = gungorWinterton({ ...GW1_STATE, qpp: 0 }).h;
    for (const dT of [0, -5]) {
      const r = solveWallFlux(input(250 + dT, 250));
      expect(r.qpp).toBe(0);
      expect(r.chf).toBe(false);
      expect(r.h).toBeCloseTo(expected, 8);
      expect(Number.isFinite(r.h)).toBe(true);
    }
  });

  it('q″ is strictly increasing in ΔT; h stays finite', () => {
    let prev = 0;
    for (const dT of [0.5, 1, 2, 4, 8]) {
      const r = solveWallFlux(input(260 + dT, 260));
      expect(r.qpp).toBeGreaterThan(prev);
      expect(Number.isFinite(r.h)).toBe(true);
      prev = r.qpp;
    }
  });

  it('runaway (demand above the CHF cap) clamps to the cap and flags chf', () => {
    // Weak fluid (low hfg, tiny sigma) + huge superheat: h·ΔT exceeds the
    // Zuber-derived cap everywhere in the bracket.
    const weak = input(340, 260, 0.001);
    weak.state = { ...weak.state, hfg: 5e4 };
    const r = solveWallFlux(weak);
    expect(r.chf).toBe(true);
    expect(r.qpp).toBeLessThan(Q_HARD_CAP);
    expect(r.h).toBeCloseTo(r.qpp / 80, 8);
    expect(Number.isFinite(r.qpp)).toBe(true);
  });

  it('sigma ≤ 0 disables the CHF cap (hard cap only), still solves', () => {
    const r = solveWallFlux(input(253.15 + 4, 253.15, 0));
    expect(r.chf).toBe(false);
    expect(r.qpp).toBeGreaterThan(0);
    expect(r.qpp).toBeLessThan(Q_HARD_CAP);
  });

  it('byte-deterministic: repeated solves produce identical bits', () => {
    const a = solveWallFlux(input(255.7, 251.3));
    const b = solveWallFlux(input(255.7, 251.3));
    expect(Object.is(a.qpp, b.qpp)).toBe(true);
    expect(Object.is(a.h, b.h)).toBe(true);
    expect(a.factors).toEqual(b.factors);
  });
});
