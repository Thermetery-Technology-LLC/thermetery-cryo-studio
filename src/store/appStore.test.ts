/**
 * Store persistence + graph-edit regression tests:
 *  - loadDesign validates/normalizes nodes and drops dangling edges (finding 3)
 *  - Infinity (de)serialization is key-scoped to mediumFlowCapacity (finding 4)
 *  - loadDesign pins mesh descriptors to the session mesh and surfaces the
 *    file's meshName as expectedMeshName (finding 6)
 *  - setGraph advances the addPart id counter (bonus A)
 *  - graph edits mark cycleResult stale; position changes do not (finding 2)
 *  - setEdgeLine no-ops on a deep-equal LineSpec / missing edge (v2 —
 *    debounce-loop breaker for the workshop's re-route effect)
 *  - runCycle navigates to Results by default but stays put with
 *    { stay: true } (v2 — workshop HUD Run, M4 gate)
 */
import { beforeEach, describe, expect, it, vi } from 'vitest';

// The engine worker cannot exist in node — mock the client for the runCycle
// tests (everything else in this file never reaches it).
vi.mock('../engine/worker/client', () => {
  return {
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
        throw new Error('no dome in tests');
      },
      runPlate: async () => {
        throw new Error('no plate in tests');
      },
    }),
  };
});

import { useAppStore } from './appStore';
import {
  defaultPartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';
import type { CompressorData, CondenserData } from './graphTypes';
import type { TriangleMesh } from '../engine/types';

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

/** A syntactically valid design-file envelope with overridable content. */
function designJson(overrides: Record<string, unknown> = {}): string {
  return JSON.stringify({ version: 1, app: 'cryobench', nodes: [], edges: [], ...overrides });
}

beforeEach(() => {
  useAppStore.setState({
    nodes: [],
    edges: [],
    selectedNodeId: null,
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
    plate: { ...initialPlate },
  });
});

describe('loadDesign validation (finding 3)', () => {
  it('rejects the whole file when a node has an unknown kind, naming the node', () => {
    const keep = [node('compressor', 'compressor-100')];
    useAppStore.getState().setGraph(keep, []);
    const res = useAppStore.getState().loadDesign(
      designJson({
        nodes: [
          {
            id: 'condensor-1',
            type: 'condensor',
            position: { x: 0, y: 0 },
            data: { kind: 'condensor', UA: 100 },
          },
        ],
      }),
    );
    expect(res.ok).toBe(false);
    expect(res.error).toMatch(/condensor/);
    // the store must be left untouched on rejection
    expect(useAppStore.getState().nodes).toEqual(keep);
  });

  it('rejects a node without a data object or kind', () => {
    const res = useAppStore.getState().loadDesign(
      designJson({ nodes: [{ id: 'txv-1', position: { x: 0, y: 0 } }] }),
    );
    expect(res.ok).toBe(false);
    expect(res.error).toMatch(/txv-1/);
  });

  it('refills missing or wrongly typed params from defaults, keeping valid ones', () => {
    const res = useAppStore.getState().loadDesign(
      designJson({
        nodes: [
          {
            id: 'compressor-300',
            type: 'compressor',
            position: { x: 1, y: 2 },
            // etaIsentropic missing, speed has the wrong type, displacement is null
            data: { kind: 'compressor', refrigerant: 'R507A', speed: 'fast', displacement: null },
          },
        ],
      }),
    );
    expect(res.ok).toBe(true);
    const def = defaultPartData('compressor') as CompressorData;
    const d = useAppStore.getState().nodes[0].data as CompressorData;
    expect(d.kind).toBe('compressor');
    expect(d.refrigerant).toBe('R507A'); // valid field kept
    expect(d.etaIsentropic).toBe(def.etaIsentropic); // missing → default
    expect(d.speed).toBe(def.speed); // wrong type → default
    expect(d.displacement).toBe(def.displacement); // null → default
  });

  it('drops edges that reference missing nodes, silently', () => {
    const res = useAppStore.getState().loadDesign(
      designJson({
        nodes: [node('compressor', 'compressor-400'), node('condenser', 'condenser-401')],
        edges: [
          edge('e1', 'compressor-400', 'condenser-401'),
          edge('e2', 'condenser-401', 'ghost-9'),
          edge('e3', 'ghost-8', 'compressor-400'),
        ],
      }),
    );
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().edges.map((e) => e.id)).toEqual(['e1']);
  });

  it('round-trips a valid design unchanged through serializeDesign → loadDesign', () => {
    const nodes = [
      node('compressor', 'compressor-100', { refrigerant: 'R290' }, { x: 0, y: 0 }),
      node('condenser', 'condenser-101', {}, { x: 200, y: 0 }),
      node('txv', 'txv-102', { superheat: 6 }, { x: 200, y: 150 }),
      node('coldplate', 'coldplate-103', { Q: 1000, linkedToPlateLab: false }, { x: 0, y: 150 }),
    ];
    const edges = [
      edge('e1', 'compressor-100', 'condenser-101'),
      edge('e2', 'condenser-101', 'txv-102'),
      edge('e3', 'txv-102', 'coldplate-103'),
      edge('e4', 'coldplate-103', 'compressor-100'),
    ];
    useAppStore.getState().setGraph(structuredClone(nodes), structuredClone(edges));
    const json = useAppStore.getState().serializeDesign();
    useAppStore.getState().clearGraph();
    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().nodes).toEqual(nodes);
    expect(useAppStore.getState().edges).toEqual(edges);
  });
});

