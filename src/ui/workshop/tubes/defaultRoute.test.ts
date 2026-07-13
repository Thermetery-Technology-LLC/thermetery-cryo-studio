/**
 * Auto-router + route-resolution tests (PLAN-v2 §3.3). Pure geometry.
 */
import { describe, expect, it } from 'vitest';
import { Vector3 } from 'three';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import type { PartTransform, TubeRoute } from '../../../store/workshopStore';
import { DECK_HEIGHT, defaultRouteWaypoints } from './defaultRoute';
import { buildRoute, type PortPose } from './routeMath';
import { leadOutFor } from './tubeParams';
import { gaugeById } from '../../../domain/workshop/gauges';
import { resolveRoute } from './resolveRoute';

const GAUGE = gaugeById('3/8')!;
const R = GAUGE.minBendRadius;
const LEAD = leadOutFor(R);

function pose(p: [number, number, number], d: [number, number, number]): PortPose {
  return { position: new Vector3(...p), direction: new Vector3(...d) };
}

describe('defaultRouteWaypoints', () => {
  it('two well-separated ground ports get a two-elbow deck-height dogleg', () => {
    const wps = defaultRouteWaypoints({
      start: pose([0, 0, 0], [1, 0, 0]),
      end: pose([1, 0, 0], [-1, 0, 0]),
      minBendRadius: R,
      leadOut: LEAD,
    });
    expect(wps.length).toBe(2);
    // Both waypoints sit at deck height.
    for (const w of wps) expect(w[1]).toBeCloseTo(DECK_HEIGHT, 9);
  });

  it('the default route builds without min-bend violations', () => {
    const start = pose([0, 0, 0], [1, 0, 0]);
    const end = pose([0.9, 0, 0.3], [-1, 0, 0]);
    const wps = defaultRouteWaypoints({ start, end, minBendRadius: R, leadOut: LEAD });
    const geom = buildRoute({
      start,
      end,
      waypoints: wps.map((w) => new Vector3(...w)),
      minBendRadius: R,
      leadOut: LEAD,
    });
    expect(geom.violations).toEqual([]);
    expect(geom.developedLength).toBeGreaterThan(0);
    expect(Number.isFinite(geom.developedLength)).toBe(true);
    // curve length agrees with the analytic developed length.
    expect(geom.curve.getLength()).toBeCloseTo(geom.developedLength, 6);
  });

  it('very close ports fall back to a direct route (no waypoints)', () => {
    const wps = defaultRouteWaypoints({
      start: pose([0, 0.3, 0], [1, 0, 0]),
      end: pose([0.05, 0.3, 0], [-1, 0, 0]),
      minBendRadius: R,
      leadOut: LEAD,
    });
    expect(wps).toEqual([]);
  });

  it('ports whose lead-out tips nearly coincide get a single lift waypoint', () => {
    // Both lead-outs point +x, so the tips share x and differ only slightly in
    // z (traverse < minSeg) — a two-elbow dogleg would hairpin, so one lift.
    const wps = defaultRouteWaypoints({
      start: pose([0, 0, 0], [1, 0, 0]),
      end: pose([0, 0, 0.02], [1, 0, 0]),
      minBendRadius: R,
      leadOut: LEAD,
    });
    expect(wps.length).toBe(1);
    expect(wps[0][1]).toBeCloseTo(DECK_HEIGHT, 9);
  });
});

describe('resolveRoute', () => {
  function node(id: string, kind: PartNode['data']['kind']): PartNode {
    return { id, type: kind, position: { x: 0, y: 0 }, data: { kind } as PartNode['data'] };
  }
  const nodes = [node('compressor-1', 'compressor'), node('condenser-1', 'condenser')];
  const nodeById = new Map(nodes.map((n) => [n.id, n] as const));
  const transforms: Record<string, PartTransform> = {
    'compressor-1': { position: [0, 0, 0], rotationY: 0 },
    'condenser-1': { position: [0.8, 0, 0], rotationY: 0 },
  };
  const edge: PartEdge = {
    id: 'e1',
    source: 'compressor-1',
    sourceHandle: 'out',
    target: 'condenser-1',
    targetHandle: 'in',
  };

  it('builds geometry from ports + gauge + waypoints', () => {
    const route: TubeRoute = { waypoints: [], gaugeId: '3/8', autoRouted: true };
    const resolved = resolveRoute(edge, route, nodeById, transforms);
    expect(resolved).not.toBeNull();
    expect(resolved!.gauge.id).toBe('3/8');
    expect(resolved!.geometry.developedLength).toBeGreaterThan(0);
  });

  it('falls back to the declared default gauge for an unknown gaugeId', () => {
    const route: TubeRoute = { waypoints: [], gaugeId: 'bogus', autoRouted: true };
    const resolved = resolveRoute(edge, route, nodeById, transforms);
    expect(resolved).not.toBeNull();
    expect(resolved!.gauge.id).toBe('3/8');
  });

  it('returns null when an endpoint transform is missing', () => {
    const route: TubeRoute = { waypoints: [], gaugeId: '3/8', autoRouted: true };
    expect(resolveRoute(edge, route, nodeById, { 'compressor-1': transforms['compressor-1'] })).toBeNull();
  });
});
