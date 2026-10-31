import { describe, expect, it, vi } from 'vitest';
import type { PlateSimInput } from '../types';
import type { PropsAPI } from '../props/api';
import type { CoupledPlateArgs } from '../coupled';
import { runCoupledPlateSim } from '../coupled';
import { runPlateSim, runPlateSimForward } from './index';
import { makeBoxMesh } from './sample';
import { webPlateDiscretizationBlock } from './discretization';

function input(): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.004]), voxelSize: 0.002,
    material: { name: 'Copper', k: 390 }, hCoolant: 5000, Tcoolant: 250,
    wettedMode: 'allExceptBase',
    load: { sources: [{ x: 0.002, y: 0.002, w: 0.004, d: 0.004, power: 5 }] },
  };
}

describe('E16 web discretization capability', () => {
  it('explicit version-1 uniform retains the entire absent-mode result', () => {
    const legacy = runPlateSim(input());
    expect(legacy.ok).toBe(true);
    const explicit = runPlateSim({ ...input(), discretization: { version: 1, mode: 'uniform' } });
    expect(explicit).toEqual(legacy);
    expect(legacy).not.toHaveProperty('discretization');
  });

  it.each([null, [], {}, 'adaptive', { version: 1, mode: 'adaptive' },
    { version: 2, mode: 'uniform' }, { version: 1, mode: 'future' },
    { version: 1, mode: 'uniform', adaptive: null },
    { version: 1, mode: 'uniform', adaptive: { minCellSize: -1 } },
  ])('refuses %j before progress, geometry or coupled cycle work', (raw) => {
    const progress = vi.fn();
    // Deliberately incomplete input: touching uniform fields would throw a different error.
    const blocked = { discretization: raw } as PlateSimInput;
    expect(() => runPlateSim(blocked, progress)).toThrow('native-only');
    expect(() => runPlateSimForward(blocked, progress)).toThrow('native-only');
    expect(() => runCoupledPlateSim({ input: blocked } as CoupledPlateArgs,
      {} as PropsAPI, progress)).toThrow('native-only');
    expect(progress).not.toHaveBeenCalled();
  });

  it('accepts uniform with a valid retained inactive policy and unknown extension fields', () => {
    expect(webPlateDiscretizationBlock({ version: 1, mode: 'uniform', future: 3,
      adaptive: { minCellSize: 0.001, maxCellSize: 0.004, maxCells: 600000,
        maxRefinementPasses: 4, temperatureTolerance: 0.2, future: [1] },
    })).toBeNull();
  });
});
