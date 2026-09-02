import type {
  BindingConstraint,
  FloodedPoolSpec,
  LoopResult,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  SolveForResult,
  SolveForSpec,
  SystemResult,
} from '../types';
import type { PropsAPI } from '../props/api';
import {
  type ForwardPlateDiagnostics,
  measureBurnout,
  measureJunction,
  runPlateSimForward,
  withDesignatedPower,
  SOLVEFOR_CHF_RESOLUTION_REL,
  SOLVEFOR_DEFAULT_HI_W,
  SOLVEFOR_INTERVAL_ABS_W,
  SOLVEFOR_INTERVAL_REL,
  SOLVEFOR_MAX_BISECTIONS,
} from '../plate';
import { COLD_LOOP_INDEX, SECANT_GUARD_FRACTION, STAGE2_TJ_RESOLUTION_K } from './constants';
import { cycleFeasible, loopCapacity, turndownFloorOf } from './feasibility';
import { attachLoopReadout, forwardAt, mergeCuratedCycleWarnings } from './forward';
import { makeSeedPool, resolveReference } from './pool';
import { appendJetFromCycleDisclosure, carryJetSpec, floodedFromLoop } from './poolMapping';
import { stampCoupledProvenance } from './provenance';
import type { CoupledPlateArgs, RunCache } from './types';

/** Execute the two-stage coupled solve-for path. The public composition root has already established
 * that spec is present; this module deliberately preserves the original probe and warning order. */
