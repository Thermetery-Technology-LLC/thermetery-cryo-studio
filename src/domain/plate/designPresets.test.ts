import { describe, expect, it } from 'vitest';
import { classifyVoidsSealed, labelComponents } from '../../engine/plate/channels/label';
import { runPlateSim } from '../../engine/plate/index';
import { VOID_INTERNAL, VOID_OUTSIDE, voxelize } from '../../engine/plate/voxelize';
import type { BathSpec, PlateSimInput } from '../../engine/types';
import { bathPotSeal, plateDesignPresets } from './designPresets';

function preset(id: string) {
  const p = plateDesignPresets.find((x) => x.id === id);
  if (!p) throw new Error(`no preset ${id}`);
  return p;
}

/** Voxelize + seal-classify a preset, then count cavities / interior / exterior void cells. */
function voidClassification(id: string, voxelSize: number) {
  const p = preset(id);
  const vox = voxelize(p.buildMesh(), voxelSize);
  if (!vox.ok) throw new Error(`voxelize failed for ${id}`);
  const cls = classifyVoidsSealed(vox.grid, p.bath.seal, p.bath.seal);
  const { count } = labelComponents(vox.grid, cls);
  let internal = 0;
  let outside = 0;
  for (const c of cls) {
    if (c === VOID_INTERNAL) internal += 1;
    else if (c === VOID_OUTSIDE) outside += 1;
  }
  return { count, internal, outside };
}

describe('E7δ plate design presets — void-classification invariant (D-E7-18 / F10)', () => {
  it.each(['ln2-pot', 'dry-ice-pot'])(
    '%s: exactly one enclosed interior cavity and no exterior void (both voxel sizes)',
    (id) => {
      for (const voxelSize of [0.001, 0.002]) {
        const { count, internal, outside } = voidClassification(id, voxelSize);
        // F10: a wrong seal would leave 0 cavities (cavity floods to VOID_OUTSIDE) or >1 —
        // either fails loudly here, before any solve.
        expect(count, `${id} @ ${voxelSize} m: exactly one enclosed cavity`).toBe(1);
        expect(internal, `${id} @ ${voxelSize} m: interior cells present`).toBeGreaterThan(0);
        expect(outside, `${id} @ ${voxelSize} m: sealed pot has no reachable exterior void`).toBe(0);
      }
    },
  );

  it('the LN2 pot preset reproduces the α-golden rim seal exactly', () => {
    const golden = {
      shape: 'box' as const,
      min: [0.006, 0.006, 0.0225] as [number, number, number],
      max: [0.034, 0.034, 0.05] as [number, number, number],
    };
    expect(bathPotSeal(0.04, 0.04, 0.024, 0.006)).toEqual(golden);
    expect(preset('ln2-pot').bath.seal).toEqual(golden);
  });

  it('both pots are the bath family with a top-seal and a die on the exterior base', () => {
    for (const id of ['ln2-pot', 'dry-ice-pot']) {
      const p = preset(id);
      expect(p.wettedMode).toBe('bath');
      expect(p.bath.seal.shape).toBe('box');
      expect(p.load.sources).toHaveLength(1);
      expect(p.load.sources[0].power).toBeGreaterThan(0);
    }
  });
});

describe('E7δ dry-ice pot preset — end-to-end natural-convection solve (no CoolProp)', () => {
  it('solves interior-only and convects to a sane die temperature above the bath', () => {
    const p = preset('dry-ice-pot');
    const input: PlateSimInput = {
      mesh: p.buildMesh(),
      voxelSize: 0.002,
      material: p.material,
      hCoolant: 0,
      Tcoolant: p.bath.bathTemp,
      wettedMode: 'bath',
      load: p.load,
    };
    const bath: BathSpec = {
      family: 'naturalConvection',
      fluid: p.bath.fluid,
      bathTemp: p.bath.bathTemp,
      poured: { volumeM3: p.bath.pouredValue },
      seal: p.bath.seal,
    };
    input.bath = bath;

    const result = runPlateSim(input);
    expect(result.ok, result.error ?? 'solve failed').toBe(true);
    expect(result.bath).toBeDefined();
    const b = result.bath!;
    expect(b.family).toBe('naturalConvection');
    expect(b.Tbath).toBe(194.7);
    expect(b.boiloffLh).toBeUndefined(); // dry-ice does not boil off
    expect(Number.isFinite(b.poolDuty)).toBe(true);
    expect(b.submergedArea).toBeGreaterThan(0);
    // D-E7-18: interior-only wetting — the submerged area is the cavity's, far below the pot's
    // full exterior surface; a regressed allExceptBase would inflate it and depress the die-T.
    expect(b.submergedArea).toBeLessThan(0.01);
    // Heat flows die → bath, so the die runs above the bath, and the pool duty closes on the load.
    expect(result.Tmax).toBeGreaterThan(194.7);
    expect(Math.abs(b.poolDuty - 30)).toBeLessThan(3);
  });
});
