/**
 * Tests 3 & 6 — sample-plate end-to-end sim and LOAD_OUTSIDE_PLATE handling,
 * plus watertightness of generateSamplePlate() verified via voxelization.
 */
import { describe, expect, it } from 'vitest';
import type { HeatSourceRect, PlateSimInput } from '../types';
import { generateSamplePlate, loadPresets, runPlateSim } from './index';
import { makeBoxMesh } from './sample';
import { classifyVoids, VOID_INTERNAL, voxelize } from './voxelize';

const COPPER = { name: 'Copper', k: 390 };

/** Uniform preset scaled onto the sample plate's 60×60 mm base. */
function uniformLoadOnSampleBase(totalPower: number): HeatSourceRect[] {
  const preset = loadPresets.find((p) => p.id === 'uniform');
  if (!preset) throw new Error('uniform preset missing');
  const sx = 0.06 / preset.footprintW;
  const sy = 0.06 / preset.footprintD;
  return preset.build(totalPower).map((r) => ({ ...r, x: r.x * sx, w: r.w * sx, y: r.y * sy, d: r.d * sy }));
}

describe('generateSamplePlate', () => {
  it('is watertight: all five channels classify as internal voids at 1 mm', () => {
    const out = voxelize(generateSamplePlate(), 1e-3);
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.warnings.filter((w) => w.code === 'MESH_PARITY')).toHaveLength(0);
    expect(out.grid.nx).toBe(60);
    expect(out.grid.ny).toBe(60);
    expect(out.grid.nz).toBe(8);
    const cls = classifyVoids(out.grid);
    let internal = 0;
    for (let i = 0; i < cls.length; i++) if (cls[i] === VOID_INTERNAL) internal++;
    // 5 channels × 56 (x) × 5 (y) × 4 (z) voxel centers strictly inside
    expect(internal).toBe(5600);
    expect(out.solidCount).toBe(60 * 60 * 8 - 5600);
  });
});

describe('runPlateSim — sample plate end to end', () => {
  it('solves the 400 W uniform load against 250 K coolant', () => {
    const t0 = Date.now();
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 1e-3,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'internalChannels',
      load: { sources: uniformLoadOnSampleBase(400) },
    };
    const pcts: Array<number | null> = [];
    const result = runPlateSim(input, (pct) => pcts.push(pct));
    const elapsed = Date.now() - t0;

    expect(result.ok).toBe(true);
    expect(elapsed).toBeLessThan(30_000);
    expect(result.wettedArea).toBeGreaterThan(0);
    expect(result.totalPower).toBeCloseTo(400, 6);
    expect(Number.isFinite(result.Tmax)).toBe(true);
    expect(result.Tmax).toBeGreaterThan(250);
    expect(result.TbaseAvg).toBeGreaterThan(250);
    expect(result.Tmax).toBeGreaterThanOrEqual(result.TbaseAvg - 1e-6);
    expect(result.Rjc).toBeGreaterThan(0.005);
    expect(result.Rjc).toBeLessThan(0.5);
    expect(result.energyBalance.relError).toBeLessThan(0.01);
    expect(result.warnings.some((w) => w.code === 'LOAD_OUTSIDE_PLATE')).toBe(false);
    expect(result.warnings.some((w) => w.code === 'ENERGY_IMBALANCE')).toBe(false);

    // void voxels carry NaN temperature
    const { nx, ny, nz } = result.grid;
    expect(result.T.length).toBe(nx * ny * nz);
    let sawVoidNaN = false;
    for (let i = 0; i < result.T.length; i++) {
      if (result.solid[i] === 0) {
        expect(Number.isNaN(result.T[i])).toBe(true);
        sawVoidNaN = true;
        break;
      }
    }
    expect(sawVoidNaN).toBe(true);

    // Tmax location lies inside the plate's bounding box
    expect(result.TmaxLocation[0]).toBeGreaterThan(0);
    expect(result.TmaxLocation[0]).toBeLessThan(0.06);
    expect(result.TmaxLocation[2]).toBeGreaterThan(0);
    expect(result.TmaxLocation[2]).toBeLessThan(0.008);

    // progress reached 100
    expect(pcts.length).toBeGreaterThan(0);
    expect(pcts[pcts.length - 1]).toBe(100);
  });

  it('returns PLATE_NOT_WETTED for a solid box in internalChannels mode', () => {
    const result = runPlateSim({
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.005]),
      voxelSize: 1e-3,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'internalChannels',
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100 }] },
    });
    expect(result.ok).toBe(false);
    expect(result.warnings.some((w) => w.code === 'PLATE_NOT_WETTED')).toBe(true);
    expect(result.wettedArea).toBe(0);
  });
});