export function runCoupledSolveFor(
  args: CoupledPlateArgs,
  spec: SolveForSpec,
  run: RunCache,
  props: PropsAPI,
  onProgress?: (pct: number | null, note: string) => void,
): PlateSimResult {
  const { input, cycleSpec, commandedChargeKg } = args;

  const { Qref, referenceSolve } = resolveReference(cycleSpec, props);
  const getSeed = makeSeedPool(input, run, commandedChargeKg, props, Qref, referenceSolve);

  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (r.label === spec.label) matches.push(i);
  });
  if (matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const result = forwardAt(input, run, commandedChargeKg, props, totalInput, Qref, getSeed, undefined, onProgress).result;
    result.warnings.push({
      code: 'SOLVEFOR_BAD_SOURCE',
      severity: 'critical',
      message: !Number.isFinite(spec.maxJunctionTemp)
        ? `solveFor is invalid: maxJunctionTemp (${spec.maxJunctionTemp} K) must be finite — solved forward at the input powers instead.`
        : `solveFor label "${spec.label}" matches ${matches.length} heat sources (must match exactly one) — solved forward at the input powers instead.`,
    });
    // A bad designation still ran through the coupled cycle/pool forward path,
    // so it carries the same provenance contract as every other coupled return.
    stampCoupledProvenance(result);
    return result;
  }
  const index = matches[0];
  const rect = input.load.sources[index];
  const Tlimit = spec.maxJunctionTemp;
  const label = spec.label;
  const sumOthers = input.load.sources.reduce((s, r, i) => (i === index ? s : s + r.power), 0);

  const solveCycleAt = (Qtotal: number): SystemResult => run.cycleAt(Qtotal);
  const cycFeasibleAt = (Qtotal: number): boolean => cycleFeasible(solveCycleAt(Qtotal), props);

  // `chfRatio` is the SAME stashed ratio the `over` verdict was decided from (measureBurnout's
  // stash; NaN when the loop was infeasible or the bound inevaluable) — the CHF-resolution exit's
  // signal (chfResolved below).
  interface Candidate {
    loopFeasible: boolean;
    Tj: number;
    over: boolean;
    chfRatio: number;
    cyc: SystemResult;
  }
  let plateSolves = 0;
  let warmField: Float64Array | undefined;
  const keepWarm = (result: PlateSimResult): void => {
    if (result.T.length > 0) warmField = Float64Array.from(result.T);
  };
  let probeField: Float64Array | undefined;
  let loField: Float64Array | undefined;
  /**
   * R1/C2 (coupled-0.8.0) — the ACCEPTED-PROBE REPLAY CACHE. finish()'s verification solve replays
   * the probe that last set loField byte-identically BY CONSTRUCTION: same designated power (the
   * exact number travels from the probe site into finish unmodified), same Qtotal, same
   * deterministic cycle solve, same bucket table (RunCache map hit), same candidate
   * (withDesignatedPower + flooded + solveFor undefined), and — the coupled-0.7.2 invariant this
   * cache is keyed to — the same warm-field INPUT (`loField` IS the probeField snapshot taken
   * before that probe ran; loProbe binds at exactly the loField assignment sites so the two can
   * never desynchronize). So the controller retains the probe's full plate + cycle results (and
   * its burnout diagnostics, which measureBurnout needs since the result side channel was
   * retired) and finish() returns them instead of re-solving — the returned result is still a
   * VERIFIED solve at the returned power: the ACCEPTING lo probe on converged paths, the
   * certifying (rejected) floor probe on the LIMIT_UNREACHABLE-at-floor path. `solves`
   * intentionally does NOT count a replayed finish (it reports plate forwards actually run),
   * which is why COUPLED_ENGINE_VERSION bumps and the five coupled goldens regenerate — their
   * diff (solves + provenance strings ONLY) is the recorded byte-identity proof.
   */
  interface ProbeSnapshot {
    Qdes: number;
    plate: PlateSimResult;
    cyc: SystemResult;
    diagnostics: ForwardPlateDiagnostics;
  }
  let lastProbe: ProbeSnapshot | undefined; // the most recent stage-2 probe (any verdict)
  let loProbe: ProbeSnapshot | undefined; // the probe finish() may replay (binds with loField)
  const probePlate = (
    Qdes: number,
    flooded: FloodedPoolSpec,
    table: SatTable | null,
    cold: LoopResult,
  ): { Tj: number; over: boolean; chfRatio: number } => {
    // E12 carry site 3 of 3 (the stage-2 probe): the per-candidate pool spec is rebuilt from the
    // solved cold loop, so the user's jet block has to be re-attached or the coupled controller
    // would search against a ceiling the plate-local one does not have.
    // E12γ: every probe RE-RESOLVES a from-cycle drive against ITS OWN operating point. That is
    // not redundancy — the search moves the load, which moves mdot and x_in, which moves the
    // resolved flow, U_n and therefore the multiplier M. M is operating-point-dependent inside a
    // coupled solve-for, and the composition invariant holds anyway because the exit consumes the
    // SAME stashed chfRatio measureBurnout stashes at each probe (R3 — verified by pin, never by
    // editing the exit).
    const carried = carryJetSpec(flooded, input, cold, table);
    const cand: PlateSimInput = { ...withDesignatedPower(input, index, Qdes), flooded: carried.flooded, solveFor: undefined };
    probeField = warmField;
    if (warmField !== undefined) cand.warmStart = { T: warmField };
    const diagnostics: ForwardPlateDiagnostics = {};
    const pr = runPlateSimForward(cand, undefined, table, null, null, diagnostics);
    // Pushed onto the PROBE's own result, before the snapshot below: when finish() serves the
    // accepted probe from the R1/C2 replay cache, the returned result already carries exactly one
    // disclosure — the one for the operating point it actually landed on.
    appendJetFromCycleDisclosure(pr, carried.disclosure, diagnostics);
    plateSolves++;
    keepWarm(pr);
    // R1/C2: retain the full probe result + diagnostics for the finish() replay cache
    // (evaluate() completes the snapshot with its cycle result). The placeholder is a REAL empty
    // SystemResult, not a lied-about `undefined` (adversarial-review remediation): if a future
    // edit ever consumed the snapshot before evaluate() completes it, both engines now fail the
    // same honest way — an empty non-converged cycle — instead of the web throwing on undefined.
    const emptyCyc: SystemResult = {
      ok: false,
      loops: [],
      netCapacity: Number.NaN,
      systemCOP: Number.NaN,
      iterations: 0,
      residual: Number.NaN,
      warnings: [],
    };
    lastProbe = { Qdes, plate: pr, cyc: emptyCyc, diagnostics };
    const b = measureBurnout(pr, cand, 'chf', diagnostics);
    return { Tj: measureJunction(pr, rect), over: b.over, chfRatio: b.chfRatio };
  };
  const evaluate = (Qdes: number): Candidate => {
    const Qtotal = Qdes + sumOthers;
    const cyc = solveCycleAt(Qtotal);
    if (cycleFeasible(cyc, props)) {
      const loop = cyc.loops[COLD_LOOP_INDEX];
      const flooded = floodedFromLoop(loop, commandedChargeKg);
      const { Tj, over, chfRatio } = probePlate(Qdes, flooded, run.table(flooded), loop);
      if (lastProbe !== undefined) lastProbe.cyc = cyc; // R1/C2: complete the snapshot
      return { loopFeasible: true, Tj, over, chfRatio, cyc };
    }
    return { loopFeasible: false, Tj: Number.NaN, over: false, chfRatio: Number.NaN, cyc };
  };

  // (R1/C3: the STRICT bracketing predicate (Tj < L) retired with the doubling phase — every
  // remaining acceptance is the <= L rule.)
  const acceptFeasible = (c: Candidate): boolean => c.loopFeasible && c.Tj <= Tlimit && !c.over;
  const plateDegenerate = (c: Candidate): boolean => c.loopFeasible && !Number.isFinite(c.Tj);
  const classify = (hi: Candidate): BindingConstraint => (hi.Tj > Tlimit ? 'junction' : 'chf');

  const finish = (
    power: number,
    converged: boolean,
    extra: SimWarning | undefined,
    binding: BindingConstraint,
    capacity: number | undefined,
    turndownFloor: number,
  ): PlateSimResult => {
    // R1/C2 (coupled-0.8.0): serve the verification from the accepted probe when it IS that probe —
    // see ProbeSnapshot above for the byte-identity argument. The exact-number key is sufficient:
    // `power` only ever takes the value of a probe point that set loField (lo / hi / xDes / loDes),
    // and loProbe binds at those same sites. The one caller with NO probe behind it — the
    // xDes <= 0 LIMIT_UNREACHABLE finish(0) — misses (loProbe is undefined there) and replays.
    let result: PlateSimResult;
    let cyc: SystemResult;
    let poolSource: 'loop' | 'seed';
    let diagnostics: ForwardPlateDiagnostics;
    if (loProbe !== undefined && loProbe.Qdes === power) {
      ({ plate: result, cyc, diagnostics } = loProbe);
      // Mirror of the native loProbe.reset(): finish() is terminal today, but a hypothetical
      // second finish() at the same power must MISS rather than alias the consumed snapshot
      // (adversarial-review remediation — same latent hazard, same failure mode, both engines).
      loProbe = undefined;
      // Probes exist only where evaluate() saw a FEASIBLE cycle, so the replayed pool source is
      // the loop by construction (forwardAt would re-derive exactly this branch from the same cyc).
      poolSource = 'loop';
      // NOT plateSolves++ — `solves` reports plate forwards actually run. The probe itself ran
      // without a progress channel, so emit the terminal event the replay used to produce.
      onProgress?.(100, 'done');
    } else {
      const fo = forwardAt(
        input,
        run,
        commandedChargeKg,
        props,
        power + sumOthers,
        Qref,
        getSeed,
        loField,
        onProgress,
        index,
        power,
      );
      plateSolves++;
      ({ result, cyc, poolSource, diagnostics } = fo);
    }
    mergeCuratedCycleWarnings(result.warnings, cyc);
    const achieved = measureJunction(result, rect);
    if (Number.isFinite(achieved) && !measureBurnout(result, input, 'chf', diagnostics).evaluable) {
      result.warnings.push({
        code: 'SOLVEFOR_BURNOUT_UNBOUNDED',
        severity: 'warning',
        message:
          `solveFor("${label}"): the pool-boiling burnout bound could not be evaluated ` +
          `(critical heat flux unavailable at the pool state) — the allowable power is limited by the ` +
          `junction temperature ONLY; verify it against the pool's dryout limit separately.`,
      });
    }
    if (extra) result.warnings.push(extra);
    if (binding === 'loop') {
      result.warnings.push({
        code: 'SOLVEFOR_LOOP_LIMITED',
        severity: 'warning',
        message:
          `solveFor("${label}"): the allowable power is capped by the attached cycle — the loop has no ` +
          `sub-critical operating point above this load, though the die stays under its junction limit.`,
      });
    }
    const sfr: SolveForResult = { label, method: 'bisection', solves: plateSolves, converged };
    if (Number.isFinite(power)) sfr.allowablePower = power;
    if (Number.isFinite(achieved)) sfr.achievedJunctionTemp = achieved;
    sfr.bindingConstraint = binding;
    attachLoopReadout(sfr, cyc, poolSource, getSeed);
    if (sfr.loop) {
      if (capacity !== undefined && Number.isFinite(capacity)) sfr.loop.capacity = capacity;
      if (Number.isFinite(turndownFloor)) sfr.loop.turndownFloor = turndownFloor;
    }
    result.solveForResult = sfr;
    stampCoupledProvenance(result);
    return result;
  };

  const notConverged = (why: string): PlateSimResult => {
    const totalInput = input.load.sources.reduce((s, r) => s + r.power, 0);
    const { result, cyc, poolSource } = forwardAt(
      input,
      run,
      commandedChargeKg,
      props,
      totalInput,
      Qref,
      getSeed,
      warmField,
      onProgress,
    );
    plateSolves++;
    mergeCuratedCycleWarnings(result.warnings, cyc);
    result.warnings.push({
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}") could not determine an allowable power (${why}) — solved forward at the input powers instead.`,
    });
    const sfr: SolveForResult = { label, method: 'bisection', solves: plateSolves, converged: false };
    attachLoopReadout(sfr, cyc, poolSource, getSeed);
    result.solveForResult = sfr;
    stampCoupledProvenance(result);
    return result;
  };

  if (!(Number.isFinite(Qref) && Qref > 0) || !cycFeasibleAt(Qref)) {
    return notConverged('the attached cycle does not converge at its reference load');
  }
  const { x, bounded } = loopCapacity(cycFeasibleAt, Qref);
  const tf = turndownFloorOf(cycFeasibleAt, Qref);
  const capacity = bounded ? x : undefined;
  const xDes = x - sumOthers;

  if (xDes <= 0) {
    return finish(0, true, {
      code: 'SOLVEFOR_LIMIT_UNREACHABLE',
      severity: 'warning',
      message:
        `solveFor("${label}"): the attached cycle has no sub-critical operating point even at zero ` +
        `designated power (the other sources alone exceed the loop capacity) — the allowable power is 0 W.`,
    }, 'loop', capacity, tf);
  }

  const cCeil = evaluate(xDes);
  if (plateDegenerate(cCeil)) return notConverged(`the probe at the loop ceiling ${xDes.toFixed(1)} W is not finite`);
  if (acceptFeasible(cCeil)) {
    loField = probeField;
    loProbe = lastProbe; // R1/C2: the replay-cache binding rides every loField update
    lastProbe = undefined; // fail-safe: a hypothetical re-bind must MISS, never alias a stale probe
    return finish(xDes, true, undefined, 'loop', capacity, tf);
  }

  /**
   * R1/C3 (coupled-0.8.1) — CERTIFIED-CEILING bracket + floor-probe demotion.
   *
   * cCeil is already a certified INFEASIBLE upper endpoint (we are past the acceptFeasible return),
   * so it seeds the bracket directly: hi = xDes, hiC = cCeil, and `hi` only ever moves DOWN. The
   * v0.6 doubling phase — and its `if (hi <= lo) hi = xDes` / rect.power >= xDes paths that RE-RAN
   * evaluate(xDes) — is deleted outright. That re-probe was not verbatim: it re-ran the identical
   * designated power under a DIFFERENT warm field (the v0.7 cross-candidate chain), so within the
   * closure's ~2e-3 K noise it could contradict cCeil's verdict and flip the loop/junction
   * classification at the old bracketFeasible(th)-at-xDes exit on noise alone. Loop-limited
   * classification remains reachable exactly where it is CERTIFIED: the acceptFeasible(cCeil)
   * return above and the xDes <= 0 return.
   *
   * The turndown-floor probe (cLo) is DEMOTED to a fallback. It exists to certify
   * SOLVEFOR_LIMIT_UNREACHABLE ("even the minimum sustainable load is infeasible") and to seed the
   * bracket's feasible side — but when the AUTHORED power (the old bracket start) is itself
   * feasible, it already IS a feasible lo, and the floor probe proves nothing the search needs:
   * if ANY feasible point exists, LIMIT_UNREACHABLE is false by definition. So the authored power
   * is probed first (interior points only), and the floor is probed only when that probe is
   * infeasible or out of range. Certification is UNCHANGED where it matters: LIMIT_UNREACHABLE is
   * still issued only after an actual infeasible floor probe, still classified from that probe,
   * still landed at loDes — and finish() still replays that probe (the C2 cache binds on it).
   *
   * The hybrid-secant loop below keeps the C3 shape (width() exit, Tj-resolution exit, guard band,
   * SOLVEFOR_MAX_BISECTIONS cap, feasible-side landing) — plus, since 2026-08-17, the CHF-margin
   * resolution exit on burnout-signal brackets (chfResolved below). `loTj` tracks the junction
   * temperature AT `lo` for the secant and follows every lo update, exactly as before (`loRatio`
   * rides the same updates for chfResolved).
   */
  let hi = xDes;
  let hiC = cCeil;
  let lo = Number.NaN;
  let loTj = Number.NaN;
  // CHF-resolution exit: the stashed chfRatio AT `lo` (NaN when unknown/inevaluable).
  let loRatio = Number.NaN;
  let haveLo = false;
  const loDes = Math.max(0, tf - sumOthers);
  const p0 = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, xDes);
  if (loDes < p0 && p0 < xDes) {
    const c0 = evaluate(p0);
    if (plateDegenerate(c0)) return notConverged(`the probe at ${p0.toFixed(1)} W is not finite`);
    if (acceptFeasible(c0)) {
      loField = probeField;
      loProbe = lastProbe; // R1/C2: the replay-cache binding rides every loField update
      lastProbe = undefined; // fail-safe: a hypothetical re-bind must MISS, never alias a stale probe
      lo = p0;
      loTj = c0.Tj;
      loRatio = c0.chfRatio;
      haveLo = true;
    } else {
      hi = p0;
      hiC = c0;
    }
  }
  if (!haveLo) {
    const cLo = evaluate(loDes);
    if (plateDegenerate(cLo)) return notConverged(`the probe at ${loDes.toFixed(3)} W is not finite`);
    loField = probeField;
    loProbe = lastProbe; // R1/C2: the replay-cache binding rides every loField update
    lastProbe = undefined; // fail-safe: a hypothetical re-bind must MISS, never alias a stale probe
    if (!acceptFeasible(cLo)) {
      return finish(loDes, true, {
        code: 'SOLVEFOR_LIMIT_UNREACHABLE',
        severity: 'warning',
        message:
          `solveFor("${label}"): even the minimum sustainable load keeps the junction above its limit — ` +
          `no feasible power exists; the allowable power is the minimum sustainable load.`,
      }, classify(cLo), capacity, tf);
    }
    lo = loDes;
    loTj = cLo.Tj;
    loRatio = cLo.chfRatio;
  }
  /**
   * R1/C3 refinement (measured): a CHF-OVER ceiling gives the secant no usable signal — Tj is not
   * the binding function on an `over` endpoint (the 0.7.2 tjResolved exclusion's argument), so a
   * wide [lo, xDes] bracket under a CHF-over cCeil would grind hi down by midpoint / guard-band
   * steps (measured +3 probes on the CHF-bound reference leg vs the v0.6 doubling). Restore the
   * v0.6 geometric tightening for EXACTLY that case: double UP from the feasible lo until an
   * interior infeasible point tightens hi. Unlike v0.6 this never probes xDes itself (cCeil stays
   * the certified endpoint; the candidate is strictly below it), and it never runs when the
   * ceiling is infeasible on the junction alone — the secant's own regime, where a wide bracket
   * costs nothing (near-affine Tj). `lo > 0` guards the degenerate floor-at-zero shape, whose
   * bracket was equally wide pre-C3 (the old flow re-probed xDes there and midpoint-bisected).
   */
  while (hiC.over && hi >= xDes && lo > 0 && lo * 2 < xDes) {
    const next = lo * 2;
    const cd = evaluate(next);
    if (plateDegenerate(cd)) return notConverged(`the probe at ${next.toFixed(1)} W is not finite`);
    if (acceptFeasible(cd)) {
      loField = probeField;
      loProbe = lastProbe; // R1/C2: the replay-cache binding rides every loField update
      lastProbe = undefined; // fail-safe: a hypothetical re-bind must MISS, never alias a stale probe
      lo = next;
      loTj = cd.Tj;
      loRatio = cd.chfRatio;
    } else {
      hi = next;
      hiC = cd;
    }
  }
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  const nextProbe = (): number => {
    const span = hi - lo;
    const mid = 0.5 * (lo + hi);
    const hiTj = hiC.Tj;
    if (!Number.isFinite(loTj) || !Number.isFinite(hiTj)) return mid;
    if (!(loTj < Tlimit) || !(hiTj > Tlimit)) return mid;
    const secant = lo + ((Tlimit - loTj) * span) / (hiTj - loTj);
    if (!Number.isFinite(secant)) return mid;
    const guard = SECANT_GUARD_FRACTION * span;
    return Math.max(lo + guard, Math.min(hi - guard, secant));
  };
  const tjResolved = (): boolean => {
    if (hiC.over) return false;
    const hiTj = hiC.Tj;
    if (!Number.isFinite(loTj) || !Number.isFinite(hiTj)) return false;
    if (!(hiTj > Tlimit)) return false;
    return hiTj - loTj < STAGE2_TJ_RESOLUTION_K;
  };
  /**
   * The CHF-MARGIN RESOLUTION EXIT (2026-08-17, both engines — the plate-local controller's twin,
   * solveFor.ts chfResolved; constant + derivation at SOLVEFOR_CHF_RESOLUTION_REL): the
   * population tjResolved refuses — a burnout-signal (`over`) upper endpoint — terminates once
   * the span of the STASHED chfRatio across the bracket is inside the closure's own margin
   * resolution. over(hi) ⇒ ratio(hi) ≥ 1 and feasible lo ⇒ ratio(lo) < 1, so the landing's ratio
   * sits in (1 − band, 1). Loop-infeasible / inevaluable endpoints carry NaN and fall through to
   * the width() rule. CONVERGED landing at `lo`, exactly the tjResolved semantics. Native twin:
   * chfResolved in coupled.cpp.
   */
  const chfResolved = (): boolean => {
    if (!hiC.over) return false;
    if (!Number.isFinite(loRatio) || !Number.isFinite(hiC.chfRatio)) return false;
    return hiC.chfRatio - loRatio < SOLVEFOR_CHF_RESOLUTION_REL;
  };
  while (hi - lo > width() && !tjResolved() && !chfResolved() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = nextProbe();
    const tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (acceptFeasible(tm)) {
      lo = mid;
      loTj = tm.Tj;
      loRatio = tm.chfRatio;
      loField = probeField;
      loProbe = lastProbe; // R1/C2: the replay-cache binding rides every loField update
      lastProbe = undefined; // fail-safe: a hypothetical re-bind must MISS, never alias a stale probe
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (hi - lo > width() && !tjResolved() && !chfResolved()) {
    return finish(lo, false, {
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
    }, classify(hiC), capacity, tf);
  }
  return finish(lo, true, undefined, classify(hiC), capacity, tf);
}
