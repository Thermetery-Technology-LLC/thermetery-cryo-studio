/**
 * Tube collision avoidance + detection (v2.1 — supersedes PLAN-v2 §3.4's
 * "collisions out of scope" note; see the amendment in docs/PLAN-v2.md).
 *
 * Two layers, pure geometry (no React/store):
 *
 *  AVOIDANCE — defaultRoute's horizontal traverse detours around part obstacle
 *  boxes in plan view: the first box the traverse pierces contributes its two
 *  corner waypoints on the cheaper side, recursively until clean (bounded
 *  depth). Only AUTO routes ever call this; manual waypoints are the user's.
 *
 *  DETECTION — after routeSync rebuilds every route, sampled polylines are
 *  tested tube-vs-part (segment vs inflated AABB, the tube's own endpoint
 *  parts excluded) and tube-vs-tube (min segment-segment distance vs summed
 *  radii). Hits go to workshopStore.collisions → danger paint + inspector list.
 *  Detection covers what avoidance can't fix: manual routes, risers (their XZ
 *  is pinned to the port, so no detour exists short of moving the part), and
 *  parts dragged into an existing run.
 *
 * Obstacle boxes are conservative: the part footprint's rotated XZ extents
 * (axis-aligned hull of the rotated rectangle) × [0, footprint.height] on the
 * bench. Strict SI: meters.
 */
import type { Vector3 } from 'three';
import type { PartNode } from '../../../store/graphTypes';
import type { PartTransform, TubeCollision } from '../../../store/workshopStore';
import { PART_VISUALS } from '../parts/registry';

/** Clearance kept between an auto-routed tube surface and part boxes, m. */
export const AVOID_CLEARANCE = 0.02;
/** Detection slack beyond geometric touch, m (tighter than AVOID_CLEARANCE so freshly detoured routes never self-flag). */
export const DETECT_CLEARANCE = 0.005;
/** Corners are pushed this far outside the inflated box so detour legs don't graze it. */
const CORNER_EPS = 1e-3;
const T_EPS = 1e-9;
/** Detour recursion bound (obstacles resolved per traverse). */
const MAX_DETOUR_DEPTH = 6;

export interface ObstacleBox {
  nodeId: string;
  min: [number, number, number];
  max: [number, number, number];
}

/** Conservative world AABBs for every placed part (bench-seated, rotation-hulled). */
export function partObstacles(
  nodes: Iterable<PartNode>,
  transforms: Readonly<Record<string, PartTransform>>,
): ObstacleBox[] {
  const out: ObstacleBox[] = [];
  for (const node of nodes) {
    const t = transforms[node.id];
    if (!t) continue;
    const fp = PART_VISUALS[node.data.kind]?.footprint;
    if (!fp) continue;
    const c = Math.abs(Math.cos(t.rotationY));
    const s = Math.abs(Math.sin(t.rotationY));
    const ex = (c * fp.width + s * fp.depth) / 2;
    const ez = (s * fp.width + c * fp.depth) / 2;
    const [x, , z] = t.position;
    out.push({
      nodeId: node.id,
      min: [x - ex, 0, z - ez],
      max: [x + ex, fp.height, z + ez],
    });
  }
  return out;
}

// ---------------------------------------------------------------------------
// Slab intersection tests
// ---------------------------------------------------------------------------

interface Rect {
  minX: number;
  minZ: number;
  maxX: number;
  maxZ: number;
}

export interface PtXZ {
  x: number;
  z: number;
}

/**
 * Entry parameter t of the OPEN segment a→b through the rect's interior, or
 * null. Boundary grazes (zero-thickness overlap) are not hits.
 */
function hitRect(a: PtXZ, b: PtXZ, r: Rect): number | null {
  let t0 = 0;
  let t1 = 1;
  const axes: [number, number, number, number][] = [
    [a.x, b.x - a.x, r.minX, r.maxX],
    [a.z, b.z - a.z, r.minZ, r.maxZ],
  ];
  for (const [o, d, lo, hi] of axes) {
    if (Math.abs(d) < 1e-12) {
      if (o <= lo || o >= hi) return null;
      continue;
    }
    const tA = (lo - o) / d;
    const tB = (hi - o) / d;
    t0 = Math.max(t0, Math.min(tA, tB));
    t1 = Math.min(t1, Math.max(tA, tB));
  }
  return t1 - t0 > T_EPS && t1 > T_EPS && t0 < 1 - T_EPS ? Math.max(t0, 0) : null;
}

