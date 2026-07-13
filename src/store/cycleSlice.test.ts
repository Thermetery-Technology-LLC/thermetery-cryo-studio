import { createStore } from 'zustand/vanilla';
import { beforeEach, describe, expect, it, vi } from 'vitest';

const mocks = vi.hoisted(() => ({
  compileGraph: vi.fn(),
  ready: vi.fn(),
  runCycle: vi.fn(),
  runPlate: vi.fn(),
  dome: vi.fn(),
}));

vi.mock('../domain/graph/compile', () => ({ compileGraph: mocks.compileGraph }));
vi.mock('../engine/worker/client', () => ({
  getEngine: () => ({
    ready: mocks.ready,
    runCycle: mocks.runCycle,
    runPlate: mocks.runPlate,
    dome: mocks.dome,
  }),
}));

import type { SaturationDome } from '../engine/props/api';
import type { SystemResult, SystemSpec } from '../engine/types';
import type {
  AppStore,
  AppStoreGet,
  AppStoreSet,
  CycleSlice,
} from './appStoreTypes';
import { createCycleSlice } from './cycleSlice';

interface Deferred<T> {
  promise: Promise<T>;
  resolve(value: T): void;
  reject(reason?: unknown): void;
}

function deferred<T>(): Deferred<T> {
  let resolve!: (value: T) => void;
  let reject!: (reason?: unknown) => void;
  const promise = new Promise<T>((onResolve, onReject) => {
    resolve = onResolve;
    reject = onReject;
  });
  return { promise, resolve, reject };
}

function makeSpec(): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'loop-1',
        refrigerant: 'R290',
        compressor: {
          displacement: 12e-6,
          speed: 2900 / 60,
          etaVolumetric: 0.88,
          etaIsentropic: 0.65,
          heatLossFraction: 0.1,
        },
        condenser: {
          UA: 120,
          mediumInletT: 298.15,
          mediumFlowCapacity: 500,
          subcooling: 3,
        },
        evaporator: { mode: 'imposedLoad', Q: 400 },
        expansion: { kind: 'txv', superheat: 7 },
      },
    ],
  };
}

const cycleResult: SystemResult = {
  ok: true,
  loops: [],
  netCapacity: 1000,
  systemCOP: 3,
  iterations: 3,
  residual: 1e-9,
  warnings: [],
};

const previousResult: SystemResult = {
  ok: false,
  loops: [],
  netCapacity: 0,
  systemCOP: 0,
  iterations: 1,
  residual: 1,
  warnings: [],
  error: 'previous result',
};

const dome: SaturationDome = {
  fluid: 'R290',
  Tcrit: 369.89,
  Pcrit: 4.25e6,
  P: [1e5],
  Tbubble: [231],
  Tdew: [231],
  hLiq: [100e3],
  hVap: [500e3],
};

type CycleHarness = CycleSlice &
  Pick<AppStore, 'nodes' | 'edges' | 'view' | 'plateInputRevision'>;

function createHarness(overrides: Partial<CycleHarness> = {}) {
  return createStore<CycleHarness>()((set, get) => ({
    ...createCycleSlice(set as AppStoreSet, get as AppStoreGet),
    nodes: [],
    edges: [],
    view: 'builder',
    plateInputRevision: 0,
    ...overrides,
  }));
}

beforeEach(() => {
  mocks.compileGraph.mockReset().mockReturnValue({ spec: makeSpec(), errors: [] });
  mocks.ready.mockReset().mockResolvedValue([]);
  mocks.runCycle.mockReset().mockResolvedValue(cycleResult);
  mocks.runPlate.mockReset();
  mocks.dome.mockReset().mockResolvedValue(dome);
});

