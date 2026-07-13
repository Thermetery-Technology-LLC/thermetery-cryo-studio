/**
 * Workshop sub-store + design-file v2 persistence tests (PLAN-v2 §2.2/§3.5):
 *  - syncToGraph seeds defaults for new ids and prunes routes of deleted edges
 *  - v1 design files load with empty workshop state (it regenerates)
 *  - v2 design files round-trip transforms + routes exactly
 *  - setEdgeLine writes edge.data.line and marks the cycle stale
 *  - loadDesign sanitization drops NaN/garbage line specs (isEdgeLike passes
 *    arbitrary extra props, so this guards the solver against NaN injection)
 */
import { beforeEach, describe, expect, it } from 'vitest';
import { useAppStore } from './appStore';
import { useWorkshopStore, type PartTransform, type TubeRoute } from './workshopStore';
import { DEFAULT_GAUGE_ID } from '../domain/workshop/gauges';
import {
  defaultPartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';
import type { LineSpec } from '../engine/types';

function node(kind: PartKind, id: string, position = { x: 0, y: 0 }): PartNode {
  return { id, type: kind, position, data: defaultPartData(kind) };
}

function edge(id: string, source: string, target: string): PartEdge {
  return { id, source, target, sourceHandle: 'out', targetHandle: 'in' };
}

/** A syntactically valid design-file envelope with overridable content. */
function designJson(overrides: Record<string, unknown> = {}): string {
  return JSON.stringify({ version: 1, app: 'cryo-studio', nodes: [], edges: [], ...overrides });
}

beforeEach(() => {
  useAppStore.setState({
    nodes: [],
    edges: [],
    selectedNodeId: null,
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
  });
  useWorkshopStore.setState({ transforms: {}, routes: {}, selected: null, pendingPort: null });
});

describe('workshopStore.syncToGraph', () => {
  it('seeds defaults for new ids and prunes the route when its edge is deleted', () => {
    const nodes = [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')];
    const edges = [edge('e1', 'compressor-1', 'condenser-1')];

    useWorkshopStore.getState().syncToGraph(nodes, edges);
    const ws = useWorkshopStore.getState();
    // new parts got distinct bench-grid cells; new edge got a default route
    const t1 = ws.transforms['compressor-1'];
    const t2 = ws.transforms['condenser-1'];
    expect(t1).toBeDefined();
    expect(t2).toBeDefined();
    expect(t1.position).not.toEqual(t2.position);
    expect(ws.routes.e1).toEqual({ waypoints: [], gaugeId: DEFAULT_GAUGE_ID, autoRouted: true });

    // deleting the edge (and one node) prunes the route/transform, keeps the rest
    useWorkshopStore.getState().select({ kind: 'tube', id: 'e1' });
    useWorkshopStore.getState().syncToGraph([nodes[0]], []);
    const after = useWorkshopStore.getState();
    expect(after.routes.e1).toBeUndefined();
    expect(after.transforms['condenser-1']).toBeUndefined();
    expect(after.transforms['compressor-1']).toEqual(t1);
    expect(after.selected).toBeNull(); // selection pointed at the pruned tube
  });

  it('cancels a pending connection on every graph sync, including reused node ids', () => {
    const nodes = [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')];
    const edges = [edge('e1', 'compressor-1', 'condenser-1')];
    useWorkshopStore.getState().syncToGraph(nodes, edges);
    useWorkshopStore.getState().setPendingPort({
      nodeId: 'compressor-1',
      handle: 'out',
      isOutput: true,
    });

    // A loaded/replaced graph may reuse the exact same ids. The latch still belongs to the old
    // graph identity and must not survive the synchronization boundary.
    useWorkshopStore.getState().syncToGraph(structuredClone(nodes), structuredClone(edges));

    expect(useWorkshopStore.getState().pendingPort).toBeNull();
  });
});

describe('design-file persistence (v1 → v2)', () => {
  it('a v1 design file loads with empty workshop state', () => {
    // stale workshop state from a previous session must not survive the load
    useWorkshopStore.setState({
      transforms: { 'ghost-1': { position: [1, 0, 1], rotationY: 0 } },
      routes: { 'ghost-e': { waypoints: [], gaugeId: DEFAULT_GAUGE_ID, autoRouted: true } },
      selected: { kind: 'part', id: 'ghost-1' },
      pendingPort: { nodeId: 'ghost-1', handle: 'out', isOutput: true },
    });
    const res = useAppStore.getState().loadDesign(
      designJson({
        version: 1,
        nodes: [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')],
        edges: [edge('e1', 'compressor-1', 'condenser-1')],
      }),
    );
    expect(res.ok).toBe(true);
    const ws = useWorkshopStore.getState();
    expect(ws.transforms).toEqual({});
    expect(ws.routes).toEqual({});
    expect(ws.selected).toBeNull();
    expect(ws.pendingPort).toBeNull();
  });

  it('round-trips a v2 design (transforms + routes) exactly', () => {
    const nodes = [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')];
    const edges = [edge('e1', 'compressor-1', 'condenser-1')];
    useAppStore.getState().setGraph(structuredClone(nodes), structuredClone(edges));
    const transforms: Record<string, PartTransform> = {
      'compressor-1': { position: [-0.6, 0, 0], rotationY: Math.PI / 2 },
      'condenser-1': { position: [0.6, 0, 0.6], rotationY: 0 },
    };
    const routes: Record<string, TubeRoute> = {
      e1: { waypoints: [[0.1, 0.25, 0.3]], gaugeId: '1/4', autoRouted: false },
    };
    useWorkshopStore.setState({ transforms, routes });

    const json = useAppStore.getState().serializeDesign();
    // v5 since E4/P1 (plate.floodLevel/meshImport); the workshop payload is unchanged from v2.
    expect((JSON.parse(json) as { version: number }).version).toBe(5);

    useAppStore.getState().clearGraph();
    useWorkshopStore.setState({ transforms: {}, routes: {}, selected: null });
    const res = useAppStore.getState().loadDesign(json);
    expect(res.ok).toBe(true);
    expect(useWorkshopStore.getState().transforms).toEqual(transforms);
    expect(useWorkshopStore.getState().routes).toEqual(routes);
  });

  it('drops orphan routes, non-finite vectors and unknown gauge ids on load', () => {
    const good: TubeRoute = { waypoints: [[0, 0.2, 0]], gaugeId: '5/8', autoRouted: false };
    const res = useAppStore.getState().loadDesign(
      designJson({
        version: 2,
        nodes: [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')],
        edges: [edge('e1', 'compressor-1', 'condenser-1')],
        workshop: {
          transforms: {
            'compressor-1': { position: [0, 0, Number.NaN], rotationY: 0 }, // non-finite
            'ghost-2': { position: [0, 0, 0], rotationY: 0 }, // orphan node
          },
          routes: {
            e1: good,
            'ghost-e': { waypoints: [], gaugeId: '3/8', autoRouted: true }, // orphan edge
          },
        },
      }),
    );
    expect(res.ok).toBe(true);
    const ws = useWorkshopStore.getState();
    expect(ws.transforms).toEqual({});
    expect(ws.routes).toEqual({ e1: good });

    // unknown gauge id → route dropped
    useAppStore.getState().loadDesign(
      designJson({
        version: 2,
        nodes: [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')],
        edges: [edge('e1', 'compressor-1', 'condenser-1')],
        workshop: { routes: { e1: { ...good, gaugeId: '9/16' } } },
      }),
    );
    expect(useWorkshopStore.getState().routes).toEqual({});
  });
});

describe('appStore.setEdgeLine', () => {
  it('writes edge.data.line and marks the cycle stale', () => {
    useAppStore
      .getState()
      .setGraph(
        [node('compressor', 'compressor-1'), node('condenser', 'condenser-1')],
        [edge('e1', 'compressor-1', 'condenser-1')],
      );
    expect(useAppStore.getState().cycleStale).toBe(false);

    const line: LineSpec = { length: 1.8, innerDiameter: 7.899e-3, bendCount: 3 };
    useAppStore.getState().setEdgeLine('e1', line);
    expect(useAppStore.getState().edges[0].data?.line).toEqual(line);
    expect(useAppStore.getState().cycleStale).toBe(true);

    // clearing removes the field (edge falls back to the engine v1 path)
    useAppStore.setState({ cycleStale: false });
    useAppStore.getState().setEdgeLine('e1', undefined);
    expect(useAppStore.getState().edges[0].data?.line).toBeUndefined();
    expect(useAppStore.getState().cycleStale).toBe(true);
  });
});

describe('loadDesign line-spec sanitization', () => {
  it('drops NaN/garbage line specs but keeps valid ones (and the edges themselves)', () => {
    const valid: LineSpec = {
      length: 2.2,
      innerDiameter: 10.9e-3,
      bendCount: 4,
      totalBendAngle: 2 * Math.PI,
      heatGain: 8,
    };
    const res = useAppStore.getState().loadDesign(
      designJson({
        version: 2,
        nodes: [
          node('compressor', 'compressor-1'),
          node('condenser', 'condenser-1'),
          node('txv', 'txv-1'),
          node('coldplate', 'coldplate-1'),
        ],
        edges: [
          { ...edge('e1', 'compressor-1', 'condenser-1'), data: { line: valid } },
          {
            ...edge('e2', 'condenser-1', 'txv-1'),
            data: { line: { length: Number.NaN, innerDiameter: 7.9e-3, bendCount: 1 } },
          },
          {
            ...edge('e3', 'txv-1', 'coldplate-1'),
            data: { line: { length: -2, innerDiameter: 7.9e-3, bendCount: 0 } },
          },
          {
            ...edge('e4', 'coldplate-1', 'compressor-1'),
            data: { line: { length: 1, innerDiameter: 7.9e-3 } }, // bendCount missing
          },
        ],
      }),
    );
    expect(res.ok).toBe(true);
    const edges = useAppStore.getState().edges;
    expect(edges).toHaveLength(4);
    const byId = new Map(edges.map((e) => [e.id, e]));
    expect(byId.get('e1')!.data?.line).toEqual(valid);
    expect(byId.get('e2')!.data?.line).toBeUndefined(); // NaN length
    expect(byId.get('e3')!.data?.line).toBeUndefined(); // negative length
    expect(byId.get('e4')!.data?.line).toBeUndefined(); // missing field
  });
});