/** 3D segment vs AABB (same slab method), inflated by `inflate` on all faces. */
export function segmentHitsBox(
  p: Vector3,
  q: Vector3,
  box: ObstacleBox,
  inflate: number,
): boolean {
  let t0 = 0;
  let t1 = 1;
  const o = [p.x, p.y, p.z];
  const d = [q.x - p.x, q.y - p.y, q.z - p.z];
  for (let i = 0; i < 3; i++) {
    const lo = box.min[i] - inflate;
    const hi = box.max[i] + inflate;
    if (Math.abs(d[i]) < 1e-12) {
      if (o[i] <= lo || o[i] >= hi) return false;
      continue;
    }
    const tA = (lo - o[i]) / d[i];
    const tB = (hi - o[i]) / d[i];
    t0 = Math.max(t0, Math.min(tA, tB));
    t1 = Math.min(t1, Math.max(tA, tB));
  }
  return t1 - t0 > T_EPS && t1 > T_EPS && t0 < 1 - T_EPS;
}

// ---------------------------------------------------------------------------
// Plan-view detour (avoidance)
// ---------------------------------------------------------------------------

function pathLength(pts: PtXZ[]): number {
  let len = 0;
  for (let i = 1; i < pts.length; i++) len += Math.hypot(pts[i].x - pts[i - 1].x, pts[i].z - pts[i - 1].z);
  return len;
}

function detour(a: PtXZ, b: PtXZ, rects: Rect[], depth: number): PtXZ[] | null {
  let first: { t: number; rect: Rect } | null = null;
  for (const rect of rects) {
    const t = hitRect(a, b, rect);
    if (t !== null && (first === null || t < first.t)) first = { t, rect };
  }
  if (first === null) return [];
  if (depth <= 0) return null;

  const g: Rect = {
    minX: first.rect.minX - CORNER_EPS,
    minZ: first.rect.minZ - CORNER_EPS,
    maxX: first.rect.maxX + CORNER_EPS,
    maxZ: first.rect.maxZ + CORNER_EPS,
  };
  const corners: PtXZ[] = [
    { x: g.minX, z: g.minZ },
    { x: g.minX, z: g.maxZ },
    { x: g.maxX, z: g.minZ },
    { x: g.maxX, z: g.maxZ },
  ];
  const dx = b.x - a.x;
  const dz = b.z - a.z;
  const sideOf = (c: PtXZ) => dx * (c.z - a.z) - dz * (c.x - a.x);
  const along = (c: PtXZ) => (c.x - a.x) * dx + (c.z - a.z) * dz;
  const sides = [
    corners.filter((c) => sideOf(c) > 0).sort((p, q) => along(p) - along(q)),
    corners.filter((c) => sideOf(c) <= 0).sort((p, q) => along(p) - along(q)),
  ];

  let best: { len: number; interior: PtXZ[] } | null = null;
  for (const side of sides) {
    if (side.length === 0) continue;
    const pts = [a, ...side, b];
    const interior: PtXZ[] = [];
    let ok = true;
    for (let i = 0; i < pts.length - 1; i++) {
      const sub = detour(pts[i], pts[i + 1], rects, depth - 1);
      if (sub === null) {
        ok = false;
        break;
      }
      if (i > 0) interior.push(pts[i]);
      interior.push(...sub);
    }
    if (!ok) continue;
    const len = pathLength([a, ...interior, b]);
    if (best === null || len < best.len) best = { len, interior };
  }
  return best === null ? null : best.interior;
}

/**
 * Interior XZ waypoints steering the deck traverse a→b around every obstacle
 * whose (inflated) box reaches the deck height. Returns [] when the straight
 * traverse is already clean, and falls back to [] (detection will flag it)
 * when no bounded-depth detour resolves.
 */
export function traverseDetourXZ(
  a: PtXZ,
  b: PtXZ,
  deck: number,
  obstacles: ObstacleBox[],
  tubeRadius: number,
): PtXZ[] {
  const inflate = tubeRadius + AVOID_CLEARANCE;
  const rects: Rect[] = [];
  for (const o of obstacles) {
    if (deck > o.max[1] + inflate || deck < o.min[1] - inflate) continue; // box never reaches this deck
    rects.push({
      minX: o.min[0] - inflate,
      minZ: o.min[2] - inflate,
      maxX: o.max[0] + inflate,
      maxZ: o.max[2] + inflate,
    });
  }
  if (rects.length === 0) return [];
  return detour(a, b, rects, MAX_DETOUR_DEPTH) ?? [];
}

