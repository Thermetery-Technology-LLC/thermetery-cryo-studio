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
import type { LoopResult, PlateChannelsResult, PortRegion, TriangleMesh } from '../engine/types';
import { meshBounds } from '../engine/plate/stl';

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
  it.each([1, 2, 3, 4, 5, 5.9])('accepts supported design version %f', (version) => {
    expect(useAppStore.getState().loadDesign(designJson({ version })).ok).toBe(true);
  });

  it.each([0, 6, 999, -1, 4294967297])(
    'rejects unsupported design version %f without mutating state',
    (version) => {
      const keep = [node('compressor', 'compressor-version-guard')];
      useAppStore.getState().setGraph(keep, []);
      useAppStore.getState().setPlate({ hCoolant: 4321 });

      const res = useAppStore.getState().loadDesign(
        designJson({ version, nodes: [], plate: { hCoolant: 9999 } }),
      );

      expect(res.ok).toBe(false);
      expect(res.error).toBe(`Unsupported design file version ${version} (this build accepts 1-5)`);
      expect(useAppStore.getState().nodes).toEqual(keep);
      expect(useAppStore.getState().plate.hCoolant).toBe(4321);
    },
  );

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

  it('ignores malformed persisted plate scalars instead of poisoning typed store state', () => {
    const load = {
      sources: [{ x: 0.01, y: 0.02, w: 0.03, d: 0.04, power: 250, label: 'seed' }],
    };
    useAppStore.getState().setPlate({
      material: { name: 'Aluminum', k: 205 },
      hCoolant: 4321,
      TcoolantMode: 'manual',
      TcoolantManual: 260,
      wettedMode: 'allExceptBase',
      floodLevel: 0.7,
      floodVaporH: 40,
      voxelSize: 0.002,
      load,
    });

    const res = useAppStore.getState().loadDesign(
      designJson({
        version: 5,
        plate: {
          material: { name: 7, k: 'conductive' },
          hCoolant: 'poison',
          TcoolantMode: 'sometimes',
          TcoolantManual: { kelvin: 250 },
          wettedMode: 'outside',
          floodLevel: 'high',
          floodVaporH: 'warm',
          voxelSize: { meters: 0.001 },
          load: 'not-a-load-map',
        },
      }),
    );

    expect(res.ok).toBe(true);
    const plate = useAppStore.getState().plate;
    expect(plate.material).toEqual({ name: 'Aluminum', k: 205 });
    expect(plate.hCoolant).toBe(4321);
    expect(plate.TcoolantMode).toBe('fromCycle'); // native fallback for any non-"manual" string
    expect(plate.TcoolantManual).toBe(260);
    expect(plate.wettedMode).toBe('allExceptBase');
    expect(plate.floodLevel).toBe(0.7);
    expect(plate.floodVaporH).toBe(0); // canonical-absent/invalid rule, matching native value_or(0)
    expect(plate.voxelSize).toBe(0.002);
    expect(plate.load).toBe(load);
  });

  it('preserves unrelated load-map extension keys while validating modeled fields', () => {
    const source = {
      x: 0.01,
      y: 0.02,
      w: 0.03,
      d: 0.04,
      power: 250,
      futureCalibrationId: 'cal-17',
    };
    const res = useAppStore.getState().loadDesign(
      designJson({
        version: 5,
        plate: { load: { sources: [source], futureLoadPolicy: 'preserve-me' } },
      }),
    );
    expect(res.ok).toBe(true);

    const saved = JSON.parse(useAppStore.getState().serializeDesign()) as {
      plate: { load: { sources: Array<Record<string, unknown>>; futureLoadPolicy?: string } };
    };
    expect(saved.plate.load.futureLoadPolicy).toBe('preserve-me');
    expect(saved.plate.load.sources[0].futureCalibrationId).toBe('cal-17');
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

describe('design v5 amendment: floodVaporH (E4/P2)', () => {
  it('serializes iff > 0, in the pinned key position (after floodLevel, before voxelSize)', () => {
    useAppStore.getState().clearGraph();
    useAppStore.getState().setPlate({ floodVaporH: 0 });
    let parsed = JSON.parse(useAppStore.getState().serializeDesign()) as {
      plate: Record<string, unknown>;
    };
    // canonical form of 0 is ABSENT — pre-P2 v5 fixtures stay byte-identical
    expect('floodVaporH' in parsed.plate).toBe(false);

    useAppStore.getState().setPlate({ floodVaporH: 40 });
    parsed = JSON.parse(useAppStore.getState().serializeDesign()) as {
      plate: Record<string, unknown>;
    };
    expect(parsed.plate.floodVaporH).toBe(40);
    const keys = Object.keys(parsed.plate);
    expect(keys.indexOf('floodVaporH')).toBe(keys.indexOf('floodLevel') + 1);
    expect(keys.indexOf('voxelSize')).toBe(keys.indexOf('floodVaporH') + 1);
  });

  it('save → load → save is byte-identical with and without the key', () => {
    useAppStore.getState().clearGraph();
    useAppStore.getState().setPlate({ floodVaporH: 40 });
    const withKey = useAppStore.getState().serializeDesign();
    expect(useAppStore.getState().loadDesign(withKey).ok).toBe(true);
    expect(useAppStore.getState().serializeDesign()).toBe(withKey);

    useAppStore.getState().setPlate({ floodVaporH: 0 });
    const withoutKey = useAppStore.getState().serializeDesign();
    // load into a session with a NON-zero value: absent must mean 0 (canonical-absent),
    // not keep-session — otherwise open→save would silently rewrite an adiabatic design.
    useAppStore.getState().setPlate({ floodVaporH: 75 });
    expect(useAppStore.getState().loadDesign(withoutKey).ok).toBe(true);
    expect(useAppStore.getState().plate.floodVaporH).toBe(0);
    expect(useAppStore.getState().serializeDesign()).toBe(withoutKey);
  });

  it('malformed or negative floodVaporH is adopted as 0 (native value_or(0.0) parity)', () => {
    useAppStore.getState().clearGraph();
    useAppStore.getState().setPlate({ floodVaporH: 40 });
    const doc = JSON.parse(useAppStore.getState().serializeDesign()) as {
      plate: Record<string, unknown>;
    };
    doc.plate.floodVaporH = 'warm';
    expect(useAppStore.getState().loadDesign(JSON.stringify(doc)).ok).toBe(true);
    expect(useAppStore.getState().plate.floodVaporH).toBe(0);

    useAppStore.getState().setPlate({ floodVaporH: 40 });
    doc.plate.floodVaporH = -12;
    expect(useAppStore.getState().loadDesign(JSON.stringify(doc)).ok).toBe(true);
    expect(useAppStore.getState().plate.floodVaporH).toBe(0);
  });
});

// ---------------------------------------------------------------------------
// E4/P1: mesh-import derivation pipeline (importPlateMesh / setMeshImport)
// ---------------------------------------------------------------------------

describe('mesh import (E4/P1)', () => {
  /**
   * One axis-aligned box as a 12-triangle soup. Every triangle reuses the same 8
   * corner literals, so splitComponents welds it into a single connected component;
   * distinct extents (sx/sy/sz) let the rotation tests read the axis swap off the bounds.
   */
  function box(ox: number, oy: number, oz: number, sx: number, sy: number, sz: number): number[] {
    const c: Record<string, [number, number, number]> = {
      '000': [ox, oy, oz],
      '100': [ox + sx, oy, oz],
      '010': [ox, oy + sy, oz],
      '110': [ox + sx, oy + sy, oz],
      '001': [ox, oy, oz + sz],
      '101': [ox + sx, oy, oz + sz],
      '011': [ox, oy + sy, oz + sz],
      '111': [ox + sx, oy + sy, oz + sz],
    };
    const tris: [string, string, string][] = [
      ['000', '100', '110'], ['000', '110', '010'], // bottom (z-)
      ['001', '011', '111'], ['001', '111', '101'], // top (z+)
      ['000', '001', '101'], ['000', '101', '100'], // front (y-)
      ['010', '110', '111'], ['010', '111', '011'], // back (y+)
      ['000', '010', '011'], ['000', '011', '001'], // left (x-)
      ['100', '101', '111'], ['100', '111', '110'], // right (x+)
    ];
    const out: number[] = [];
    for (const t of tris) for (const k of t) out.push(...c[k]);
    return out;
  }

  // Body 0 = box A (tris 0-11), body 1 = box B (tris 12-23). Disjoint => 2 components,
  // ordered [A, B] by smallest triangle index. Distinct extents on both.
  const BOX_A = { o: [0, 0, 0] as const, s: [0.01, 0.02, 0.03] as const };
  const BOX_B = { o: [1.0, 0, 0] as const, s: [0.04, 0.05, 0.06] as const };
  function twoCubes(): TriangleMesh {
    return {
      positions: new Float32Array([
        ...box(...BOX_A.o, ...BOX_A.s),
        ...box(...BOX_B.o, ...BOX_B.s),
      ]),
    };
  }

  const DEFAULT_IMPORT = { loadFace: '-z', center: false, hiddenBodies: [] as number[] };

  it('1. a fresh-named import resets meshImport and splits into bodies', () => {
    useAppStore.getState().setPlate({ meshImport: { loadFace: '+x', center: true, hiddenBodies: [0] } });
    const mesh = twoCubes();
    useAppStore.getState().importPlateMesh(mesh, 'part.stl');
    const p = useAppStore.getState().plate;
    expect(p.rawImport).toBe(mesh); // untransformed input retained
    expect(p.bodies?.length).toBe(2);
    expect(p.meshImport).toEqual(DEFAULT_IMPORT); // new name => identity reset
    expect(p.meshTriangles).toBe(24); // 12 + 12, both visible
    const b = p.meshBounds!;
    expect(b[0][0]).toBeCloseTo(0, 5);
    expect(b[0][1]).toBeCloseTo(0, 5);
    expect(b[0][2]).toBeCloseTo(0, 5);
    expect(b[1][0]).toBeCloseTo(1.04, 4); // spans box B's far x
    expect(b[1][1]).toBeCloseTo(0.05, 4);
    expect(b[1][2]).toBeCloseTo(0.06, 4);
  });

  it('2. hiding a body shrinks the merged mesh but keeps every body and the setting', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [1] });
    const p = useAppStore.getState().plate;
    expect(p.bodies?.length).toBe(2); // hidden bodies are retained
    expect(p.meshImport.hiddenBodies).toEqual([1]);
    expect(p.meshTriangles).toBe(12); // only box A merged
    const b = p.meshBounds!;
    expect(b[1][0]).toBeCloseTo(0.01, 4); // box A extent, not box B's ~1.04
    expect(b[1][1]).toBeCloseTo(0.02, 4);
    expect(b[1][2]).toBeCloseTo(0.03, 4);
  });

  it('3. a loadFace change rotates the bounds and keeps hiding the same physical body', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [1] });
    useAppStore.getState().setMeshImport({ loadFace: '-y' }); // x-axis +90°: (x,y,z)->(x,-z,y)
    const p = useAppStore.getState().plate;
    expect(p.meshImport.hiddenBodies).toEqual([1]); // unchanged across the rotation
    const b = p.meshBounds!;
    // Still box A (visible body 0), not box B — x stays ~0.01, not ~1.04.
    expect(b[1][0]).toBeCloseTo(0.01, 4);
    // Original box A y-extent 0.02 / z-extent 0.03 swap to 0.03 / 0.02 after the turn.
    expect(b[1][1] - b[0][1]).toBeCloseTo(0.03, 4);
    expect(b[1][2] - b[0][2]).toBeCloseTo(0.02, 4);
  });

  it('4. centering re-centers the visible bbox and shifts hidden bodies by the same offset', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [1], center: true });
    const p = useAppStore.getState().plate;
    const b = p.meshBounds!;
    // Visible = box A: x/y centered on origin, z-min at 0.
    expect((b[0][0] + b[1][0]) / 2).toBeCloseTo(0, 5);
    expect((b[0][1] + b[1][1]) / 2).toBeCloseTo(0, 5);
    expect(b[0][2]).toBeCloseTo(0, 5);
    // Hidden box B translated by the same offset (dx=-0.005, dy=-0.01, dz=0).
    const hb = meshBounds(p.bodies![1]);
    expect(hb.min[0]).toBeCloseTo(0.995, 4);
    expect(hb.min[1]).toBeCloseTo(-0.01, 4);
    expect(hb.min[2]).toBeCloseTo(0, 5);
    expect(hb.max[0]).toBeCloseTo(1.035, 4);
    expect(hb.max[1]).toBeCloseTo(0.04, 4);
    expect(hb.max[2]).toBeCloseTo(0.06, 4);
  });

  it('5. hiding all bodies clears the merged mesh and runPlate early-returns', async () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [0, 1] });
    const p = useAppStore.getState().plate;
    expect(p.mesh).toBeNull();
    expect(p.meshTriangles).toBe(0);
    expect(p.meshBounds).toBeNull();
    expect(p.bodies?.length).toBe(2); // ghosts still present
    // No mesh => runPlate returns before touching the (throwing) mock engine.
    await useAppStore.getState().runPlate();
    expect(useAppStore.getState().plate.result).toBeNull();
    expect(useAppStore.getState().plate.running).toBe(false);
  });

  it('6a. re-importing the design-expected STL keeps its saved settings and clears the hint', () => {
    useAppStore.getState().loadDesign(
      designJson({ plate: { meshName: 'foo.stl', meshImport: { loadFace: '+z', hiddenBodies: [1] } } }),
    );
    expect(useAppStore.getState().plate.expectedMeshName).toBe('foo.stl');
    useAppStore.getState().importPlateMesh(twoCubes(), 'foo.stl');
    const p = useAppStore.getState().plate;
    expect(p.meshImport).toEqual({ loadFace: '+z', center: false, hiddenBodies: [1] });
    expect(p.expectedMeshName).toBeNull();
    expect(p.bodies?.length).toBe(2);
  });

  it('6b. importing a different STL resets meshImport to the identity defaults', () => {
    useAppStore.getState().loadDesign(
      designJson({ plate: { meshName: 'foo.stl', meshImport: { loadFace: '+z', hiddenBodies: [1] } } }),
    );
    useAppStore.getState().importPlateMesh(twoCubes(), 'other.stl');
    expect(useAppStore.getState().plate.meshImport).toEqual(DEFAULT_IMPORT);
  });

  it('7. setPlateMesh (sample plate) after an import clears the pipeline back to identity', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ loadFace: '+x', hiddenBodies: [0] });
    const sample: TriangleMesh = { positions: new Float32Array(box(0, 0, 0, 0.02, 0.02, 0.02)) };
    useAppStore.getState().setPlateMesh(sample, 'Sample cold plate (procedural)');
    const p = useAppStore.getState().plate;
    expect(p.rawImport).toBeNull();
    expect(p.bodies).toBeNull();
    expect(p.meshImport).toEqual(DEFAULT_IMPORT);
    expect(p.mesh).toBe(sample); // single-mesh path unchanged
  });

  it('8. out-of-range hiddenBodies are ignored in the merge but preserved in state', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [7] });
    const p = useAppStore.getState().plate;
    expect(p.meshImport.hiddenBodies).toEqual([7]); // preserved
    expect(p.meshTriangles).toBe(24); // nothing actually hidden
    expect(p.bodies?.length).toBe(2);
  });

  it('10. loadDesign with a live import re-derives with the adopted settings', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    const before = useAppStore.getState().plate.meshBounds;
    // exact f32: the mesh stores fround'ed coordinates, so bounds are bit-exact f32 values
    expect(before?.[1][0]).toBe(Math.fround(BOX_B.o[0] + BOX_B.s[0])); // both cubes visible
    const lr = useAppStore
      .getState()
      .loadDesign(
        designJson({ plate: { meshName: 'part.stl', meshImport: { hiddenBodies: [1] } } }),
      );
    expect(lr.ok).toBe(true);
    const p = useAppStore.getState().plate;
    // The pipeline reflects the file's settings, not the pre-load derivation.
    expect(p.meshImport.hiddenBodies).toEqual([1]);
    expect(p.meshBounds?.[1][0]).toBe(Math.fround(BOX_A.o[0] + BOX_A.s[0])); // cube B hidden
    expect(p.bodies?.length).toBe(2); // ghosts intact
    expect(p.meshName).toBe('part.stl'); // session name kept; no hint (names match)
    expect(p.expectedMeshName).toBeNull();
  });

  it('10a. loadDesign without a meshImport key leaves the live derivation untouched', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
    useAppStore.getState().setMeshImport({ hiddenBodies: [1] });
    const before = useAppStore.getState().plate.meshBounds;
    const lr = useAppStore.getState().loadDesign(designJson({ plate: { meshName: 'part.stl' } }));
    expect(lr.ok).toBe(true);
    const p = useAppStore.getState().plate;
    expect(p.meshImport.hiddenBodies).toEqual([1]); // session settings kept (key absent)
    expect(p.meshBounds).toEqual(before); // no re-derivation churn
  });

  it('11. zero-offset derivation preserves -0 coordinates (skip-the-translate parity pin)', () => {
    const raw = twoCubes();
    raw.positions[2] = -0; // an exact negative zero z on cube A's first vertex
    useAppStore.getState().importPlateMesh(raw, 'part.stl');
    const p = useAppStore.getState().plate;
    // center=false => zero offset => comps reused, never run through translateMesh
    // (translate-by-0 would flush -0 to +0: fround(-0 + 0) is +0).
    expect(Object.is(p.bodies?.[0].positions[2], -0)).toBe(true);
  });

  it('12. malformed floodLevel in a file is not adopted (native isFinite-gate parity)', () => {
    useAppStore.getState().setPlate({ floodLevel: 0.7 });
    const lr = useAppStore.getState().loadDesign(designJson({ plate: { floodLevel: 'high' } }));
    expect(lr.ok).toBe(true);
    expect(useAppStore.getState().plate.floodLevel).toBe(0.7); // kept, not poisoned
    useAppStore.getState().loadDesign(designJson({ plate: { floodLevel: 0.25 } }));
    expect(useAppStore.getState().plate.floodLevel).toBe(0.25); // finite values adopt
  });

  it('9. re-derivation resets a prior result (the merged solve mesh changed)', () => {
    useAppStore.getState().importPlateMesh(twoCubes(), 'part.stl');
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
        totalPower: 100,
        wettedArea: 0,
        energyBalance: { Qin: 100, Qout: 100, relError: 0 },
        iterations: 1,
        residual: 1e-9,
        warnings: [],
      },
    });
    useAppStore.getState().setMeshImport({ hiddenBodies: [1] });
    expect(useAppStore.getState().plate.result).toBeNull();
  });
});

