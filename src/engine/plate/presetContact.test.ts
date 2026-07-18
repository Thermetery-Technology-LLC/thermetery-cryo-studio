/**
 * E5β/E8β Gate pins — preset default contact stacks + calculator round-trip + sanity Tj.
 *
 * E8β (D-E8-6) rewrote the lumped-value pins here to the MESHED representation: the lidded
 * packages (Threadripper, A100-lidded) now seed a mesh IHS slab (`LoadPreset.ihsBlock`) + split
 * TIMs (`tim1R`/`tim2R`) instead of a single lumped `contactResistance`. The A100 BARE-DIE preset
 * stays lumped (no lid to mesh) and its pins are unchanged. The sanity-Tj gates re-anchor to the
 * computed-at-1400 meshed values (the golden anchor is decoupled from the preset default per
 * D-E8-6 — these are the ENGINE's own outputs, not the memo's 1411.76 W rig).
 *
 * 1. build() rects carry the contact fields composed FROM the provenanced contactMaterials table
 *    (exact FP identity — the native presets_test.cpp asserts the same expressions).
 * 2. Calculator LUMPED-path round trip: a stack-calculator-composed R″ written onto a source
 *    round-trips through α's solve — junctionTemp matches the hand formula EXACTLY (the lumped
 *    mode remains for arbitrary stacks).
 * 3. SANITY (not validation): the meshed preset defaults produce plausible junction temperatures
 *    at the presets' operating powers under generous bounds; a representative Tj is pinned to the
 *    engine's computed value. This is NOT bench validation of the stack numbers.
 */
import { describe, expect, it } from 'vitest';
import type { IhsBlockSpec, PlateSimInput } from '../types';
import { loadPresets, runPlateSim } from './index';
import { generateSamplePlate, generateThreadripperPlate, makeBoxMesh } from './sample';
import {
  composeContactResistance,
  contactMaterialById,
  contactStackBreakdown,
  defaultIhs,
} from './contactMaterials';

const kOf = (id: string): number => contactMaterialById(id)?.kWmK ?? NaN;

// --- E8β meshed split-TIM areal resistances (K·mm²/W): one bond line each, composed from the
// gated table with the SAME arithmetic the native twin uses (cross-engine value identity). The
// Cu IHS is no longer a lumped term — it is the mesh slab the solver augments in.
const TR_TIM1 = composeContactResistance([{ thicknessMm: 0.1, kWmK: kOf('indium-solder') }]);
const TR_TIM2 = composeContactResistance([{ thicknessMm: 0.05, kWmK: kOf('tg-kryonaut') }]);
const A100L_DIE_TIM1 = composeContactResistance([{ thicknessMm: 0.05, kWmK: kOf('honeywell-ptm7950') }]);
const A100L_HBM_TIM1 = composeContactResistance([{ thicknessMm: 0.15, kWmK: kOf('honeywell-ptm7950') }]);
const A100L_TIM2 = composeContactResistance([{ thicknessMm: 0.05, kWmK: kOf('tg-kryonaut') }]);

// A100 BARE-DIE (unchanged, LUMPED): phase-change pad only, no lid.
const A100_DIE_EXPECTED = composeContactResistance([{ thicknessMm: 0.05, kWmK: kOf('honeywell-ptm7950') }]);
const A100_HBM_EXPECTED = composeContactResistance([{ thicknessMm: 0.15, kWmK: kOf('honeywell-ptm7950') }]);

const trPreset = loadPresets.find((p) => p.id === 'threadripper')!;
const a100Preset = loadPresets.find((p) => p.id === 'a100')!;
const a100LiddedPreset = loadPresets.find((p) => p.id === 'a100-lidded')!;
const uniformPreset = loadPresets.find((p) => p.id === 'uniform')!;

