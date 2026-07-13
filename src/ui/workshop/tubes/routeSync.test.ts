/**
 * Re-route + writeback pass tests (regressions for two confirmed defects in
 * the old TubesLayer transforms-change effect):
 *
 *   1. MANUAL ROUTES MUST WRITE BACK ON A PART MOVE. Tube endpoints always
 *      re-derive from port poses, so moving a part re-terminates a manual
 *      route and changes its developed length — the engine LineSpec has to
 *      follow, or edge.data.line silently diverges from the drawn geometry
 *      with cycleStale never set. The old effect skipped every
 *      `autoRouted: false` route.
 *
 *   2. NO WRITE WHEN NOTHING CHANGED. The old effect scheduled a write for
 *      every auto route on every run; the debounced setEdgeLine always minted
 *      a new `edges` identity + re-flagged cycleStale, which re-ran the
 *      effect — a perpetual ~300 ms loop that permanently re-staled a fresh
 *      solve. syncRoutesToEngine must skip (and cancel any pending write for)
 *      an edge whose derived LineSpec already equals edge.data.line.
 */
import { describe, expect, it, vi } from 'vitest';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import type { PartTransform, TubeRoute } from '../../../store/workshopStore';
import { deriveLineSpec, lineSpecEquals, type RouteWriteback } from './writeback';
import type { RouteGeometry } from './routeMath';
import type { TubeGauge } from '../../../domain/workshop/gauges';
import { syncRoutesToEngine } from './routeSync';

function node(id: string, kind: PartNode['data']['kind']): PartNode {
  return { id, type: kind, position: { x: 0, y: 0 }, data: { kind } as PartNode['data'] };
}

const nodes = [node('compressor-1', 'compressor'), node('condenser-1', 'condenser')];
const nodeById = new Map(nodes.map((n) => [n.id, n] as const));

const edgeBase: PartEdge = {
  id: 'e1',
  source: 'compressor-1',
  sourceHandle: 'out',
  target: 'condenser-1',
  targetHandle: 'in',
};

const T0: Record<string, PartTransform> = {
  'compressor-1': { position: [0, 0, 0], rotationY: 0 },
  'condenser-1': { position: [0.8, 0, 0], rotationY: 0 },
};
/** Condenser moved 1 m further away — every route through it gets longer. */
const T_MOVED: Record<string, PartTransform> = {
  'compressor-1': { position: [0, 0, 0], rotationY: 0 },
  'condenser-1': { position: [1.8, 0, 0], rotationY: 0 },
};

interface Scheduled {
  edgeId: string;
  geometry: RouteGeometry;
  gauge: TubeGauge;
}

function spyWriteback(): { wb: RouteWriteback; scheduled: Scheduled[]; cancelled: string[] } {
  const scheduled: Scheduled[] = [];
  const cancelled: string[] = [];
  const wb: RouteWriteback = {
    schedule: (edgeId, geometry, gauge) => void scheduled.push({ edgeId, geometry, gauge }),
    flush: () => {},
    cancel: (edgeId) => void cancelled.push(edgeId),
    dispose: () => {},
  };
  return { wb, scheduled, cancelled };
}

/** Run one pass and return what got scheduled. */
function runPass(
  edge: PartEdge,
  route: TubeRoute,
  transforms: Record<string, PartTransform>,
  setRoute = vi.fn(),
) {
  const { wb, scheduled, cancelled } = spyWriteback();
  syncRoutesToEngine({
    edges: [edge],
    routes: { [edge.id]: route },
    nodeById,
    transforms,
    setRoute,
    writeback: wb,
  });
  return { scheduled, cancelled, setRoute };
}

const MANUAL: TubeRoute = { waypoints: [[0.4, 0.35, 0]], gaugeId: '3/8', autoRouted: false };
const AUTO: TubeRoute = { waypoints: [], gaugeId: '3/8', autoRouted: true };

/** The LineSpec syncRoutesToEngine derives for (route, transforms) right now. */
function derivedSpec(route: TubeRoute, transforms: Record<string, PartTransform>) {
  const { scheduled } = runPass({ ...edgeBase }, route, transforms);
  expect(scheduled).toHaveLength(1); // edge without data.line always schedules
  return deriveLineSpec(scheduled[0].geometry, scheduled[0].gauge);
}