// ---------------------------------------------------------------------------
// E4/P2 [L2-UI]: effectiveFloodedSpec + its interplay with effectiveChannelSpec
// ---------------------------------------------------------------------------

/** Minimal-but-fully-typed LoopResult fixture for the fromCycle source tests. */
function fakeLoopResult(overrides: Partial<LoopResult> = {}): LoopResult {
  return {
    loopId: 'loop-1',
    refrigerant: 'R404A',
    Pe: 2.8e5,
    Pc: 12e5,
    Te: 250,
    Tc: 310,
    massFlow: 0.01,
    Qevap: 500,
    Qcond: 600,
    Wcomp: 100,
    COP: 5,
    pressureRatio: 4.3,
    dischargeT: 350,
    suctionSuperheat: 5,
    subcooling: 3,
    statePoints: [],
    warnings: [],
    ...overrides,
  };
}

describe('effectiveFloodedSpec (E4/P2)', () => {
  it('non-flooded wettedMode -> null, even with a complete manual source', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'internalChannels',
      channels: {
        ...initialPlate.channels,
        enabled: false,
        source: 'manual',
        refrigerantManual: 'R290',
        inletPressureManual: 3e5,
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();
  });

  it('manual source with channels.enabled FALSE still builds a spec (enabled not required)', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        enabled: false,
        source: 'manual',
        refrigerantManual: 'R290',
        inletPressureManual: 3.2e5,
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R290',
      pressure: 3.2e5,
    });
  });

  it('manual source falls back to the graph compressor refrigerant when refrigerantManual is null', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().updateNodeData(id, { refrigerant: 'R507A' });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        source: 'manual',
        refrigerantManual: null,
        inletPressureManual: 3e5,
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R507A',
      pressure: 3e5,
    });
  });

  it('manual source missing any refrigerant (no manual value, no graph compressor) -> null', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        source: 'manual',
        refrigerantManual: null,
        inletPressureManual: 3e5,
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();
  });

  it('manual source with pressure <= 0 (or non-finite) -> null', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        source: 'manual',
        refrigerantManual: 'R290',
        inletPressureManual: 0,
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();

    useAppStore.getState().setPlate({
      channels: { ...useAppStore.getState().plate.channels, inletPressureManual: -1e5 },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();

    useAppStore.getState().setPlate({
      channels: { ...useAppStore.getState().plate.channels, inletPressureManual: Number.NaN },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();
  });

  it('fromCycle source without a solved cycle -> null', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    expect(useAppStore.getState().cycleResult).toBeNull();
    expect(useAppStore.getState().effectiveFloodedSpec()).toBeNull();
  });

  it('fromCycle source reads refrigerant + Pe from cycleResult.loops[0]', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    useAppStore.setState({
      cycleResult: {
        ok: true,
        loops: [fakeLoopResult({ refrigerant: 'R404A', Pe: 2.8e5 })],
        netCapacity: 500,
        systemCOP: 5,
        iterations: 3,
        residual: 1e-9,
        warnings: [],
      },
    });
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R404A',
      pressure: 2.8e5,
    });
  });
});

