/**
 * Cascade solve: two loops coupled by a cascade heat exchanger with both
 * sides near-isothermal, Q_casc = UA·(Tsat_c,low − Tsat_e,high) using
 * saturation mid-temperatures.
 *
 * Unknowns [ln Pe_L, ln Pc_L, ln Pe_H, ln Pc_H] (+ superheat per cap-tube
 * loop, low first). Residuals, paired index-wise for the bisection fallback:
 *   r0 = (Q_evap,L,cycle − Q_evap,L,spec) / Qchar   (low evaporator balance)
 *   r1 = (Q_cond,L,cycle − Q_casc) / Qchar          (cascade HX transfer)
 *   r2 = (Q_evap,H,cycle − Q_cond,L,cycle) / Qchar  (cascade coupling)
 *   r3 = (Q_cond,H,cycle − Q_cond,H,hx) / Qchar     (high condenser balance)
 *   (+ cap-tube mass-flow residuals)
 */
import type { SimWarning, SystemResult, SystemSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import {
  capTubeConditions,
  evalCycleCore,
  pdewClamped,
  pressureBounds,
  type CycleCore,
} from './loopModel';
import { hxHeatFlow } from './hx';
import { capTubeMassFlow } from './captube';
import { clamp, solveBounded, type BoundedProblem } from './solverUtils';
import {
  DEFAULT_CASCADE_SUBCOOL,
  MAX_ITERATIONS,
  PC_OVER_PE_MIN,
  Q_CHAR_FLOOR,
  SH_MAX,
  SH_MIN,
  SOLVE_TOL,
} from './constants';
import { buildLoopResult, buildSystemResult, noEvalResult } from './report';

export function solveCascade(spec: SystemSpec, props: PropsAPI): SystemResult {
  const low = spec.loops[0];
  const high = spec.loops[1];
  const UAcasc = spec.cascadeHX!.UA; // presence validated in index.ts
  const evapL = low.evaporator!;
  const condH = high.condenser!;
  const fluidL = low.refrigerant;
  const fluidH = high.refrigerant;
  const cascSub = low.cascadeSubcooling ?? DEFAULT_CASCADE_SUBCOOL;

  const bL = pressureBounds(props, fluidL);
  const bH = pressureBounds(props, fluidH);

  const expL = low.expansion;
  const expH = high.expansion;
  const capL = expL.kind === 'captube' ? { d: expL.diameter, L: expL.length } : null;
  const capH = expH.kind === 'captube' ? { d: expH.diameter, L: expH.length } : null;
  // E4/P4 flooded cycle exit (see singleStage.ts for the full rationale): the
  // low-stage imposedLoad evaporator carrying `flooded === true` pins its
  // suction to saturated vapor (superheat 0), bypassing the TXV setpoint.
  // Only the low stage can carry the flag (the high stage has no evaporator —
  // validated in index.ts). Cap-tube loops keep the superheat-float unknown
  // untouched (structurally ambiguous pin — lane STUCK-REPORT), and the
  // setpoint-limit warnings (NEGATIVE/HIGH_SUPERHEAT_LIMIT) are cap-tube-only
  // shPinned flags, so a flooded TXV loop cannot emit them by construction.
  const floodedL = evapL.mode === 'imposedLoad' && evapL.flooded === true;
  const shLfix = floodedL ? 0 : expL.kind === 'txv' ? expL.superheat : 0;
  const shHfix = expH.kind === 'txv' ? expH.superheat : 0;

  const lnGap = Math.log(PC_OVER_PE_MIN);
  const lower = [
    Math.log(bL.lo),
    Math.log(bL.lo) + lnGap,
    Math.log(bH.lo),
    Math.log(bH.lo) + lnGap,
  ];
  const upper = [
    Math.log(bL.hi) - lnGap,
    Math.log(bL.hi),
    Math.log(bH.hi) - lnGap,
    Math.log(bH.hi),
  ];
  const fdStep = [1e-4, 1e-4, 1e-4, 1e-4];
  let idxShL = -1;
  let idxShH = -1;
  if (capL) {
    idxShL = lower.length;
    lower.push(SH_MIN);
    upper.push(SH_MAX);
    fdStep.push(0.02);
  }
  if (capH) {
    idxShH = lower.length;
    lower.push(SH_MIN);
    upper.push(SH_MAX);
    fdStep.push(0.02);
  }
  const n = lower.length;

  const Qchar =
    evapL.mode === 'imposedLoad'
      ? Math.max(Q_CHAR_FLOOR, Math.abs(evapL.Q))
      : Math.max(Q_CHAR_FLOOR, evapL.UA * 10);

  const coreLAt = (x: number[]): CycleCore =>
    evalCycleCore(
      props,
      fluidL,
      low.compressor,
      Math.exp(x[0]),
      Math.exp(x[1]),
      capL ? x[idxShL] : shLfix,
      cascSub,
      low.lines,
      low.evapDP,
    );
  const coreHAt = (x: number[]): CycleCore =>
    evalCycleCore(
      props,
      fluidH,
      high.compressor,
      Math.exp(x[2]),
      Math.exp(x[3]),
      capH ? x[idxShH] : shHfix,
      condH.subcooling,
      high.lines,
      high.evapDP,
    );

  // --- Initial guess ---------------------------------------------------------
  // High-stage condensing above its medium; low-stage evaporating from the
  // load side; cascade HX temperatures bracketing the midpoint between them.
  const TcritH = props.Tcrit(fluidH);
  const TcritL = props.Tcrit(fluidL);
  const TminL = props.Tmin(fluidL);
  const TminH = props.Tmin(fluidH);

  const TcH0 = Math.min(condH.mediumInletT + 10, TcritH - 3);
  let TeL0 = evapL.mode === 'thermal' ? evapL.mediumInletT - 10 : 233.15;
  TeL0 = clamp(TeL0, TminL + 5, TcH0 - 15);
  const Tmid = 0.5 * (TeL0 + TcH0);
  const TcL0 = clamp(Tmid + 3, TeL0 + 5, TcritL - 3);
  const TeH0 = clamp(Tmid - 3, TminH + 5, TcH0 - 5);

  const PeL0 = pdewClamped(props, fluidL, TeL0, bL.lo, bL.hi / (PC_OVER_PE_MIN + 0.03));
  const PcL0 = pdewClamped(props, fluidL, TcL0, PeL0 * (PC_OVER_PE_MIN + 0.03), bL.hi);
  const PeH0 = pdewClamped(props, fluidH, TeH0, bH.lo, bH.hi / (PC_OVER_PE_MIN + 0.03));
  const PcH0 = pdewClamped(props, fluidH, TcH0, PeH0 * (PC_OVER_PE_MIN + 0.03), bH.hi);
  const x0 = [Math.log(PeL0), Math.log(PcL0), Math.log(PeH0), Math.log(PcH0)];
  if (capL) x0.push(5);
  if (capH) x0.push(5);

  // Fixed mass-flow residual scales (deterministic, from the initial guess).
  let mScaleL = Math.max(1e-9, low.compressor.displacement * low.compressor.speed * 5);
  let mScaleH = Math.max(1e-9, high.compressor.displacement * high.compressor.speed * 5);
  try {
    if (capL) mScaleL = Math.max(1e-9, coreLAt(x0).mdot);
    if (capH) mScaleH = Math.max(1e-9, coreHAt(x0).mdot);
  } catch (e) {
    if (!(e instanceof PropsError)) throw e;
  }

  const problem: BoundedProblem = {
    n,
    lower,
    upper,
    fdStep,
    residuals: (x) => {
      let coreL: CycleCore;
      let coreH: CycleCore;
      try {
        coreL = coreLAt(x);
        coreH = coreHAt(x);
      } catch (e) {
        if (e instanceof PropsError) return null;
        throw e;
      }
      const QeL =
        evapL.mode === 'imposedLoad'
          ? evapL.Q
          : hxHeatFlow(evapL.UA, evapL.mediumFlowCapacity, evapL.mediumInletT - coreL.TsatE);
      const Qcasc = UAcasc * (coreL.TsatC - coreH.TsatE);
      const QcH = hxHeatFlow(condH.UA, condH.mediumFlowCapacity, coreH.TsatC - condH.mediumInletT);
      const r = [
        (coreL.Qevap - QeL) / Qchar,
        (coreL.Qcond - Qcasc) / Qchar,
        (coreH.Qevap - coreL.Qcond) / Qchar,
        (coreH.Qcond - QcH) / Qchar,
      ];
      if (capL || capH) {
        // Cap tubes see post-line conditions (P3', P4) — v1 (Pc, Pe) exactly
        // when the loop has no liquid/two-phase line drops.
        try {
          if (capL) {
            const ct = capTubeConditions(props, fluidL, coreL);
            const mTube = capTubeMassFlow(capL.d, capL.L, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
            r.push((mTube - coreL.mdot) / mScaleL);
          }
          if (capH) {
            const ct = capTubeConditions(props, fluidH, coreH);
            const mTube = capTubeMassFlow(capH.d, capH.L, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
            r.push((mTube - coreH.mdot) / mScaleH);
          }
        } catch (e) {
          if (e instanceof PropsError) return null;
          throw e;
        }
      }
      return r;
    },
    project: (x) => {
      if (x[1] < x[0] + lnGap) x[1] = x[0] + lnGap;
      if (x[3] < x[2] + lnGap) x[3] = x[2] + lnGap;
    },
  };

  const outcome = solveBounded(problem, x0, {
    maxIterations: MAX_ITERATIONS,
    tol: SOLVE_TOL,
    presweeps: 2,
  });
  if (outcome.r.length === 0) return noEvalResult(outcome);

  // Decoration at the best point found (props calls hit the per-solve cache).
  const coreL = coreLAt(outcome.x);
  const coreH = coreHAt(outcome.x);
  const cascadeQ = UAcasc * (coreL.TsatC - coreH.TsatE);

  const lowResult = buildLoopResult(props, low, coreL, {
    isCascadeLow: true,
    isCaptube: capL !== null,
    shPinnedLow: capL !== null && outcome.x[idxShL] <= SH_MIN + 1e-3,
    shPinnedHigh: capL !== null && outcome.x[idxShL] >= SH_MAX - 1e-3,
  });
  const highResult = buildLoopResult(props, high, coreH, {
    isCascadeLow: false,
    isCaptube: capH !== null,
    shPinnedLow: capH !== null && outcome.x[idxShH] <= SH_MIN + 1e-3,
    shPinnedHigh: capH !== null && outcome.x[idxShH] >= SH_MAX - 1e-3,
  });

  const extraSystemWarnings: SimWarning[] = [];
  if (cascadeQ <= 0) {
    extraSystemWarnings.push({
      code: 'CASCADE_DT_INVERTED',
      severity: 'warning',
      message:
        'Cascade HX temperature difference is non-positive at the solution — low-stage condensing is not above high-stage evaporating temperature',
    });
  }

  return buildSystemResult({
    loops: [lowResult, highResult],
    outcome,
    cascadeQ,
    extraSystemWarnings,
  });
}
