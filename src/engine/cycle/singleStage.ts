/**
 * Single-stage solve. Unknowns are [ln Pe, ln Pc] (+ superheat when the
 * expansion device is a cap tube). Residuals, paired index-wise with the
 * unknowns for the coordinate-bisection fallback:
 *   r0 = (Q_evap,cycle − Q_evap,hx) / Qchar    (evaporator balance)
 *   r1 = (Q_cond,cycle − Q_cond,hx) / Qchar    (condenser balance)
 *   r2 = (m_dot,tube − m_dot,comp) / mScale    (cap tube only)
 */
import type { SystemResult, SystemSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import {
  capTubeConditions,
  evalCycleCore,
  pdewClamped,
  pressureBounds,
  type CapTubeConditions,
  type CycleCore,
} from './loopModel';
import { hxHeatFlow } from './hx';
import { capTubeMassFlow } from './captube';
import { clamp, solveBounded, type BoundedProblem } from './solverUtils';
import {
  MAX_ITERATIONS,
  PC_OVER_PE_MIN,
  Q_CHAR_FLOOR,
  SH_MAX,
  SH_MIN,
  SOLVE_TOL,
} from './constants';
import { buildLoopResult, buildSystemResult, noEvalResult } from './report';

export function solveSingleStage(spec: SystemSpec, props: PropsAPI): SystemResult {
  const loop = spec.loops[0];
  const cond = loop.condenser!; // presence validated in index.ts
  const evap = loop.evaporator!;
  const fluid = loop.refrigerant;
  const comp = loop.compressor;

  const bounds = pressureBounds(props, fluid);
  const expansion = loop.expansion;
  const capGeom =
    expansion.kind === 'captube' ? { d: expansion.diameter, L: expansion.length } : null;
  // E4/P4 flooded cycle exit: a flooded evaporator + suction accumulator pins
  // the compressor suction to saturated vapor (x = 1, superheat = 0) and
  // BYPASSES the TXV superheat setpoint. Read ONLY from the imposedLoad
  // evaporator's `flooded === true` (compile emit rule; absent ⇒ prior
  // behavior byte-identical). Cap-tube loops keep their superheat-float
  // unknown untouched: pinning it to 0 while keeping the tube/compressor
  // mass-flow residual would overdetermine the system (3 residuals, 2
  // unknowns), and dropping that residual would silently make the tube
  // geometry inert — structurally ambiguous, so the flooded pin applies to
  // fixed-superheat (TXV) loops only (see lane STUCK-REPORT).
  const flooded = evap.mode === 'imposedLoad' && evap.flooded === true;
  const fixedSH = flooded ? 0 : expansion.kind === 'txv' ? expansion.superheat : 0;
  // Warning honesty for the bypassed setpoint: NEGATIVE_SUPERHEAT_LIMIT /
  // HIGH_SUPERHEAT_LIMIT arise exclusively from the cap-tube superheat
  // unknown pinning at its [SH_MIN, SH_MAX] bounds (shPinnedLow/High below,
  // gated on isCaptube in warnings.ts). A flooded TXV loop never creates
  // that unknown, so no setpoint-limit noise can fire — nothing to gate.

  const lnGap = Math.log(PC_OVER_PE_MIN);
  const n = capGeom ? 3 : 2;
  const lower = [Math.log(bounds.lo), Math.log(bounds.lo) + lnGap];
  const upper = [Math.log(bounds.hi) - lnGap, Math.log(bounds.hi)];
  const fdStep = [1e-4, 1e-4];
  if (capGeom) {
    lower.push(SH_MIN);
    upper.push(SH_MAX);
    fdStep.push(0.02);
  }

  const Qchar =
    evap.mode === 'imposedLoad'
      ? Math.max(Q_CHAR_FLOOR, Math.abs(evap.Q))
      : Math.max(Q_CHAR_FLOOR, evap.UA * 10);

  const coreAt = (x: number[]): CycleCore =>
    evalCycleCore(
      props,
      fluid,
      comp,
      Math.exp(x[0]),
      Math.exp(x[1]),
      capGeom ? x[2] : fixedSH,
      cond.subcooling,
      loop.lines,
      loop.evapDP,
    );

  // --- Initial guess ---------------------------------------------------------
  const Tcrit = props.Tcrit(fluid);
  const Tmin = props.Tmin(fluid);
  const Tc0 = Math.min(cond.mediumInletT + 10, Tcrit - 3);
  const Pc0 = pdewClamped(props, fluid, Tc0, bounds.lo * PC_OVER_PE_MIN, bounds.hi);
  let Te0 = evap.mode === 'thermal' ? evap.mediumInletT - 10 : cond.mediumInletT - 40;
  Te0 = clamp(Te0, Tmin + 5, Tc0 - 5);
  const Pe0 = pdewClamped(props, fluid, Te0, bounds.lo, Pc0 / (PC_OVER_PE_MIN + 0.03));
  const x0 = [Math.log(Pe0), Math.log(Pc0)];
  if (capGeom) x0.push(5);

  // Fixed mass-flow residual scale (deterministic, from the initial guess).
  let mScale = Math.max(1e-9, comp.displacement * comp.speed * 5);
  if (capGeom) {
    try {
      mScale = Math.max(1e-9, coreAt(x0).mdot);
    } catch (e) {
      if (!(e instanceof PropsError)) throw e;
    }
  }

  const problem: BoundedProblem = {
    n,
    lower,
    upper,
    fdStep,
    residuals: (x) => {
      let core: CycleCore;
      try {
        core = coreAt(x);
      } catch (e) {
        if (e instanceof PropsError) return null;
        throw e;
      }
      const Qe =
        evap.mode === 'imposedLoad'
          ? evap.Q
          : hxHeatFlow(evap.UA, evap.mediumFlowCapacity, evap.mediumInletT - core.TsatE);
      const Qc = hxHeatFlow(cond.UA, cond.mediumFlowCapacity, core.TsatC - cond.mediumInletT);
      const r = [(core.Qevap - Qe) / Qchar, (core.Qcond - Qc) / Qchar];
      if (capGeom) {
        // Cap tube sees post-line conditions (P3', P4) — v1 (Pc, Pe) exactly
        // when the loop has no liquid/two-phase line drops.
        let ct: CapTubeConditions;
        try {
          ct = capTubeConditions(props, fluid, core);
        } catch (e) {
          if (e instanceof PropsError) return null;
          throw e;
        }
        const mTube = capTubeMassFlow(capGeom.d, capGeom.L, ct.rho3, ct.Pin, ct.Pout, ct.subcool);
        r.push((mTube - core.mdot) / mScale);
      }
      return r;
    },
    project: (x) => {
      if (x[1] < x[0] + lnGap) x[1] = x[0] + lnGap;
    },
  };

  const outcome = solveBounded(problem, x0, {
    maxIterations: MAX_ITERATIONS,
    tol: SOLVE_TOL,
    presweeps: 1,
  });
  if (outcome.r.length === 0) return noEvalResult(outcome);

  // Decoration at the best point found (props calls hit the per-solve cache).
  const core = coreAt(outcome.x);
  const loopResult = buildLoopResult(props, loop, core, {
    isCascadeLow: false,
    isCaptube: capGeom !== null,
    shPinnedLow: capGeom !== null && outcome.x[2] <= SH_MIN + 1e-3,
    shPinnedHigh: capGeom !== null && outcome.x[2] >= SH_MAX - 1e-3,
  });

  return buildSystemResult({ loops: [loopResult], outcome });
}
