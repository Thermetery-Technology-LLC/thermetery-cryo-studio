/**
 * E7α.2 — bath outputs + warnings. Hand-computed boil-off / time-to-dry / CHF ratio, each warning
 * trigger, the non-finite guards (D-E7-21), and an end-to-end LN2 result through runPlateSim.
 */
import { describe, expect, it } from 'vitest';
import type { BathSpec, PlateSimInput, SatTable } from '../../types';
import { generateSamplePlate, runPlateSim } from '../index';
import type { BathSolveReadouts } from './couple';
import { BATH_FILM_BOILING_SUPERHEAT_K, decorateBathResult } from './outputs';

function nucleateReadouts(over: Partial<BathSolveReadouts> = {}): BathSolveReadouts {
  return {
    family: 'nucleatePool',
    levelFraction: 0.5,
    levelHeightM: 0.004,
    submergedArea: 1e-4,
    poolDuty: 80,
    mPoured: 0.001,
    rhoLiq: 807,
    Tsat: 77.4,
    hfg: 199_000,
    peakWallSuperheat: 5,
    peakQpp: 5e4,
    qCHF: 1e5,
    ...over,
  };
}

describe('E7α.2 bath outputs (D-E7-7 / D-E7-21)', () => {
  it('boil-off kg/s + L/h anchored to the polished pool duty', () => {
    const { result } = decorateBathResult(nucleateReadouts());
    // ṁ = Q/hfg = 80/199000
    expect(result.boiloffKgS).toBeCloseTo(80 / 199_000, 12);
    // L/h = (ṁ/ρ)·1000·3600 = (80/199000/807)·3.6e6
    expect(result.boiloffLh).toBeCloseTo((80 / 199_000 / 807) * 1000 * 3600, 9);
  });

  it('time-to-dry = m_poured·hfg / Q_liq (near-exact quasi-static)', () => {
    const { result } = decorateBathResult(nucleateReadouts());
    expect(result.timeToDryS).toBeCloseTo((0.001 * 199_000) / 80, 8);
  });

  it('CHF ratio = peakQpp / qCHF; warns ≥ 0.7 and is critical ≥ 1.0', () => {
    expect(decorateBathResult(nucleateReadouts({ peakQpp: 5e4, qCHF: 1e5 })).result.chfRatio).toBeCloseTo(0.5, 10);
    const warn = decorateBathResult(nucleateReadouts({ peakQpp: 8e4, qCHF: 1e5 }));
    const cw = warn.warnings.find((w) => w.code === 'BATH_CHF_MARGIN');
    expect(cw?.severity).toBe('warning');
    const crit = decorateBathResult(nucleateReadouts({ peakQpp: 1.2e5, qCHF: 1e5 }));
    expect(crit.warnings.find((w) => w.code === 'BATH_CHF_MARGIN')?.severity).toBe('critical');
    // Below 0.7 → no CHF warning.
    expect(decorateBathResult(nucleateReadouts({ peakQpp: 5e4, qCHF: 1e5 })).warnings.map((w) => w.code)).not.toContain('BATH_CHF_MARGIN');
  });

  it('film-boiling caution fires above the pinned nucleate-validity superheat', () => {
    expect(decorateBathResult(nucleateReadouts({ peakWallSuperheat: BATH_FILM_BOILING_SUPERHEAT_K + 5 })).warnings.map((w) => w.code)).toContain('BATH_FILM_BOILING_RISK');
    expect(decorateBathResult(nucleateReadouts({ peakWallSuperheat: 5 })).warnings.map((w) => w.code)).not.toContain('BATH_FILM_BOILING_RISK');
  });

  it('open-atmosphere caveat is pinned on every LN2 result', () => {
    expect(decorateBathResult(nucleateReadouts()).warnings.map((w) => w.code)).toContain('BATH_OPEN_ATMOSPHERE');
  });

  it('non-finite guards (D-E7-21): zero duty omits timeToDry; no CHF omits chfRatio', () => {
    const zeroDuty = decorateBathResult(nucleateReadouts({ poolDuty: 0 }));
    expect(zeroDuty.result.boiloffKgS).toBe(0); // finite
    expect(zeroDuty.result.timeToDryS).toBeUndefined(); // m/0 → ∞ → omitted
    const noChf = decorateBathResult(nucleateReadouts({ qCHF: 0 }));
    expect(noChf.result.chfRatio).toBeUndefined();
  });

  it('naturalConvection: Tbath echoed, slurry caveat, no nucleate-only fields', () => {
    const { result, warnings } = decorateBathResult({
      family: 'naturalConvection',
      levelFraction: 0.5,
      levelHeightM: 0.004,
      submergedArea: 1e-4,
      poolDuty: 60,
      mPoured: 0.001,
      rhoLiq: 800,
      Tbath: 194.7,
    });
    expect(result.Tbath).toBe(194.7);
    expect(result.boiloffKgS).toBeUndefined();
    expect(result.chfRatio).toBeUndefined();
    expect(result.peakWallSuperheat).toBeUndefined();
    expect(warnings.map((w) => w.code)).toEqual(['BATH_SLURRY_UNCERTAINTY']);
  });

  it('naturalConvection: an out-of-band film-T pushes BATH_IPA_PROPS_RANGE before the slurry caveat', () => {
    // The ipaFilmTOutOfBand transient (set by couple.ts when a submerged-face film-T left the IPA
    // band, D-E7-5) turns into BATH_IPA_PROPS_RANGE here — pushed BEFORE the always-on slurry
    // caveat. A dropped push or inverted band check would silently defeat the honesty contract.
    const { warnings } = decorateBathResult({
      family: 'naturalConvection',
      levelFraction: 0.5,
      levelHeightM: 0.004,
      submergedArea: 1e-4,
      poolDuty: 60,
      mPoured: 0.001,
      rhoLiq: 800,
      Tbath: 194.7,
      ipaFilmTOutOfBand: true,
    });
    expect(warnings.map((w) => w.code)).toEqual(['BATH_IPA_PROPS_RANGE', 'BATH_SLURRY_UNCERTAINTY']);
  });
});

