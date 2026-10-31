import { beforeEach, describe, expect, it, vi } from 'vitest';

const engine = vi.hoisted(() => ({
  runPlate: vi.fn(),
  runCoupledPlate: vi.fn(),
}));

vi.mock('../engine/worker/client', () => ({ getEngine: () => engine }));

import type {
  PlateChannelsResult,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SystemResult,
  TriangleMesh,
} from '../engine/types';
import { runPlateSim } from '../engine/plate';
import { makeBoxMesh } from '../engine/plate/sample';
import { demos } from './demos';
import type {
  AppStore,
  AppStoreGet,
  AppStoreSet,
  PlateLabState,
} from './appStoreTypes';
import { serializeDesignFile } from './designFile';
import { createEngineCoordinator, type EngineCoordinator } from './engineCoordinator';
import { defaultPartData, type PartEdge, type PartNode } from './graphTypes';
import { defaultPlateChannelsUI } from './plateInput';
import type { PlateResultPresentationProvenance } from './plateMeshState';
import { createPlateSlice } from './plateSlice';
import { presentPlateResults } from '../ui/platelab/resultsPanelModel';

interface Deferred<T> {
  promise: Promise<T>;
  resolve(value: T): void;
  reject(reason?: unknown): void;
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

const mesh: TriangleMesh = {
  positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]),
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

const channelsResult: PlateChannelsResult = {
  channels: [],
  nBins: 0,
  totalDP: 12_000,
  mixedExitEnthalpy: 0,
  mixedExitSuperheat: 0,
  duty: 850,
  outerIterations: 1,
  converged: true,
  channelId: new Int32Array(0),
  sBin: new Int16Array(0),
};

// v0.5 (D-V5-5 δ, Lane E): a compact flooded-pool run for the apply-to-loop pool bridge. Synthetic
// constant-property SatTable + 20×20×10 mm solid box — the flooded.test.ts recipe (CoolProp WASM is
// not needed once the table is supplied). Produces a genuine channel-less result whose totalPower
// the bridge imposes on the loop, so the test exercises the REAL run path (no hand-assembled state).
function syntheticSatTable(): SatTable {
  const n = 16;
  const P = new Float64Array(n);
  const pLo = 5e4;
  const pHi = 5e5;
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
  const c = (v: number) => {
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

function floodedBoxInput(): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
    voxelSize: 1e-3,
    material: { name: 'copper', k: 390 },
    hCoolant: 0,
    Tcoolant: Number.NaN,
    wettedMode: 'floodedPool',
    floodLevel: 0.5,
    floodVaporH: 40,
    flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
    load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100 }] },
  };
}

const previousProvenance: PlateResultPresentationProvenance = {
  loadSources: [{ x: 0, y: 0, w: 0.01, d: 0.01, power: 77, label: 'previous solve' }],
  channelsCorrelation: 'kandlikar',
  channelCycleContext: { loopId: 'previous-loop', loopQevap: 77, txvSuperheat: 4 },
  bathFluid: null,
  poolFromCycle: false,
  jetRequested: false,
  jetOverride: null,
};

function solvedCycle(loopId: string, Qevap: number): SystemResult {
  return {
    ok: true,
    loops: [
      {
        loopId,
        refrigerant: 'R290',
        Pe: 3e5,
        Pc: 1.2e6,
        Te: 250,
        Tc: 310,
        massFlow: 0.012,
        Qevap,
        Qcond: Qevap + 100,
        Wcomp: 100,
        COP: Qevap / 100,
        pressureRatio: 4,
        dischargeT: 330,
        suctionSuperheat: 6,
        subcooling: 3,
        statePoints: [
          {
            id: '4',
            label: 'Evaporator inlet',
            P: 3e5,
            T: 250,
            h: 240_000,
            s: 1_000,
            rho: 12,
            quality: 0.2,
          },
        ],
        warnings: [],
      },
    ],
    netCapacity: Qevap,
    systemCOP: Qevap / 100,
    iterations: 1,
    residual: 0,
    warnings: [],
  };
}

function coldPlate(id: string): PartNode {
  return {
    id,
    type: 'coldplate',
    position: { x: 0, y: 0 },
    data: defaultPartData('coldplate'),
  };
}

interface Harness {
  get: AppStoreGet;
  set: AppStoreSet;
  updateNodeData: ReturnType<typeof vi.fn>;
  transitions: AppStore[];
}

/** Minimal root-state harness for the dependencies that PlateSlice actually reads. */
function createHarness(options: {
  plate?: Partial<PlateLabState>;
  nodes?: PartNode[];
  edges?: PartEdge[];
  cycleResult?: SystemResult | null;
  coordinator?: EngineCoordinator;
} = {}): Harness {
  let state!: AppStore;
  const transitions: AppStore[] = [];
  const get = (() => state) as AppStoreGet;
  const set = ((
    next: Partial<AppStore> | ((current: AppStore) => Partial<AppStore>),
    replace?: boolean,
  ) => {
    const patch = typeof next === 'function' ? next(state) : next;
    state = replace ? (patch as AppStore) : { ...state, ...patch };
    transitions.push(state);
  }) as AppStoreSet;
  // Mirror the root graph slice's input invalidation so bridge revision tests
  // exercise the real two-step setPlate -> updateNodeData behavior.
  const updateNodeData = vi.fn(() => {
    const current = get();
    set({
      cycleInputRevision: current.cycleInputRevision + 1,
      plateInputRevision: current.plateInputRevision + 1,
    });
  });
  const slice = createPlateSlice(set, get);

  state = {
    ...slice,
    nodes: options.nodes ?? [],
    edges: options.edges ?? [],
    cycleResult: options.cycleResult ?? null,
    cycleStale: false,
    cycleInputRevision: 0,
    engineCoordinator: options.coordinator ?? createEngineCoordinator('ready'),
    updateNodeData,
  } as unknown as AppStore;
  state = {
    ...state,
    plate: { ...state.plate, mesh, ...options.plate },
  };
  return { get, set, updateNodeData, transitions };
}