describe('cycleSlice lifecycle', () => {
  it('records an initialization failure and permits a later successful retry', async () => {
    const store = createHarness();
    mocks.ready.mockRejectedValueOnce(new Error('CoolProp boot failed'));

    await store.getState().initEngine();

    expect(store.getState().engineCoordinator.availability).toBe('error');
    expect(store.getState().workerError).toBe('CoolProp boot failed');
    expect(store.getState().fluids).toEqual([]);

    const fluids = [{ name: 'R290', label: 'R-290', category: 'natural' as const }];
    mocks.ready.mockResolvedValueOnce(fluids);
    await store.getState().initEngine();

    expect(store.getState().engineCoordinator.availability).toBe('ready');
    expect(store.getState().workerError).toBeNull();
    expect(store.getState().fluids).toEqual(fluids);
  });

  it('turns a worker rejection into a failed result and releases cycle ownership', async () => {
    const store = createHarness();
    await store.getState().initEngine();
    store.setState({ cycleStale: true });
    mocks.runCycle.mockRejectedValueOnce(new Error('solver exploded'));

    await store.getState().runCycle();

    expect(mocks.runCycle).toHaveBeenCalledTimes(1);
    expect(mocks.runCycle.mock.calls[0][0].ambient).toEqual({
      T: 298.15,
      relHumidity: 0.45,
    });
    expect(store.getState().cycleResult).toEqual({
      ok: false,
      loops: [],
      netCapacity: 0,
      systemCOP: 0,
      iterations: 0,
      residual: 0,
      warnings: [],
      error: 'solver exploded',
    });
    expect(store.getState().cycleStale).toBe(false);
    expect(store.getState().engineCoordinator.active).toBeNull();
    expect(store.getState().engineCoordinator.availability).toBe('ready');
    expect(store.getState().view).toBe('builder');
    expect(mocks.dome).not.toHaveBeenCalled();
  });

  it('keeps a successful cycle result when saturation-dome decoration fails', async () => {
    const store = createHarness();
    await store.getState().initEngine();
    mocks.dome.mockRejectedValueOnce(new Error('dome unavailable'));

    await store.getState().runCycle();

    expect(mocks.dome).toHaveBeenCalledWith('R290');
    expect(store.getState().cycleResult).toBe(cycleResult);
    expect(store.getState().domes).toEqual({});
    expect(store.getState().cycleStale).toBe(false);
    expect(store.getState().view).toBe('results');
    expect(store.getState().engineCoordinator.active).toBeNull();
  });

  it('does not let a stale completion overwrite state or release a newer owner', async () => {
    const store = createHarness({
      cycleResult: previousResult,
      cycleStale: true,
      domes: { R290: dome },
    });
    await store.getState().initEngine();
    const pending = deferred<SystemResult>();
    mocks.runCycle.mockReturnValueOnce(pending.promise);

    const oldRun = store.getState().runCycle();
    expect(store.getState().engineCoordinator.active).toEqual({
      kind: 'cycle',
      generation: 1,
    });

    const newerOwner = {
      availability: 'ready' as const,
      nextGeneration: 3,
      active: { kind: 'plate' as const, generation: 2 },
    };
    store.setState({ engineCoordinator: newerOwner });
    const stateBeforeCompletion = store.getState();
    let notifications = 0;
    const unsubscribe = store.subscribe(() => notifications++);
    pending.resolve(cycleResult);
    await oldRun;
    unsubscribe();

    expect(store.getState()).toBe(stateBeforeCompletion);
    expect(notifications).toBe(0);
    expect(store.getState().cycleResult).toBe(previousResult);
    expect(store.getState().cycleStale).toBe(true);
    expect(store.getState().view).toBe('builder');
    expect(store.getState().engineCoordinator).toBe(newerOwner);
    expect(mocks.dome).not.toHaveBeenCalled();
  });

  it('returns compile errors without claiming or dispatching the worker', async () => {
    const store = createHarness();
    await store.getState().initEngine();
    mocks.compileGraph.mockReturnValueOnce({ spec: null, errors: ['loop is open'] });

    await store.getState().runCycle();

    expect(store.getState().compileErrors).toEqual(['loop is open']);
    expect(store.getState().engineCoordinator.active).toBeNull();
    expect(mocks.runCycle).not.toHaveBeenCalled();
  });

  it('does not dispatch when another engine job owns admission', async () => {
    const store = createHarness();
    await store.getState().initEngine();
    store.setState({
      engineCoordinator: {
        availability: 'ready',
        nextGeneration: 2,
        active: { kind: 'plate', generation: 1 },
      },
    });

    await store.getState().runCycle();

    expect(mocks.runCycle).not.toHaveBeenCalled();
    expect(store.getState().engineCoordinator.active).toEqual({ kind: 'plate', generation: 1 });
  });

  it('releases ownership without publishing when graph inputs change in flight', async () => {
    const store = createHarness({ cycleResult: previousResult });
    await store.getState().initEngine();
    const pending = deferred<SystemResult>();
    mocks.runCycle.mockReturnValueOnce(pending.promise);
    mocks.dome.mockRejectedValue(new Error('skip decoration'));

    const run = store.getState().runCycle();
    store.getState().setAmbient({ T: 300 });
    pending.resolve(cycleResult);
    await run;

    expect(store.getState().cycleResult).toBe(previousResult);
    expect(store.getState().cycleStale).toBe(true);
    expect(store.getState().engineCoordinator.active).toBeNull();
    expect(store.getState().view).toBe('builder');
    expect(store.getState().plateInputRevision).toBe(0);
  });

  it('publishes a current result and releases ownership in one store update', async () => {
    const store = createHarness();
    await store.getState().initEngine();
    const pending = deferred<SystemResult>();
    mocks.runCycle.mockReturnValueOnce(pending.promise);
    mocks.dome.mockRejectedValue(new Error('skip decoration'));
    const run = store.getState().runCycle();
    const snapshots: CycleHarness[] = [];
    const unsubscribe = store.subscribe((state) => snapshots.push(state));

    pending.resolve(cycleResult);
    await run;
    unsubscribe();

    expect(snapshots).toHaveLength(1);
    expect(snapshots[0].cycleResult).toBe(cycleResult);
    expect(snapshots[0].engineCoordinator.active).toBeNull();
    expect(snapshots[0].view).toBe('results');
  });
});
