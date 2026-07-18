/**
 * E8/α — meshed IHS-slab augmentation + split-TIM decoration (D-E8-1..7).
 *
 * Pins: absent ⇒ byte-identical; the voxel augmentation (grid extension + origin.z shift +
 * on-slab load landing); the D-E8-2 mode/coverage/thin guards; the D-E8-4 clamped-cone spread
 * ratio + split-TIM junction formula; the D-E8-3 per-source ignore multiset; the D-E8-5
 * thickness non-monotonicity; the D-E8-7 meshed solveFor predicate. The memo-agreement values
 * are pinned by the Gate-α goldens (plate-e8-*), not here.
 */
import { describe, expect, it } from 'vitest';
import type { IhsBlockSpec, PlateSimInput } from '../types';
import { runPlateSim } from './index';
import { generateSamplePlate } from './sample';
import {
  augmentGridForIhs,
  classifyVoids,
  collectBoundaryFaces,
  ihsSpreadRatio,
  rectSlabCoverage,
  voxelize,
} from './voxelize';

const COPPER = { name: 'Copper', k: 390 };

/** The 60×60×8 sample plate, internalChannels (the only E0 mode the IHS slab supports). */
function plateInput(
  sources: PlateSimInput['load']['sources'],
  ihsBlock?: IhsBlockSpec,
  extra?: Partial<PlateSimInput>,
): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 1e-3,
    material: COPPER,
    hCoolant: 10000,
    Tcoolant: 300,
    wettedMode: 'internalChannels',
    load: { sources },
    ...(ihsBlock ? { ihsBlock } : {}),
    ...extra,
  };
}

/** A 40×40 slab centered on the 60×60 plate; a 10×10 die centered inside it. */
const SLAB: IhsBlockSpec = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, thicknessMm: 3 };
const DIE = { x: 0.025, y: 0.025, w: 0.01, d: 0.01, power: 200, label: 'die' };

describe('D-E8-1 augmentation: grid extension + origin shift + on-slab landing', () => {
  it('an active slab extends nz by ceil(t/dx), shifts origin.z down, and lands the load on the underside', () => {
    const flat = runPlateSim(plateInput([{ ...DIE, contactResistance: 10 }]));
    const meshed = runPlateSim(plateInput([{ ...DIE }], SLAB));
    expect(flat.ok && meshed.ok).toBe(true);
    // 3 mm slab at dx = 1 mm ⇒ +3 layers; origin.z shifts down by 3·dx.
    expect(meshed.grid.nz).toBe(flat.grid.nz + 3);
    expect(meshed.grid.origin[2]).toBeCloseTo(flat.grid.origin[2] - 0.003, 12);
    expect(meshed.grid.nx).toBe(flat.grid.nx);
    expect(meshed.grid.ny).toBe(flat.grid.ny);
    // The die is on-slab: presence-gated meshed extras appear.
    const cs = meshed.contactSources![0];
    expect(cs.onIhs).toBe(true);
    expect(cs.spreadRatio).toBeGreaterThan(1);
  });

  it('absent ihsBlock ⇒ byte-identical (no onIhs/spreadRatio; solved field untouched)', () => {
    const a = runPlateSim(plateInput([{ ...DIE, contactResistance: 10 }]));
    const b = runPlateSim(plateInput([{ ...DIE, contactResistance: 10 }]));
    expect(a.T).toEqual(b.T);
    expect('onIhs' in (a.contactSources![0] as object)).toBe(false);
    expect(a.provenance).toBeUndefined(); // E0 stamps nothing when no slab
  });
});

