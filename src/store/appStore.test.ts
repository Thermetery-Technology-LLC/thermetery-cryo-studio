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
import type { PlateChannelsUI } from './appStore';
import {
  defaultPartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';
import type { CompressorData, CondenserData } from './graphTypes';
import type { PlateChannelsResult, PortRegion, TriangleMesh } from '../engine/types';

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

describe('loadDesign line segments (M11.1, fail-safe loader)', () => {
  const SEG_A = { length: 0.9, innerDiameter: 7.9e-3, bendCount: 1, totalBendAngle: Math.PI / 2 };
  const SEG_B = { length: 0.7, innerDiameter: 7.9e-3, bendCount: 1, totalBendAngle: Math.PI / 2 };
  const lineWith = (segments: unknown): unknown => ({
    length: 1.6,
    innerDiameter: 7.9e-3,
    bendCount: 2,
    totalBendAngle: Math.PI,
    segments,
  });
  const design = (lineSpec: unknown): string =>
    designJson({
      nodes: [node('compressor', 'compressor-1'), node('condenser', 'condenser-2')],
      edges: [{ ...edge('e1', 'compressor-1', 'condenser-2'), data: { line: lineSpec } }],
    });

  it('keeps valid, aggregate-consistent segments', () => {
    const res = useAppStore.getState().loadDesign(design(lineWith([SEG_A, SEG_B])));
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().edges[0].data?.line?.segments).toEqual([SEG_A, SEG_B]);
  });

  it('drops segments but KEEPS the lumped scalars on a >0.1% length mismatch', () => {
    const res = useAppStore
      .getState()
      .loadDesign(design(lineWith([SEG_A, { ...SEG_B, length: 0.71 }]))); // Σ 0.6% off
    expect(res.ok).toBe(true);
    const line = useAppStore.getState().edges[0].data?.line;
    expect(line).toBeDefined();
    expect(line!.length).toBe(1.6); // proven lumped path survives
    expect(line!.segments).toBeUndefined();
  });

  it('drops segments on bendCount mismatch and on a malformed segment', () => {
    const badCount = useAppStore
      .getState()
      .loadDesign(design(lineWith([{ ...SEG_A, bendCount: 2 }, SEG_B]))); // Σ 3 ≠ 2
    expect(badCount.ok).toBe(true);
    expect(useAppStore.getState().edges[0].data?.line?.segments).toBeUndefined();

    const malformed = useAppStore
      .getState()
      .loadDesign(design(lineWith([{ ...SEG_A, length: -1 }, SEG_B])));
    expect(malformed.ok).toBe(true);
    const line = useAppStore.getState().edges[0].data?.line;
    expect(line).toBeDefined();
    expect(line!.segments).toBeUndefined();
  });

  it('survives a serialize → load round trip (writer stamps v5 since E4/P1)', () => {
    const first = useAppStore.getState().loadDesign(design(lineWith([SEG_A, SEG_B])));
    expect(first.ok).toBe(true);
    const json = useAppStore.getState().serializeDesign();
    expect((JSON.parse(json) as { version: number }).version).toBe(5);
    useAppStore.getState().clearGraph();
    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().edges[0].data?.line?.segments).toEqual([SEG_A, SEG_B]);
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

// ---------------------------------------------------------------------------
// M9.2: plate.channels persistence + effectiveChannelSpec + applyPlateToLoop
// ---------------------------------------------------------------------------

/** A syntactically valid PortRegion for inlet/outlet fixtures. */
const PORT_A: PortRegion = { shape: 'box', min: [0, 0, 0], max: [0.01, 0.01, 0.001] };
const PORT_B: PortRegion = { shape: 'box', min: [0.02, 0, 0], max: [0.03, 0.01, 0.001] };

describe('design v3: plate.channels round-trip', () => {
  it('serializeDesign emits version 3 and a plate.channels object matching the store state', () => {
    const channels: PlateChannelsUI = {
      enabled: true,
      source: 'manual',
      refrigerantManual: 'R290',
      mdotManual: 0.0042,
      inletPressureManual: 3e5,
      inletQualityManual: 0.25,
      inlet: PORT_A,
      outlet: PORT_B,
      correlation: 'kandlikar',
    };
    useAppStore.getState().setPlate({ channels });
    const json = useAppStore.getState().serializeDesign();
    const parsed = JSON.parse(json) as { version: number; plate: { channels: unknown } };
    expect(parsed.version).toBe(5); // writer stamps v5 since E4/P1
    expect(parsed.plate.channels).toEqual(channels);
  });

  it('loadDesign round-trips channels exactly (enabled/source/ports/correlation)', () => {
    const channels: PlateChannelsUI = {
      enabled: true,
      source: 'fromCycle',
      refrigerantManual: null,
      mdotManual: 0.0031,
      inletPressureManual: 2.2e5,
      inletQualityManual: 0.15,
      inlet: PORT_A,
      outlet: PORT_B,
      correlation: 'gungorWinterton',
    };
    useAppStore.getState().setPlate({ channels });
    const json = useAppStore.getState().serializeDesign();
    useAppStore.getState().setPlate({ channels: { ...initialPlate.channels } });

    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().plate.channels).toEqual(channels);
  });
});

describe('loadDesign sanitization: malformed plate.channels', () => {
  it('malformed fields fall back to defaults; well-formed ones are dropped only if malformed', () => {
    const res = useAppStore.getState().loadDesign(
      designJson({
        plate: {
          channels: {
            enabled: true,
            source: 'manual',
            inlet: { shape: 'box', min: 'x' },
            outlet: { shape: 'box', min: 'x' },
            correlation: 'bogus',
            mdotManual: NaN,
            inletQualityManual: 7,
          },
        },
      }),
    );
    expect(res.ok).toBe(true);
    const ch = useAppStore.getState().plate.channels;
    expect(ch.inlet).toBeNull();
    expect(ch.outlet).toBeNull();
    expect(ch.correlation).toBe('gungorWinterton');
    expect(ch.mdotManual).toBe(0.005);
    expect(ch.inletQualityManual).toBe(0.2);
  });

  it('a v2 file WITHOUT plate.channels keeps the current (default) channels state', () => {
    // Pre-seed something non-default to prove loadDesign leaves it alone.
    const seeded: PlateChannelsUI = { ...initialPlate.channels, enabled: true, mdotManual: 0.009 };
    useAppStore.getState().setPlate({ channels: seeded });

    const res = useAppStore.getState().loadDesign(
      designJson({ version: 2, plate: { material: { name: 'Copper', k: 390 } } }),
    );
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().plate.channels).toEqual(seeded);
  });
});

describe('effectiveChannelSpec', () => {
  beforeEach(() => {
    useAppStore.getState().setPlate({
      channels: {
        enabled: true,
        source: 'fromCycle',
        refrigerantManual: null,
        mdotManual: 0.005,
        inletPressureManual: 2e5,
        inletQualityManual: 0.2,
        inlet: PORT_A,
        outlet: PORT_B,
        correlation: 'gungorWinterton',
      },
    });
  });

  it('disabled -> null', () => {
    useAppStore.getState().setPlate({ channels: { ...useAppStore.getState().plate.channels, enabled: false } });
    expect(useAppStore.getState().effectiveChannelSpec()).toBeNull();
  });

  it('enabled + ports set + source fromCycle + no cycleResult -> null', () => {
    expect(useAppStore.getState().cycleResult).toBeNull();
    expect(useAppStore.getState().effectiveChannelSpec()).toBeNull();
  });

  it('manual source with refrigerantManual set builds a spec from the UI fields', () => {
    useAppStore.getState().setPlate({
      channels: {
        ...useAppStore.getState().plate.channels,
        source: 'manual',
        refrigerantManual: 'R290',
        mdotManual: 0.004,
        inletPressureManual: 2.5e5,
        inletQualityManual: 0.3,
      },
    });
    const spec = useAppStore.getState().effectiveChannelSpec();
    expect(spec).not.toBeNull();
    expect(spec?.refrigerant).toBe('R290');
    expect(spec?.mdotTotal).toBe(0.004);
    expect(spec?.inletPressure).toBe(2.5e5);
    expect(spec?.inletQuality).toBe(0.3);
    expect(spec?.inletEnthalpy).toBe(0);
  });

  it('manual source without refrigerantManual falls back to the graph compressor refrigerant', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().updateNodeData(id, { refrigerant: 'R507A' });
    useAppStore.getState().setPlate({
      channels: {
        ...useAppStore.getState().plate.channels,
        source: 'manual',
        refrigerantManual: null,
        mdotManual: 0.004,
        inletPressureManual: 2.5e5,
      },
    });
    const spec = useAppStore.getState().effectiveChannelSpec();
    expect(spec).not.toBeNull();
    expect(spec?.refrigerant).toBe('R507A');
  });
});

