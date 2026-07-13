/**
 * Pure tube-interaction policy shared by the R3F adapter and direct tests.
 * Picking, pointer capture, transient drag rendering, and store lookup remain
 * in TubesLayer; this module owns deterministic decisions and route edits.
 */
import type { Connection } from '@xyflow/react';
import { Vector3 } from 'three';
import type {
  PendingPort,
  TubeRoute,
  WorkshopSelection,
} from '../../../store/workshopState';

export type { PendingPort } from '../../../store/workshopState';

export interface PortClickTransition {
  pending: PendingPort | null;
  connection: Connection | null;
}

/** Tube Inspector owns both a whole-tube and an interior-waypoint selection. */
export function selectedTubeEdgeId(selected: WorkshopSelection | null): string | null {
  return selected?.kind === 'tube' || selected?.kind === 'waypoint' ? selected.id : null;
}

/** Output-first latch followed by a normalized output → input connection. */
export function portClickTransition(
  pending: PendingPort | null,
  clicked: PendingPort,
): PortClickTransition {
  if (pending === null) {
    return clicked.isOutput
      ? { pending: clicked, connection: null }
      : { pending: null, connection: null };
  }
  if (clicked.nodeId === pending.nodeId) return { pending: null, connection: null };
  if (pending.isOutput && !clicked.isOutput) {
    return {
      pending: null,
      connection: {
        source: pending.nodeId,
        sourceHandle: pending.handle,
        target: clicked.nodeId,
        targetHandle: clicked.handle,
      },
    };
  }
  if (!pending.isOutput && clicked.isOutput) {
    return {
      pending: null,
      connection: {
        source: clicked.nodeId,
        sourceHandle: clicked.handle,
        target: pending.nodeId,
        targetHandle: pending.handle,
      },
    };
  }
  return { pending: null, connection: null };
}

function closestOnSegment(
  point: Vector3,
  start: Vector3,
  end: Vector3,
): { point: Vector3; distanceSquared: number } {
  const segment = end.clone().sub(start);
  const lengthSquared = segment.lengthSq();
  const t =
    lengthSquared > 0
      ? Math.max(0, Math.min(1, point.clone().sub(start).dot(segment) / lengthSquared))
      : 0;
  const closest = start.clone().addScaledVector(segment, t);
  return { point: closest, distanceSquared: closest.distanceToSquared(point) };
}

/**
 * Insert at the nearest segment of [startTip, ...waypoints, endTip]. Strict
 * less-than keeps the first segment when two segments are equally near.
 */
export function insertionIndexForHit(
  hit: Vector3,
  startTip: Vector3,
  endTip: Vector3,
  waypoints: readonly Vector3[],
): { index: number; point: Vector3 } {
  const polyline = [startTip, ...waypoints, endTip];
  let best = { index: 0, point: hit.clone(), distanceSquared: Infinity };
  for (let segment = 0; segment < polyline.length - 1; segment++) {
    const candidate = closestOnSegment(hit, polyline[segment], polyline[segment + 1]);
    if (candidate.distanceSquared < best.distanceSquared) {
      best = { index: segment, ...candidate };
    }
  }
  return { index: best.index, point: best.point };
}

export type RouteEditSelection =
  | { kind: 'unchanged' }
  | { kind: 'tube' }
  | { kind: 'waypoint'; waypointIndex: number };

export interface RouteEdit {
  route: TubeRoute;
  select: RouteEditSelection;
}

type Point3 = Pick<Vector3, 'x' | 'y' | 'z'>;

function tuple(point: Point3): [number, number, number] {
  return [point.x, point.y, point.z];
}

export function commitWaypointsEdit(
  route: TubeRoute,
  waypoints: readonly Point3[],
): RouteEdit {
  return {
    route: { ...route, waypoints: waypoints.map(tuple), autoRouted: false },
    select: { kind: 'unchanged' },
  };
}

export function insertWaypointEdit(
  route: TubeRoute,
  index: number,
  point: Point3,
): RouteEdit {
  const waypoints = route.waypoints.map(
    (waypoint): [number, number, number] => [waypoint[0], waypoint[1], waypoint[2]],
  );
  waypoints.splice(index, 0, tuple(point));
  return {
    route: { ...route, waypoints, autoRouted: false },
    select: { kind: 'waypoint', waypointIndex: index },
  };
}

export function removeWaypointEdit(route: TubeRoute, index: number): RouteEdit {
  return {
    route: {
      ...route,
      waypoints: route.waypoints
        .filter((_, waypointIndex) => waypointIndex !== index)
        .map((waypoint): [number, number, number] => [waypoint[0], waypoint[1], waypoint[2]]),
      autoRouted: false,
    },
    select: { kind: 'tube' },
  };
}

export interface RouteEditAdapter {
  setRoute(edgeId: string, route: TubeRoute): void;
  select(selection: {
    kind: 'tube' | 'waypoint';
    id: string;
    waypointIndex?: number;
  }): void;
  scheduleWriteback(edgeId: string): void;
}

/** Apply one route edit in the load-bearing store → selection → reread/schedule order. */
export function applyRouteEdit(edgeId: string, edit: RouteEdit, adapter: RouteEditAdapter): void {
  adapter.setRoute(edgeId, edit.route);
  if (edit.select.kind === 'tube') adapter.select({ kind: 'tube', id: edgeId });
  else if (edit.select.kind === 'waypoint') {
    adapter.select({
      kind: 'waypoint',
      id: edgeId,
      waypointIndex: edit.select.waypointIndex,
    });
  }
  adapter.scheduleWriteback(edgeId);
}
