/**
 * Assembly of LoopResult / SystemResult from solved cycle states, including
 * convergence bookkeeping and warning aggregation.
 */
import type { LoopResult, LoopSpec, SimWarning, SystemResult } from '../types';
import type { PropsAPI } from '../props/api';
import { buildStatePoints, type CycleCore } from './loopModel';
import { loopWarnings } from './warnings';
import { OK_RESIDUAL, SOLVE_TOL } from './constants';
import type { SolveOutcome } from './solverUtils';

export interface LoopBuildOpts {
  isCascadeLow: boolean;
  isCaptube: boolean;
  shPinnedLow: boolean;
  shPinnedHigh: boolean;
}

export function buildLoopResult(
  props: PropsAPI,
  spec: LoopSpec,
  core: CycleCore,
  opts: LoopBuildOpts,
): LoopResult {
  const Pcrit = props.Pcrit(spec.refrigerant);
  const { points, T2 } = buildStatePoints(
    props,
    spec.refrigerant,
    core,
    opts.isCascadeLow ? 'Cascade HX outlet (liquid)' : 'Condenser outlet',
  );
  const warnings = loopWarnings({
    Pe: core.Pe,
    Pc: core.Pc,
    pressureRatio: core.pressureRatio,
    dischargeT: T2,
    Pcrit,
    isCaptube: opts.isCaptube,
    shPinnedLow: opts.shPinnedLow,
    shPinnedHigh: opts.shPinnedHigh,
  });

  return {
    loopId: spec.id,
    refrigerant: spec.refrigerant,
    Pe: core.Pe,
    Pc: core.Pc,
    Te: core.TdewE,
    Tc: core.TdewC,
    massFlow: core.mdot,
    Qevap: core.Qevap,
    Qcond: core.Qcond,
    Wcomp: core.Wcomp,
    COP: core.Wcomp > 0 ? core.Qevap / core.Wcomp : 0,
    pressureRatio: core.pressureRatio,
    dischargeT: T2,
    suctionSuperheat: core.T1 - core.TdewE,
    subcooling: core.TbubbleC - core.T3,
    statePoints: points,
    warnings,
  };
}

export interface SystemBuildArgs {
  loops: LoopResult[];
  outcome: SolveOutcome;
  cascadeQ?: number;
  extraSystemWarnings?: SimWarning[];
}

export function buildSystemResult(args: SystemBuildArgs): SystemResult {
  const { loops, outcome } = args;
  const warnings: SimWarning[] = [];
  let ok = true;
  let error: string | undefined;

  if (outcome.norm >= OK_RESIDUAL || loops.length === 0) {
    ok = false;
    error = `Solver did not converge: max scaled residual ${outcome.norm.toExponential(2)} after ${outcome.iterations} iterations`;
    warnings.push({ code: 'NO_CONVERGENCE', severity: 'critical', message: error });
  } else if (outcome.norm >= SOLVE_TOL) {
    warnings.push({
      code: 'LOOSE_CONVERGENCE',
      severity: 'warning',
      message: `Solver stopped with max scaled residual ${outcome.norm.toExponential(2)} (target ${SOLVE_TOL.toExponential(0)}); results are approximate`,
    });
  }

  for (const w of args.extraSystemWarnings ?? []) warnings.push(w);
  // Aggregate loop warnings so a system-level consumer misses nothing.
  for (const loop of loops) {
    for (const w of loop.warnings) {
      warnings.push({ ...w, message: `Loop '${loop.loopId}': ${w.message}` });
    }
  }

  const netCapacity = loops.length > 0 ? loops[0].Qevap : 0;
  const Wtot = loops.reduce((acc, l) => acc + l.Wcomp, 0);

  const result: SystemResult = {
    ok,
    loops,
    netCapacity,
    systemCOP: Wtot > 0 ? netCapacity / Wtot : 0,
    iterations: outcome.iterations,
    residual: outcome.norm,
    warnings,
  };
  if (args.cascadeQ !== undefined) result.cascadeQ = args.cascadeQ;
  if (error !== undefined) result.error = error;
  return result;
}

/** Result when no evaluable state was ever found inside the pressure bounds. */
export function noEvalResult(outcome: SolveOutcome): SystemResult {
  const msg =
    'No evaluable cycle state found within the pressure bounds — check refrigerant choice and component parameters';
  return {
    ok: false,
    loops: [],
    netCapacity: 0,
    systemCOP: 0,
    iterations: outcome.iterations,
    residual: Number.POSITIVE_INFINITY,
    warnings: [{ code: 'NO_CONVERGENCE', severity: 'critical', message: msg }],
    error: msg,
  };
}

/** Result for hard failures (bad spec, unknown fluid, internal props error). */
export function errorResult(message: string, code: string): SystemResult {
  return {
    ok: false,
    loops: [],
    netCapacity: 0,
    systemCOP: 0,
    iterations: 0,
    residual: Number.POSITIVE_INFINITY,
    warnings: [{ code, severity: 'critical', message }],
    error: message,
  };
}