describe('applyPlateToLoop', () => {
  /** Minimal fake PlateChannelsResult — just enough to typecheck; unused fields are empty. */
  function fakeChannelsResult(overrides: Partial<PlateChannelsResult> = {}): PlateChannelsResult {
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

  it('no plate result -> {ok:false}', () => {
    expect(useAppStore.getState().plate.result).toBeNull();
    const res = useAppStore.getState().applyPlateToLoop();
    expect(res.ok).toBe(false);
  });

  it('a fake channels result plus exactly one coldplate node applies Q/evapDP and marks the cycle stale', () => {
    useAppStore.getState().addPart('coldplate', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.setState({ cycleStale: false });

    useAppStore.getState().setPlate({
      result: {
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
        channels: fakeChannelsResult(),
      },
    });

    const res = useAppStore.getState().applyPlateToLoop();
    expect(res.ok).toBe(true);
    const node = useAppStore.getState().nodes.find((n) => n.id === id);
    const data = node?.data as { Q: number; evapDP: number; linkedToPlateLab: boolean };
    expect(data.Q).toBe(850);
    expect(data.evapDP).toBe(12000);
    expect(data.linkedToPlateLab).toBe(false);
    expect(useAppStore.getState().cycleStale).toBe(true);
  });

  it('zero cold-plate nodes -> {ok:false} with a reason mentioning cold-plate', () => {
    useAppStore.getState().setPlate({
      result: {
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
        channels: fakeChannelsResult(),
      },
    });
    const res = useAppStore.getState().applyPlateToLoop();
    expect(res.ok).toBe(false);
    expect(res.reason).toMatch(/cold-plate/);
  });
});

describe('design v5: floodLevel + meshImport round-trip (E4/P1)', () => {
  it('serializes floodLevel and meshImport and loads them back', () => {
    useAppStore.getState().clearGraph();
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      floodLevel: 0.65,
      meshImport: { loadFace: '-y', center: true, hiddenBodies: [1, 2] },
    });
    const json = useAppStore.getState().serializeDesign();
    const parsed = JSON.parse(json) as {
      version: number;
      plate: { wettedMode: string; floodLevel: number; meshImport: unknown };
    };
    expect(parsed.version).toBe(5);
    expect(parsed.plate.wettedMode).toBe('floodedPool');
    expect(parsed.plate.floodLevel).toBe(0.65);
    expect(parsed.plate.meshImport).toEqual({ loadFace: '-y', center: true, hiddenBodies: [1, 2] });

    useAppStore.getState().setPlate({
      wettedMode: 'internalChannels',
      floodLevel: 0.5,
      meshImport: { loadFace: '-z', center: false, hiddenBodies: [] },
    });
    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    const p = useAppStore.getState().plate;
    expect(p.wettedMode).toBe('floodedPool');
    expect(p.floodLevel).toBe(0.65);
    expect(p.meshImport).toEqual({ loadFace: '-y', center: true, hiddenBodies: [1, 2] });
  });

  it('sanitizes a hostile meshImport field-by-field (fall back to identity defaults)', () => {
    const json = useAppStore.getState().serializeDesign();
    const doc = JSON.parse(json) as { plate: { meshImport: unknown } };
    doc.plate.meshImport = { loadFace: 'diagonal', center: 'yes', hiddenBodies: [0, -1, 2.5, 'x', 3] };
    const res = useAppStore.getState().loadDesign(JSON.stringify(doc));
    expect(res.ok).toBe(true);
    expect(useAppStore.getState().plate.meshImport).toEqual({
      loadFace: '-z',
      center: false,
      hiddenBodies: [0, 3],
    });
  });

  it('a v4 file without the v5 fields keeps the current session values', () => {
    useAppStore.getState().setPlate({
      floodLevel: 0.7,
      meshImport: { loadFace: '+x', center: true, hiddenBodies: [4] },
    });
    const v4 = JSON.stringify({ version: 4, app: 'cryo-studio', nodes: [], edges: [], plate: {} });
    const res = useAppStore.getState().loadDesign(v4);
    expect(res.ok).toBe(true);
    // absent keys are not patched (presence-based loader) — session values survive
    expect(useAppStore.getState().plate.floodLevel).toBe(0.7);
    expect(useAppStore.getState().plate.meshImport.loadFace).toBe('+x');
  });
});