describe('runPlateSim — LOAD_OUTSIDE_PLATE', () => {
  it('warns and drops the outside rect but still solves the rest', () => {
    const result = runPlateSim({
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.005]),
      voxelSize: 1e-3,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'allExceptBase',
      load: {
        sources: [
          { x: 0.002, y: 0.002, w: 0.005, d: 0.005, power: 50, label: 'die' },
          { x: 1.0, y: 1.0, w: 0.005, d: 0.005, power: 25, label: 'stray' },
        ],
      },
    });
    expect(result.ok).toBe(true);
    expect(result.warnings.some((w) => w.code === 'LOAD_OUTSIDE_PLATE')).toBe(true);
    // dropped power is excluded from Qin / totalPower
    expect(result.totalPower).toBeCloseTo(50, 9);
    expect(result.energyBalance.Qin).toBeCloseTo(50, 9);
    expect(result.energyBalance.relError).toBeLessThan(0.01);
    expect(result.Rjc).toBeGreaterThan(0);
  });
});

describe('loadPresets', () => {
  it('has the three required presets with fractions summing to 1', () => {
    expect(loadPresets.map((p) => p.id)).toEqual(['uniform', 'threadripper', 'a100']);
    for (const preset of loadPresets) {
      const rects = preset.build(1000);
      const total = rects.reduce((acc, r) => acc + r.power, 0);
      expect(total).toBeCloseTo(1000, 6);
      for (const r of rects) {
        expect(r.x).toBeGreaterThanOrEqual(-1e-12);
        expect(r.y).toBeGreaterThanOrEqual(-1e-12);
        expect(r.x + r.w).toBeLessThanOrEqual(preset.footprintW + 1e-12);
        expect(r.y + r.d).toBeLessThanOrEqual(preset.footprintD + 1e-12);
      }
    }
  });

  it('threadripper has 1 IO die + 8 CCDs; a100 has 1 die + 6 HBM', () => {
    const tr = loadPresets.find((p) => p.id === 'threadripper');
    const a100 = loadPresets.find((p) => p.id === 'a100');
    expect(tr?.build(100)).toHaveLength(9);
    expect(a100?.build(100)).toHaveLength(7);
    const trRects = tr ? tr.build(100) : [];
    expect(trRects[0].power).toBeCloseTo(15, 9);
    const a100Rects = a100 ? a100.build(100) : [];
    expect(a100Rects[0].power).toBeCloseTo(85, 9);
  });
});

describe('floodedPool dispatch (E4/P2 — the E4/P1 guard is gone)', () => {
  it('an unresolved pool source yields FLOODED_SOURCE_MISSING, not the old wholesale rejection', () => {
    // Same input the old FLOODED_POOL_UNAVAILABLE guard test used: floodedPool
    // with no `flooded` spec and no satTable. The solver branch now dispatches
    // and fails on the FIRST flooded guard (missing pool source) — it still
    // never falls back to another wetted mode.
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 1e-3,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      load: { sources: uniformLoadOnSampleBase(200) },
    };
    const result = runPlateSim(input, () => {});
    expect(result.ok).toBe(false);
    expect(
      result.warnings.some((w) => w.code === 'FLOODED_SOURCE_MISSING' && w.severity === 'critical'),
    ).toBe(true);
    expect(result.error).toBe(
      'floodedPool pool source unresolved — set manual refrigerant + pressure or solve the cycle first',
    );
    expect(result.warnings.some((w) => w.code === 'FLOODED_POOL_UNAVAILABLE')).toBe(false);
    // The guard now fires post-voxelization, so the grid is present in the result.
    expect(result.grid.nx).toBeGreaterThan(0);
  });
});