describe('Infinity handling is key-scoped (finding 4)', () => {
  it('mediumFlowCapacity Infinity survives as a number; a label "Infinity" stays a string', () => {
    useAppStore.getState().setGraph(
      [
        node('compressor', 'compressor-200'),
        node('condenser', 'condenser-201', { mediumFlowCapacity: Number.POSITIVE_INFINITY }),
      ],
      [],
    );
    useAppStore.getState().setPlate({
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 150, label: 'Infinity' }] },
    });
    const json = useAppStore.getState().serializeDesign();
    useAppStore.getState().clearGraph();
    useAppStore.getState().setPlate({ load: { sources: [] } });

    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    const cond = useAppStore.getState().nodes.find((n) => n.id === 'condenser-201');
    expect((cond?.data as CondenserData).mediumFlowCapacity).toBe(Number.POSITIVE_INFINITY);
    const source = useAppStore.getState().plate.load.sources[0];
    expect(typeof source.label).toBe('string');
    expect(source.label).toBe('Infinity');
  });
});

describe('loadDesign mesh pinning (finding 6)', () => {
  const mesh: TriangleMesh = { positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]) };

  it('keeps session mesh descriptors and surfaces a differing file meshName', () => {
    useAppStore.getState().setPlateMesh(mesh, 'session.stl');
    const res = useAppStore.getState().loadDesign(
      designJson({ plate: { meshName: 'design.stl', hCoolant: 4321 } }),
    );
    expect(res.ok).toBe(true);
    const plate = useAppStore.getState().plate;
    expect(plate.mesh).toBe(mesh);
    expect(plate.meshName).toBe('session.stl'); // pinned to the session mesh
    expect(plate.meshTriangles).toBe(1);
    expect(plate.meshBounds).not.toBeNull();
    expect(plate.hCoolant).toBe(4321); // other plate settings still load
    expect(plate.expectedMeshName).toBe('design.stl'); // hint for the user
  });

  it('sets no hint when the file meshName matches the session mesh', () => {
    useAppStore.getState().setPlateMesh(mesh, 'session.stl');
    const res = useAppStore
      .getState()
      .loadDesign(designJson({ plate: { meshName: 'session.stl' } }));
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().plate.expectedMeshName).toBeNull();
  });

  it('clears the hint once the expected mesh is imported', () => {
    useAppStore.getState().setPlateMesh(mesh, 'session.stl');
    useAppStore.getState().loadDesign(designJson({ plate: { meshName: 'design.stl' } }));
    expect(useAppStore.getState().plate.expectedMeshName).toBe('design.stl');
    useAppStore.getState().setPlateMesh(mesh, 'design.stl');
    expect(useAppStore.getState().plate.expectedMeshName).toBeNull();
    expect(useAppStore.getState().plate.meshName).toBe('design.stl');
  });
});

describe('setGraph id-counter advance (bonus A)', () => {
  it('ids added after setGraph never collide with loaded ids', () => {
    useAppStore.getState().setGraph([node('compressor', 'compressor-9000')], []);
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const ids = useAppStore.getState().nodes.map((n) => n.id);
    expect(new Set(ids).size).toBe(ids.length);
    const added = useAppStore.getState().nodes.find((n) => n.id !== 'compressor-9000');
    expect(added).toBeDefined();
    const m = /-(\d+)$/.exec(added?.id ?? '');
    expect(Number(m?.[1])).toBeGreaterThanOrEqual(9001);
  });
});

