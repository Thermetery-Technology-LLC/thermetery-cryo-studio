/**
 * v2.1 collision avoidance + detection (collision.ts, defaultRoute escalation).
 * Pure geometry — no React/renderer.
 */
import { Vector3 } from 'three';
import { describe, expect, it } from 'vitest';
import type { CompressorData, PartKind, PartNode } from '../../../store/graphTypes';
import { defaultPartData } from '../../../store/graphTypes';
import {
  AVOID_CLEARANCE,
  detectCollisions,
  partObstacles,
  segSegDistance,
  segmentHitsBox,
  traverseDetourXZ,
  type ObstacleBox,
} from './collision';
import { defaultRouteWaypoints } from './defaultRoute';
import type { PortPose } from './routeMath';

function box(nodeId: string, min: [number, number, number], max: [number, number, number]): ObstacleBox {
  return { nodeId, min, max };
}

function pose(x: number, y: number, z: number, dir: [number, number, number]): PortPose {
  return { position: new Vector3(x, y, z), direction: new Vector3(...dir) };
}

const polyline = (pts: [number, number, number][]) => pts.map((p) => new Vector3(...p));

describe('partObstacles', () => {
  function node(id: string, kind: PartKind): PartNode {
    const data =
      kind === 'compressor'
        ? { ...(defaultPartData('compressor') as CompressorData), refrigerant: 'R290' }
        : defaultPartData(kind);
    return { id, type: kind, position: { x: 0, y: 0 }, data };
  }

  it('sits the box on the bench and hulls a rotated footprint conservatively', () => {
    const t = { position: [1, 0, 2] as [number, number, number], rotationY: Math.PI / 2 };
    const [o] = partObstacles([node('cond', 'condenser')], { cond: t });
    expect(o.min[1]).toBe(0);
    expect(o.max[1]).toBeGreaterThan(0.05); // footprint height
    // 90° rotation swaps width/depth exactly (|cos|=0, |sin|=1)
    const halfX = (o.max[0] - o.min[0]) / 2;
    const halfZ = (o.max[2] - o.min[2]) / 2;
    expect(halfX).toBeCloseTo(0.09 / 2, 3); // condenser depth 0.09
    expect(halfZ).toBeCloseTo(0.28 / 2, 3); // condenser width 0.28
  });

  it('skips nodes without a transform', () => {
    expect(partObstacles([node('cond', 'condenser')], {})).toHaveLength(0);
  });
});

describe('traverseDetourXZ', () => {
  const tall = box('p', [-0.1, 0, -0.1], [0.1, 0.5, 0.1]); // reaches any deck ≤ 0.5+
  const deck = 0.35;
  const r = 0.005;

  it('returns [] when the straight traverse is clean', () => {
    const side = box('p', [-0.1, 0, 0.3], [0.1, 0.5, 0.5]); // off to +z
    expect(traverseDetourXZ({ x: -1, z: 0 }, { x: 1, z: 0 }, deck, [side], r)).toEqual([]);
  });

  it('ignores boxes that never reach the deck', () => {
    const short = box('p', [-0.1, 0, -0.1], [0.1, 0.2, 0.1]); // top 0.2 « deck 0.35
    expect(traverseDetourXZ({ x: -1, z: 0 }, { x: 1, z: 0 }, deck, [short], r)).toEqual([]);
  });

  it('detours around a blocking box and the result is collision-free', () => {
    const corners = traverseDetourXZ({ x: -1, z: 0 }, { x: 1, z: 0 }, deck, [tall], r);
    expect(corners.length).toBeGreaterThanOrEqual(2);
    // walk the full path in 3D at deck height — must clear the inflated box
    const path = polyline([
      [-1, deck, 0],
      ...corners.map((c): [number, number, number] => [c.x, deck, c.z]),
      [1, deck, 0],
    ]);
    for (let i = 0; i < path.length - 1; i++) {
      expect(segmentHitsBox(path[i], path[i + 1], tall, r + AVOID_CLEARANCE - 1e-4)).toBe(false);
    }
  });

  it('picks the shorter side', () => {
    const offset = box('p', [-0.1, 0, -0.3], [0.1, 0.5, 0.05]); // bulk on -z side
    const corners = traverseDetourXZ({ x: -1, z: 0 }, { x: 1, z: 0 }, deck, [offset], r);
    // cheaper to pass on +z (0.05 side) than -z (0.3 side)
    for (const c of corners) expect(c.z).toBeGreaterThan(0);
  });

  it('chains detours around two staggered boxes', () => {
    const b1 = box('a', [-0.5, 0, -0.1], [-0.3, 0.5, 0.1]);
    const b2 = box('b', [0.3, 0, -0.1], [0.5, 0.5, 0.1]);
    const corners = traverseDetourXZ({ x: -1, z: 0 }, { x: 1, z: 0 }, deck, [b1, b2], r);
    expect(corners.length).toBeGreaterThanOrEqual(4);
    const path = polyline([
      [-1, deck, 0],
      ...corners.map((c): [number, number, number] => [c.x, deck, c.z]),
      [1, deck, 0],
    ]);
    for (const b of [b1, b2]) {
      for (let i = 0; i < path.length - 1; i++) {
        expect(segmentHitsBox(path[i], path[i + 1], b, r + AVOID_CLEARANCE - 1e-4)).toBe(false);
      }
    }
  });
});

