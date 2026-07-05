/**
 * Port world-pose derivation (PLAN-v2 §2.4, §3.1) — pure geometry, no React.
 *
 * A tube's endpoints are never stored: they always derive from the port poses
 * of the parts it connects. The world pose is `part transform × local anchor`
 * (the part transform is a translation plus a rotation about the vertical Y
 * axis, per PartTransform), so this module composes a PartTransform with a
 * PortAnchor into a world-space PortPose that buildRoute() consumes.
 *
 * Strict SI: meters, radians.
 */
import { Vector3 } from 'three';
import type { PortAnchor } from '../parts/ports';
import { portAnchor } from '../parts/ports';
import type { PartTransform } from '../../../store/workshopStore';
import type { PartEdge, PartKind, PartNode } from '../../../store/graphTypes';
import type { PortPose } from './routeMath';

/** Rotate a local vector about the vertical Y axis by `rotationY` (rad), into a fresh Vector3. */
function rotateY(v: Vector3, rotationY: number): Vector3 {
  const c = Math.cos(rotationY);
  const s = Math.sin(rotationY);
  // Right-handed rotation about +Y: x' = x·c + z·s, z' = −x·s + z·c.
  return new Vector3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

/**
 * World pose of a single port anchor placed by a part transform: position is
 * the transform origin plus the Y-rotated local anchor position; direction is
 * the Y-rotated (normalized) outward anchor direction.
 */
export function anchorWorldPose(anchor: PortAnchor, t: PartTransform): PortPose {
  const rotPos = rotateY(anchor.pos, t.rotationY);
  const position = new Vector3(
    t.position[0] + rotPos.x,
    t.position[1] + rotPos.y,
    t.position[2] + rotPos.z,
  );
  const direction = rotateY(anchor.dir, t.rotationY).normalize();
  return { position, direction };
}

/**
 * World pose of a named port on a placed part, or undefined when the part kind
 * has no such port id (defensive — the graph compiler already validates handle
 * ids, so this only guards against stale/edge-case data).
 */
export function portWorldPose(
  kind: PartKind,
  portId: string,
  t: PartTransform,
): PortPose | undefined {
  const a = portAnchor(kind, portId);
  return a ? anchorWorldPose(a, t) : undefined;
}

/** The two world poses of a tube edge (source `out`-side port → target `in`-side port). */
export interface EdgePorts {
  start: PortPose;
  end: PortPose;
}

/**
 * Resolve an edge's endpoint poses from the part transforms and port anchors.
 * Returns undefined when either endpoint part/transform/port is missing (the
 * tube then has nothing to render). `sourceHandle`/`targetHandle` fall back to
 * the plain `out`/`in` ids, mirroring the graph compiler's convention.
 */
export function edgePorts(
  edge: PartEdge,
  nodeById: ReadonlyMap<string, PartNode>,
  transforms: Readonly<Record<string, PartTransform>>,
): EdgePorts | undefined {
  const src = nodeById.get(edge.source);
  const tgt = nodeById.get(edge.target);
  if (!src || !tgt) return undefined;
  const srcT = transforms[edge.source];
  const tgtT = transforms[edge.target];
  if (!srcT || !tgtT) return undefined;
  const start = portWorldPose(src.data.kind, edge.sourceHandle ?? 'out', srcT);
  const end = portWorldPose(tgt.data.kind, edge.targetHandle ?? 'in', tgtT);
  if (!start || !end) return undefined;
  return { start, end };
}