beforeEach(() => {
  engine.runPlate.mockReset();
  engine.runCoupledPlate.mockReset();
});

describe('plateSlice run lifecycle', () => {
  it('reports unsupported face loads without dispatching a solve or showing a stale result', async () => {
    const source = { x: 0, y: 0, w: 0.004, d: 0.004, power: 40, label: 'top-ic', face: '+z' };
    const harness = createHarness({
      plate: { load: { sources: [source] }, result: plateResult },
    });
    const coordinator = harness.get().engineCoordinator;

    await harness.get().runPlate();

    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(engine.runCoupledPlate).not.toHaveBeenCalled();
    expect(harness.get().engineCoordinator).toBe(coordinator);
    expect(harness.get().plate.result).toMatchObject({ ok: false });
    expect(harness.get().plate.result?.error).toContain('top-ic (+z)');
    expect(harness.get().plate.result?.error).toContain('native engine');
    expect(harness.get().plate.resultPresentationProvenance).toBeNull();
    expect(harness.get().plate.load.sources[0]).toEqual(source);
  });

  it('publishes owned progress and result, then releases the worker claim', async () => {
    const pending = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pending.promise);
    const harness = createHarness();

    const run = harness.get().runPlate();
    expect(harness.get().engineCoordinator.active).toEqual({ kind: 'plate', generation: 1 });
    expect(harness.get().plate).toMatchObject({
      running: true,
      progress: { pct: null, note: 'starting' },
    });

    const reportProgress = engine.runPlate.mock.calls[0][1] as (
      pct: number | null,
      note: string,
    ) => void;
    reportProgress(0.25, 'voxelizing');
    expect(harness.get().plate.progress).toEqual({ pct: 0.25, note: 'voxelizing' });

    harness.transitions.length = 0;
    pending.resolve(plateResult);
    await run;

    expect(harness.transitions).toHaveLength(1);
    expect(harness.get().plate.result).toBe(plateResult);
    expect(harness.get().plate.resultPresentationProvenance).toEqual({
      loadSources: harness.get().plate.load.sources,
      channelsCorrelation: null,
      channelCycleContext: null,
      bathFluid: null,
      poolFromCycle: false,
      jetRequested: false,
      jetOverride: null,
    });
    const solvedSources = harness.get().plate.resultPresentationProvenance?.loadSources;
    harness.get().setPlate({ load: { sources: [] } });
    expect(solvedSources).not.toBe(harness.get().plate.load.sources);
    expect(harness.get().plate.resultPresentationProvenance?.loadSources).toEqual(solvedSources);
    expect(harness.get().plate.running).toBe(false);
    expect(harness.get().plate.progress).toBeNull();
    expect(harness.get().engineCoordinator.active).toBeNull();
    expect(harness.get().engineCoordinator.nextGeneration).toBe(2);
  });

  it('turns an owned worker rejection into a plate error result and cleans up', async () => {
    const pending = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pending.promise);
    const harness = createHarness({
      plate: {
        channels: {
          ...defaultPlateChannelsUI(),
          enabled: true,
          source: 'manual',
          refrigerantManual: 'R290',
          inlet: { shape: 'sphere', center: [0, 0, 0], radius: 0.01 },
          outlet: { shape: 'sphere', center: [0.03, 0, 0], radius: 0.01 },
        },
      },
    });

    const run = harness.get().runPlate();
    pending.reject(new Error('plate worker failed'));
    await run;

    expect(harness.get().plate.result).toMatchObject({
      ok: false,
      error: 'plate worker failed',
      iterations: 0,
    });
    expect(harness.get().plate.resultPresentationProvenance).toEqual({
      loadSources: harness.get().plate.load.sources,
      channelsCorrelation: 'gungorWinterton',
      channelCycleContext: null,
      bathFluid: null,
      poolFromCycle: false,
      jetRequested: false,
      jetOverride: null,
    });
    expect(harness.get().plate.running).toBe(false);
    expect(harness.get().plate.progress).toBeNull();
    expect(harness.get().engineCoordinator.active).toBeNull();
  });

  it('ignores stale progress, result, and cleanup after ownership moves to a newer generation', async () => {
    const pending = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pending.promise);
    const harness = createHarness();
    const run = harness.get().runPlate();
    const reportProgress = engine.runPlate.mock.calls[0][1] as (
      pct: number | null,
      note: string,
    ) => void;
    const newerResult = { ...plateResult, Tmax: 999 };
    const newerCoordinator: EngineCoordinator = {
      availability: 'ready',
      nextGeneration: 3,
      active: { kind: 'plate', generation: 2 },
    };
    harness.set({
      engineCoordinator: newerCoordinator,
      plate: {
        ...harness.get().plate,
        running: true,
        progress: { pct: 0.75, note: 'new owner' },
        result: newerResult,
      },
    });
    harness.transitions.length = 0;

    reportProgress(0.9, 'stale progress');
    expect(harness.get().plate.progress).toEqual({ pct: 0.75, note: 'new owner' });

    pending.resolve(plateResult);
    await run;

    expect(harness.get().plate.result).toBe(newerResult);
    expect(harness.get().plate.running).toBe(true);
    expect(harness.get().plate.progress).toEqual({ pct: 0.75, note: 'new owner' });
    expect(harness.get().engineCoordinator).toBe(newerCoordinator);
    expect(harness.transitions).toHaveLength(0);
  });

  it('returns before claiming or dispatching when no mesh input is available', async () => {
    const harness = createHarness({ plate: { mesh: null } });

    await harness.get().runPlate();

    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(harness.get().engineCoordinator.active).toBeNull();
    expect(harness.get().plate.running).toBe(false);
  });

  it('drops an in-flight result after a real plate-input edit and releases atomically', async () => {
    const pending = deferred<PlateSimResult>();
    engine.runPlate.mockReturnValueOnce(pending.promise);
    const harness = createHarness({
      plate: { result: plateResult, resultPresentationProvenance: previousProvenance },
    });
    const run = harness.get().runPlate();
    const reportProgress = engine.runPlate.mock.calls[0][1] as (
      pct: number | null,
      note: string,
    ) => void;

    harness.get().setPlate({ hCoolant: 7000 });
    reportProgress(0.5, 'obsolete input');
    expect(harness.get().plate.progress).toEqual({ pct: null, note: 'starting' });

    harness.transitions.length = 0;
    pending.resolve({ ...plateResult, Tmax: 333 });
    await run;

    expect(harness.get().plate.hCoolant).toBe(7000);
    expect(harness.get().plate.result).toBe(plateResult);
    expect(harness.get().plate.resultPresentationProvenance).toBe(previousProvenance);
    expect(harness.transitions).toHaveLength(1);
    expect(harness.transitions[0].plate).toMatchObject({ running: false, result: plateResult });
    expect(harness.transitions[0].engineCoordinator.active).toBeNull();
    expect(harness.get().plate.progress).toBeNull();
  });

  it('pairs a real from-cycle channel result with its Kandlikar and owning-loop snapshot', async () => {
    const demo = demos.find((candidate) => candidate.id === 'r290-chiller-1kw');
    if (!demo) throw new Error('single-stage demo fixture missing');
    const cycleResult = solvedCycle('demo1-comp', 875);
    const channels = {
      ...defaultPlateChannelsUI(),
      enabled: true,
      source: 'fromCycle' as const,
      correlation: 'kandlikar' as const,
      inlet: {
        shape: 'box' as const,
        min: [0, 0, 0] as [number, number, number],
        max: [0.01, 0.01, 0.01] as [number, number, number],
      },
      outlet: {
        shape: 'box' as const,
        min: [0.02, 0, 0] as [number, number, number],
        max: [0.03, 0.01, 0.01] as [number, number, number],
      },
    };
    engine.runPlate.mockResolvedValueOnce({ ...plateResult, channels: channelsResult });
    const harness = createHarness({
      nodes: demo.nodes,
      edges: demo.edges,
      cycleResult,
      plate: { channels },
    });

    await harness.get().runPlate();

    expect(engine.runPlate.mock.calls[0][0].channels?.correlation).toBe('kandlikar');
    expect(harness.get().plate.resultPresentationProvenance).toEqual({
      loadSources: harness.get().plate.load.sources,
      channelsCorrelation: 'kandlikar',
      channelCycleContext: {
        loopId: 'demo1-comp',
        loopQevap: 875,
        txvSuperheat: 6,
      },
      bathFluid: null,
      poolFromCycle: false, // channels run — never a pool solve (0.4.2 review MAJOR-1)
      jetRequested: false,
      jetOverride: null,
    });

    harness.get().setPlate({
      channels: { ...channels, correlation: 'gungorWinterton' },
    });
    expect(harness.get().plate.resultPresentationProvenance?.channelsCorrelation).toBe(
      'kandlikar',
    );
    expect(harness.get().plate.resultPresentationProvenance?.channelCycleContext).toEqual({
      loopId: 'demo1-comp',
      loopQevap: 875,
      txvSuperheat: 6,
    });
  });

  // D-V4-8 / 0.4.2 review MAJOR-1: the plate-local advisory must key on the STORE-BUILT
  // poolFromCycle signal. These tests build provenance the way the REAL runPlate path does —
  // wettedMode/channels-source state + a solved cycle, through derivePlateInput — instead of
  // hand-injecting an impossible provenance (the false-green pattern the review caught: the old
  // tests paired channelCycleContext with a pool bindingConstraint, a combination the store can
  // never emit, so the dead advisory gate passed).
  it('D-V4-8/D-V5-5: flooded-from-cycle run sets poolFromCycle; a plate-local result shows no advisory', async () => {
    const cycleResult = solvedCycle('cascade-low', 500);
    const chfBoundResult: PlateSimResult = {
      ...plateResult,
      solveForResult: {
        label: 'die',
        method: 'bisection',
        solves: 17,
        converged: true,
        allowablePower: 367,
        achievedJunctionTemp: 275,
        bindingConstraint: 'chf',
      },
    };
    engine.runPlate.mockResolvedValueOnce(chfBoundResult);
    const harness = createHarness({
      cycleResult,
      plate: {
        wettedMode: 'floodedPool',
        // defaultPlateChannelsUI().source is 'fromCycle' — spelled out for the test's claim.
        channels: { ...defaultPlateChannelsUI(), source: 'fromCycle' },
      },
    });

    await harness.get().runPlate();

    // The run derived a REAL from-cycle pool spec (loop refrigerant + Pe) …
    expect(engine.runPlate.mock.calls[0][0].wettedMode).toBe('floodedPool');
    expect(engine.runPlate.mock.calls[0][0].flooded).toMatchObject({
      refrigerant: 'R290',
      pressure: 3e5,
    });
    // … and the store-built provenance carries the pool-from-cycle signal (channels context null:
    // a pool run never has one — the mutual exclusion at the heart of MAJOR-1).
    const provenance = harness.get().plate.resultPresentationProvenance!;
    expect(provenance.poolFromCycle).toBe(true);
    expect(provenance.channelCycleContext).toBeNull();

    // End to end: v0.5 REPLACED the plate-local advisory — it is now gated on the `loop` block the
    // COUPLED module emits, NOT on provenance.poolFromCycle. This mocked run returns a PLATE-LOCAL
    // result (no loop block), so the presenter shows no advisory. The coupled loop-block advisory is
    // pinned against a REAL runCoupledPlateSim run in resultsPanelModel.coupled.test.ts.
    const presented = presentPlateResults(chfBoundResult, false, provenance);
    if (presented.kind !== 'ready') throw new Error(`expected ready, got ${presented.kind}`);
    expect(presented.solveFor?.advisory).toBeNull();
  });

  it('D-V4-8: a MANUAL-pool flooded run leaves poolFromCycle false — no advisory', async () => {
    const chfBoundResult: PlateSimResult = {
      ...plateResult,
      solveForResult: {
        label: 'die',
        method: 'bisection',
        solves: 17,
        converged: true,
        allowablePower: 367,
        achievedJunctionTemp: 275,
        bindingConstraint: 'chf',
      },
    };
    engine.runPlate.mockResolvedValueOnce(chfBoundResult);
    const harness = createHarness({
      plate: {
        wettedMode: 'floodedPool',
        channels: {
          ...defaultPlateChannelsUI(),
          source: 'manual',
          refrigerantManual: 'R1150',
          inletPressureManual: 521_600,
        },
      },
    });

    await harness.get().runPlate();

    expect(engine.runPlate.mock.calls[0][0].flooded).toMatchObject({ refrigerant: 'R1150' });
    const provenance = harness.get().plate.resultPresentationProvenance!;
    expect(provenance.poolFromCycle).toBe(false);
    const presented = presentPlateResults(chfBoundResult, false, provenance);
    if (presented.kind !== 'ready') throw new Error(`expected ready, got ${presented.kind}`);
    // The binding-constraint row still shows; the plate-local advisory does not.
    expect(presented.solveFor?.rows.some((row) => row.label === 'Binding constraint')).toBe(true);
    expect(presented.solveFor?.advisory).toBeNull();
  });

  it('D-V4-8: a bath run never sets poolFromCycle (its pool state is not from the cycle)', async () => {
    // channels.source DEFAULTS to fromCycle, and a solved cycle exists — but the bath pool state
    // comes from the bath UI keys, so the advisory signal must stay false.
    engine.runPlate.mockResolvedValueOnce(plateResult);
    const harness = createHarness({
      cycleResult: solvedCycle('loop-1', 500),
      plate: { wettedMode: 'bath' },
    });
    await harness.get().runPlate();
    expect(harness.get().plate.resultPresentationProvenance?.poolFromCycle).toBe(false);
  });

  // v0.5 (D-V5-2): a From-cycle flooded-pool solve-for is bound by the attached cycle, so runPlate
  // must route to the coupled engine (runCoupledPlateSim on the worker) instead of the plate-local
  // solve. REAL run path: the graph compiles through compileGraph exactly as the cycle slice does,
  // the store forwards the compiled+ambient cycleSpec and the mirror-of-selectEffectiveFloodedSpec
  // commandedChargeKg, and the pool-from-cycle provenance stays intact. Uses a real demo graph so
  // the compile is genuine (no hand-assembled spec).
  it('v0.5: a From-cycle flooded-pool solve-for routes to the coupled engine with a compiled cycle spec', async () => {
    const demo = demos.find((candidate) => candidate.id === 'r290-chiller-1kw');
    if (!demo) throw new Error('single-stage demo fixture missing');
    // The cold loop id is the compressor id (compile pins loop.id = comp.id); stamp a commanded
    // charge on it so commandedChargeKg = grams/1000 mirrors selectEffectiveFloodedSpec's source.
    const nodes = demo.nodes.map((node) =>
      node.id === 'demo1-comp'
        ? ({ ...node, data: { ...node.data, refrigerantCharge: 500 } } as PartNode)
        : node,
    );
    const cycleResult = solvedCycle('demo1-comp', 875);
    const coupledResult: PlateSimResult = {
      ...plateResult,
      solveForResult: {
        label: 'die',
        method: 'bisection',
        solves: 18,
        converged: true,
        allowablePower: 269,
        achievedJunctionTemp: 300,
        bindingConstraint: 'loop',
        loop: { poolPressure: 3e5, poolTemp: 250, cycleResidual: 0, cycleConverged: true },
      },
    };
    engine.runCoupledPlate.mockResolvedValueOnce(coupledResult);
    const harness = createHarness({
      nodes,
      edges: demo.edges,
      cycleResult,
      plate: {
        wettedMode: 'floodedPool',
        channels: { ...defaultPlateChannelsUI(), source: 'fromCycle' },
        solveFor: { enabled: true, label: 'die', maxJunctionTemp: 358.15 },
      },
    });
    harness.set({ ambient: { T: 300, relHumidity: 0.5 } });

    await harness.get().runPlate();

    // Routed to the coupled engine; the plate-local path is NOT taken.
    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(engine.runCoupledPlate).toHaveBeenCalledOnce();
    const [inputArg, cycleSpecArg, commandedChargeArg] = engine.runCoupledPlate.mock.calls[0];
    expect(inputArg.wettedMode).toBe('floodedPool');
    expect(inputArg.flooded).toBeDefined(); // resolved from-cycle pool seed (loops[0] refrigerant + Pe)
    expect(inputArg.solveFor).toEqual({ label: 'die', maxJunctionTemp: 358.15 });
    // A genuine compileGraph spec, with ambient attached exactly as the cycle slice does.
    expect(cycleSpecArg.loops.length).toBeGreaterThan(0);
    expect(cycleSpecArg.ambient).toEqual({ T: 300, relHumidity: 0.5 });
    // commandedChargeKg = 500 g / 1000 (mirror of selectEffectiveFloodedSpec's compressor source).
    expect(commandedChargeArg).toBe(0.5);
    // The coupled result publishes through the SAME store path, provenance unchanged.
    expect(harness.get().plate.result).toBe(coupledResult);
    expect(harness.get().plate.resultPresentationProvenance?.poolFromCycle).toBe(true);
    expect(harness.get().plate.running).toBe(false);
    expect(harness.get().engineCoordinator.active).toBeNull();
  });

  // D-V6-3 / v0.6 review C-1: a From-cycle flooded-pool FORWARD run (solveFor OFF) now ALSO routes to
  // the coupled engine (the coupled-forward mode) — the v0.6 gate drops the solveFor conjunct. The web
  // twin of app_state_test.cpp::beginRunPlateCoupledRouting's flipped "routes coupled-forward"
  // assertion (mirror discipline). A regression re-adding the solveFor conjunct would silently send
  // forward From-cycle runs back to the plate-local frozen-snapshot path — re-opening the 8000 W
  // "confident 87.7 °C" and 10 W "−120 °C incoherence" bugs — and this is the only web guard.
  it('v0.6 (D-V6-3): a From-cycle flooded FORWARD run (solveFor OFF) routes coupled-forward, forwardLoop surfaces', async () => {
    const demo = demos.find((candidate) => candidate.id === 'r290-chiller-1kw');
    if (!demo) throw new Error('single-stage demo fixture missing');
    const nodes = demo.nodes.map((node) =>
      node.id === 'demo1-comp'
        ? ({ ...node, data: { ...node.data, refrigerantCharge: 500 } } as PartNode)
        : node,
    );
    const cycleResult = solvedCycle('demo1-comp', 875);
    const forwardResult: PlateSimResult = {
      ...plateResult,
      forwardLoop: { poolPressure: 3e5, poolTemp: 250, cycleResidual: 1e-9, cycleConverged: true },
    };
    engine.runCoupledPlate.mockResolvedValueOnce(forwardResult);
    const harness = createHarness({
      nodes,
      edges: demo.edges,
      cycleResult,
      plate: {
        wettedMode: 'floodedPool',
        channels: { ...defaultPlateChannelsUI(), source: 'fromCycle' },
        solveFor: { enabled: false, label: 'die', maxJunctionTemp: 358.15 },
      },
    });
    harness.set({ ambient: { T: 300, relHumidity: 0.5 } });

    await harness.get().runPlate();

    // Routed to the coupled engine WITHOUT solveFor (the coupled-forward mode); plate-local NOT taken.
    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(engine.runCoupledPlate).toHaveBeenCalledOnce();
    const [inputArg, cycleSpecArg, commandedChargeArg] = engine.runCoupledPlate.mock.calls[0];
    expect(inputArg.solveFor).toBeUndefined(); // the coupled-forward key (selectEffectiveSolveFor null)
    expect(inputArg.flooded).toBeDefined(); // resolved from-cycle pool seed
    expect(cycleSpecArg.loops.length).toBeGreaterThan(0);
    expect(cycleSpecArg.ambient).toEqual({ T: 300, relHumidity: 0.5 });
    expect(commandedChargeArg).toBe(0.5);
    // The forward result publishes through the SAME store path; forwardLoop + poolFromCycle surface.
    expect(harness.get().plate.result).toBe(forwardResult);
    expect(harness.get().plate.result?.forwardLoop).toBeDefined();
    expect(harness.get().plate.resultPresentationProvenance?.poolFromCycle).toBe(true);
  });

  it('v0.6 (D-V6-3): a coupled-forward overload REFUSAL (ok:false + LOOP_CAPACITY_EXCEEDED) publishes intact', async () => {
    const demo = demos.find((candidate) => candidate.id === 'r290-chiller-1kw');
    if (!demo) throw new Error('single-stage demo fixture missing');
    const cycleResult = solvedCycle('demo1-comp', 875);
    const refusal: PlateSimResult = {
      ...plateResult,
      ok: false,
      error: 'Loop capacity exceeded',
      warnings: [
        {
          code: 'LOOP_CAPACITY_EXCEEDED',
          severity: 'critical',
          message: 'The attached cycle has no sub-critical operating point at the imposed load.',
        },
      ],
      // A refusal attaches NO forwardLoop and NO solveForResult (voxelize refuse-before-solving style).
    };
    engine.runCoupledPlate.mockResolvedValueOnce(refusal);
    const harness = createHarness({
      nodes: demo.nodes,
      edges: demo.edges,
      cycleResult,
      plate: {
        wettedMode: 'floodedPool',
        channels: { ...defaultPlateChannelsUI(), source: 'fromCycle' },
        solveFor: { enabled: false, label: 'die', maxJunctionTemp: 358.15 },
      },
    });
    harness.set({ ambient: { T: 300, relHumidity: 0.5 } });

    await harness.get().runPlate();

    expect(engine.runCoupledPlate).toHaveBeenCalledOnce();
    const published = harness.get().plate.result;
    expect(published?.ok).toBe(false);
    expect(
      published?.warnings.some((w) => w.code === 'LOOP_CAPACITY_EXCEEDED' && w.severity === 'critical'),
    ).toBe(true);
    expect(published?.forwardLoop).toBeUndefined();
    // poolFromCycle keys on the input routing, not the result, so it is true even on the refusal.
    expect(harness.get().plate.resultPresentationProvenance?.poolFromCycle).toBe(true);
  });
});

