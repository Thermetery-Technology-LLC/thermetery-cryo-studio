/**
 * Root-store composition tests.
 *
 * Pure graph, design-file, design-adoption, plate-input, and mesh-transition
 * policy is covered beside those modules. This suite only pins the Zustand
 * wiring across the retained public action surface; derived worker-status/run
 * selectors are covered by appStore.engineCoordinator.test.ts.
 */
import { beforeEach, describe, expect, it, vi } from 'vitest';

vi.mock('../engine/worker/client', () => ({
  getEngine: () => ({
    ready: async () => [],
    runCycle: async () => ({
      ok: true,
      loops: [],
      netCapacity: 1000,
      systemCOP: 3,
      iterations: 3,
      residual: 1e-9,
      warnings: [],
    }),
    dome: async () => {
      throw new Error('no dome in composition tests');
    },
    runPlate: async () => {
      throw new Error('no plate solve in composition tests');
    },
  }),
}));

import type {
  PlateChannelsResult,
  PlateSimResult,
  PortRegion,
  TriangleMesh,
} from '../engine/types';
import { useAppStore } from './appStore';
import { createEngineCoordinator } from './engineCoordinator';
import {
  defaultPartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';
import { useWorkshopStore } from './workshopStore';

const initialPlate = useAppStore.getState().plate;

function node(
  kind: PartKind,
  id: string,
  patch: Record<string, unknown> = {},
  position = { x: 10, y: 20 },
): PartNode {
  return {
    id,
    type: kind,
    position,
    data: { ...defaultPartData(kind), ...patch } as PartNode['data'],
  };
}

function edge(id: string, source: string, target: string): PartEdge {
  return { id, source, target, sourceHandle: 'out', targetHandle: 'in' };
}

function designJson(overrides: Record<string, unknown> = {}): string {
  return JSON.stringify({ version: 5, app: 'cryo-studio', nodes: [], edges: [], ...overrides });
}

function triangleMesh(): TriangleMesh {
  return {
    positions: new Float32Array([0, 0, -0, 0.01, 0, 0, 0, 0.02, 0]),
  };
}

function channelsResult(
  overrides: Partial<PlateChannelsResult> = {},
): PlateChannelsResult {
  return {
    channels: [],
    nBins: 0,
    totalDP: 12000,
    mixedExitEnthalpy: 0,
    mixedExitSuperheat: 0,
    duty: 850,
    outerIterations: 1,
    converged: true,
    channelId: new Int32Array(0),
    sBin: new Int16Array(0),
    ...overrides,
  };
}

function plateResult(withChannels = true): PlateSimResult {
  const result: PlateSimResult = {
    ok: true,
    grid: { nx: 1, ny: 1, nz: 1, dx: 1e-3, origin: [0, 0, 0] },
    solid: new Uint8Array(1),
    T: new Float32Array(1),
    Tmax: 300,
    TmaxLocation: [0, 0, 0],
    TbaseAvg: 290,
    Rjc: 0.01,
    totalPower: 850,
    wettedArea: 0,
    energyBalance: { Qin: 850, Qout: 850, relError: 0 },
    iterations: 1,
    residual: 1e-9,
    warnings: [],
  };
  if (withChannels) result.channels = channelsResult();
  return result;
}

function setPlateResult(result: PlateSimResult): void {
  useAppStore.setState((state) => ({ plate: { ...state.plate, result } }));
}

beforeEach(() => {
  useAppStore.setState({
    view: 'builder',
    nodes: [],
    edges: [],
    selectedNodeId: null,
    engineCoordinator: createEngineCoordinator('ready'),
    workerError: null,
    fluids: [],
    cycleResult: null,
    cycleStale: false,
    cycleInputRevision: 0,
    compileErrors: [],
    domes: {},
    ambient: { T: 298.15, relHumidity: 0.45 },
    plateInputRevision: 0,
    plate: {
      ...initialPlate,
      channels: { ...initialPlate.channels },
      meshImport: {
        ...initialPlate.meshImport,
        hiddenBodies: [...initialPlate.meshImport.hiddenBodies],
      },
      load: structuredClone(initialPlate.load),
    },
  });
  useWorkshopStore.setState({
    transforms: {},
    routes: {},
    selected: null,
    collisions: [],
  });
});

describe('graph-slice wiring', () => {
  it('delegates edits and preserves the public stale/no-op/selection contract', () => {
    const compressor = node('compressor', 'compressor-1');
    const condenser = node('condenser', 'condenser-1');
    useAppStore.getState().setGraph(
      [compressor, condenser],
      [edge('e1', compressor.id, condenser.id)],
    );
    useAppStore.getState().setSelectedNode(compressor.id);

    useAppStore.getState().onNodesChange([
      { id: compressor.id, type: 'position', position: { x: 5, y: 6 } },
    ]);
    expect(useAppStore.getState().cycleStale).toBe(false);

    const line = { length: 2, innerDiameter: 0.008, bendCount: 1 };
    useAppStore.getState().setEdgeLine('e1', line);
    expect(useAppStore.getState().cycleStale).toBe(true);

    useAppStore.setState({ cycleStale: false });
    const edgesBefore = useAppStore.getState().edges;
    useAppStore.getState().setEdgeLine('e1', { ...line });
    expect(useAppStore.getState().edges).toBe(edgesBefore);
    expect(useAppStore.getState().cycleStale).toBe(false);

    useAppStore.getState().onNodesChange([{ id: compressor.id, type: 'remove' }]);
    expect(useAppStore.getState().selectedNodeId).toBeNull();
    expect(useAppStore.getState().cycleStale).toBe(true);
  });
});

describe('persistence-slice wiring', () => {
  it('parses once, commits app/workshop state, observes ids, and serializes the joined snapshot', () => {
    const mesh = triangleMesh();
    useAppStore.getState().setPlateMesh(mesh, 'session.stl');
    useWorkshopStore.setState({
      transforms: { stale: { position: [9, 9, 9], rotationY: 0 } },
      routes: {},
      selected: { kind: 'part', id: 'stale' },
      collisions: [{ edgeId: 'stale-edge', kind: 'part', otherId: 'stale' }],
    });

    const compressor = node('compressor', 'compressor-9000');
    const condenser = node('condenser', 'condenser-2');
    const tube = edge('tube-1', compressor.id, condenser.id);
    const transform = { position: [1, 2, 3], rotationY: 0.25 };
    const route = { waypoints: [[0, 0, 0]], gaugeId: '1/4', autoRouted: false };
    const loaded = useAppStore.getState().loadDesign(
      designJson({
        nodes: [compressor, condenser],
        edges: [tube],
        ambient: { T: 280, relHumidity: 0.6 },
        workshop: {
          transforms: { [compressor.id]: transform },
          routes: { [tube.id]: route },
        },
        plate: { hCoolant: 4321, meshName: 'design.stl' },
      }),
    );

    expect(loaded).toEqual({ ok: true });
    expect(useAppStore.getState()).toMatchObject({
      nodes: [compressor, condenser],
      edges: [tube],
      ambient: { T: 280, relHumidity: 0.6 },
      cycleResult: null,
      cycleStale: false,
    });
    expect(useAppStore.getState().plate).toMatchObject({
      mesh,
      meshName: 'session.stl',
      expectedMeshName: 'design.stl',
      hCoolant: 4321,
    });
    expect(useWorkshopStore.getState()).toMatchObject({
      transforms: { [compressor.id]: transform },
      routes: { [tube.id]: route },
      selected: null,
      collisions: [{ edgeId: 'stale-edge', kind: 'part', otherId: 'stale' }],
    });

    const saved = JSON.parse(useAppStore.getState().serializeDesign()) as {
      nodes: PartNode[];
      workshop: unknown;
      plate: { hCoolant: number; meshName: string | null };
    };
    expect(saved.nodes).toEqual([compressor, condenser]);
    expect(saved.workshop).toEqual({
      transforms: { [compressor.id]: transform },
      routes: { [tube.id]: route },
    });
    expect(saved.plate).toMatchObject({ hCoolant: 4321, meshName: 'session.stl' });

    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const added = useAppStore
      .getState()
      .nodes.find((candidate) => candidate.id !== compressor.id && candidate.id !== condenser.id);
    expect(Number(/-(\d+)$/.exec(added?.id ?? '')?.[1])).toBeGreaterThanOrEqual(9001);
  });

  it('leaves both stores untouched when parsing rejects the document', () => {
    useAppStore.getState().setGraph([node('compressor', 'compressor-keep')], []);
    useAppStore.getState().setPlate({ hCoolant: 4321 });
    useWorkshopStore.setState({
      transforms: { keep: { position: [1, 0, 0], rotationY: 0 } },
      routes: {},
      selected: { kind: 'part', id: 'keep' },
    });
    const appBefore = useAppStore.getState();
    const workshopBefore = useWorkshopStore.getState();

    expect(useAppStore.getState().loadDesign(designJson({ version: 99 }))).toEqual({
      ok: false,
      error: 'Unsupported design file version 99 (this build accepts 1-5)',
    });
    expect(useAppStore.getState()).toBe(appBefore);
    expect(useWorkshopStore.getState()).toBe(workshopBefore);
  });
});

describe('cycle-slice wiring', () => {
  function seedLoop(): void {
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

  it('navigates to results after the default run', async () => {
    seedLoop();
    await useAppStore.getState().runCycle();
    expect(useAppStore.getState()).toMatchObject({
      compileErrors: [],
      cycleResult: { ok: true },
      cycleStale: false,
      view: 'results',
    });
  });

  it('keeps the workshop mounted for a stay run', async () => {
    seedLoop();
    useAppStore.setState({ view: 'workshop' });
    await useAppStore.getState().runCycle({ stay: true });
    expect(useAppStore.getState()).toMatchObject({
      cycleResult: { ok: true },
      cycleStale: false,
      view: 'workshop',
    });
  });
});

describe('plate-slice wiring', () => {
  const PORT_A: PortRegion = {
    shape: 'box',
    min: [0, 0, 0],
    max: [0.01, 0.01, 0.001],
  };
  const PORT_B: PortRegion = {
    shape: 'box',
    min: [0.02, 0, 0],
    max: [0.03, 0.01, 0.001],
  };

  it('delegates all mesh-session wrappers', () => {
    const imported = triangleMesh();
    setPlateResult(plateResult());
    useAppStore.getState().importPlateMesh(imported, 'part.stl');
    expect(useAppStore.getState().plate).toMatchObject({
      rawImport: imported,
      meshName: 'part.stl',
      meshTriangles: 1,
      result: null,
    });
    expect(useAppStore.getState().plate.bodies).toHaveLength(1);

    useAppStore.getState().setMeshImport({ center: true, hiddenBodies: [7] });
    // D-E14-19 (Q1): a FRESH import (no kept settings -- meshName was null before this call)
    // now defaults to -y, matching the desktop app's fresh-import default; setMeshImport's
    // partial patch above touches only center/hiddenBodies, so loadFace rides through as '-y'.
    expect(useAppStore.getState().plate.meshImport).toEqual({
      loadFace: '-y',
      center: true,
      hiddenBodies: [7],
    });

    const sample = triangleMesh();
    useAppStore.getState().setPlateMesh(sample, 'sample');
    expect(useAppStore.getState().plate).toMatchObject({
      mesh: sample,
      rawImport: null,
      bodies: null,
      meshName: 'sample',
      meshImport: { loadFace: '-z', center: false, hiddenBodies: [] },
    });
  });

  it('re-importing a name with saved settings keeps them instead of re-forcing -y (D-E14-19)', () => {
    useAppStore.getState().importPlateMesh(triangleMesh(), 'part.stl');
    expect(useAppStore.getState().plate.meshImport.loadFace).toBe('-y');

    useAppStore.getState().setMeshImport({ loadFace: '+z' });
    expect(useAppStore.getState().plate.meshImport.loadFace).toBe('+z');

    // Re-importing the SAME name is a kept-settings landing, not a fresh one: the saved '+z'
    // rides through untouched rather than being forced back to the fresh-import '-y' default.
    useAppStore.getState().importPlateMesh(triangleMesh(), 'part.stl');
    expect(useAppStore.getState().plate.meshImport.loadFace).toBe('+z');
  });

  it('derives every public selector wrapper from the current snapshot', () => {
    useAppStore.getState().setPlate({
      TcoolantMode: 'manual',
      TcoolantManual: 260,
      load: { sources: [{ x: 0, y: 0, w: 1, d: 1, power: 125 }] },
      wettedMode: 'internalChannels',
      channels: {
        ...initialPlate.channels,
        enabled: true,
        source: 'manual',
        refrigerantManual: 'R290',
        mdotManual: 0.004,
        inletPressureManual: 2.5e5,
        inletQualityManual: 0.3,
        inlet: PORT_A,
        outlet: PORT_B,
      },
    });
    expect(useAppStore.getState().effectiveTcoolant()).toBe(260);
    expect(useAppStore.getState().totalLoad()).toBe(125);
    expect(useAppStore.getState().effectiveChannelSpec()).toMatchObject({
      refrigerant: 'R290',
      mdotTotal: 0.004,
      inletPressure: 2.5e5,
      inletQuality: 0.3,
    });

    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...useAppStore.getState().plate.channels,
        enabled: false,
        inlet: null,
        outlet: null,
        inletPressureManual: 3e5,
      },
    });
    expect(useAppStore.getState().effectiveChannelSpec()).toBeNull();
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R290',
      pressure: 3e5,
    });
  });

  it('rejects applying without a channel result or a cold-plate target', () => {
    expect(useAppStore.getState().applyPlateToLoop()).toMatchObject({ ok: false });
    setPlateResult(plateResult());
    expect(useAppStore.getState().applyPlateToLoop()).toMatchObject({
      ok: false,
      reason: expect.stringMatching(/cold-plate/),
    });
  });

  it('applies channel duty and pressure drop to the sole cold plate', () => {
    useAppStore.getState().addPart('coldplate', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.setState({ cycleStale: false });
    setPlateResult(plateResult());

    expect(useAppStore.getState().applyPlateToLoop()).toEqual({ ok: true });
    expect(useAppStore.getState().nodes.find((candidate) => candidate.id === id)?.data).toMatchObject({
      Q: 850,
      evapDP: 12000,
      linkedToPlateLab: false,
    });
    expect(useAppStore.getState().cycleStale).toBe(true);
  });
});