describe('setEdgeLine — deep-equal no-op (v2 debounce-loop breaker)', () => {
  const LINE = { length: 6, innerDiameter: 0.008, bendCount: 2, totalBendAngle: Math.PI };
  const EDGE_ID = 'e1';

  beforeEach(() => {
    useAppStore.getState().setGraph(
      [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')],
      [edge(EDGE_ID, 'compressor-1', 'condenser-1')],
    );
  });

  it('a first write lands and marks the cycle stale', () => {
    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE });
    const e = useAppStore.getState().edges.find((x) => x.id === EDGE_ID)!;
    expect(e.data?.line).toEqual(LINE);
    expect(useAppStore.getState().cycleStale).toBe(true);
  });

  it('re-writing a deep-equal spec changes neither the edges identity nor cycleStale', () => {
    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE });
    useAppStore.setState({ cycleStale: false }); // as after a fresh solve
    const identityBefore = useAppStore.getState().edges;

    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE }); // value-identical
    expect(useAppStore.getState().edges).toBe(identityBefore);
    expect(useAppStore.getState().cycleStale).toBe(false); // solve stays fresh
  });

  it('an actually-different spec still writes and re-flags stale', () => {
    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE });
    useAppStore.setState({ cycleStale: false });
    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE, length: 2 });
    const e = useAppStore.getState().edges.find((x) => x.id === EDGE_ID)!;
    expect(e.data?.line?.length).toBe(2);
    expect(useAppStore.getState().cycleStale).toBe(true);
  });

  it('clearing an absent line is a no-op; clearing a present one is not', () => {
    const identityBefore = useAppStore.getState().edges;
    useAppStore.getState().setEdgeLine(EDGE_ID, undefined);
    expect(useAppStore.getState().edges).toBe(identityBefore);
    expect(useAppStore.getState().cycleStale).toBe(false);

    useAppStore.getState().setEdgeLine(EDGE_ID, { ...LINE });
    useAppStore.setState({ cycleStale: false });
    useAppStore.getState().setEdgeLine(EDGE_ID, undefined);
    const e = useAppStore.getState().edges.find((x) => x.id === EDGE_ID)!;
    expect(e.data?.line).toBeUndefined();
    expect(useAppStore.getState().cycleStale).toBe(true);
  });

  it('a write for a missing edge (e.g. flushed after tube deletion) is a no-op', () => {
    const identityBefore = useAppStore.getState().edges;
    useAppStore.getState().setEdgeLine('gone', { ...LINE });
    expect(useAppStore.getState().edges).toBe(identityBefore);
    expect(useAppStore.getState().cycleStale).toBe(false);
  });
});

describe('runCycle view navigation (v2 workshop HUD Run)', () => {
  /** A minimal valid single loop: comp → cond → txv → evap → comp. */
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

  it('navigates to Results by default (TopBar behavior unchanged)', async () => {
    seedLoop();
    useAppStore.setState({ view: 'builder' });
    await useAppStore.getState().runCycle();
    expect(useAppStore.getState().compileErrors).toEqual([]);
    expect(useAppStore.getState().cycleResult?.ok).toBe(true);
    expect(useAppStore.getState().view).toBe('results');
  });

  it('stays in the workshop with { stay: true } (HUD stays mounted)', async () => {
    seedLoop();
    useAppStore.setState({ view: 'workshop' });
    await useAppStore.getState().runCycle({ stay: true });
    expect(useAppStore.getState().cycleResult?.ok).toBe(true);
    expect(useAppStore.getState().view).toBe('workshop');
    expect(useAppStore.getState().cycleStale).toBe(false);
  });
});

describe('cycleStale (finding 2)', () => {
  it('graph edits mark the cycle stale; position/selection changes do not', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    expect(useAppStore.getState().cycleStale).toBe(true);
    const id = useAppStore.getState().nodes[0].id;

    useAppStore.setState({ cycleStale: false });
    useAppStore
      .getState()
      .onNodesChange([{ id, type: 'position', position: { x: 5, y: 5 } }]);
    expect(useAppStore.getState().cycleStale).toBe(false);

    useAppStore.getState().updateNodeData(id, { etaIsentropic: 0.7 });
    expect(useAppStore.getState().cycleStale).toBe(true);

    useAppStore.setState({ cycleStale: false });
    useAppStore.getState().onNodesChange([{ id, type: 'remove' }]);
    expect(useAppStore.getState().cycleStale).toBe(true);

    // loading a fresh graph resets staleness
    useAppStore.getState().setGraph([], []);
    expect(useAppStore.getState().cycleStale).toBe(false);
  });
});
