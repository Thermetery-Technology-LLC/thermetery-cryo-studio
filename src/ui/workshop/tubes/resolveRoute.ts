/**
 * Resolve a stored TubeRoute into a routed RouteGeometry (PLAN-v2 §3.2) — pure,
 * no React. Shared by the tube layer (rendering + writeback) and the inspector
 * (readouts) so both compute the exact same geometry from the same inputs.
 *
 * Endpoints derive from the port poses (never stored); interior waypoints and
 * the gauge come from the TubeRoute. Returns null when the edge's endpoints
 * cannot be resolved (missing part/transform/port), i.e. the tube can't render.
 *
 * Strict SI: meters.
 */
import { Vector3 } from 'three';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import type { PartTransform, TubeRoute } from '../../../store/workshopStore';
import { gaugeById, type TubeGauge } from '../../../domain/workshop/gauges';
import { buildRoute, type RouteGeometry } from './routeMath';
import { edgePorts } from './portPose';
import { leadOutFor } from './tubeParams';

export interface ResolvedRoute {
  geometry: RouteGeometry;
  gauge: TubeGauge;
  /** Interior waypoints as Vector3 (endpoints excluded). */
  waypoints: Vector3[];
}

/**
 * Build the geometry for one edge's route. `gaugeId` falls back to a valid
 * gauge if the stored id is unknown (sanitization should prevent that, but the
 * router must never throw). Returns null when endpoints are unresolvable.
 */
export function resolveRoute(
  edge: PartEdge,
  route: TubeRoute,
  nodeById: ReadonlyMap<string, PartNode>,
  transforms: Readonly<Record<string, PartTransform>>,
): ResolvedRoute | null {
  const ports = edgePorts(edge, nodeById, transforms);
  if (!ports) return null;
  const gauge = gaugeById(route.gaugeId) ?? gaugeById('3/8')!;
  const waypoints = route.waypoints.map((w) => new Vector3(w[0], w[1], w[2]));
  const geometry = buildRoute({
    start: ports.start,
    end: ports.end,
    waypoints,
    minBendRadius: gauge.minBendRadius,
    leadOut: leadOutFor(gauge.minBendRadius),
  });
  return { geometry, gauge, waypoints };
}