describe('preset default contact stacks — meshed migration (E8β [O], D-E8-6)', () => {
  it('threadripper: all 9 rects carry split TIMs; 3 mm meshed IHS lid; 1400 W default; no lumped R″', () => {
    const rects = trPreset.build(1400);
    expect(rects).toHaveLength(9);
    for (const r of rects) {
      expect(r.tim1R).toBe(TR_TIM1);
      expect(r.tim2R).toBe(TR_TIM2);
      expect('contactResistance' in r).toBe(false);
    }
    // Magnitude pins (documented approximation): TIM1 (solder) ≈ 1.1628, TIM2 (Kryonaut) = 4.0.
    expect(TR_TIM1).toBeCloseTo(1.1628, 3);
    expect(TR_TIM2).toBeCloseTo(4.0, 9);
    // The preset seeds a 3 mm Cu IHS slab over the FULL package footprint (preset-local origin).
    const ihs: IhsBlockSpec = trPreset.ihsBlock!;
    expect(ihs).toEqual({ x: 0, y: 0, w: trPreset.footprintW, d: trPreset.footprintD, thicknessMm: 3 });
    // Default power = the 1400 W user operating point (≈ 148.75 W/CCD); description discloses both.
    expect(trPreset.defaultPower).toBe(1400);
    expect(trPreset.description).toContain('1400 W');
    expect(trPreset.description).toContain('148.75');
    expect(trPreset.description).toContain('280 W');
    expect(trPreset.description).toContain('MESHED');
  });

  it('a100-lidded: split TIMs (die/HBM differ in TIM1) + 2 mm meshed lid; no lumped R″', () => {
    const rects = a100LiddedPreset.build(400);
    expect(rects).toHaveLength(7);
    expect(rects[0].label).toBe('GPU die');
    expect(rects[0].tim1R).toBe(A100L_DIE_TIM1);
    expect(rects[0].tim2R).toBe(A100L_TIM2);
    for (const r of rects.slice(1)) {
      expect(r.tim1R).toBe(A100L_HBM_TIM1);
      expect(r.tim2R).toBe(A100L_TIM2);
    }
    for (const r of rects) expect('contactResistance' in r).toBe(false);
    // die ≈ 5.8824, HBM ≈ 17.6471 (the pad bond-line step, D-E5-4); TIM2 = 4.0 shared.
    expect(A100L_DIE_TIM1).toBeCloseTo(5.8824, 3);
    expect(A100L_HBM_TIM1).toBeCloseTo(17.6471, 3);
    expect(A100L_DIE_TIM1).not.toBe(A100L_HBM_TIM1);
    expect(A100L_TIM2).toBeCloseTo(4.0, 9);
    const ihs: IhsBlockSpec = a100LiddedPreset.ihsBlock!;
    expect(ihs).toEqual({
      x: 0,
      y: 0,
      w: a100LiddedPreset.footprintW,
      d: a100LiddedPreset.footprintD,
      thicknessMm: 2,
    });
    // Same geometry as the bare-die default (reused builder): identical rects bar the contact fields.
    const bare = a100Preset.build(400);
    expect(rects.map((r) => [r.x, r.y, r.w, r.d, r.power, r.label])).toEqual(
      bare.map((r) => [r.x, r.y, r.w, r.d, r.power, r.label]),
    );
    expect(a100LiddedPreset.description).toContain('MESHED 2 mm Cu lid');
    expect(a100LiddedPreset.name).toContain('lidded');
  });

  it('a100: bare-die LUMPED stacks — die and HBM DIFFER (D-E5-4); no slab, no split TIMs', () => {
    const rects = a100Preset.build(400);
    expect(rects).toHaveLength(7);
    expect(rects[0].label).toBe('GPU die');
    expect(rects[0].contactResistance).toBe(A100_DIE_EXPECTED);
    for (const r of rects.slice(1)) expect(r.contactResistance).toBe(A100_HBM_EXPECTED);
    for (const r of rects) {
      expect('tim1R' in r).toBe(false);
      expect('tim2R' in r).toBe(false);
    }
    expect(a100Preset.ihsBlock).toBeUndefined();
    expect(a100Preset.defaultPower).toBeUndefined();
    expect(A100_DIE_EXPECTED).toBeCloseTo(5.8824, 3);
    expect(A100_HBM_EXPECTED).toBeCloseTo(17.6471, 3);
    expect(A100_DIE_EXPECTED).not.toBe(A100_HBM_EXPECTED);
    // The user-facing description discloses the stack (review MINOR-1 honesty gap #2).
    expect(a100Preset.description).toContain('bare-die TIM contact');
  });

  it('uniform: deliberately NO contact stack (no real package), no slab', () => {
    const rects = uniformPreset.build(400);
    expect(rects).toHaveLength(1);
    expect('contactResistance' in rects[0]).toBe(false);
    expect('tim1R' in rects[0]).toBe(false);
    expect(uniformPreset.ihsBlock).toBeUndefined();
  });
});

describe('calculator LUMPED-path round trip through α solve (Gate β)', () => {
  it('a stack-composed R″ written to a source yields junctionTemp = TbaseAvg + q″·R″·1e-6 exactly', () => {
    // The lumped calculator path (still supported for arbitrary stacks): breakdown → total →
    // canonical write. Composes the classic solder+IHS+paste stack into ONE R″.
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
    expect(R).toBeCloseTo(12.8551, 3); // the classic soldered-IHS lumped magnitude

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
    // α's exact lumped decoration identity — the hand formula, not a tolerance.
    expect(src.junctionTemp).toBe(src.TbaseAvg + (die.power / (die.w * die.d)) * R * 1e-6);
  });
});

// --- meshed sanity solve (mirror of the app path): center the preset sources AND slab onto the
// plate with the identical offset, solve internalChannels (the D-E8-2 supported E0 mode). ----------
function meshedPresetSolve(
  preset: typeof trPreset,
  totalPower: number,
  mesh: PlateSimInput['mesh'],
  plateW: number,
  plateD: number,
) {
  const ox = (plateW - preset.footprintW) / 2;
  const oy = (plateD - preset.footprintD) / 2;
  const sources = preset.build(totalPower).map((r) => ({ ...r, x: r.x + ox, y: r.y + oy }));
  const ihsBlock: IhsBlockSpec = {
    ...preset.ihsBlock!,
    x: preset.ihsBlock!.x + ox,
    y: preset.ihsBlock!.y + oy,
  };
  const input: PlateSimInput = {
    mesh,
    voxelSize: 1e-3,
    material: { name: 'Copper', k: 390 },
    hCoolant: 10000,
    Tcoolant: 300,
    wettedMode: 'internalChannels',
    load: { sources },
    ihsBlock,
  };
  return runPlateSim(input);
}

