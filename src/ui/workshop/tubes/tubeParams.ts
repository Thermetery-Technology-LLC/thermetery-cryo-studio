/**
 * Shared tube-routing parameters (PLAN-v2 §2.4) — pure, no React.
 *
 * The mandatory straight lead-out length every port enforces before the first
 * fillet is `max(2·minBendRadius, 30 mm)`; keeping it in one place means the
 * router, the auto-router, the writeback path, and the inspector all agree.
 *
 * Strict SI: meters.
 */

/** Absolute lead-out floor, m (§2.4). */
export const MIN_LEAD_OUT = 0.03; // 30 mm

/** Mandatory straight lead-out at a port for a gauge of given min bend radius, m. */
export function leadOutFor(minBendRadius: number): number {
  return Math.max(2 * minBendRadius, MIN_LEAD_OUT);
}
