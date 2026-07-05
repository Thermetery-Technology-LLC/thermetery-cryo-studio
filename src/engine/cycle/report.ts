/**
 * Assembly of LoopResult / SystemResult from solved cycle states, including
 * convergence bookkeeping and warning aggregation.
 */
import type { LineSpec, LoopResult, LoopSpec, SimWarning, SystemResult } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { buildStatePoints, type CycleCore } from './loopModel';
import { compressorFlow } from './compressor';
import { marchLine } from './lineSegments';
import { computeCharge, type SegmentMarches } from './charge';
import { loopWarnings } from './warnings';
import { OK_RESIDUAL, SAT_EPS_K, SOLVE_TOL } from './constants';
import type { SolveOutcome } from './solverUtils';

// ---------------------------------------------------------------------------
// Distributed-line profile/charge decoration (M11.3) — decoration-time ONLY.
// Runs marchLine ONCE per segmented role at the CONVERGED state, mirroring the
// exact inlet constructions the loopModel.ts splice sites use in pass 2. These
// constants MIRROR loopModel.ts's private consts (kept in sync by S2's
// byte-identity coverage; loopModel is [O]-frozen so they can't be exported).
// ---------------------------------------------------------------------------
const SUCTION_P1_FLOOR = 0.6;
const VAPOR_MU_FALLBACK = 12e-6;
const LIQUID_MU_FALLBACK = 200e-6;

/** A line participates only when it has developed length (LineSpec contract). */
function activeLine(line: LineSpec | undefined): LineSpec | undefined {
  return line && line.length > 0 ? line : undefined;
}

/**
 * Run marchLine once per segmented role at the converged `core`, reconstructing
 * each role's inlet exactly as the loopModel pass-2 splice site does (same
 * property keys, same fallback constants, same mdot anchor). Returns the marches
 * keyed by role for the profile attach + charge hand-off. Roles without
 * `segments` are absent from the result ⇒ zero new marchLine calls, so a loop
 * with no segmented line does no extra work and stays byte-identical.
 */