describe('D-E8-2/γ guards: coverage / thin-grid (D-E8γ-3 retired the mode guard)', () => {
  it('D-E8γ-3: a base-wetting mode + slab now SOLVES (no IHS_WETTED_MODE_UNSUPPORTED refusal)', () => {
    const r = runPlateSim(plateInput([{ ...DIE }], SLAB, { wettedMode: 'allExceptBase' }));
    expect(r.ok).toBe(true);
    // The retired code must never surface again on any path.
    expect(r.warnings.some((w) => w.code === 'IHS_WETTED_MODE_UNSUPPORTED')).toBe(false);
    // The on-slab die still gets its meshed junction decoration.
    const cs = r.contactSources![0];
    expect(cs.onIhs).toBe(true);
    expect(cs.spreadRatio).toBeGreaterThan(1);
    expect(Number.isFinite(cs.junctionTemp as number)).toBe(true);
  });

  it('a source straddling the slab edge ⇒ IHS_PARTIAL_OVERLAP (critical, once per source) and refuses', () => {
    // Straddles the slab left edge (x = 0.01): rect x ∈ [0.006, 0.016].
    const straddle = { x: 0.006, y: 0.025, w: 0.01, d: 0.01, power: 100, label: 'straddle' };
    const r = runPlateSim(plateInput([straddle], SLAB));
    expect(r.ok).toBe(false);
    const partials = r.warnings.filter((w) => w.code === 'IHS_PARTIAL_OVERLAP');
    expect(partials).toHaveLength(1);
    expect(partials[0].severity).toBe('critical');
  });

  it('an edge-flush "inside" source whose shared edge sits on a column center ⇒ voxel-resolution IHS_PARTIAL_OVERLAP and refuses (review engine MINOR-1)', () => {
    // Slab right edge at x = 0.0575 m = the center of column 57 (dx = 1 mm): the eps-exclusive
    // slab fill drops column 57 while the eps-inclusive load landing includes it — that column
    // would load the lifted plate base, not the slab underside. Continuous coverage says 'inside';
    // the voxel-resolution check must refuse.
    const flushSlab: IhsBlockSpec = { x: 0.01, y: 0.01, w: 0.0475, d: 0.04, thicknessMm: 3 };
    const flushDie = { x: 0.0475, y: 0.025, w: 0.01, d: 0.01, power: 100, label: 'flush' };
    expect(rectSlabCoverage(flushDie, flushSlab)).toBe('inside'); // the continuous check alone passes
    const r = runPlateSim(plateInput([flushDie], flushSlab));
    expect(r.ok).toBe(false);
    const partials = r.warnings.filter((w) => w.code === 'IHS_PARTIAL_OVERLAP');
    expect(partials).toHaveLength(1);
    expect(partials[0].severity).toBe('critical');
    expect('contactSources' in r).toBe(false);
    // Nudged half a voxel inboard, the same die solves cleanly on the same slab.
    const nudged = runPlateSim(
      plateInput([{ ...flushDie, x: flushDie.x - 0.0005 }], flushSlab),
    );
    expect(nudged.ok).toBe(true);
    expect(nudged.warnings.some((w) => w.code === 'IHS_PARTIAL_OVERLAP')).toBe(false);
    expect(nudged.contactSources![0].onIhs).toBe(true);
  });

  it('a slab under 2 voxel layers ⇒ IHS_THIN_GRID (warning) but the solve runs', () => {
    const thin: IhsBlockSpec = { ...SLAB, thicknessMm: 1 }; // ceil(1/1) = 1 layer
    const r = runPlateSim(plateInput([{ ...DIE }], thin));
    expect(r.ok).toBe(true);
    expect(r.warnings.some((w) => w.code === 'IHS_THIN_GRID' && w.severity === 'warning')).toBe(true);
    // 2 mm slab (2 layers) does NOT warn.
    const ok2 = runPlateSim(plateInput([{ ...DIE }], { ...SLAB, thicknessMm: 2 }));
    expect(ok2.warnings.some((w) => w.code === 'IHS_THIN_GRID')).toBe(false);
  });
});

