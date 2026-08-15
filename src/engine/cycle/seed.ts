/**
 * Cycle warm-start seeds (v0.7 probe-efficiency change set).
 *
 * A `SystemSeed` is the cycle solver's UNKNOWN VECTOR in physical units, per loop and in
 * `SystemSpec.loops` order: the evaporating/condensing pressures the solver carries as
 * [ln Pe, ln Pc] plus, for a cap-tube loop, its third unknown (the floating suction superheat).
 * See singleStage.ts / cascade.ts for the vector layouts this maps onto.
 *
 * WHY a seed at all: `solveSystem` is robust by construction — it runs mandatory coordinate
 * pre-sweeps (1 single-stage, 2 cascade) to shape a COLD initial guess before Newton, and each
 * sweep costs `n · (grid 9 + up to 20 bisections)` residual evaluations. A caller sweeping a
 * MONOTONE parameter axis re-solves from a few percent away from an already-solved operating point
 * every time, so those pre-sweeps look like pure waste and the seeded Newton converges in a handful
 * of steps.
 *
 * STATUS — INFRASTRUCTURE, NOT WIRED (v0.7 amendment 2). The coupled two-stage search was this seam's
 * first consumer and was UNWIRED the day it landed (2026-08-12) after measurement: that module's
 * run-scoped props memo already makes the cold pre-sweeps nearly free, because the coordinate sweep
 * evaluates a FIXED 9-point grid over the pressure box, identical for all ~30 stage-1 solves, so
 * everything after the first solve is a cache HIT — and the cold Newton trajectories start from that
 * same shaped point and largely repeat too. Seeding deliberately starts each solve somewhere new, so
 * it traded cached work for fresh CoolProp misses: 10–25 % slower on the stage-1-dominated rigs,
 * byte-neutral on all five. Everything here is retained, exercised by `seed.test.ts`, and costs
 * nothing when the parameter is absent (the one unconditional cost is `stashSystemSeed`'s single
 * non-enumerable property assignment per solve — no property evaluations, no arithmetic). The intended
 * next consumer is a speculative-evaluation lane, which needs the solved vector regardless.
 *
 * DETERMINISM: a seed is data, not a schedule — it only moves the Newton START point. Two rules keep
 * the outcome a pure function of the inputs:
 *  - a seeded solve is ACCEPTED only when it converges below SOLVE_TOL; otherwise the ENTIRE cold
 *    path (pre-sweeps included) is rerun and its outcome is the one reported, so worst-case
 *    robustness and every non-convergence verdict are exactly the cold-path verdicts;
 *  - an ABSENT seed changes nothing — no branch, no arithmetic, byte-identical to pre-v0.7 (this is
 *    what keeps the 38 non-coupled goldens frozen).
 * A future caller's seed CHOICE must be deterministic too — a seed picked from wall-clock order, or
 * from whichever speculative solve happened to finish first, would break that even though everything
 * in this module stayed pure.
 *
 * The solved seed rides back on the result as a NON-ENUMERABLE property: `canonicalize()` walks
 * `Object.keys`, so the stash is invisible to the golden fixtures and to `JSON.stringify` — the same
 * device plate/index.ts uses for its flooded-CHF scratch. It is NEVER placed in the result literal
 * (the "post-assign optional result fields" determinism rule).
 */
import type { SystemResult } from '../types';

/** One loop's initial unknowns. `superheat` is meaningful for a CAP-TUBE loop only (a TXV loop's
 *  superheat is a fixed setpoint, not an unknown); it is ignored when the loop has no cap tube. */
export interface SystemSeedLoop {
  /** Evaporating pressure, Pa (the solver's exp(ln Pe)). */
  Pe: number;
  /** Condensing pressure, Pa (the solver's exp(ln Pc)). */
  Pc: number;
  /** Cap-tube floating suction superheat, K. Absent ⇒ the cold default is used. */
  superheat?: number;
}

/** Per-loop initial unknowns, in `SystemSpec.loops` order (single: [loop]; cascade: [low, high]). */
export interface SystemSeed {
  loops: SystemSeedLoop[];
}

const SYSTEM_SEED_KEY = '__cycleSolvedSeed';

/**
 * Attach the solved unknown vector to a SystemResult as a non-enumerable property. Called on every
 * solve that reached an evaluable point, seeded or not (the coupled orchestrator's FIRST solves are
 * cold ones, and their solutions are exactly the seeds the later probes need).
 */
export function stashSystemSeed(result: SystemResult, seed: SystemSeed): void {
  Object.defineProperty(result, SYSTEM_SEED_KEY, {
    value: seed,
    enumerable: false,
    writable: true,
    configurable: true,
  });
}

/** Read a solve's own solved unknowns, or undefined when the solve never evaluated a point. */
export function readSystemSeed(result: SystemResult): SystemSeed | undefined {
  return (result as unknown as Record<string, unknown>)[SYSTEM_SEED_KEY] as SystemSeed | undefined;
}
