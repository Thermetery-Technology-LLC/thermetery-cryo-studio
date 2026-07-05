import { describe, it, expect } from 'vitest';
import type { LineSpec } from '../types';
import {
  churchillF,
  singlePhaseDP,
  twoPhaseDP,
  ziviVoidFraction,
  ziviMeanDensity,
  DRAWN_COPPER_ROUGHNESS,
} from './lineLoss';

/** Straight line (no bends) with the given length/diameter. */
function line(length: number, innerDiameter: number, extra: Partial<LineSpec> = {}): LineSpec {
  return { length, innerDiameter, bendCount: 0, ...extra };
}

describe('churchillF', () => {
  it('reduces to 64/Re in the laminar regime (Re=500, within 2%)', () => {
    // At low Re the roughness term is irrelevant; use a representative bore.
    const f = churchillF(500, DRAWN_COPPER_ROUGHNESS / 0.01);
    const laminar = 64 / 500;
    expect(Math.abs(f - laminar) / laminar).toBeLessThan(0.02);
  });

  it('matches Blasius at Re=1e5 (smooth pipe, f≈0.0180 ±3%)', () => {
    // Blasius / Moody smooth-pipe reference; the friction factor's smooth limit.
    const f = churchillF(1e5, 0);
    expect(Math.abs(f - 0.018) / 0.018).toBeLessThan(0.03);
  });
});

describe('singlePhaseDP', () => {
  it('matches Hagen–Poiseuille exactly in laminar flow (to 0.5%)', () => {
    // Water-like fluid, Re = 100 (deep laminar) so Churchill = 64/Re exactly.
    const D = 0.01;
    const L = 1.0;
    const mu = 1e-3;
    const rho = 1000;
    const Re = 100;
    const mdot = (Re * Math.PI * mu * D) / 4;

    const dp = singlePhaseDP(mdot, line(L, D), rho, mu);

    // Hagen–Poiseuille: ΔP = 128·μ·L·Q / (π·D⁴), Q = mdot/ρ.
    const Q = mdot / rho;
    const dpHP = (128 * mu * L * Q) / (Math.PI * Math.pow(D, 4));
    expect(Math.abs(dp - dpHP) / dpHP).toBeLessThan(0.005);
  });

  it('is zero for a zero-length line with no bends', () => {
    expect(singlePhaseDP(0.01, line(0, 0.01), 1000, 1e-3)).toBe(0);
  });

  it('4×90° bends add exactly 4·15·D of equivalent length', () => {
    const D = 0.01;
    const L = 2.0;
    const mu = 1e-3;
    const rho = 1000;
    const mdot = 0.02;

    // Same physical length; the only difference is 4 bends via bendCount.
    const straight = singlePhaseDP(mdot, line(L, D, { bendCount: 0 }), rho, mu);
    const withBends = singlePhaseDP(mdot, line(L, D, { bendCount: 4 }), rho, mu);

    // ΔP is linear in equivalent length (f, ρ, v fixed by mdot/D), so the ratio
    // is exactly (L + 4·15·D) / L.
    const expectedRatio = (L + 4 * 15 * D) / L;
    expect(withBends / straight).toBeCloseTo(expectedRatio, 10);
  });

  it('totalBendAngle of 2π (four 90° bends) equals bendCount=4', () => {
    const D = 0.01;
    const L = 2.0;
    const byCount = singlePhaseDP(0.02, line(L, D, { bendCount: 4 }), 1000, 1e-3);
    const byAngle = singlePhaseDP(
      0.02,
      line(L, D, { bendCount: 0, totalBendAngle: 4 * (Math.PI / 2) }),
      1000,
      1e-3,
    );
    expect(byAngle).toBeCloseTo(byCount, 12);
  });
});

describe('ziviVoidFraction', () => {
  it('hand case x=0.5, ρg/ρf=0.05 → α=0.8805', () => {
    const alpha = ziviVoidFraction(0.5, 0.05, 1.0);
    expect(alpha).toBeCloseTo(0.8805, 4);
  });

  it('is 0 at x=0 and 1 at x=1', () => {
    expect(ziviVoidFraction(0, 0.05, 1.0)).toBe(0);
    expect(ziviVoidFraction(1, 0.05, 1.0)).toBe(1);
  });

  it('increases monotonically with quality', () => {
    const rg = 20;
    const rf = 1200;
    let prev = ziviVoidFraction(0.01, rg, rf);
    for (let x = 0.05; x <= 0.99; x += 0.05) {
      const a = ziviVoidFraction(x, rg, rf);
      expect(a).toBeGreaterThan(prev);
      prev = a;
    }
  });
});

describe('ziviMeanDensity', () => {
  it('equals ρf at x=0 and ρg at x=1', () => {
    const rg = 20;
    const rf = 1200;
    expect(ziviMeanDensity(0, rg, rf)).toBeCloseTo(rf, 6);
    expect(ziviMeanDensity(1, rg, rf)).toBeCloseTo(rg, 6);
  });

  it('is bounded by [ρg, ρf] and monotonically decreasing in x', () => {
    const rg = 20;
    const rf = 1200;
    let prev = ziviMeanDensity(0, rg, rf);
    for (let x = 0.05; x <= 1; x += 0.05) {
      const rho = ziviMeanDensity(x, rg, rf);
      expect(rho).toBeLessThanOrEqual(prev);
      expect(rho).toBeGreaterThanOrEqual(rg - 1e-9);
      expect(rho).toBeLessThanOrEqual(rf + 1e-9);
      prev = rho;
    }
  });
});

describe('twoPhaseDP', () => {
  it('increases monotonically with quality (higher x → higher velocity → higher ΔP)', () => {
    const l = line(3.0, 0.008);
    const rhoF = 1200;
    const rhoG = 20;
    const muF = 200e-6;
    const muG = 12e-6;
    const mdot = 0.01;

    let prev = twoPhaseDP(mdot, l, rhoF, rhoG, muF, muG, 0.05);
    for (let x = 0.1; x <= 0.95; x += 0.05) {
      const dp = twoPhaseDP(mdot, l, rhoF, rhoG, muF, muG, x);
      expect(dp).toBeGreaterThan(prev);
      prev = dp;
    }
  });

  it('is zero for a zero-length line with no bends', () => {
    expect(twoPhaseDP(0.01, line(0, 0.008), 1200, 20, 200e-6, 12e-6, 0.5)).toBe(0);
  });
});
