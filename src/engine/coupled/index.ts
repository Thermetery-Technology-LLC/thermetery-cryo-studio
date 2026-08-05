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
import { runCoupledForward } from './forward';
import { runCoupledSolveFor } from './solveFor';
import type { CoupledPlateArgs } from './types';

export type { CoupledPlateArgs } from './types';

/** Run a coupled flooded-pool simulation. solveFor present selects the two-stage path; absent retains
 * the one-pass coupled-forward path. */
export function runCoupledPlateSim(
  args: CoupledPlateArgs,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const { input, cycleSpec, commandedChargeKg } = args;
  const spec = input.solveFor;
  if (spec === undefined) {
    return runCoupledForward(input, cycleSpec, commandedChargeKg, props, onProgress);
  }
  return runCoupledSolveFor(args, spec, props, onProgress);
}