// --- end-to-end -------------------------------------------------------------------------------

function nitrogenTable(): SatTable {
  const n = 8;
  const P = new Float64Array(n);
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(5e4) + ((Math.log(3e5) - Math.log(5e4)) * i) / (n - 1));
  const c = (v: number) => Float64Array.from({ length: n }, () => v);
  return {
    fluid: 'Nitrogen', Pcrit: 3.4e6, Tcrit: 126.2, molarMass: 0.028, P,
    Tbubble: c(77.4), Tdew: c(77.4), hF: c(-122_000), hG: c(77_000),
    rhoF: c(807), rhoG: c(4.6), muF: c(1.6e-4), muG: c(5.5e-6),
    kF: c(0.145), kG: c(0.0073), cpF: c(2040), cpG: c(1120), sigma: c(0.0089),
  };
}

describe('E7α.2 bath outputs end-to-end (runPlateSim, LN2)', () => {
  it('an LN2 bath result carries the derived outputs + the open-atmosphere caveat', () => {
    const bath: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 101325, poured: { volumeM3: 3e-7 }, seal: { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] } };
    const input: PlateSimInput = {
      mesh: generateSamplePlate(), voxelSize: 2e-3, material: { name: 'Cu', k: 400 },
      hCoolant: 0, Tcoolant: NaN, wettedMode: 'bath', bath,
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 80 }] },
    };
    const r = runPlateSim(input, undefined, nitrogenTable());
    expect(r.ok).toBe(true);
    expect(r.bath?.boiloffKgS).toBeGreaterThan(0);
    expect(r.bath?.boiloffLh).toBeGreaterThan(0);
    expect(r.bath?.peakWallSuperheat).toBeGreaterThan(0);
    expect(r.warnings.map((w) => w.code)).toContain('BATH_OPEN_ATMOSPHERE');
    // A high-power LN2 pot on a small cavity runs far past nucleate validity — the realistic XOC
    // case where film-boiling + CHF warnings fire together (D-E7-7 / review physics#7).
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('BATH_FILM_BOILING_RISK');
    expect(codes).toContain('BATH_CHF_MARGIN');
  });
});
