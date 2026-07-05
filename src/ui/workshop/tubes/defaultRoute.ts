/**
 * Auto-router: a tidy axis-aligned default tube route (PLAN-v2 §3.3) — pure
 * geometry, no React.
 *
 * Given the two port poses, produce the INTERIOR waypoints of a clean dogleg
 * that leaves each port along its lead-out, rises to a standard tube-deck
 * height, runs horizontally across the bench, then drops to the other port.
 * buildRoute() adds the mandatory lead-outs and rounds every corner with a
 * fillet, so this module only emits the corner vertices.
 *
 * Design rules (spec §3.3):
 *  - waypoints sit at a fixed deck height above the bench so tubes clear the
 *    parts and run at a consistent level;
 *  - the run is axis-aligned (vertical risers + one horizontal traverse) — one
 *    or two elbows;
 *  - every straight segment is kept ≥ 2× the 90° fillet setback (= 2·r) so the
 *    fillets never collide and the route reports no min-bend violations;
 *  - when the ports are too close for a full dogleg to satisfy that, the route
 *    degrades gracefully (fewer waypoints, ultimately a direct lead-out-to-
 *    lead-out line) rather than emitting a cramped, violating path.
 *
 * `autoRouted` routes are regenerated on every endpoint-part move; a manual
 * edit clears the flag and freezes the waypoints (handled by the caller).
 *
 * Strict SI: meters.
 */
import { Vector3 } from 'three';
import type { PortPose } from './routeMath';
import { segmentHitsBox, traverseDetourXZ, AVOID_CLEARANCE, type ObstacleBox } from './collision';

/** Standard tube-deck height above the bench plane, m (routes run at this Y). */
export const DECK_HEIGHT = 0.35;

export interface DefaultRouteInput {
  start: PortPose;
  end: PortPose;
  /** Gauge minimum centerline bend radius, m — sets the segment-length floor. */
  minBendRadius: number;
  /** Mandatory straight lead-out at each port, m (§2.4). */
  leadOut: number;
  /**
   * Tube-deck height for THIS route, m. Callers layer routes in z (one deck
   * per segment role + loop — see deckHeights.ts) so plan-view crossings never
   * intersect in 3D. Default: the legacy shared DECK_HEIGHT.
   */
  deckHeight?: number;
  /**
   * Part obstacle boxes to route around (v2.1 avoidance — the caller excludes
   * this tube's own two endpoint parts). Direct low routes that would pierce a
   * box escalate to a deck dogleg; the dogleg's traverse then detours in plan
   * view around every box tall enough to reach its deck.
   */
  obstacles?: ObstacleBox[];
  /** Tube outer radius, m — sets the avoidance inflation with AVOID_CLEARANCE. */
  tubeRadius?: number;
}

/** Lead-out tip: the point the mandatory straight lead-out reaches from a port. */
function leadOutTip(pose: PortPose, leadOut: number): Vector3 {
  return pose.position.clone().addScaledVector(pose.direction.clone().normalize(), leadOut);
}

/**
 * Interior waypoints for the default dogleg. Endpoints are NOT included (they
 * derive from the port poses); the returned points are what TubeRoute.waypoints
 * stores. May be empty (direct route) when both ports already sit near the deck.
 *
 * Cases:
 *  - both lead-out tips already at/near deck height ⇒ no lift needed, direct
 *    lead-out-to-lead-out route ([]) — buildRoute still fillets the corners;
 *  - a real lift is worthwhile and the tips are horizontally apart ⇒ two-elbow
 *    dogleg (up · traverse · down) at the deck;
 *  - the tips sit nearly on top of each other (tiny horizontal separation) ⇒ a
 *    single mid lift waypoint, avoiding a zero-length traverse / 180° hairpin.
 */
export function defaultRouteWaypoints(input: DefaultRouteInput): [number, number, number][] {
  const { start, end, minBendRadius, leadOut } = input;
  const deckHeight = input.deckHeight ?? DECK_HEIGHT;
  const obstacles = input.obstacles ?? [];
  const tubeRadius = input.tubeRadius ?? 0;
  // Minimum straight-segment length so a 90° fillet (setback = r) fits twice over.
  const minSeg = 2 * minBendRadius;

  const a = leadOutTip(start, leadOut); // start lead-out tip
  const b = leadOutTip(end, leadOut); // end lead-out tip

  // Route over the deck only when it buys clearance: at least one lead-out tip
  // must sit a full riser below the deck (otherwise a straight tube between two
  // already-elevated ports is fine and a forced dogleg is just clutter)…
  let needsLift = a.y < deckHeight - minSeg || b.y < deckHeight - minSeg;
  // …UNLESS the direct low run would pierce a part box — then escalate to the
  // deck dogleg, whose traverse can detour (v2.1 avoidance).
  if (!needsLift && obstacles.length > 0) {
    const inflate = tubeRadius + AVOID_CLEARANCE;
    needsLift = obstacles.some((o) => segmentHitsBox(a, b, o, inflate));
  }
  if (!needsLift) return [];

  // Deck sits at the assigned height, but never less than a full riser above the
  // higher tip so both vertical segments can carry their fillets.
  const deck = Math.max(deckHeight, a.y + minSeg, b.y + minSeg);

  // Horizontal separation of the two risers (the traverse length at deck level).
  const traverse = Math.hypot(b.x - a.x, b.z - a.z);
  if (traverse < minSeg) {
    // Tips nearly vertically aligned — a single lift avoids a hairpin traverse.
    return [[(a.x + b.x) / 2, deck, (a.z + b.z) / 2]];
  }

  // Full two-elbow dogleg: up to deck, traverse, down to the far lead-out tip —
  // with the traverse steered around any part box tall enough to reach this
  // deck (corner waypoints on the cheaper side; see collision.ts).
  const corners = traverseDetourXZ(
    { x: a.x, z: a.z },
    { x: b.x, z: b.z },
    deck,
    obstacles,
    tubeRadius,
  );
  const up: [number, number, number] = [a.x, deck, a.z];
  const down: [number, number, number] = [b.x, deck, b.z];
  return [up, ...corners.map((c): [number, number, number] => [c.x, deck, c.z]), down];
}