describe('D-E8-3 split-TIM ignore multiset (never mix representations per source)', () => {
  it('tim splits WITHOUT a slab ⇒ IHS_TIM_SPLIT_IGNORED once per offending source; solve byte-identical', () => {
    const plain = runPlateSim(plateInput([{ ...DIE, contactResistance: 10 }]));
    const withSplits = runPlateSim(
      plateInput([{ ...DIE, contactResistance: 10, tim1R: 5, tim2R: 3 }]),
    );
    expect(withSplits.warnings.filter((w) => w.code === 'IHS_TIM_SPLIT_IGNORED')).toHaveLength(1);
    // The splits are ignored: lumped R″ still drives the decoration, field untouched.
    expect(withSplits.T).toEqual(plain.T);
    expect(withSplits.contactSources![0].junctionTemp).toBe(plain.contactSources![0].junctionTemp);
  });

  it('a lumped R″ on an ON-slab source ⇒ IHS_TIM_SPLIT_IGNORED, R″ ignored (contactResistance echoes 0)', () => {
    const r = runPlateSim(plateInput([{ ...DIE, contactResistance: 99, tim1R: 4, tim2R: 2 }], SLAB));
    expect(r.ok).toBe(true);
    expect(r.warnings.filter((w) => w.code === 'IHS_TIM_SPLIT_IGNORED')).toHaveLength(1);
    const cs = r.contactSources![0];
    expect(cs.onIhs).toBe(true);
    expect(cs.contactResistance).toBe(0); // lumped R″ ignored on-slab
    expect(cs.tim1R).toBe(4);
    expect(cs.tim2R).toBe(2);
  });

  it('an OFF-slab source keeps E5α lumped behavior (no ignore warning) when the slab is elsewhere', () => {
    // slab in the corner; die well outside it (fully outside on x).
    const cornerSlab: IhsBlockSpec = { x: 0.002, y: 0.002, w: 0.014, d: 0.014, thicknessMm: 3 };
    const off = { x: 0.03, y: 0.03, w: 0.01, d: 0.01, power: 150, label: 'off', contactResistance: 12 };
    const r = runPlateSim(plateInput([off], cornerSlab));
    expect(r.ok).toBe(true);
    expect(rectSlabCoverage(off, cornerSlab)).toBe('outside');
    expect(r.warnings.some((w) => w.code === 'IHS_TIM_SPLIT_IGNORED')).toBe(false);
    const cs = r.contactSources![0];
    expect(cs.contactResistance).toBe(12); // lumped path intact off-slab
    expect('onIhs' in (cs as object)).toBe(false);
  });
});

describe('D-E8-4 clamped-cone spread ratio (pure geometry, meters)', () => {
  const t = 0.003;
  it('centered die far from every slab edge ⇒ each side grows by t exactly', () => {
    // die 10×10 centered in a 40×40 slab, ≥ 3 mm from every edge.
    const sr = ihsSpreadRatio({ x: 0.025, y: 0.025, w: 0.01, d: 0.01 }, SLAB, t);
    // (0.01 + 2·0.003)² / 0.01² = 0.016²/0.01² = 2.56
    expect(sr).toBeCloseTo(2.56, 12);
  });
  it('edge-adjacent die ⇒ the flush side is clamped to 0 growth', () => {
    // die flush with the slab left edge (x = 0.01): growL = 0, growR = t.
    const sr = ihsSpreadRatio({ x: 0.01, y: 0.025, w: 0.01, d: 0.01 }, SLAB, t);
    // spreadW = 0.01 + 0 + 0.003 = 0.013; spreadD = 0.016 ⇒ 0.013·0.016/0.0001 = 2.08
    expect(sr).toBeCloseTo(2.08, 12);
  });
  it('cone exceeding the lid ⇒ growth clamped to the slab edge (never anti-conservative)', () => {
    // die nearly fills the slab: only 1 mm to each edge, so growth clamps to 1 mm not t = 3 mm.
    const sr = ihsSpreadRatio({ x: 0.011, y: 0.011, w: 0.038, d: 0.038 }, SLAB, t);
    // spreadW = 0.038 + 0.001 + 0.001 = 0.04 ⇒ 0.04²/0.038² ≈ 1.108
    expect(sr).toBeCloseTo((0.04 * 0.04) / (0.038 * 0.038), 12);
  });
});