describe('plateSlice applyPlateToLoop bridge', () => {
  it('delegates the solved duty and pressure drop to the sole cold-plate node', () => {
    const result = { ...plateResult, channels: channelsResult };
    const harness = createHarness({ nodes: [coldPlate('plate-1')], plate: { result } });

    expect(harness.get().applyPlateToLoop()).toEqual({ ok: true });
    expect(harness.updateNodeData).toHaveBeenCalledOnce();
    expect(harness.updateNodeData).toHaveBeenCalledWith('plate-1', {
      Q: 850,
      evapDP: 12_000,
      linkedToPlateLab: false,
    });
  });

  it('requires a per-channel result before touching the graph', () => {
    const harness = createHarness({ nodes: [coldPlate('plate-1')], plate: { result: plateResult } });

    const outcome = harness.get().applyPlateToLoop();

    expect(outcome.ok).toBe(false);
    expect(outcome.reason).toMatch(/per-channel plate result/);
    expect(harness.updateNodeData).not.toHaveBeenCalled();
  });

  it('rejects an ambiguous graph with multiple cold-plate receivers', () => {
    const result = { ...plateResult, channels: channelsResult };
    const harness = createHarness({
      nodes: [coldPlate('plate-1'), coldPlate('plate-2')],
      plate: { result },
    });

    const outcome = harness.get().applyPlateToLoop();

    expect(outcome.ok).toBe(false);
    expect(outcome.reason).toMatch(/Multiple cold-plate parts/);
    expect(harness.updateNodeData).not.toHaveBeenCalled();
  });

  // v0.5 (D-V5-5 δ, Lane E): a flooded-pool run has no per-channel block, but a converged pool
  // solve applies its total absorbed power to the loop as a flooded imposed load. REAL run path —
  // the result comes from an actual runPlateSim flooded solve (genuine totalPower, genuinely no
  // channels), not hand-assembled state.
  it('imposes a converged flooded-pool totalPower on the sole cold-plate as a flooded load', () => {
    const result = runPlateSim(floodedBoxInput(), () => {}, syntheticSatTable());
    expect(result.ok).toBe(true);
    expect(result.channels).toBeUndefined();
    expect(result.totalPower).toBeGreaterThan(0);

    const harness = createHarness({
      nodes: [coldPlate('plate-1')],
      plate: { wettedMode: 'floodedPool', result },
    });

    expect(harness.get().applyPlateToLoop()).toEqual({ ok: true });
    expect(harness.updateNodeData).toHaveBeenCalledOnce();
    expect(harness.updateNodeData).toHaveBeenCalledWith('plate-1', {
      Q: result.totalPower,
      evapDP: 0,
      flooded: true,
      linkedToPlateLab: false,
    });
  });

  // A flooded-pool result that did NOT converge is not applicable — the byte-frozen channels
  // reason still stands (the pool branch gates on result.ok).
  it('leaves the graph untouched when the flooded-pool run did not converge', () => {
    const harness = createHarness({
      nodes: [coldPlate('plate-1')],
      plate: { wettedMode: 'floodedPool', result: { ...plateResult, ok: false } },
    });

    const outcome = harness.get().applyPlateToLoop();

    expect(outcome.ok).toBe(false);
    expect(outcome.reason).toMatch(/per-channel plate result/);
    expect(harness.updateNodeData).not.toHaveBeenCalled();
  });
});