describe('effectiveChannelSpec is null in floodedPool mode (E4/P2)', () => {
  it('channels enabled + valid ports + a solved fromCycle result still yields null (flooded replaces E1)', () => {
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        enabled: true,
        source: 'fromCycle',
        inlet: PORT_A,
        outlet: PORT_B,
      },
    });
    useAppStore.setState({
      cycleResult: {
        ok: true,
        loops: [fakeLoopResult()],
        netCapacity: 500,
        systemCOP: 5,
        iterations: 3,
        residual: 1e-9,
        warnings: [],
      },
    });
    expect(useAppStore.getState().effectiveChannelSpec()).toBeNull();
  });
});

// NOTE (runPlate threading of effectiveFloodedSpec()): the top-of-file
// vi.mock('../engine/worker/client', ...) factory returns getEngine as a
// plain arrow function (not vi.fn()), and its runPlate always throws — there
// is no call-args-capturing hook available without restructuring that mock
// (out of this lane's append-only scope for this file). runPlate's `flooded:
// s.effectiveFloodedSpec() ?? undefined` wiring is therefore exercised
// indirectly: the truth table above pins effectiveFloodedSpec() itself, and
// runPlate's source line was inspected by hand to confirm it reads that
// selector the same way it already does for effectiveChannelSpec().

