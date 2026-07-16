/**
 * E5β Gate-β pins — preset default contact stacks + calculator round-trip + sanity Tj.
 *
 * 1. buildThreadripper/buildA100 rects carry contactResistance composed FROM the provenanced
 *    contactMaterials table (exact FP identity with composeContactResistance over the same
 *    layer lists — the native presets_test.cpp asserts the same expressions, so cross-engine
 *    value identity rides the table gate + identical arithmetic).
 * 2. Calculator-path round trip: a stack-calculator-composed R″ written onto a source
 *    round-trips through α's solve — junctionTemp matches the hand formula EXACTLY.
 * 3. SANITY (not validation): the preset defaults produce plausible junction temperatures at
 *    the presets' nominal TDPs under generous bounds. This pins "nothing absurd", it does NOT
 *    validate the stack numbers against any bench measurement.
 */
import { describe, expect, it } from 'vitest';
import type { PlateSimInput } from '../types';
import { loadPresets, runPlateSim } from './index';
import { makeBoxMesh } from './sample';
import {
  composeContactResistance,
  contactMaterialById,
  contactStackBreakdown,
  defaultIhs,
} from './contactMaterials';

const kOf = (id: string): number => contactMaterialById(id)?.kWmK ?? NaN;

const TR_EXPECTED = composeContactResistance([
  { thicknessMm: 0.1, kWmK: kOf('indium-solder') },
  { thicknessMm: defaultIhs.thicknessMm, kWmK: defaultIhs.kWmK },
  { thicknessMm: 0.05, kWmK: kOf('tg-kryonaut') },
]);
// A100 is BARE-DIE (Gate-β review data MINOR-1): phase-change pad only, no lid.
const A100_DIE_EXPECTED = composeContactResistance([
  { thicknessMm: 0.05, kWmK: kOf('honeywell-ptm7950') },
]);
const A100_HBM_EXPECTED = composeContactResistance([
  { thicknessMm: 0.15, kWmK: kOf('honeywell-ptm7950') },
]);

const trPreset = loadPresets.find((p) => p.id === 'threadripper')!;
const a100Preset = loadPresets.find((p) => p.id === 'a100')!;
const uniformPreset = loadPresets.find((p) => p.id === 'uniform')!;

describe('preset default contact stacks (E5β [S])', () => {
  it('threadripper: all 9 rects carry the solder+IHS+paste stack, exact compose identity', () => {
    const rects = trPreset.build(280);
    expect(rects).toHaveLength(9);
    for (const r of rects) expect(r.contactResistance).toBe(TR_EXPECTED);
    // Magnitude pin (documented approximation): ≈ 12.8551 K·mm²/W.
    expect(TR_EXPECTED).toBeCloseTo(12.8551, 3);
  });

  it('a100: bare-die TIM stacks — die and HBM DIFFER (D-E5-4), exact compose identity', () => {
    const rects = a100Preset.build(400);
    expect(rects).toHaveLength(7);
    expect(rects[0].label).toBe('GPU die');
    expect(rects[0].contactResistance).toBe(A100_DIE_EXPECTED);
    for (const r of rects.slice(1)) expect(r.contactResistance).toBe(A100_HBM_EXPECTED);
    expect(A100_DIE_EXPECTED).toBeCloseTo(5.8824, 3);
    expect(A100_HBM_EXPECTED).toBeCloseTo(17.6471, 3);
    expect(A100_DIE_EXPECTED).not.toBe(A100_HBM_EXPECTED);
    // The user-facing description discloses the stack (review MINOR-1 honesty gap #2).
    expect(a100Preset.description).toContain('bare-die TIM contact');
    expect(trPreset.description).toContain('soldered-IHS package');
  });

  it('uniform: deliberately NO contact stack (no real package to derive one from)', () => {
    const rects = uniformPreset.build(400);
    expect(rects).toHaveLength(1);
    expect('contactResistance' in rects[0]).toBe(false);
  });
});

describe('calculator-path round trip through α solve (Gate β)', () => {
  it('a stack-composed R″ written to a source yields junctionTemp = TbaseAvg + q″·R″·1e-6 exactly', () => {
    // The calculator path: breakdown → total → canonical write (>0 ⇒ present).
    const breakdown = contactStackBreakdown({
      tim1Id: 'indium-solder',
      tim1BltMm: 0.1,
      ihsOn: true,
      ihsThicknessMm: defaultIhs.thicknessMm,
      ihsKWmK: defaultIhs.kWmK,
      tim2On: true,
      tim2Id: 'tg-kryonaut',
      tim2BltMm: 0.05,
    })!;
    const R = breakdown.totalKmm2W;
    expect(R).toBe(TR_EXPECTED); // the calculator composes the exact preset stack

    const die = { x: 0.002, y: 0.002, w: 0.005, d: 0.005, power: 50, label: 'die', contactResistance: R };
    const input: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.005]),
      voxelSize: 1e-3,
      material: { name: 'Copper', k: 390 },
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'allExceptBase',
      load: { sources: [die] },
    };
    const result = runPlateSim(input);
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(1);
    const src = result.contactSources![0];
    expect(src.contactResistance).toBe(R);
    // α's exact decoration identity — the hand formula, not a tolerance.
    expect(src.junctionTemp).toBe(src.TbaseAvg + (die.power / (die.w * die.d)) * R * 1e-6);
  });
});

describe('preset defaults — sanity Tj at nominal TDP (SANITY, NOT VALIDATION)', () => {
  // Generous bounds on ΔT above coolant: this asserts the defaults are not absurd (no
  // negative/NaN/hundreds-of-K junction offsets), nothing more. Real validation of the stack
  // numbers would need bench data (out of E5 scope; provenance carries the honesty).
  const solveWithPreset = (
    preset: typeof trPreset,
    totalPower: number,
    plateW: number,
    plateD: number,
  ) => {
    const ox = (plateW - preset.footprintW) / 2;
    const oy = (plateD - preset.footprintD) / 2;
    const sources = preset
      .build(totalPower)
      .map((r) => ({ ...r, x: r.x + ox, y: r.y + oy }));
    const input: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [plateW, plateD, 0.006]),
      voxelSize: 1e-3,
      material: { name: 'Copper', k: 390 },
      hCoolant: 10000,
      Tcoolant: 300,
      wettedMode: 'allExceptBase',
      load: { sources },
    };
    return runPlateSim(input);
  };

  it('threadripper @ 280 W: 9 junction temps, all plausibly above a 300 K coolant', () => {
    const result = solveWithPreset(trPreset, 280, 0.08, 0.062);
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(9);
    for (const src of result.contactSources!) {
      expect(Number.isFinite(src.junctionTemp)).toBe(true);
      const dT = src.junctionTemp - 300;
      expect(dT).toBeGreaterThan(0.5);
      expect(dT).toBeLessThan(100);
    }
  });

  it('a100 @ 400 W: 7 junction temps, all plausibly above a 300 K coolant', () => {
    const result = solveWithPreset(a100Preset, 400, 0.06, 0.05);
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(7);
    for (const src of result.contactSources!) {
      expect(Number.isFinite(src.junctionTemp)).toBe(true);
      const dT = src.junctionTemp - 300;
      expect(dT).toBeGreaterThan(0.5);
      expect(dT).toBeLessThan(100);
    }
  });
});