describe('plateSlice load-map bridge', () => {
  it('replaces sources and mirrors their total into the first linked cold plate', () => {
    const first = coldPlate('plate-1');
    const second = coldPlate('plate-2');
    const harness = createHarness({ nodes: [first, second] });
    const beforeRevision = harness.get().plateInputRevision;
    const sources = [
      { x: 0, y: 0, w: 0.01, d: 0.01, power: 150 },
      { x: 0.01, y: 0, w: 0.01, d: 0.01, power: 100 },
    ];

    harness.get().applyLoadSources(sources);

    expect(harness.get().plate.load.sources).toEqual(sources);
    expect(harness.get().plateInputRevision).toBe(beforeRevision + 2);
    expect(harness.updateNodeData).toHaveBeenCalledOnce();
    expect(harness.updateNodeData).toHaveBeenCalledWith('plate-1', { Q: 250 });
  });

  it('still invalidates plate input but leaves the graph alone without a linked receiver', () => {
    const unlinked = coldPlate('plate-1');
    unlinked.data = { ...unlinked.data, linkedToPlateLab: false };
    const harness = createHarness({ nodes: [unlinked] });

    harness.get().applyLoadSources([{ x: 0, y: 0, w: 0.01, d: 0.01, power: 999 }]);

    expect(harness.get().plate.load.sources[0].power).toBe(999);
    expect(harness.get().plateInputRevision).toBe(1);
    expect(harness.updateNodeData).not.toHaveBeenCalled();
  });

  it('routes an unchanged linked total through updateNodeData to preserve stale semantics', () => {
    const harness = createHarness({ nodes: [coldPlate('plate-1')] });

    harness.get().applyLoadSources([
      { x: 0, y: 0, w: 0.02, d: 0.02, power: 400, label: 'die' },
    ]);

    expect(harness.updateNodeData).toHaveBeenCalledWith('plate-1', { Q: 400 });
  });
});

