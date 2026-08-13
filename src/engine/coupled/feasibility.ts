import type { SystemResult, SystemSpec } from '../types';
import type { PropsAPI } from '../props/api';
import { COLD_LOOP_INDEX, PC_CEILING_FRACTION, PIN_TOL, STAGE1_ABS_W, STAGE1_CAPACITY_REL } from './constants';
import { SOLVEFOR_POWER_CAP_W } from '../plate';

function hasCode(cyc: SystemResult, code: string): boolean {
  return cyc.warnings.some((w) => w.code === code);
}

/**
 * Any Pc pin is the authoritative monotone capacity boundary: Pc at or above
 * 0.95·Pcrit·(1 − PIN_TOL) is not a soft warning but the cycle-capacity predicate used by stage one.
 * PIN_TOL prevents an ulp-scale flip at that boundary from changing serialized capacity.
 */
function anyPcPinned(cyc: SystemResult, props: PropsAPI): boolean {
  return cyc.loops.some((loop) => loop.Pc >= PC_CEILING_FRACTION * props.Pcrit(loop.refrigerant) * (1 - PIN_TOL));
}

/**
 * Cycle feasibility used by both stage-one search and forward routing.
 *
 * `ok` alone is deliberately insufficient. A LOOSE_CONVERGENCE result can sit just inside the
 * residual acceptance threshold, making the capacity landing depend on CoolProp guess-state history.
 * Rejecting it moves the edge to the sharp clean-root cliff. Pc-pin boundaries are already cleanly
 * converged, so they retain the same boundary. CASCADE_DT_INVERTED is likewise a hard infeasibility.
 */
export function cycleFeasible(cyc: SystemResult, props: PropsAPI): boolean {
  return (
    cyc.ok &&
    !hasCode(cyc, 'LOOSE_CONVERGENCE') &&
    !hasCode(cyc, 'CASCADE_DT_INVERTED') &&
    !anyPcPinned(cyc, props)
  );
}

/** Build the overridden cycle spec with an imposed, flooded cold-loop load. */
export function withImposedLoad(cycleSpec: SystemSpec, Qtotal: number): SystemSpec {
  return {
    ...cycleSpec,
    loops: cycleSpec.loops.map((lp, i) =>
      i === COLD_LOOP_INDEX ? { ...lp, evaporator: { mode: 'imposedLoad', Q: Qtotal, flooded: true } } : lp,
    ),
  };
}

/**
 * Stage-one capacity ceiling: expand upward from the feasible seed, then bisect on the feasible side.
 *
 * Precondition: cycleFeasible is monotone on the seed's hole-free feasible interval
 * [turndownFloor, capacity]. The search must never anchor at zero: below the turndown floor the
 * predicate is non-monotone. An interior LOOSE island would violate this precondition; the
 * LOOSE_CONVERGENCE rejection above removes the observed guess-state-sensitive band.
 */
export function loopCapacity(
  cycFeasibleAt: (Q: number) => boolean,
  Qref: number,
): { x: number; bounded: boolean } {
  let lo = Qref;
  let hi = Math.min(Qref * 2, SOLVEFOR_POWER_CAP_W);
  let hiFeas = cycFeasibleAt(hi);
  while (hiFeas && hi < SOLVEFOR_POWER_CAP_W) {
    lo = hi;
    hi = Math.min(hi * 2, SOLVEFOR_POWER_CAP_W);
    hiFeas = cycFeasibleAt(hi);
  }
  if (hiFeas) return { x: SOLVEFOR_POWER_CAP_W, bounded: false };
  while (hi - lo > Math.max(STAGE1_ABS_W, STAGE1_CAPACITY_REL * hi)) {
    const mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid)) lo = mid;
    else hi = mid;
  }
  return { x: lo, bounded: true };
}

/** Stage-one turndown floor: symmetric downward expansion followed by feasible-side bisection. */
export function turndownFloorOf(cycFeasibleAt: (Q: number) => boolean, Qref: number): number {
  let hi = Qref;
  let lo = Qref * 0.5;
  let loFeas = cycFeasibleAt(lo);
  while (loFeas && lo > STAGE1_ABS_W) {
    hi = lo;
    lo = lo * 0.5;
    loFeas = cycFeasibleAt(lo);
  }
  if (loFeas) return lo;
  while (hi - lo > STAGE1_ABS_W) {
    const mid = 0.5 * (lo + hi);
    if (cycFeasibleAt(mid)) hi = mid;
    else lo = mid;
  }
  return hi;
}
