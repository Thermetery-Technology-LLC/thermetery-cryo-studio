/**
 * Assembly of LoopResult / SystemResult from solved cycle states, including
 * convergence bookkeeping and warning aggregation.
 */
import type { LoopResult, LoopSpec, SimWarning, SystemResult } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { buildStatePoints, type CycleCore } from './loopModel';
import { computeCharge } from './charge';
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

  // Liquid-line flash detection — decoration time only (PLAN-v2 §1.2 step 6):
  // flash gas forms when h3 exceeds the saturated-liquid enthalpy at the line
  // exit pressure P3' = Pc − ΔP_liq.
  let liquidLineFlash = false;
  if (core.lineDrops && core.lineDrops.liquid > 0) {
    try {
      const hSatExit = props.props(
        'H',
        'P',
        core.Pc - core.lineDrops.liquid,
        'Q',
        0,
        spec.refrigerant,
      );
      liquidLineFlash = core.h3 > hSatExit;
    } catch (e) {
      if (!(e instanceof PropsError)) throw e;
    }
  }

  const warnings = loopWarnings({
    Pe: core.Pe,
    Pc: core.Pc,
    pressureRatio: core.pressureRatio,
    dischargeT: T2,
    Pcrit,
    isCaptube: opts.isCaptube,
    shPinnedLow: opts.shPinnedLow,
    shPinnedHigh: opts.shPinnedHigh,
    lineDrops: core.lineDrops,
    liquidLineFlash,
    viscosityFallback: core.viscosityFallback,
  });

  const result: LoopResult = {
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

  // lineDrops/P1/P2/TevapOut present iff the spec had active lines
  // (core.lineDrops is set exactly then), so v1 / zero-length-line results
  // stay byte-identical. TevapOut lets the UI paint the real suction-line
  // gradient TevapOut → T1 (Te + suctionSuperheat reconstructs T1, not this).
  if (core.lineDrops) {
    result.lineDrops = core.lineDrops;
    result.P1 = core.P1;
    result.P2 = core.P2;
    result.TevapOut = core.TevapOut;
  }

  // Charge inventory — once, at the solved point, iff any line/volume given.
  const l = spec.lines;
  const hasActiveLine =
    !!l && [l.suction, l.discharge, l.liquid, l.twoPhase].some((s) => !!s && s.length > 0);
  const v = spec.volumes;
  const hasVolume = !!v && ((v.condenser ?? 0) > 0 || (v.evaporator ?? 0) > 0);
  if (hasActiveLine || hasVolume) {
    result.charge = computeCharge(props, spec.refrigerant, spec, {
      Pe: core.Pe,
      Pc: core.Pc,
      P1: core.P1,
      P2: core.P2,
      hEvapOut: core.hEvapOut,
      h1: core.h1,
      h2: core.h2,
      T3: core.T3,
      h3: core.h3,
      h4: core.h4,
      dpLiquid: core.lineDrops?.liquid ?? 0,
      dpTwoPhase: core.lineDrops?.twoPhase ?? 0,
    });
  }

  return result;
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
