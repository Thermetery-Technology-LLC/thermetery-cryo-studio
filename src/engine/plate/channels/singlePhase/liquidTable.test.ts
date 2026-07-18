/**
 * E7β liquidTable tests — the subcooled-liquid property table build + C¹ interpolation.
 * A constant-cp fixture makes the T↔h map exactly linear (FC interp is exact on linear data),
 * so every round-trip anchor is analytic. Pure (no WASM — a fake PropsAPI drives the build).
 */
import { describe, expect, it } from 'vitest';
import type { LiquidPropTable } from '../../../types';
import { PropsError, type PropsAPI } from '../../../props/api';
import { buildLiquidPropTable, makeLiquidInterp } from './liquidTable';

/** Constant-cp (or optionally cp(T)-varying) fixture: h(T) is the exact ∫cp dT from Tlo. */
export function fixtureTable(opts: { cpVaries?: boolean; Tsat?: number } = {}): LiquidPropTable {
  const n = 8;
  const Tlo = 290;
  const Thi = 360;
  const T = new Float64Array(n);
  const h = new Float64Array(n);
  const rho = new Float64Array(n);
  const mu = new Float64Array(n);
  const k = new Float64Array(n);
  const cp = new Float64Array(n);
  for (let i = 0; i < n; i++) {
    const Ti = Tlo + ((Thi - Tlo) * i) / (n - 1);
    T[i] = Ti;
    // cpVaries uses a deliberately-exaggerated cp(T) slope (synthetic — real water is ~1%/40 K)
    // to make the sensible-march's `dT = q/(ṁ·cp)` diagnostic visibly diverge from the enthalpy
    // state in the march test (review physics#8).
    cp[i] = opts.cpVaries ? 4180 + 30 * (Ti - 290) : 4180;
    rho[i] = 1000 - 0.5 * (Ti - 290);
    mu[i] = 1e-3;
    k[i] = 0.6;
  }
  h[0] = 0;
  for (let i = 1; i < n; i++) h[i] = h[i - 1] + 0.5 * (cp[i] + cp[i - 1]) * (T[i] - T[i - 1]);
  return { fluid: 'Water', pressure: 1e5, Tsat: opts.Tsat ?? 372.76, T, h, rho, mu, k, cp };
}

/** Minimal fake PropsAPI: water-like liquid props, Tsat(1 bar) = 372.76 K. Optional throw-set. */
function fakeProps(throwAboveT?: number): PropsAPI {
  const api = {
    props(output: string, n1: string, v1: number, _n2: string, _v2: number, _fluid: string): number {
      if (n1 === 'P' && output === 'T') return 372.76; // Tsat at Q=0
      const T = n1 === 'T' ? v1 : 300;
      if (throwAboveT !== undefined && T > throwAboveT) throw new PropsError('out of range', 'fake');
      switch (output) {
        case 'H':
          return 4180 * (T - 290);
        case 'D':
          return 1000 - 0.5 * (T - 290);
        case 'V':
          return 1e-3;
        case 'L':
          return 0.6;
        case 'C':
          return 4180;
        default:
          return 0;
      }
    },
  } as Partial<PropsAPI>;
  return api as PropsAPI;
}

describe('makeLiquidInterp (constant-cp fixture — exact analytic map)', () => {
  it('atT returns props; hAtT is exact linear; TfromH round-trips', () => {
    const interp = makeLiquidInterp(fixtureTable());
    // At a knot and between knots the constant-cp h is exactly 4180·(T−290).
    for (const T of [290, 305, 325, 360]) {
      expect(interp.hAtT(T)).toBeCloseTo(4180 * (T - 290), 6);
      const s = interp.atT(T);
      expect(s.T).toBe(T);
      expect(s.mu).toBeCloseTo(1e-3, 12);
      expect(s.k).toBeCloseTo(0.6, 12);
      expect(s.cp).toBeCloseTo(4180, 9);
      expect(s.rho).toBeCloseTo(1000 - 0.5 * (T - 290), 9);
    }
    // T = T(h) inverts the ascending h column exactly (linear data).
    for (const T of [292, 318, 351]) {
      const h = 4180 * (T - 290);
      expect(interp.TfromH(h)).toBeCloseTo(T, 6);
      expect(interp.atH(h).T).toBeCloseTo(T, 6);
    }
  });

  it('clamps out-of-range queries and sets the sticky flags', () => {
    const interp = makeLiquidInterp(fixtureTable());
    // Above the top T knot → clamps to the last row, sets clampedHigh.
    const hi = interp.atT(500);
    expect(hi.rho).toBeCloseTo(1000 - 0.5 * (360 - 290), 9);
    expect(interp.clampedHigh).toBe(true);
    // Below the low knot → clampedLow.
    interp.TfromH(-1);
    expect(interp.clampedLow).toBe(true);
  });
});

describe('buildLiquidPropTable', () => {
  it('samples an ascending T grid, ascending h, Tsat = Tsat(P), tHi clamped below Tsat', () => {
    const { table, warnings } = buildLiquidPropTable(fakeProps(), 'Water', 300, 500, 1e5, 16);
    expect(warnings).toEqual([]);
    expect(table).not.toBeNull();
    if (!table) return;
    expect(table.Tsat).toBeCloseTo(372.76, 6);
    // tHi = min(500, Tsat − 0.5) = 372.26 → the top row is below Tsat.
    expect(table.T[table.T.length - 1]).toBeLessThan(table.Tsat);
    expect(table.T[table.T.length - 1]).toBeCloseTo(372.26, 6);
    for (let i = 1; i < table.T.length; i++) {
      expect(table.T[i]).toBeGreaterThan(table.T[i - 1]);
      expect(table.h[i]).toBeGreaterThan(table.h[i - 1]); // cp > 0 ⇒ h ascending
    }
  });

  it('returns null + a critical SP_PROPS_RANGE when too few points are computable', () => {
    // Everything above 305 K throws ⇒ only ~1 valid point over [300, 372.26].
    const { table, warnings } = buildLiquidPropTable(fakeProps(305), 'Water', 300, 500, 1e5, 16);
    expect(table).toBeNull();
    expect(warnings.some((w) => w.code === 'SP_PROPS_RANGE' && w.severity === 'critical')).toBe(true);
  });

  it('returns null when the range is empty after the Tsat clamp', () => {
    // tLo above Tsat − margin ⇒ empty band.
    const { table, warnings } = buildLiquidPropTable(fakeProps(), 'Water', 400, 450, 1e5);
    expect(table).toBeNull();
    expect(warnings.some((w) => w.code === 'SP_PROPS_RANGE')).toBe(true);
  });
});
