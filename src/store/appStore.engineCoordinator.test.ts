import { beforeEach, describe, expect, it, vi } from 'vitest';

const engine = vi.hoisted(() => ({
  ready: vi.fn(),
  runCycle: vi.fn(),
  runPlate: vi.fn(),
  dome: vi.fn(),
}));

vi.mock('../engine/worker/client', () => ({ getEngine: () => engine }));

import type { PlateSimResult, SystemResult } from '../engine/types';
import { createEngineCoordinator } from './engineCoordinator';
import { derivePlateInput } from './plateInput';
import {
  selectCycleRunning,
  selectWorkerStatus,
  useAppStore,
} from './appStore';
import { defaultPartData, type PartEdge, type PartNode } from './graphTypes';

interface Deferred<T> {
  promise: Promise<T>;
  resolve: (value: T) => void;
  reject: (reason?: unknown) => void;
}

function deferred<T>(): Deferred<T> {
  let resolve!: (value: T) => void;
  let reject!: (reason?: unknown) => void;
  const promise = new Promise<T>((res, rej) => {
    resolve = res;
    reject = rej;
  });
  return { promise, resolve, reject };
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

const plateResult: PlateSimResult = {
  ok: true,
  grid: { nx: 1, ny: 1, nz: 1, dx: 0.001, origin: [0, 0, 0] },
  solid: new Uint8Array([1]),
  T: new Float32Array([280]),
  Tmax: 280,
  TmaxLocation: [0, 0, 0],
  TbaseAvg: 280,
  Rjc: 0.1,
  totalPower: 10,
  wettedArea: 0.001,
  energyBalance: { Qin: 10, Qout: 10, relError: 0 },
  iterations: 1,
  residual: 0,
  warnings: [],
};

const initialPlate = useAppStore.getState().plate;

function seedCycle(): void {
  const node = (kind: PartNode['data']['kind'], id: string): PartNode => ({
    id,
    type: kind,
    position: { x: 0, y: 0 },
    data: defaultPartData(kind),
  });
  const edge = (id: string, source: string, target: string): PartEdge => ({
    id,
    source,
    target,
    sourceHandle: 'out',
    targetHandle: 'in',
  });
  useAppStore.getState().setGraph(
    [
      node('compressor', 'compressor-1'),
      node('condenser', 'condenser-1'),
      node('txv', 'txv-1'),
      node('evaporator', 'evaporator-1'),
    ],
    [
      edge('e1', 'compressor-1', 'condenser-1'),
      edge('e2', 'condenser-1', 'txv-1'),
      edge('e3', 'txv-1', 'evaporator-1'),
      edge('e4', 'evaporator-1', 'compressor-1'),
    ],
  );
}

function seedPlate(): void {
  useAppStore.getState().setPlateMesh(
    { positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]) },
    'coordinator-test.stl',
  );
}

beforeEach(() => {
  engine.ready.mockReset().mockResolvedValue([]);
  engine.runCycle.mockReset().mockResolvedValue(cycleResult);
  engine.runPlate.mockReset().mockResolvedValue(plateResult);
  engine.dome.mockReset().mockRejectedValue(new Error('not needed'));
  useAppStore.setState({
    view: 'builder',
    nodes: [],
    edges: [],
    cycleResult: null,
    cycleStale: false,
    cycleInputRevision: 0,
    compileErrors: [],
    engineCoordinator: createEngineCoordinator('ready'),
    workerError: null,
    plateInputRevision: 0,
    plate: { ...initialPlate, mesh: null, running: false, progress: null, result: null },
  });
});

describe('appStore engine coordinator', () => {
  it('reports a plate solve as busy and refuses a cycle request until it completes', async () => {
    seedCycle();
    seedPlate();
    const pendingPlate = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pendingPlate.promise);
    const expectedInput = derivePlateInput(useAppStore.getState());
    expect(expectedInput).not.toBeNull();

    const plateRun = useAppStore.getState().runPlate();
    expect(engine.runPlate).toHaveBeenCalledTimes(1);
    const submittedInput = engine.runPlate.mock.calls[0][0];
    expect(submittedInput).toEqual(expectedInput);
    expect(submittedInput.mesh).toBe(expectedInput!.mesh);
    expect(submittedInput.load).toBe(expectedInput!.load);
    expect(selectWorkerStatus(useAppStore.getState())).toBe('busy');
    expect(useAppStore.getState().plate.running).toBe(true);

    await useAppStore.getState().runCycle();
    expect(engine.runCycle).not.toHaveBeenCalled();
    expect(selectWorkerStatus(useAppStore.getState())).toBe('busy');

    pendingPlate.resolve(plateResult);
    await plateRun;
    expect(selectWorkerStatus(useAppStore.getState())).toBe('ready');
    expect(useAppStore.getState().plate.running).toBe(false);
  });

  it('refuses a plate request during a cycle solve without disturbing cycle ownership', async () => {
    seedCycle();
    seedPlate();
    const pendingCycle = deferred<SystemResult>();
    engine.runCycle.mockReturnValueOnce(pendingCycle.promise);

    const cycleRun = useAppStore.getState().runCycle({ stay: true });
    expect(selectWorkerStatus(useAppStore.getState())).toBe('busy');
    expect(selectCycleRunning(useAppStore.getState())).toBe(true);

    await useAppStore.getState().runPlate();
    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(useAppStore.getState().plate.running).toBe(false);
    expect(selectCycleRunning(useAppStore.getState())).toBe(true);

    pendingCycle.resolve(cycleResult);
    await cycleRun;
    expect(selectWorkerStatus(useAppStore.getState())).toBe('ready');
    expect(selectCycleRunning(useAppStore.getState())).toBe(false);
  });

  it('releases a plate run without publishing after a graph edit invalidates its input', async () => {
    seedCycle();
    seedPlate();
    const pendingPlate = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pendingPlate.promise);

    const plateRun = useAppStore.getState().runPlate();
    const compressor = useAppStore.getState().nodes[0];
    useAppStore.getState().updateNodeData(compressor.id, { speed: 55 });
    const reportProgress = engine.runPlate.mock.calls[0][1] as (
      pct: number | null,
      note: string,
    ) => void;
    reportProgress(0.5, 'obsolete');
    expect(useAppStore.getState().plate.progress).toEqual({ pct: null, note: 'starting' });

    pendingPlate.resolve(plateResult);
    await plateRun;

    expect(useAppStore.getState().plate.result).toBeNull();
    expect(useAppStore.getState().plate.running).toBe(false);
    expect(selectWorkerStatus(useAppStore.getState())).toBe('ready');
  });

  it('keeps a newly loaded design authoritative when an older cycle run completes', async () => {
    seedCycle();
    const pendingCycle = deferred<SystemResult>();
    engine.runCycle.mockReturnValueOnce(pendingCycle.promise);
    const cycleRun = useAppStore.getState().runCycle();

    expect(
      useAppStore.getState().loadDesign(
        JSON.stringify({ version: 5, app: 'cryo-studio', nodes: [], edges: [] }),
      ),
    ).toEqual({ ok: true });
    pendingCycle.resolve(cycleResult);
    await cycleRun;

    expect(useAppStore.getState().nodes).toEqual([]);
    expect(useAppStore.getState().cycleResult).toBeNull();
    expect(useAppStore.getState().view).toBe('builder');
    expect(selectWorkerStatus(useAppStore.getState())).toBe('ready');
  });
});
