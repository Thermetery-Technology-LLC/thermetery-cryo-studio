/**
 * Single-stage solve. Unknowns are [ln Pe, ln Pc] (+ superheat when the
 * expansion device is a cap tube). Residuals, paired index-wise with the
 * unknowns for the coordinate-bisection fallback:
 *   r0 = (Q_evap,cycle − Q_evap,hx) / Qchar    (evaporator balance)
 *   r1 = (Q_cond,cycle − Q_cond,hx) / Qchar    (condenser balance)
 *   r2 = (m_dot,tube − m_dot,comp) / mScale    (cap tube only)
 *
 * v0.7 (probe-efficiency change set): an optional WARM-START `seed` may replace the cold initial
 * guess and skip the mandatory pre-sweep. See seed.ts for the contract; the accept-or-rerun-cold rule
 * is implemented at the `solveBounded` call site below.
 */
import type { SystemResult, SystemSpec } from '../types';
import { PropsError, type PropsAPI } from '../props/api';
import { stashSystemSeed, type SystemSeed } from './seed';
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
import {
  clamp,
  clampProjectPoint,
  solveBounded,
  type BoundedProblem,
  type SolveOutcome,
} from './solverUtils';
import {
  MAX_ITERATIONS,
  PC_OVER_PE_MIN,
  Q_CHAR_FLOOR,
  SH_MAX,
  SH_MIN,
  SOLVE_TOL,
} from './constants';
import { buildLoopResult, buildSystemResult, noEvalResult } from './report';

export function solveSingleStage(spec: SystemSpec, props: PropsAPI, seed?: SystemSeed): SystemResult {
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

  // --- solve: cold (pre-swept) by default, warm-started when a usable seed is supplied ----------
  // The COLD path is untouched — same x0, same presweeps: 1 — so an absent/unusable seed is
  // byte-identical to pre-v0.7 (the frozen non-coupled goldens). NOTE mScale above stays derived
  // from x0 in BOTH paths on purpose: it scales the cap-tube residual, so re-deriving it from the
  // seed would redefine the residual vector and make "converged below SOLVE_TOL" mean something
  // different warm than cold (the accept test below compares the two).
  const coldSolve = (): SolveOutcome =>
    solveBounded(problem, x0, { maxIterations: MAX_ITERATIONS, tol: SOLVE_TOL, presweeps: 1 });
  /** The seed as an unknown vector on this problem's box, or null when unusable/non-evaluable. */
  const seedVector = (): number[] | null => {
    const s = seed?.loops[0];
    if (!s || !Number.isFinite(s.Pe) || !(s.Pe > 0) || !Number.isFinite(s.Pc) || !(s.Pc > 0)) return null;
    const xs = [Math.log(s.Pe), Math.log(s.Pc)];
    if (capGeom) xs.push(s.superheat !== undefined && Number.isFinite(s.superheat) ? s.superheat : 5);
    // CLAMPED, not rejected: an out-of-range but finite/positive pair lands on the SAME box
    // solveBounded clamps its own x0 onto, so an absurd seed degrades to a box-corner start (one
    // possibly-wasted solve) rather than being refused — correctness is carried by the accept test
    // below, never by the seed's plausibility. Only non-finite/non-positive values are refused above.
    clampProjectPoint(problem, xs);
    // "Evaluable" is checked HERE, before spending a solve: a non-evaluable seed would otherwise
    // send solveBounded into its quasi-random recovery scan, which is the cold path's job.
    return problem.residuals(xs) === null ? null : xs;
  };
  const xSeed = seedVector();
  let outcome: SolveOutcome;
  if (xSeed === null) {
    outcome = coldSolve();
  } else {
    // presweeps: 0 — the seed IS the shaped guess. Accept only a CLEAN convergence (norm < SOLVE_TOL,
    // i.e. `converged`); anything looser (or non-evaluable-everywhere) is discarded and the entire
    // cold path is rerun, so no verdict — NO_CONVERGENCE, LOOSE_CONVERGENCE, or the coupled
    // feasibility oracle's reading of them — is ever softened by the presence of a seed.
    const warm = solveBounded(problem, xSeed, { maxIterations: MAX_ITERATIONS, tol: SOLVE_TOL, presweeps: 0 });
    outcome = warm.converged ? warm : coldSolve();
  }
  if (outcome.r.length === 0) return noEvalResult(outcome);

  // Decoration at the best point found (props calls hit the per-solve cache).
  const core = coreAt(outcome.x);
  const loopResult = buildLoopResult(props, loop, core, {
    isCascadeLow: false,
    isCaptube: capGeom !== null,
    shPinnedLow: capGeom !== null && outcome.x[2] <= SH_MIN + 1e-3,
    shPinnedHigh: capGeom !== null && outcome.x[2] >= SH_MAX - 1e-3,
  });

  const result = buildSystemResult({ loops: [loopResult], outcome });
  // v0.7: hand the SOLVED unknown vector back for the next probe to warm-start from. Non-enumerable
  // (seed.ts) and post-assigned, so the serialized result is byte-unchanged.
  stashSystemSeed(result, {
    loops: [
      capGeom
        ? { Pe: Math.exp(outcome.x[0]), Pc: Math.exp(outcome.x[1]), superheat: outcome.x[2] }
        : { Pe: Math.exp(outcome.x[0]), Pc: Math.exp(outcome.x[1]) },
    ],
  });
  return result;
}