// ---------------------------------------------------------------------------
// Detection
// ---------------------------------------------------------------------------

export interface TubeSample {
  edgeId: string;
  /** Sampled centerline (buildRoute curve points). */
  points: Vector3[];
  /** Tube outer radius, m. */
  radius: number;
  /** The tube's own endpoint parts — excluded from part-collision tests. */
  endpointNodeIds: readonly string[];
}

/** Closest distance between segments p1→q1 and p2→q2 (Ericson §5.1.9). */
export function segSegDistance(p1: Vector3, q1: Vector3, p2: Vector3, q2: Vector3): number {
  const d1x = q1.x - p1.x, d1y = q1.y - p1.y, d1z = q1.z - p1.z;
  const d2x = q2.x - p2.x, d2y = q2.y - p2.y, d2z = q2.z - p2.z;
  const rx = p1.x - p2.x, ry = p1.y - p2.y, rz = p1.z - p2.z;
  const A = d1x * d1x + d1y * d1y + d1z * d1z;
  const E = d2x * d2x + d2y * d2y + d2z * d2z;
  const F = d2x * rx + d2y * ry + d2z * rz;
  let s = 0;
  let t = 0;
  if (A <= 1e-18 && E <= 1e-18) {
    // both degenerate: point-point
  } else if (A <= 1e-18) {
    t = Math.min(1, Math.max(0, F / E));
  } else {
    const C = d1x * rx + d1y * ry + d1z * rz;
    if (E <= 1e-18) {
      s = Math.min(1, Math.max(0, -C / A));
    } else {
      const B = d1x * d2x + d1y * d2y + d1z * d2z;
      const denom = A * E - B * B;
      s = denom > 1e-18 ? Math.min(1, Math.max(0, (B * F - C * E) / denom)) : 0;
      t = (B * s + F) / E;
      if (t < 0) {
        t = 0;
        s = Math.min(1, Math.max(0, -C / A));
      } else if (t > 1) {
        t = 1;
        s = Math.min(1, Math.max(0, (B - C) / A));
      }
    }
  }
  const cx = p1.x + d1x * s - (p2.x + d2x * t);
  const cy = p1.y + d1y * s - (p2.y + d2y * t);
  const cz = p1.z + d1z * s - (p2.z + d2z * t);
  return Math.hypot(cx, cy, cz);
}

/**
 * All tube-part and tube-tube collisions over the sampled routes. Tube pairs
 * report one entry per participant so paint is a per-edge set lookup.
 */
export function detectCollisions(
  tubes: readonly TubeSample[],
  obstacles: readonly ObstacleBox[],
): TubeCollision[] {
  const out: TubeCollision[] = [];

  for (const tube of tubes) {
    const excluded = new Set(tube.endpointNodeIds);
    for (const box of obstacles) {
      if (excluded.has(box.nodeId)) continue;
      const inflate = tube.radius + DETECT_CLEARANCE;
      let hit = false;
      for (let i = 0; i < tube.points.length - 1 && !hit; i++) {
        hit = segmentHitsBox(tube.points[i], tube.points[i + 1], box, inflate);
      }
      if (hit) out.push({ edgeId: tube.edgeId, kind: 'part', otherId: box.nodeId });
    }
  }

  for (let i = 0; i < tubes.length; i++) {
    for (let j = i + 1; j < tubes.length; j++) {
      const a = tubes[i];
      const b = tubes[j];
      // Tubes that share an endpoint part converge on the same manifold by
      // design (e.g. the cascade HX's four ports) — their port-adjacent runs
      // are legitimately close, so the pair is exempt. Mid-run crossings of
      // sibling tubes are already prevented by the per-role deck layering.
      if (a.endpointNodeIds.some((id) => b.endpointNodeIds.includes(id))) continue;
      const threshold = a.radius + b.radius + DETECT_CLEARANCE;
      let collided = false;
      for (let m = 0; m < a.points.length - 1 && !collided; m++) {
        for (let n = 0; n < b.points.length - 1 && !collided; n++) {
          collided =
            segSegDistance(a.points[m], a.points[m + 1], b.points[n], b.points[n + 1]) < threshold;
        }
      }
      if (collided) {
        out.push({ edgeId: a.edgeId, kind: 'tube', otherId: b.edgeId });
        out.push({ edgeId: b.edgeId, kind: 'tube', otherId: a.edgeId });
      }
    }
  }
  return out;
}