describe('defaultRouteWaypoints escalation (direct route through a part)', () => {
  it('lifts a low direct run over the deck when a box blocks it, then detours', () => {
    // Two ports at deck-ish height facing each other → normally a direct route.
    const start = pose(-1, 0.4, 0, [1, 0, 0]);
    const end = pose(1, 0.4, 0, [-1, 0, 0]);
    const blocker = box('mid', [-0.1, 0, -0.1], [0.1, 0.6, 0.1]); // tall part in the way
    const noObstacle = defaultRouteWaypoints({
      start,
      end,
      minBendRadius: 0.03,
      leadOut: 0.06,
      deckHeight: 0.35,
    });
    expect(noObstacle).toEqual([]); // sanity: direct without the blocker
    const wps = defaultRouteWaypoints({
      start,
      end,
      minBendRadius: 0.03,
      leadOut: 0.06,
      deckHeight: 0.35,
      obstacles: [blocker],
      tubeRadius: 0.005,
    });
    // Escalated to a dogleg (up + ≥2 detour corners + down): the deck itself
    // (max(0.35, tip 0.4 + minSeg 0.06) = 0.46) is still inside the 0.6 m
    // blocker's span, so the clearance comes from the XZ detour.
    expect(wps.length).toBeGreaterThanOrEqual(4);
    const deckY = wps[0][1];
    expect(deckY).toBeCloseTo(0.46, 6);
    const path = polyline([[-0.94, 0.4, 0], ...wps, [0.94, 0.4, 0]]);
    let clean = true;
    for (let i = 0; i < path.length - 1 && clean; i++) {
      clean = !segmentHitsBox(path[i], path[i + 1], blocker, 0.005);
    }
    expect(clean).toBe(true);
  });
});

describe('detectCollisions', () => {
  const boxes = [box('part1', [-0.1, 0, -0.1], [0.1, 0.3, 0.1])];

  it('flags a tube passing through a part and names it', () => {
    const hits = detectCollisions(
      [
        {
          edgeId: 'e1',
          radius: 0.005,
          points: polyline([[-1, 0.15, 0], [1, 0.15, 0]]),
          endpointNodeIds: ['a', 'b'],
        },
      ],
      boxes,
    );
    expect(hits).toEqual([{ edgeId: 'e1', kind: 'part', otherId: 'part1' }]);
  });

  it("excludes the tube's own endpoint parts", () => {
    const hits = detectCollisions(
      [
        {
          edgeId: 'e1',
          radius: 0.005,
          points: polyline([[-1, 0.15, 0], [1, 0.15, 0]]),
          endpointNodeIds: ['part1', 'b'],
        },
      ],
      boxes,
    );
    expect(hits).toHaveLength(0);
  });

  it('exempts tube pairs that share an endpoint part (manifold convergence)', () => {
    const mk = (edgeId: string, y: number, ends: string[]) => ({
      edgeId,
      radius: 0.011,
      points: polyline([[-1, y, 0], [1, y, 0]]),
      endpointNodeIds: ends,
    });
    // 5 mm apart — would collide, but both terminate on the cascade HX
    expect(
      detectCollisions([mk('a', 0.35, ['hx', 'comp']), mk('b', 0.355, ['txv', 'hx'])], []),
    ).toHaveLength(0);
  });

  it('flags tube-tube contact symmetrically and respects the threshold', () => {
    const mk = (edgeId: string, y: number) => ({
      edgeId,
      radius: 0.011, // 7/8" OD
      points: polyline([[-1, y, 0], [1, y, 0]]),
      endpointNodeIds: [] as string[],
    });
    // 30 mm apart (adjacent decks): clear — 22 mm radii sum + 5 mm slack = 27 mm
    expect(detectCollisions([mk('a', 0.35), mk('b', 0.38)], [])).toHaveLength(0);
    // 20 mm apart: collision, one entry per tube
    const hits = detectCollisions([mk('a', 0.35), mk('b', 0.37)], []);
    expect(hits).toHaveLength(2);
    expect(hits.map((h) => `${h.edgeId}->${h.otherId}`).sort()).toEqual(['a->b', 'b->a']);
    for (const h of hits) expect(h.kind).toBe('tube');
  });
});

describe('segSegDistance', () => {
  it('crossing segments → 0-ish at the crossing gap', () => {
    const d = segSegDistance(
      new Vector3(-1, 0, 0),
      new Vector3(1, 0, 0),
      new Vector3(0, 0.05, -1),
      new Vector3(0, 0.05, 1),
    );
    expect(d).toBeCloseTo(0.05, 6);
  });

  it('parallel segments → lateral gap; degenerate points handled', () => {
    expect(
      segSegDistance(new Vector3(0, 0, 0), new Vector3(1, 0, 0), new Vector3(0, 0.2, 0), new Vector3(1, 0.2, 0)),
    ).toBeCloseTo(0.2, 9);
    expect(
      segSegDistance(new Vector3(0, 0, 0), new Vector3(0, 0, 0), new Vector3(3, 4, 0), new Vector3(3, 4, 0)),
    ).toBeCloseTo(5, 9);
  });
});
