/**
 * M7.3/M8 wall-flux closure tests ([F]). Pure — no CoolProp.
 * The GW-1 canon state (docs/PLAN-E1-native.md anchor vectors) is reused so
 * the closure is pinned to the same blind-verified chain as
 * correlations.test.ts. E/S are frozen at the LAGGED flux (see wallFlux.ts
 * header for why the full Bo-in-E dependence is ill-posed in a closure).
 */
import { describe, expect, it } from 'vitest';
import { cooperPoolH, gungorWinterton, gwFactors } from './correlations';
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

function input(Tw: number, Tf: number, laggedQpp = 20_000, sigma = 0.0106): WallFluxInput {
  return { Tw, Tf, state: { ...GW1_STATE }, laggedQpp, sigma };
}

/** Reference h(q) with E/S frozen at the lagged flux — the closure's model. */
function hRef(q: number, laggedQpp: number): number {
  const f = gwFactors({ ...GW1_STATE, qpp: laggedQpp });
  return f.E * f.hL + f.S * cooperPoolH(GW1_STATE.pr, GW1_STATE.mGramsPerMol, q);
}

describe('solveWallFlux', () => {
  it('root satisfies q = h_lag(q)·ΔT (self-consistency ≤ 1e-6 rel)', () => {
    const r = solveWallFlux(input(253.15 + 4, 253.15));
    expect(r.chf).toBe(false);
    expect(Math.abs(r.qpp - hRef(r.qpp, 20_000) * 4) / r.qpp).toBeLessThan(1e-6);
    // Returned h is exactly q/ΔT (Robin-consistency contract).
    expect(r.h).toBeCloseTo(r.qpp / 4, 10);
  });

  it('pins to the GW-1 canon vector: at lag = root = 20 kW/m² the closure is exact', () => {
    // With E/S frozen at 20 kW/m², h(20000) IS the canon gungorWinterton value,
    // so ΔT = 20000/h makes q″ = 20000 the self-consistent fixed point.
    const href = gungorWinterton({ ...GW1_STATE, qpp: 20_000 }).h; // ≈ 5090 (anchored)
    const dT = 20_000 / href;
    const r = solveWallFlux(input(300 + dT, 300, 20_000));
    expect(r.chf).toBe(false);
    expect(Math.abs(r.qpp - 20_000) / 20_000).toBeLessThan(1e-6);
  });

  it('ΔT ≤ 0 ⇒ q″ = 0 with the lagged-flux GW coefficient, no NaN', () => {
    const expected = gungorWinterton({ ...GW1_STATE, qpp: 20_000 }).h;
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
    const weak = input(340, 260, 20_000, 0.001);
    weak.state = { ...weak.state, hfg: 5e4 };
    const r = solveWallFlux(weak);
    expect(r.chf).toBe(true);
    expect(r.qpp).toBeLessThan(Q_HARD_CAP);
    expect(r.h).toBeCloseTo(r.qpp / 80, 8);
    expect(Number.isFinite(r.qpp)).toBe(true);
  });

  it('sigma ≤ 0 disables the CHF cap (hard cap only), still solves', () => {
    const r = solveWallFlux(input(253.15 + 4, 253.15, 20_000, 0));
    expect(r.chf).toBe(false);
    expect(r.qpp).toBeGreaterThan(0);
    expect(r.qpp).toBeLessThan(Q_HARD_CAP);
  });

  it('well-posed at low G (boiling-dominated): the lagged-E freeze has a stable root', () => {
    // G = 50 kg/m²s — the regime where the full Bo-in-E closure has no stable
    // root (see header). With E/S frozen the root exists, is unique, and h is
    // monotone in ΔT.
    const lowG = { ...GW1_STATE, G: 50 };
    let prev = 0;
    for (const dT of [1, 2, 4]) {
      const r = solveWallFlux({ Tw: 250 + dT, Tf: 250, state: { ...lowG }, laggedQpp: 40_000, sigma: 0.0106 });
      expect(Number.isFinite(r.qpp)).toBe(true);
      expect(r.qpp).toBeGreaterThan(prev);
      prev = r.qpp;
    }
  });

  it('byte-deterministic: repeated solves produce identical bits', () => {
    const a = solveWallFlux(input(255.7, 251.3));
    const b = solveWallFlux(input(255.7, 251.3));
    expect(Object.is(a.qpp, b.qpp)).toBe(true);
    expect(Object.is(a.h, b.h)).toBe(true);
    expect(a.factors).toEqual(b.factors);
  });

  it('caller-frozen factors input == internal recompute, bit-for-bit (WP5 hoist parity)', () => {
    // The E1 per-face hot loop hoists the per-bin GW E/S/hL bundle and passes it
    // in via `factors`. That MUST be a pure no-op — identical bits vs letting
    // solveWallFlux recompute gwFactors itself — across the bisection (ΔT>0) and
    // the ΔT≤0 short-circuit paths.
    for (const [Tw, Tf] of [
      [255.7, 251.3],
      [250, 250],
      [245, 250],
    ] as const) {
      const base = input(Tw, Tf);
      // Same inputs solveWallFlux uses internally: lag = max(0, laggedQpp).
      const frozen = gwFactors({ ...GW1_STATE, qpp: Math.max(0, base.laggedQpp) });
      const a = solveWallFlux(base);
      const b = solveWallFlux({ ...base, factors: frozen });
      expect(Object.is(a.qpp, b.qpp)).toBe(true);
      expect(Object.is(a.h, b.h)).toBe(true);
      expect(a.chf).toBe(b.chf);
      expect(a.factors).toEqual(b.factors);
    }
  });
});
