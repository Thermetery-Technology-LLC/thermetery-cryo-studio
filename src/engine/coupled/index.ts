import { assertWebPlateDiscretization } from '../plate/discretization';
/**
 * Public coupled-solver composition root.
 *
 * The deterministic machinery lives in focused modules:
 * - feasibility: cycle predicate and stage-one bracketing;
 * - pool: loop-to-pool mapping, fixed saturation table, and seed resolution;
 * - forward: coupled-forward and final/probe forward execution;
 * - solveFor: the two-stage coupled solve-for orchestration.
 *
 * This module intentionally contains no solver policy beyond selecting the established public mode.
 */
import type { PlateSimResult } from '../types';
import type { PropsAPI } from '../props/api';
import { makeCachedProps } from '../cycle/propsCache';
import { runCoupledForward } from './forward';
import { runCoupledSolveFor } from './solveFor';
import { makeRunCache } from './pool';
import type { CoupledPlateArgs } from './types';

export type { CoupledPlateArgs } from './types';
/**
 * E12γ (R2): the from-cycle resolution disclosure. The native warnings registry
 * (`warnings_registry.cpp`) pins this code {Info} and names `coupled/index.ts` as this side's
 * home, so the module's public face carries it here; it is emitted at the three carryJetSpec
 * sites (`poolMapping.ts`), which is where the resolution happens.
 */
export { JET_FLOW_FROM_CYCLE } from './poolMapping';

/** Run a coupled flooded-pool simulation. solveFor present selects the two-stage path; absent retains
 * the one-pass coupled-forward path. */
export function runCoupledPlateSim(
  args: CoupledPlateArgs,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  assertWebPlateDiscretization(args.input.discretization);
  props = makeCachedProps(props);
  const { input, cycleSpec, commandedChargeKg } = args;
  const spec = input.solveFor;
  const run = makeRunCache(cycleSpec, props);
  if (spec === undefined) {
    return runCoupledForward(input, run, commandedChargeKg, props, onProgress);
  }
  return runCoupledSolveFor(args, spec, run, props, onProgress);
}