function marchSegmentedRoles(
  props: PropsAPI,
  spec: LoopSpec,
  core: CycleCore,
): SegmentMarches {
  const out: SegmentMarches = {};
  const lines = spec.lines;
  if (!lines) return out;

  const fluid = spec.refrigerant;
  const comp = spec.compressor;
  const { Pe, Pc } = core;

  // PropsError-guarded viscosity, mirroring loopModel's private `mu()` helper
  // (decoration only — warnings already came from core.viscosityFallback, so we
  // do not re-flag; we only need the identical fallback value for a float-equal
  // inlet μ).
  const muOr = (
    fallback: number,
    n1: string,
    v1: number,
    n2: string,
    v2: number,
  ): number => {
    try {
      return props.props('V', n1, v1, n2, v2, fluid);
    } catch (e) {
      if (e instanceof PropsError) return fallback;
      throw e;
    }
  };

  const suction = activeLine(lines.suction);
  const discharge = activeLine(lines.discharge);
  const liquid = activeLine(lines.liquid);
  const twoPhase = activeLine(lines.twoPhase);

  // mdot⁰ (pass-1 compressor flow at ΔP = 0) drives the suction/discharge march
  // exactly as pass 2 does; it needs rhoEo, so compute the evaporator-outlet
  // state up front when any vapor-role march is required.
  const needMdot0 =
    !!suction?.segments?.length || !!discharge?.segments?.length;
  let rhoEo = core.rho1;
  let hEo = core.hEvapOut;
  let mdot0 = core.mdot;
  const satEo = core.superheat < SAT_EPS_K;
  if (needMdot0) {
    hEo = core.hEvapOut;
    rhoEo = satEo
      ? props.props('D', 'P', Pe, 'Q', 1, fluid)
      : props.props('D', 'P', Pe, 'T', core.TevapOut, fluid);
    mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot;
  }

  // ---- Suction (downstream from the evaporator outlet, mdot⁰) --------------
  if (suction?.segments?.length) {
    const muEo = satEo
      ? muOr(VAPOR_MU_FALLBACK, 'P', Pe, 'Q', 1)
      : muOr(VAPOR_MU_FALLBACK, 'P', Pe, 'T', core.TevapOut);
    out.suction = marchLine(
      props,
      fluid,
      'suction',
      mdot0,
      suction.segments,
      { P: Pe, h: hEo, rho: rhoEo, mu: muEo },
      {
        vaporMuFallback: VAPOR_MU_FALLBACK,
        liquidMuFallback: LIQUID_MU_FALLBACK,
        pFloorFrac: SUCTION_P1_FLOOR,
        heatGain: suction.heatGain,
      },
    );
  }

  // ---- Discharge (against flow from the condenser inlet, mdot⁰) ------------
  if (discharge?.segments?.length) {
    const h2sEst = props.props('H', 'P', Pc, 'S', core.s1, fluid);
    const h2Est =
      core.h1 + ((h2sEst - core.h1) / comp.etaIsentropic) * (1 - comp.heatLossFraction);
    const rho2Est = props.props('D', 'P', Pc, 'H', h2Est, fluid);
    const mu2Est = muOr(VAPOR_MU_FALLBACK, 'P', Pc, 'H', h2Est);
    out.discharge = marchLine(
      props,
      fluid,
      'discharge',
      mdot0,
      discharge.segments,
      { P: Pc, h: h2Est, rho: rho2Est, mu: mu2Est },
      { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK },
    );
  }

  // ---- Liquid (downstream from the condenser outlet, converged mdot) -------
  if (liquid?.segments?.length) {
    const satC = core.subcooling < SAT_EPS_K;
    const mu3 = satC
      ? muOr(LIQUID_MU_FALLBACK, 'P', Pc, 'Q', 0)
      : muOr(LIQUID_MU_FALLBACK, 'P', Pc, 'T', core.T3);
    out.liquid = marchLine(
      props,
      fluid,
      'liquid',
      core.mdot,
      liquid.segments,
      { P: Pc, h: core.h3, rho: core.rho3, mu: mu3 },
      { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK },
    );
  }

  // ---- Two-phase (against flow from the evaporator inlet, converged mdot) ---
  if (twoPhase?.segments?.length) {
    const rhoF = props.props('D', 'P', Pe, 'Q', 0, fluid);
    const muF = muOr(LIQUID_MU_FALLBACK, 'P', Pe, 'Q', 0);
    out.twoPhase = marchLine(
      props,
      fluid,
      'twoPhase',
      core.mdot,
      twoPhase.segments,
      { P: Pe, h: core.h4, rho: rhoF, mu: muF },
      { vaporMuFallback: VAPOR_MU_FALLBACK, liquidMuFallback: LIQUID_MU_FALLBACK },
    );
  }

  return out;
}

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

  // Distributed-line decoration (M11.3): iff any role carries `segments`, march
  // each segmented role ONCE at the converged state. A loop with no segmented
  // line does ZERO extra marchLine calls and no extra property calls, so its
  // output stays byte-identical (goldens:check enforces this).
  const anySegments =
    !!spec.lines &&
    [spec.lines.suction, spec.lines.discharge, spec.lines.liquid, spec.lines.twoPhase].some(
      (s) => !!s && s.length > 0 && !!s.segments?.length,
    );
  const segmentMarches: SegmentMarches | undefined = anySegments
    ? marchSegmentedRoles(props, spec, core)
    : undefined;

  // Attach the boundary profiles per marched role onto lineDrops.profiles.
  if (segmentMarches && result.lineDrops) {
    const profiles: NonNullable<LoopResult['lineDrops']>['profiles'] = {};
    if (segmentMarches.suction) profiles.suction = segmentMarches.suction.boundaries;
    if (segmentMarches.discharge) profiles.discharge = segmentMarches.discharge.boundaries;
    if (segmentMarches.liquid) profiles.liquid = segmentMarches.liquid.boundaries;
    if (segmentMarches.twoPhase) profiles.twoPhase = segmentMarches.twoPhase.boundaries;
    result.lineDrops.profiles = profiles;
  }

  // Charge inventory — once, at the solved point, iff any line/volume given.
  const l = spec.lines;
  const hasActiveLine =
    !!l && [l.suction, l.discharge, l.liquid, l.twoPhase].some((s) => !!s && s.length > 0);
  const v = spec.volumes;
  const hasVolume = !!v && ((v.condenser ?? 0) > 0 || (v.evaporator ?? 0) > 0);
  if (hasActiveLine || hasVolume) {
    result.charge = computeCharge(
      props,
      spec.refrigerant,
      spec,
      {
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
      },
      segmentMarches,
    );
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