describe('preset defaults — meshed sanity Tj re-anchored to computed-at-power (SANITY, NOT VALIDATION)', () => {
  it('threadripper @ 1400 W: 9 on-slab junctions, split-TIM decoration + plausible/pinned Tj', () => {
    const r = meshedPresetSolve(trPreset, 1400, generateThreadripperPlate(), 0.088, 0.072);
    expect(r.ok).toBe(true);
    // Provenance stamps the meshed engine version (present-IFF-slab-active, D-E8-4).
    expect(r.provenance?.engineVersion).toBe('e8-ihs-0.2.0');
    expect(r.contactSources).toHaveLength(9);
    for (const s of r.contactSources!) {
      expect(s.onIhs).toBe(true);
      expect(s.spreadRatio).toBeGreaterThan(1);
      expect(s.tim1R).toBe(TR_TIM1);
      expect(s.tim2R).toBe(TR_TIM2);
      expect(s.contactResistance).toBe(0); // the lumped R″ is ignored on-slab (split TIMs replace it)
      expect(Number.isFinite(s.junctionTemp)).toBe(true);
      const dT = s.junctionTemp - 300;
      expect(dT).toBeGreaterThan(0.5);
      expect(dT).toBeLessThan(100);
    }
    // The D-E8-4 split-TIM decoration identity (exact) on the IO die.
    const io = r.contactSources!.find((s) => s.label === 'IO die')!;
    const q = io.appliedPower / (0.0248 * 0.016); // W/m²
    expect(io.junctionTemp).toBe(
      io.TbaseAvg + q * io.tim1R! * 1e-6 + (q / io.spreadRatio!) * io.tim2R! * 1e-6,
    );
    // Re-anchored computed-at-1400 values (the engine's own output, decoupled from the golden rig).
    expect(io.spreadRatio).toBeCloseTo(1.707661, 5);
    expect(io.junctionTemp).toBeCloseTo(333.6255, 2);
    const worst = Math.max(...r.contactSources!.map((s) => s.junctionTemp));
    expect(worst).toBeCloseTo(344.0073, 2); // hottest CCD
  });

  it('a100-lidded @ 400 W: 7 on-slab junctions, split-TIM decoration + plausible/pinned Tj', () => {
    const r = meshedPresetSolve(a100LiddedPreset, 400, generateSamplePlate(), 0.06, 0.06);
    expect(r.ok).toBe(true);
    expect(r.provenance?.engineVersion).toBe('e8-ihs-0.2.0');
    expect(r.contactSources).toHaveLength(7);
    for (const s of r.contactSources!) {
      expect(s.onIhs).toBe(true);
      expect(s.spreadRatio).toBeGreaterThan(1);
      expect(s.tim2R).toBe(A100L_TIM2);
      expect(s.contactResistance).toBe(0);
      const dT = s.junctionTemp - 300;
      expect(dT).toBeGreaterThan(0.5);
      expect(dT).toBeLessThan(100);
    }
    const die = r.contactSources!.find((s) => s.label === 'GPU die')!;
    expect(die.tim1R).toBe(A100L_DIE_TIM1);
    expect(die.spreadRatio).toBeCloseTo(1.293706, 5);
    expect(die.junctionTemp).toBeCloseTo(318.9075, 2);
    for (const s of r.contactSources!.filter((c) => c.label !== 'GPU die')) {
      expect(s.tim1R).toBe(A100L_HBM_TIM1);
    }
  });

  it('a100 bare-die @ 400 W: 7 LUMPED junctions, plausibly above a 300 K coolant (unchanged)', () => {
    // The bare-die default stays lumped (allExceptBase box mesh, no slab) — pre-E8 sanity path.
    const plateW = 0.06;
    const plateD = 0.05;
    const ox = (plateW - a100Preset.footprintW) / 2;
    const oy = (plateD - a100Preset.footprintD) / 2;
    const sources = a100Preset.build(400).map((rct) => ({ ...rct, x: rct.x + ox, y: rct.y + oy }));
    const result = runPlateSim({
      mesh: makeBoxMesh([0, 0, 0], [plateW, plateD, 0.006]),
      voxelSize: 1e-3,
      material: { name: 'Copper', k: 390 },
      hCoolant: 10000,
      Tcoolant: 300,
      wettedMode: 'allExceptBase',
      load: { sources },
    });
    expect(result.ok).toBe(true);
    expect(result.contactSources).toHaveLength(7);
    for (const src of result.contactSources!) {
      expect(src.onIhs).toBeUndefined(); // no slab ⇒ no meshed extras
      expect(Number.isFinite(src.junctionTemp)).toBe(true);
      const dT = src.junctionTemp - 300;
      expect(dT).toBeGreaterThan(0.5);
      expect(dT).toBeLessThan(100);
    }
  });
});