describe('syncRoutesToEngine — manual routes follow part moves', () => {
  it('schedules a writeback for a manual route whose endpoint part moved', () => {
    const before = derivedSpec(MANUAL, T0);
    // Edge carries the pre-move spec (as if the debounce already flushed).
    const edge: PartEdge = { ...edgeBase, data: { line: before } };

    // Same pose ⇒ no write. Moved pose ⇒ manual route must write back.
    expect(runPass(edge, MANUAL, T0).scheduled).toHaveLength(0);
    const { scheduled, setRoute } = runPass(edge, MANUAL, T_MOVED);
    expect(scheduled).toHaveLength(1);
    // Waypoints are the user's — a manual route is never regenerated…
    expect(setRoute).not.toHaveBeenCalled();
    // …but the re-terminated geometry is longer and reaches the engine.
    const after = deriveLineSpec(scheduled[0].geometry, scheduled[0].gauge);
    expect(after.length).toBeGreaterThan(before.length + 0.5);
    expect(lineSpecEquals(after, before)).toBe(false);
  });
});

/** The auto route after its dogleg has been regenerated + committed once. */
function settledAuto(transforms: Record<string, PartTransform>): TubeRoute {
  const setRoute = vi.fn();
  runPass({ ...edgeBase }, AUTO, transforms, setRoute);
  expect(setRoute).toHaveBeenCalledTimes(1);
  return setRoute.mock.calls[0][1] as TubeRoute;
}

describe('syncRoutesToEngine — steady state schedules nothing (loop breaker)', () => {
  it('skips the write and cancels pending when the derived spec equals edge.data.line', () => {
    const route = settledAuto(T0);
    const spec = derivedSpec(route, T0);
    const edge: PartEdge = { ...edgeBase, data: { line: spec } };
    const { scheduled, cancelled, setRoute } = runPass(edge, route, T0);
    expect(scheduled).toHaveLength(0); // no redundant setEdgeLine → no loop
    expect(cancelled).toEqual(['e1']); // any pending stale write is dropped
    expect(setRoute).not.toHaveBeenCalled(); // dogleg unchanged → no store churn
  });

  it('converges after one write: pass 2 with the written spec is silent', () => {
    // Pass 1: fresh edge (no data.line) → exactly one scheduled write.
    const spec = derivedSpec(AUTO, T_MOVED);
    // Pass 2: the debounced write landed on the edge → nothing to do.
    const edge: PartEdge = { ...edgeBase, data: { line: spec } };
    expect(runPass(edge, AUTO, T_MOVED).scheduled).toHaveLength(0);
  });

  it('still schedules for an auto route when the part actually moved', () => {
    const spec = derivedSpec(AUTO, T0);
    const edge: PartEdge = { ...edgeBase, data: { line: spec } };
    const { scheduled, setRoute } = runPass(edge, AUTO, T_MOVED);
    expect(scheduled).toHaveLength(1);
    expect(setRoute).toHaveBeenCalledTimes(1); // dogleg regenerated + committed
  });
});

describe('lineSpecEquals', () => {
  const a = { length: 1.5, innerDiameter: 0.008, bendCount: 2, totalBendAngle: Math.PI };
  it('equal fields compare equal; any field difference breaks it', () => {
    expect(lineSpecEquals(a, { ...a })).toBe(true);
    expect(lineSpecEquals(a, { ...a, length: 1.5000001 })).toBe(false);
    expect(lineSpecEquals(a, { ...a, innerDiameter: 0.01 })).toBe(false);
    expect(lineSpecEquals(a, { ...a, bendCount: 3 })).toBe(false);
    expect(lineSpecEquals(a, { ...a, totalBendAngle: 1 })).toBe(false);
    expect(lineSpecEquals(a, undefined)).toBe(false);
    expect(lineSpecEquals(undefined, a)).toBe(false);
    expect(lineSpecEquals(undefined, undefined)).toBe(true);
  });
  it('ignores heatGain (router never derives it; must not defeat the skip)', () => {
    expect(lineSpecEquals(a, { ...a, heatGain: 50 })).toBe(true);
  });
});
