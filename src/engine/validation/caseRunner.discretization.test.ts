import { beforeEach, expect, it, vi } from 'vitest';
import type { PlateSimInput } from '../types';
import type { PropsAPI } from '../props/api';
import { solveCase, type GoldenCase } from './caseRunner';

const solves = vi.hoisted(() => ({
  plate: vi.fn((_input: PlateSimInput) => ({ warnings: [] })),
  coupled: vi.fn((_args: { input: PlateSimInput }) => ({ warnings: [] })),
}));
vi.mock('../plate', () => ({ runPlateSim: solves.plate }));
vi.mock('../coupled', () => ({ runCoupledPlateSim: solves.coupled }));
beforeEach(() => { solves.plate.mockClear(); solves.coupled.mockClear(); });

it.each(['plate', 'coupled'])('E16 %s cases retain uniform requests and omit absent requests', (kind) => {
  for (const raw of [undefined, { version: 1, mode: 'uniform', extension: [1] }]) {
    const plate = { generator: 'samplePlate', discretization: raw };
    const gcase = { kind, input: kind === 'plate' ? plate : { plate, cycleSpec: {} } } as GoldenCase;
    solveCase(gcase, {} as PropsAPI);
    const lowered = kind === 'plate' ? solves.plate.mock.lastCall![0] : solves.coupled.mock.lastCall![0].input;
    if (raw === undefined) expect(lowered).not.toHaveProperty('discretization');
    else expect(lowered.discretization).toBe(raw);
  }
});

it.each(['plate', 'coupled'])('E16 %s cases refuse before property calls or uniform work', (kind) => {
  const touched = vi.fn();
  const props = new Proxy({}, { get: () => { touched(); throw new Error('property work'); } }) as PropsAPI;
  for (const raw of [null, {}, { version: 1, mode: 'adaptive' }, { version: 2, mode: 'uniform' }]) {
    const plate = { discretization: raw, satTableBuild: { fluid: 'R134a', pLo: 1e5, pHi: 2e5 } };
    const gcase = { kind, input: kind === 'plate' ? plate : { plate, cycleSpec: {} } } as GoldenCase;
    expect(() => solveCase(gcase, props)).toThrow('native-only');
  }
  expect(touched).not.toHaveBeenCalled();
  expect(solves.plate).not.toHaveBeenCalled();
  expect(solves.coupled).not.toHaveBeenCalled();
});