describe('commanded charge on the compressor node (E4/P3 M2)', () => {
  const designWithCharge = (charge: unknown) =>
    JSON.stringify({
      version: 5,
      app: 'cryo-studio',
      nodes: [
        {
          id: 'compressor-1',
          position: { x: 0, y: 0 },
          data: {
            kind: 'compressor',
            refrigerant: 'R290',
            displacement: 1e-5,
            speed: 50,
            etaVolumetric: 0.9,
            etaVolSlope: 0,
            etaIsentropic: 0.7,
            heatLossFraction: 0,
            ...(charge === undefined ? {} : { refrigerantCharge: charge }),
          },
        },
      ],
      edges: [],
    });

  it('adopts a finite positive charge and round-trips it (canonical-absent otherwise)', () => {
    expect(useAppStore.getState().loadDesign(designWithCharge(250)).ok).toBe(true);
    const node = useAppStore.getState().nodes.find((n) => n.id === 'compressor-1')!;
    expect((node.data as Record<string, unknown>).refrigerantCharge).toBe(250);
    const parsed = JSON.parse(useAppStore.getState().serializeDesign()) as {
      nodes: { data: Record<string, unknown> }[];
    };
    expect(parsed.nodes[0].data.refrigerantCharge).toBe(250);
  });

  it('drops junk, zero, and negative charges on load (key absent through a re-save)', () => {
    for (const bad of ['heavy', 0, -50, Number.NaN, undefined]) {
      expect(useAppStore.getState().loadDesign(designWithCharge(bad)).ok).toBe(true);
      const node = useAppStore.getState().nodes.find((n) => n.id === 'compressor-1')!;
      expect('refrigerantCharge' in node.data).toBe(false);
      const parsed = JSON.parse(useAppStore.getState().serializeDesign()) as {
        nodes: { data: Record<string, unknown> }[];
      };
      expect('refrigerantCharge' in parsed.nodes[0].data).toBe(false);
    }
  });
});

