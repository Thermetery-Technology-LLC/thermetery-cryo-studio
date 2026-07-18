/**
 * E8β app-path test (web): a meshed preset load, threaded through the REAL app path
 * (applyLoadPreset → plate state → derivePlateInput → runPlateSim), decorates the result with the
 * meshed extras (onIhs / spreadRatio / tim splits / e8-ihs provenance); and a solveFor designation
 * on a meshed on-slab source round-trips (the D-E8-7 predicate reads the meshed junction, not the
 * base temperature). Native twin: solver_thread.cpp checkIhsAppPath.
 */
import { describe, expect, it } from 'vitest';
import type { PlateInputState, PlateSelectorState } from './plateInput';
import { defaultPlateChannelsUI, defaultSolveForUiState, derivePlateInput } from './plateInput';
import { applyLoadPreset } from '../ui/platelab/loadMapModel';
import { generateThreadripperPlate } from '../engine/plate/sample';
import { meshBounds } from '../engine/plate/stl';
import { runPlateSim } from '../engine/plate';

// Mirror of the LoadMapEditor preset-apply path: center the meshed preset onto the plate footprint
// and seed plate state (sources + ihsBlock) exactly as applyPreset()/setPlate do in the component.
function seedThreadripperPreset(): PlateInputState {
  const mesh = generateThreadripperPlate();
  const b = meshBounds(mesh);
  const plateW = b.max[0] - b.min[0];
  const plateD = b.max[1] - b.min[1];
  const application = applyLoadPreset('threadripper', 1400, plateW, plateD)!;
  expect(application.ihsBlock).toBeDefined(); // the meshed preset carries a slab
  return {
    mesh,
    material: { name: 'Copper', k: 390 },
    hCoolant: 10000,
    TcoolantMode: 'manual',
    TcoolantManual: 300,
    wettedMode: 'internalChannels', // a D-E8-2 supported mode
    voxelSize: 1e-3,
    load: { sources: application.sources },
    channels: defaultPlateChannelsUI(),
    floodLevel: 0.5,
    floodVaporH: 0,
    solveFor: defaultSolveForUiState(),
    ihsBlock: application.ihsBlock,
  };
}

const stateOf = (plate: PlateInputState): PlateSelectorState => ({
  nodes: [],
  cycleResult: null,
  plate,
});

describe('E8β app path: meshed preset → derivePlateInput → solve', () => {
  it('threads the slab through derivePlateInput and decorates the solve with the meshed extras', () => {
    const plate = seedThreadripperPreset();
    const input = derivePlateInput(stateOf(plate));
    expect(input).not.toBeNull();
    // The slab reached the engine input (not dropped by the derive).
    expect(input!.ihsBlock).toEqual(plate.ihsBlock);

    const result = runPlateSim(input!);
    expect(result.ok).toBe(true);
    // e8-ihs provenance stamped present-IFF-slab-active (D-E8-4).
    expect(result.provenance?.engineVersion).toBe('e8-ihs-0.2.0');
    expect(result.contactSources).toHaveLength(9);
    for (const s of result.contactSources!) {
      expect(s.onIhs).toBe(true);
      expect(s.spreadRatio).toBeGreaterThan(1);
      expect(s.tim1R).toBeGreaterThan(0);
      expect(s.tim2R).toBeGreaterThan(0);
      expect(s.contactResistance).toBe(0); // lumped R″ ignored on-slab
    }
  });

  it('solveFor on a meshed on-slab source round-trips (D-E8-7: reads the meshed junction)', () => {
    const plate = seedThreadripperPreset();
    // Designate the IO die and solve for its allowable power under a junction limit.
    const withSolveFor: PlateInputState = {
      ...plate,
      solveFor: { enabled: true, label: 'IO die', maxJunctionTemp: 360 },
    };
    const input = derivePlateInput(stateOf(withSolveFor));
    expect(input!.solveFor).toEqual({ label: 'IO die', maxJunctionTemp: 360 });

    const result = runPlateSim(input!);
    expect(result.ok).toBe(true);
    expect(result.solveForResult).toBeDefined();
    const sfr = result.solveForResult!;
    expect(sfr.label).toBe('IO die');
    // The returned solve is AT the found allowable power: the IO die's meshed junction sits at the
    // limit (the objective read the split-TIM junctionTemp, not the base temp — D-E8-7). The
    // presence assertion is UNCONDITIONAL (β review presets NOTE-4): a future change leaving the
    // field absent must fail here, never silently no-op the regression check.
    expect(sfr.achievedJunctionTemp).toBeDefined();
    const io = result.contactSources!.find((s) => s.label === 'IO die')!;
    expect(io.onIhs).toBe(true);
    // D-V4-1: the solve-for objective is the PEAK meshed junction, so achieved == junctionTempPeak.
    expect(io.junctionTempPeak).toBeCloseTo(sfr.achievedJunctionTemp!, 6);
    expect(sfr.achievedJunctionTemp!).toBeCloseTo(360, 1); // reached the limit
  });
});