describe('plateSlice loadPlateDesignPreset (E7δ)', () => {
  it('seeds mesh + bath config for the LN2 pot and rederives a runnable bath input', () => {
    const harness = createHarness();
    const before = harness.get().plateInputRevision;

    harness.get().loadPlateDesignPreset('ln2-pot');

    const plate = harness.get().plate;
    expect(plate.mesh).not.toBeNull();
    expect(plate.meshName).toBe('LN2 pot (procedural)');
    expect(plate.wettedMode).toBe('bath');
    expect(plate.material).toEqual({ name: 'Copper', k: 390 });
    expect(plate.load.sources[0].label).toBe('die');
    expect(plate.channels.bathFamily).toBe('nucleatePool');
    expect(plate.channels.bathFluid).toBe('Nitrogen');
    expect(plate.channels.bathPouredBasis).toBe('mass');
    expect(plate.channels.bathSeal).toEqual({
      shape: 'box',
      min: [0.006, 0.006, 0.0225],
      max: [0.034, 0.034, 0.05],
    });
    expect(harness.get().plateInputRevision).toBe(before + 1);
    // The store re-derives a runnable BathSpec (nucleatePool carries pressure + the seal).
    const bath = harness.get().effectiveBathSpec();
    expect(bath).toMatchObject({ family: 'nucleatePool', fluid: 'Nitrogen', pressure: 101325 });
    expect(bath?.poured).toEqual({ massKg: 0.006 });
  });

  it('seeds the dry-ice pot with a naturalConvection volume-poured bath', () => {
    const harness = createHarness();
    harness.get().loadPlateDesignPreset('dry-ice-pot');
    const plate = harness.get().plate;
    expect(plate.channels.bathFamily).toBe('naturalConvection');
    expect(plate.channels.bathFluid).toBe('IPA');
    expect(plate.channels.bathPouredBasis).toBe('volume');
    const bath = harness.get().effectiveBathSpec();
    expect(bath).toMatchObject({ family: 'naturalConvection', fluid: 'IPA', bathTemp: 194.7 });
    expect(bath?.poured).toEqual({ volumeM3: 1.5e-5 });
  });

  it('seeds the waterblock with a single-phase channel config and re-derives a Water spec (E7β)', () => {
    const harness = createHarness();
    harness.get().loadPlateDesignPreset('waterblock');
    const plate = harness.get().plate;
    expect(plate.meshName).toBe('Waterblock (procedural)');
    expect(plate.wettedMode).toBe('internalChannels');
    expect(plate.channels.enabled).toBe(true);
    expect(plate.channels.phase).toBe('singlePhase');
    expect(plate.channels.inletTemperature).toBe(300);
    expect(plate.channels.mdotManual).toBe(0.02);
    expect(plate.channels.inlet).not.toBeNull();
    expect(plate.channels.outlet).not.toBeNull();
    const spec = harness.get().effectiveChannelSpec();
    expect(spec).toMatchObject({ refrigerant: 'Water', phase: 'singlePhase', inletTemperature: 300 });
  });

  it('ignores an unknown preset id', () => {
    const harness = createHarness();
    const before = harness.get().plateInputRevision;
    harness.get().loadPlateDesignPreset('nope');
    expect(harness.get().plateInputRevision).toBe(before);
    expect(harness.get().plate.wettedMode).toBe('internalChannels');
  });

  it('loads with a clear result at a supported voxel size (F10 invariant holds)', () => {
    const harness = createHarness({ plate: { voxelSize: 0.001 } });
    harness.get().loadPlateDesignPreset('waterblock');
    expect(harness.get().plate.result).toBeNull();
    harness.get().loadPlateDesignPreset('ln2-pot');
    expect(harness.get().plate.result).toBeNull();
  });

  it('E8/α: preset apply is authoritative for the slab — a stale ihsBlock never leaks into a preset (review persistence MAJOR-1)', () => {
    // Sequence: a loaded slab-bearing design seeds state.plate.ihsBlock (planDesignAdoption);
    // applying ANY preset must clear it — otherwise the "bare" preset silently solves a phantom
    // copper lid (the slab now supports every wetted mode after D-E8γ-3, so the hazard is the
    // phantom lid, no longer a spurious refusal).
    const harness = createHarness({
      plate: { ihsBlock: { x: 0.01, y: 0.01, w: 0.04, d: 0.04, thicknessMm: 3 }, voxelSize: 0.001 },
    });
    expect(harness.get().plate.ihsBlock).toBeDefined();
    harness.get().loadPlateDesignPreset('waterblock');
    // No phantom: the slab is gone from state, so the derived input carries none (no refusal,
    // no augmented grid) and a save serializes clean (undefined ⇒ the key is dropped).
    expect(harness.get().plate.ihsBlock).toBeUndefined();
    expect(serializeDesignFile({
      nodes: [],
      edges: [],
      ambient: { T: 298.15, relHumidity: 0.45 },
      workshop: { transforms: {}, routes: {} },
      plate: harness.get().plate,
    })).not.toContain('ihsBlock');
    // The same clear discipline holds for a bath preset — the preset must still not inherit the lid.
    harness.get().setPlate({ ihsBlock: { x: 0, y: 0, w: 0.01, d: 0.01, thicknessMm: 2 } });
    harness.get().loadPlateDesignPreset('ln2-pot');
    expect(harness.get().plate.ihsBlock).toBeUndefined();
  });

  it('clears a stale E9 transient block when a preset is applied (D-E9-7, the ihsBlock rule)', () => {
    // Same class as the phantom lid above. `transientRaw` is opaque to the web, but it is
    // LABEL-KEYED at the native reader and every shipped preset labels its single source "die" —
    // so a block that rides through re-binds to the preset's own die and drives it with the
    // previous design's power schedule, emitting no TRANSIENT_PROFILE_UNMATCHED to say so.
    const harness = createHarness({ plate: { voxelSize: 0.001 } });
    harness.get().setPlate({
      transientRaw: { durationS: 300, step: { dtMaxS: 0.5 } },
    } as Partial<ReturnType<typeof harness.get>['plate']>);
    expect(harness.get().plate.transientRaw).toBeDefined();
    harness.get().loadPlateDesignPreset('waterblock');
    expect(harness.get().plate.transientRaw).toBeUndefined();
    // And it must not come back out of a save.
    expect(serializeDesignFile({
      nodes: [],
      edges: [],
      ambient: { T: 298.15, relHumidity: 0.45 },
      workshop: { transforms: {}, routes: {} },
      plate: harness.get().plate,
    })).not.toContain('"transient"');
  });

  it('clears stale E13 sourceBodies / interfaces / loop blocks when a preset is applied (D-E13-19, the ihsBlock rule)', () => {
    // Same class as the phantom lid and the transient block above: the three blocks are opaque to
    // the web but are GEOMETRY/TOPOLOGY of the previously loaded design's rig, and no shipped
    // preset carries them — a preset apply must clear all three, and none may come back out of a
    // save.
    const harness = createHarness({ plate: { voxelSize: 0.001 } });
    harness.get().setPlate({
      sourceBodiesRaw: [{ id: 'gpu-0', x: 0.012, y: 0.015, w: 0.016, d: 0.03, h: 0.002, power: 100 }],
      interfacesRaw: [{ a: 'gpu-0', b: 'plate', resistance: 5 }],
      loopRaw: { enabled: true, branches: 1, stationsPerBranch: 1 },
    } as Partial<ReturnType<typeof harness.get>['plate']>);
    expect(harness.get().plate.sourceBodiesRaw).toBeDefined();
    expect(harness.get().plate.interfacesRaw).toBeDefined();
    expect(harness.get().plate.loopRaw).toBeDefined();
    harness.get().loadPlateDesignPreset('waterblock');
    expect(harness.get().plate.sourceBodiesRaw).toBeUndefined();
    expect(harness.get().plate.interfacesRaw).toBeUndefined();
    expect(harness.get().plate.loopRaw).toBeUndefined();
    const json = serializeDesignFile({
      nodes: [],
      edges: [],
      ambient: { T: 298.15, relHumidity: 0.45 },
      workshop: { transforms: {}, routes: {} },
      plate: harness.get().plate,
    });
    expect(json).not.toContain('"sourceBodies"');
    expect(json).not.toContain('"interfaces"');
    expect(json).not.toContain('"loop"');
  });

  it('refuses loudly when a preset does not classify one enclosed cavity at the current voxel size (F10 / regress#3)', () => {
    // The pots leak the seal classification at dx ≳ 2.5 mm (a discretization knife-edge). Loading at
    // an unsupported voxel size must fail LOUDLY with a failed result rather than silently seeding a
    // wrong/empty wetted set the solve would then run on (the plan's fails-loudly requirement).
    const harness = createHarness({ plate: { voxelSize: 0.003 } });
    harness.get().loadPlateDesignPreset('ln2-pot');
    const plate = harness.get().plate;
    expect(plate.result?.ok).toBe(false);
    expect(plate.result?.error).toContain('does not classify exactly one enclosed cavity');
  });
});


it.each([null, {}, { version: 1, mode: 'adaptive' }, { version: 2, mode: 'uniform' }])(
  'E16 refuses unsupported discretization %j before dispatch and clears stale results', async (raw) => {
    const harness = createHarness({ plate: { discretizationRaw: raw, result: plateResult } });
    const coordinator = harness.get().engineCoordinator;
    await harness.get().runPlate();
    expect(engine.runPlate).not.toHaveBeenCalled();
    expect(engine.runCoupledPlate).not.toHaveBeenCalled();
    expect(harness.get().engineCoordinator).toBe(coordinator);
    expect(harness.get().plate.result).toMatchObject({ ok: false });
    expect(harness.get().plate.result?.error).toContain('native-only');
    expect(harness.get().plate.discretizationRaw).toEqual(raw);
    expect(harness.get().plate.resultPresentationProvenance).toBeNull();
  },
);