// ---------------------------------------------------------------------------
// E4/P3 M2 [L6]: effectiveFloodedSpec's chargeInverse — attached only for the
// fromCycle source, only when the first compressor node carries a commanded
// charge AND the solved loop supplies its forward charge inventory. Manual
// source never attaches it (M1 user-set level always wins there).
// ---------------------------------------------------------------------------

describe('effectiveFloodedSpec chargeInverse (E4/P3 M2)', () => {
  const chargeLoop = (overrides: Partial<LoopResult> = {}): LoopResult =>
    fakeLoopResult({
      refrigerant: 'R404A',
      Pe: 2.8e5,
      massFlow: 0.012,
      charge: {
        total: 0.5,
        items: [
          { segment: 'evaporator', volume: 1e-4, meanDensity: 900, mass: 0.3 },
          { segment: 'suctionLine', volume: 1e-5, meanDensity: 5, mass: 0.05 },
          { segment: 'liquidLine', volume: 2e-5, meanDensity: 1000, mass: 0.15 },
        ],
      },
      ...overrides,
    });

  function setSolvedLoop(loop: LoopResult) {
    useAppStore.setState({
      cycleResult: {
        ok: true,
        loops: [loop],
        netCapacity: 500,
        systemCOP: 5,
        iterations: 3,
        residual: 1e-9,
        warnings: [],
      },
    });
  }

  it('fromCycle + commanded charge + loop charge inventory -> chargeInverse attached, externalInventoryKg excludes the evaporator item', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().updateNodeData(id, { refrigerantCharge: 250 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    // The charge comes from THE COMPRESSOR OF loops[0]: node id === loop id (compile pins
    // loop.id = comp.id) — Gate-P3 fix; the mock loop must carry the real node's id.
    setSolvedLoop(chargeLoop({ loopId: id }));
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R404A',
      pressure: 2.8e5,
      chargeInverse: {
        commandedKg: 0.25,
        externalInventoryKg: 0.2, // 0.05 (suction) + 0.15 (liquid); evaporator's 0.3 excluded
        mdotTotal: 0.012,
      },
    });
  });

  it('cascade: the charge must sit on the loops[0] compressor — a sibling-circuit charge never arms, its own always does (Gate-P3 fix)', () => {
    // Two compressors; the HIGH-stage one is FIRST in node order and carries a charge.
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    useAppStore.getState().addPart('compressor', { x: 100, y: 0 });
    const [hiId, loId] = useAppStore.getState().nodes.map((n) => n.id);
    useAppStore.getState().updateNodeData(hiId, { refrigerantCharge: 800 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    // loops[0] belongs to the OTHER (low-stage) compressor: the sibling's charge never arms.
    setSolvedLoop(chargeLoop({ loopId: loId }));
    expect(useAppStore.getState().effectiveFloodedSpec()?.chargeInverse).toBeUndefined();
    // Charge on the loops[0] compressor arms even though another compressor is first.
    useAppStore.getState().updateNodeData(loId, { refrigerantCharge: 300 });
    expect(useAppStore.getState().effectiveFloodedSpec()?.chargeInverse).toEqual({
      commandedKg: 0.3,
      externalInventoryKg: 0.2,
      mdotTotal: 0.012,
    });
  });

  it('fromCycle without a commanded charge on the compressor -> no chargeInverse', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    setSolvedLoop(chargeLoop());
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R404A',
      pressure: 2.8e5,
    });
  });

  it('fromCycle + commanded charge but the loop carries no charge inventory -> no chargeInverse', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().updateNodeData(id, { refrigerantCharge: 250 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    setSolvedLoop(chargeLoop({ charge: undefined }));
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R404A',
      pressure: 2.8e5,
    });
  });

  it('zero, negative, and non-finite commanded charges never attach chargeInverse', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    setSolvedLoop(chargeLoop());
    for (const bad of [0, -50, Number.NaN]) {
      useAppStore.getState().updateNodeData(id, { refrigerantCharge: bad });
      expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
        refrigerant: 'R404A',
        pressure: 2.8e5,
      });
    }
  });

  it('manual source NEVER attaches chargeInverse, even with a commanded charge and a solved loop (M1)', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 });
    const id = useAppStore.getState().nodes[0].id;
    useAppStore.getState().updateNodeData(id, { refrigerant: 'R290', refrigerantCharge: 250 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: {
        ...initialPlate.channels,
        source: 'manual',
        refrigerantManual: 'R290',
        inletPressureManual: 3e5,
      },
    });
    setSolvedLoop(chargeLoop());
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R290',
      pressure: 3e5,
    });
  });

  it('only the FIRST compressor node (array order) is consulted for the commanded charge', () => {
    useAppStore.getState().addPart('compressor', { x: 0, y: 0 }); // first: no charge
    useAppStore.getState().addPart('compressor', { x: 100, y: 0 }); // second: has charge
    const secondId = useAppStore.getState().nodes[1].id;
    useAppStore.getState().updateNodeData(secondId, { refrigerantCharge: 300 });
    useAppStore.getState().setPlate({
      wettedMode: 'floodedPool',
      channels: { ...initialPlate.channels, source: 'fromCycle' },
    });
    setSolvedLoop(chargeLoop());
    expect(useAppStore.getState().effectiveFloodedSpec()).toEqual({
      refrigerant: 'R404A',
      pressure: 2.8e5,
    });
  });
});
