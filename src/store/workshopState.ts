/** Pure Workshop state contracts and design-file sanitization. */
import { gaugeById } from '../domain/workshop/gauges';

export interface PartTransform {
  position: [number, number, number];
  rotationY: number;
}

export interface TubeRoute {
  waypoints: [number, number, number][];
  gaugeId: string;
  autoRouted: boolean;
}

export interface WorkshopSelection {
  kind: 'part' | 'tube' | 'waypoint';
  id: string;
  waypointIndex?: number;
}

/** Transient output-first connection latch; never persisted in a design file. */
export interface PendingPort {
  nodeId: string;
  handle: string;
  isOutput: boolean;
}

export interface WorkshopFileSection {
  transforms: Record<string, PartTransform>;
  routes: Record<string, TubeRoute>;
}

function isVec3(value: unknown): value is [number, number, number] {
  return (
    Array.isArray(value) &&
    value.length === 3 &&
    value.every((component) => typeof component === 'number' && Number.isFinite(component))
  );
}

/** Drop malformed/orphan workshop persistence without seeding live defaults. */
export function sanitizeWorkshop(
  raw: unknown,
  nodeIds: ReadonlySet<string>,
  edgeIds: ReadonlySet<string>,
): WorkshopFileSection {
  const out: WorkshopFileSection = { transforms: {}, routes: {} };
  if (typeof raw !== 'object' || raw === null) return out;
  const workshop = raw as { transforms?: unknown; routes?: unknown };

  if (typeof workshop.transforms === 'object' && workshop.transforms !== null) {
    for (const [id, rawTransform] of Object.entries(
      workshop.transforms as Record<string, unknown>,
    )) {
      if (!nodeIds.has(id)) continue;
      const transform = rawTransform as {
        position?: unknown;
        rotationY?: unknown;
      } | null;
      if (typeof transform !== 'object' || transform === null) continue;
      if (!isVec3(transform.position)) continue;
      if (typeof transform.rotationY !== 'number' || !Number.isFinite(transform.rotationY)) {
        continue;
      }
      out.transforms[id] = {
        position: [transform.position[0], transform.position[1], transform.position[2]],
        rotationY: transform.rotationY,
      };
    }
  }

  if (typeof workshop.routes === 'object' && workshop.routes !== null) {
    for (const [id, rawRoute] of Object.entries(workshop.routes as Record<string, unknown>)) {
      if (!edgeIds.has(id)) continue;
      const route = rawRoute as {
        waypoints?: unknown;
        gaugeId?: unknown;
        autoRouted?: unknown;
      } | null;
      if (typeof route !== 'object' || route === null) continue;
      if (typeof route.gaugeId !== 'string' || gaugeById(route.gaugeId) === undefined) continue;
      if (!Array.isArray(route.waypoints) || !route.waypoints.every(isVec3)) continue;
      const waypoints = (route.waypoints as [number, number, number][]).map(
        (point): [number, number, number] => [point[0], point[1], point[2]],
      );
      out.routes[id] = {
        waypoints,
        gaugeId: route.gaugeId,
        autoRouted:
          typeof route.autoRouted === 'boolean' ? route.autoRouted : waypoints.length === 0,
      };
    }
  }

  return out;
}