describe('D-E8-4 split-TIM junction formula + bare-die (tim = 0) exactness', () => {
  it('junctionTemp = underside + q″·tim1R·1e-6 + (q″/spreadRatio)·tim2R·1e-6, exactly', () => {
    const src = { ...DIE, tim1R: 6, tim2R: 4 };
    const r = runPlateSim(plateInput([src], SLAB));
    const cs = r.contactSources![0];
    const q = src.power / (src.w * src.d);
    const expected = cs.TbaseAvg + q * 6 * 1e-6 + (q / cs.spreadRatio!) * 4 * 1e-6;
    expect(cs.junctionTemp).toBe(expected);
  });
  it('tim1R = tim2R = 0 (bare-die limit) ⇒ junctionTemp === underside temperature exactly', () => {
    const r = runPlateSim(plateInput([{ ...DIE }], SLAB));
    const cs = r.contactSources![0];
    expect(cs.onIhs).toBe(true);
    expect(cs.tim1R).toBe(0);
    expect(cs.tim2R).toBe(0);
    expect(cs.junctionTemp).toBe(cs.TbaseAvg);
  });
});

describe('D-E8-5 thickness sweep: Tj(thickness) is non-monotone (an optimum lid thickness exists)', () => {
  const src = { ...DIE, tim1R: 2, tim2R: 30 }; // heavy TIM2 so the post-spread relief is visible
  const sweep = (mm: number) => runPlateSim(plateInput([src], { ...SLAB, thicknessMm: mm })).contactSources![0];

  it('the slab-underside temperature is a U-shape (spreading relief falls then material resistance rises)', () => {
    // The optimum-thickness phenomenon in the meshed field itself: underside(t) has an interior
    // minimum (here near ~6 mm), so it is NOT monotone in thickness. No monotonicity invariant.
    const under = [1, 3, 6, 10, 12].map((mm) => sweep(mm).TbaseAvg);
    expect(under[2]).toBeLessThan(under[0]); // falls into the well
    expect(under[4]).toBeGreaterThan(under[2]); // then climbs back out
  });

  it('the junction curve turns too when swept past its optimum (a min, not monotone)', () => {
    const tj = [3, 8, 16, 20].map((mm) => sweep(mm).junctionTemp);
    // Falls toward the optimum lid thickness, then rises again — an interior minimum.
    expect(tj[2]).toBeLessThan(tj[0]);
    expect(tj[3]).toBeGreaterThan(tj[2]);
  });
});

describe('D-E8-4 provenance: present-IFF-ihsBlock-active on every solved path (review engine MAJOR-1)', () => {
  const TEC1_12706 = { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3 };

  it('standalone E0+IHS: engineVersion = e8-ihs-0.2.0 and NO ihsEngineVersion (the α-golden shape)', () => {
    const r = runPlateSim(plateInput([{ ...DIE }], SLAB));
    expect(r.provenance?.engineVersion).toBe('e8-ihs-0.2.0');
    expect('ihsEngineVersion' in (r.provenance as object)).toBe(false);
  });

  it('TEC+IHS on E0: the TEC block keeps engineVersion, e8-ihs rides ihsEngineVersion', () => {
    const r = runPlateSim(plateInput([{ ...DIE, tec: TEC1_12706 }], SLAB));
    expect(r.ok).toBe(true);
    expect(r.tecStages).toBeDefined();
    expect(r.contactSources![0].onIhs).toBe(true); // the slab is genuinely active on this path
    expect(r.provenance?.engineVersion).toBe('e7-tec-0.2.0');
    expect(r.provenance?.ihsEngineVersion).toBe('e8-ihs-0.2.0');
  });

  it('TEC without a slab: no ihsEngineVersion (the IFF holds in the absent direction)', () => {
    const r = runPlateSim(plateInput([{ ...DIE, tec: TEC1_12706 }]));
    expect(r.provenance?.engineVersion).toBe('e7-tec-0.2.0');
    expect('ihsEngineVersion' in (r.provenance as object)).toBe(false);
  });
});

