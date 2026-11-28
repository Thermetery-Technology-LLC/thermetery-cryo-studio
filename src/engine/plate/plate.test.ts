/**
 * Tests 3 & 6 — sample-plate end-to-end sim and LOAD_OUTSIDE_PLATE handling,
 * plus watertightness of generateSamplePlate() verified via voxelization.
 */
import { describe, expect, it } from 'vitest';
import type { HeatSourceRect, PlateSimInput, SatTable } from '../types';
import { generateSamplePlate, generateSamplePlateDetached, loadPresets, runPlateSim } from './index';
import { E1_ENGINE_VERSION } from './channels/couple';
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
    expect(loadPresets.map((p) => p.id)).toEqual(['uniform', 'threadripper', 'a100', 'a100-lidded']);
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

/**
 * Regression for the E1 (coupled-channels) isolated-solid reconciliation bug:
 * the success path used to skip the ISOLATED_SOLID / POWER_DROPPED reconciliation
 * that E0 and flooded perform, so an E1 sim whose geometry has a detached solid
 * island silently overstated totalPower/Qin and understated Rjc. See
 * src/engine/plate/index.ts E1 branch + validation case plate-e1-detached-solid.
 */
describe('runPlateSim — E1 isolated-solid reconciliation (detached island)', () => {
  /** 16-pt constant-property synthetic table (mirrors channels/couple.test.ts). */
  function syntheticTable(): SatTable {
    const n = 16;
    const P = new Float64Array(n);
    const pLo = 5e4;
    const pHi = 5e5;
    for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
    const c = (v: number): Float64Array => {
      const a = new Float64Array(n);
      a.fill(v);
      return a;
    };
    return {
      fluid: 'TESTFLUID',
      Pcrit: 4e6,
      Tcrit: 374,
      molarMass: 0.102,
      P,
      Tbubble: c(250),
      Tdew: c(250),
      hF: c(200_000),
      hG: c(400_000),
      rhoF: c(1200),
      rhoG: c(10),
      muF: c(2e-4),
      muG: c(1e-5),
      kF: c(0.09),
      kG: c(0.012),
      cpF: c(1400),
      cpG: c(900),
      sigma: c(0.01),
    };
  }

  const CHANNELS = {
    refrigerant: 'TESTFLUID',
    mdotTotal: 0.005,
    inletPressure: 3e5,
    inletEnthalpy: 220_000,
    inlet: { shape: 'box' as const, min: [0.0015, 0, 0] as [number, number, number], max: [0.004, 0.06, 0.008] as [number, number, number] },
    outlet: { shape: 'box' as const, min: [0.056, 0, 0] as [number, number, number], max: [0.0585, 0.06, 0.008] as [number, number, number] },
  };

  /** Plate load (200 W) shared by the detached and control inputs. */
  const PLATE_RECT: HeatSourceRect = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200 };
  /** A 50 W load that lands entirely on the detached island (x∈[66,74] mm). */
  const ISLAND_RECT: HeatSourceRect = { x: 0.066, y: 0.026, w: 0.008, d: 0.008, power: 50, label: 'detached-island' };

  function e1Base(): Omit<PlateSimInput, 'mesh' | 'load'> {
    return {
      voxelSize: 0.001,
      material: COPPER,
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'internalChannels',
      channels: CHANNELS,
    };
  }

  it('emits ISOLATED_SOLID + POWER_DROPPED and reduces totalPower/Qin by the excluded island load', () => {
    const input: PlateSimInput = {
      ...e1Base(),
      mesh: generateSamplePlateDetached(),
      load: { sources: [PLATE_RECT, ISLAND_RECT] },
    };
    const result = runPlateSim(input, undefined, syntheticTable());

    expect(result.ok).toBe(true);
    // The E1 coupled-channels path actually ran (not the E0 fallback).
    expect(result.channels).toBeDefined();
    expect(result.provenance?.engineVersion).toBe(E1_ENGINE_VERSION);

    // Reconciliation fired: island (no wetted face) excluded, its 50 W dropped.
    const iso = result.warnings.find((w) => w.code === 'ISOLATED_SOLID');
    expect(iso).toBeDefined();
    expect(iso?.severity).toBe('warning');
    expect(result.warnings.some((w) => w.code === 'POWER_DROPPED')).toBe(true);

    // totalPower/Qin are the APPLIED 200 W, not the requested 250 W — the bug.
    expect(result.totalPower).toBeCloseTo(200, 9);
    expect(result.energyBalance.Qin).toBeCloseTo(200, 9);
    // Rjc uses the applied power and stays finite/positive.
    expect(result.Rjc).toBeGreaterThan(0);
    expect(result.energyBalance.relError).toBeLessThan(0.01);
  });

  it('control: the plain sample plate (no island) fires neither ISOLATED_SOLID nor POWER_DROPPED', () => {
    const input: PlateSimInput = {
      ...e1Base(),
      mesh: generateSamplePlate(),
      load: { sources: [PLATE_RECT] },
    };
    const result = runPlateSim(input, undefined, syntheticTable());

    expect(result.ok).toBe(true);
    expect(result.channels).toBeDefined();
    expect(result.warnings.some((w) => w.code === 'ISOLATED_SOLID')).toBe(false);
    expect(result.warnings.some((w) => w.code === 'POWER_DROPPED')).toBe(false);
    expect(result.totalPower).toBeCloseTo(200, 9);
  });

  it('emits NO_CONVERGENCE from the E1 branch when the final inner solve does not converge', () => {
    // The bootstrap/outer solves run on the fixed 1e-5 ladder; only the final
    // polish solve honors input.tolerance. A machine-unreachable target (1e-20)
    // with a maxIterations budget large enough for the bootstrap to reach 1e-5
    // (~175) but smaller than the final needs to hit 1e-20 (~530) leaves the
    // outer loop converged yet solF.ok=false — runCoupledChannels returns
    // ok:true with a non-converged sol, so the E1 reconciliation must surface
    // NO_CONVERGENCE (mirroring E0/flooded). 350 sits mid-window.
    const input: PlateSimInput = {
      ...e1Base(),
      mesh: generateSamplePlateDetached(),
      load: { sources: [PLATE_RECT, ISLAND_RECT] },
      tolerance: 1e-20,
      maxIterations: 350,
    };
    const result = runPlateSim(input, undefined, syntheticTable());

    expect(result.channels).toBeDefined(); // E1 ran (did not fall through to E0)
    expect(result.warnings.some((w) => w.code === 'NO_CONVERGENCE')).toBe(true);
    expect(result.ok).toBe(false);
    // The island reconciliation still fires alongside the convergence failure.
    expect(result.warnings.some((w) => w.code === 'ISOLATED_SOLID')).toBe(true);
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
