/**
 * Re-route + engine-writeback pass over every routed edge (PLAN-v2 §3.3
 * "regenerated on part move while autoRouted", §3.5 writeback). Extracted from
 * TubesLayer's transforms-change effect so the decision logic is unit-testable
 * without React/R3F.
 *
 * For each edge with a stored route:
 *   - autoRouted: regenerate the default dogleg for the current port poses and
 *     commit it to the workshop store when it moved.
 *   - manual (autoRouted=false): keep the authored interior waypoints — but the
 *     endpoints still re-derive from the (possibly moved) port poses, so the
 *     developed geometry changes on a part move exactly like the drawn tube.
 *   - EITHER WAY, the engine LineSpec is refreshed via the debounced writeback
 *     whenever the freshly derived spec differs from `edge.data.line`. Skipping
 *     equal specs is load-bearing twice over:
 *       1. It stops the perpetual loop: an unconditional schedule → debounced
 *          setEdgeLine (new `edges` identity + cycleStale re-flag) → effect
 *          re-run → schedule … at the debounce period, forever.
 *       2. It keeps manual routes honest: they too must write back after a part
 *          move (the drawn tube re-terminates; the engine must follow), which
 *          the old auto-only pass silently skipped.
 *     When the derived spec already matches, any pending debounced write for
 *     the edge is cancelled (e.g. a part moved away and back within the
 *     debounce window) so a stale intermediate value can never land.
 *
 * Strict SI: meters, radians.
 */
import { Vector3 } from 'three';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import type { PartTransform, TubeCollision, TubeRoute } from '../../../store/workshopStore';
import { edgePorts } from './portPose';
import { defaultRouteWaypoints } from './defaultRoute';
import { assignDeckHeights } from './deckHeights';
import { detectCollisions, partObstacles, type TubeSample } from './collision';
import { buildRoute } from './routeMath';
import { gaugeById } from '../../../domain/workshop/gauges';
import { leadOutFor } from './tubeParams';
import { deriveLineSpec, lineSpecEquals, type RouteWriteback } from './writeback';

export interface RouteSyncArgs {
  edges: readonly PartEdge[];
  routes: Readonly<Record<string, TubeRoute>>;
  nodeById: ReadonlyMap<string, PartNode>;
  transforms: Readonly<Record<string, PartTransform>>;
  /** Commit regenerated auto-route waypoints to the workshop store. */
  setRoute: (edgeId: string, r: TubeRoute) => void;
  /** Shared debounced route→engine writeback. */
  writeback: RouteWriteback;
  /**
   * Receive the collision list detected over the freshly built geometries
   * (v2.1). The store action no-ops on structural equality, so calling it on
   * every pass cannot loop the effect.
   */
  setCollisions?: (collisions: TubeCollision[]) => void;
}

/** Centerline sample count for detection: ~3 cm spacing, bounded. */
function sampleCount(developedLength: number): number {
  return Math.min(120, Math.max(16, Math.round(developedLength / 0.03)));
}

export function syncRoutesToEngine({
  edges,
  routes,
  nodeById,
  transforms,
  setRoute,
  writeback,
  setCollisions,
}: RouteSyncArgs): void {
  // Per-edge tube-deck heights, layered by segment role + loop so auto-routes
  // never intersect where they cross in plan view (see deckHeights.ts).
  const decks = assignDeckHeights([...nodeById.values()], edges);
  // Part obstacle boxes (v2.1): auto-routes detour around them; every built
  // geometry is collision-tested against them afterwards.
  const obstacles = partObstacles(nodeById.values(), transforms);
  const samples: TubeSample[] = [];
  for (const edge of edges) {
    const route = routes[edge.id];
    if (!route) continue;
    const ports = edgePorts(edge, nodeById, transforms);
    if (!ports) continue;
    const gauge = gaugeById(route.gaugeId) ?? gaugeById('3/8')!;

    let wps = route.waypoints;
    if (route.autoRouted) {
      wps = defaultRouteWaypoints({
        start: ports.start,
        end: ports.end,
        minBendRadius: gauge.minBendRadius,
        leadOut: leadOutFor(gauge.minBendRadius),
        deckHeight: decks[edge.id],
        // A tube may legitimately hug its own two parts at the ports.
        obstacles: obstacles.filter((o) => o.nodeId !== edge.source && o.nodeId !== edge.target),
        tubeRadius: gauge.od / 2,
      });
      const changed =
        wps.length !== route.waypoints.length ||
        wps.some(
          (w, i) =>
            Math.abs(w[0] - route.waypoints[i][0]) > 1e-6 ||
            Math.abs(w[1] - route.waypoints[i][1]) > 1e-6 ||
            Math.abs(w[2] - route.waypoints[i][2]) > 1e-6,
        );
      if (changed) {
        setRoute(edge.id, { ...route, waypoints: wps });
      }
    }

    const geom = buildRoute({
      start: ports.start,
      end: ports.end,
      waypoints: wps.map((w) => new Vector3(w[0], w[1], w[2])),
      minBendRadius: gauge.minBendRadius,
      leadOut: leadOutFor(gauge.minBendRadius),
    });
    if (lineSpecEquals(deriveLineSpec(geom, gauge), edge.data?.line)) {
      writeback.cancel(edge.id); // converged — drop any pending stale write
    } else {
      writeback.schedule(edge.id, geom, gauge);
    }

    samples.push({
      edgeId: edge.id,
      points: geom.curve.getPoints(sampleCount(geom.developedLength)),
      radius: gauge.od / 2,
      endpointNodeIds: [edge.source, edge.target],
    });
  }

  setCollisions?.(detectCollisions(samples, obstacles));
}