describe('D-E8γ-1 shift-equality invariant: augmentation adds/removes NO wetted face', () => {
  // Representative geometry: the 60×60 sample plate (internal channels + a full exterior surface),
  // a 40×40×3 mm centered slab. The wetted multiset with the slab must equal the no-slab multiset
  // with every linear index shifted by nx·ny·addedLayers — in EVERY exterior-wetting collection.
  // SCOPE (γ review, lens1 NOTE-1): the invariant holds for geometries whose base plane is SOLID
  // under the slab footprint — the real load-face case, which this fixture represents. A
  // re-entrant void reaching the base plane inside the footprint is capped/sealed by the slab
  // (classifyVoids reclassifies it on the augmented grid), a physically-correct divergence from
  // the shift equality — deliberately NOT asserted here.
  const vox = voxelize(generateSamplePlate(), 1e-3);
  if (!vox.ok) throw new Error('sample plate failed to voxelize');
  const grid = vox.grid;
  const { grid: aug, addedLayers } = augmentGridForIhs(grid, SLAB);
  const nxny = grid.nx * grid.ny;
  const clsBase = classifyVoids(grid);
  const clsAug = classifyVoids(aug);

  // floodedPool collects faces exactly like allExceptBase (the flooded level cutoff is applied
  // later at the Robin build), so this one collection pins the invariant for BOTH modes.
  it('allExceptBase / floodedPool: wetted multiset shifts by nx·ny·addedLayers, nothing added/dropped', () => {
    expect(addedLayers).toBe(3);
    const base = collectBoundaryFaces(grid, clsBase, 'allExceptBase', 0);
    const withSlab = collectBoundaryFaces(aug, clsAug, 'allExceptBase', addedLayers);
    expect(base.wetted.length).toBeGreaterThan(0);
    expect(withSlab.wetted.length).toBe(base.wetted.length);
    // Ordered equality: slab cells emit no face and the plate cells iterate in the same order.
    expect(withSlab.wetted).toEqual(base.wetted.map((c) => c + nxny * addedLayers));
    // No wetted face lives in a slab layer (k < addedLayers) — the flanks/underside are adiabatic.
    expect(withSlab.wetted.every((c) => Math.floor(c / nxny) >= addedLayers)).toBe(true);
  });

  it('exteriorUnwetted (ambient candidates) likewise excludes the slab flanks', () => {
    const base = collectBoundaryFaces(grid, clsBase, 'allExceptBase', 0);
    const withSlab = collectBoundaryFaces(aug, clsAug, 'allExceptBase', addedLayers);
    expect(withSlab.exteriorUnwetted).toEqual(base.exteriorUnwetted.map((c) => c + nxny * addedLayers));
    expect(withSlab.exteriorUnwetted.every((c) => Math.floor(c / nxny) >= addedLayers)).toBe(true);
  });

  it('internalChannels is unaffected by the slab (the α-golden path stays byte-identical)', () => {
    const base = collectBoundaryFaces(grid, clsBase, 'internalChannels', 0);
    const withSlab = collectBoundaryFaces(aug, clsAug, 'internalChannels', addedLayers);
    expect(withSlab.wetted).toEqual(base.wetted.map((c) => c + nxny * addedLayers));
  });
});

describe('D-E8-7 meshed solveFor: an on-slab (tim-only) source is junction-bearing', () => {
  it('the solve targets the MESHED junctionTemp, not the base temperature', () => {
    const src = { ...DIE, tim1R: 6, tim2R: 4, power: 50 };
    const limit = 340; // K
    const r = runPlateSim(plateInput([src], SLAB, { solveFor: { label: 'die', maxJunctionTemp: limit } }));
    expect(r.solveForResult).toBeDefined();
    expect(r.solveForResult!.converged).toBe(true);
    const cs = r.contactSources![0];
    // D-V4-1: the achieved junction is the PEAK meshed decoration (including the TIM terms) and
    // sits at the limit — if measureJunction had fallen through to the base temperature,
    // junctionTempPeak would exceed it.
    expect(cs.onIhs).toBe(true);
    expect(cs.junctionTempPeak).toBeCloseTo(limit, 2);
    expect(r.solveForResult!.achievedJunctionTemp).toBeCloseTo(limit, 2);
    // The base underside temperature is strictly BELOW the junction (the TIM terms are positive).
    expect(cs.TbaseAvg).toBeLessThan(cs.junctionTemp);
  });
});
