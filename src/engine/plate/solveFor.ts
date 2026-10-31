import { assertWebPlateDiscretization } from './discretization';
/**
 * Deterministic solve-for-power orchestration layered above the forward plate solver.
 */
import type {
  BindingConstraint,
  HeatSourceRect,
  LiquidPropTable,
  PlateSimInput,
  PlateSimResult,
  SatTable,
  SimWarning,
  SolveForResult,
  SupercriticalPropTable,
} from '../types';
import { findLoadedCells } from './voxelize';
import { tecSpecUsable } from './tec/model';
import { runPlateSimForward } from './forward';
import {
  measureBurnout,
  poolBurnoutKind,
  type ForwardPlateDiagnostics,
} from './burnout';

// ---------------------------------------------------------------------------
// E5γ (D-E5-6): solve-for-power orchestrator — a thin wrapper ABOVE the whole
// post-E7 dispatcher. Absent `solveFor` delegates to the forward solve directly
// (byte-identical fast path); present orchestrates probe forward solves that
// differ from the input only in the designated rect's power, then returns the
// forward solve AT the found allowable power (+ a post-assigned solveForResult).
// ---------------------------------------------------------------------------

/**
 * Fixed root-find policy (D-E5-6) — never adaptive, no wall clock, no randomness. Exported
 * (D-V5-1) so the coupled solve-for-power module (src/engine/coupled/) reuses the SAME numeric
 * policy for its per-candidate bracket + bisection — single-sourced, no second copy to drift.
 */
export const SOLVEFOR_DEFAULT_HI_W = 100;
export const SOLVEFOR_POWER_CAP_W = 1e6;
export const SOLVEFOR_INTERVAL_REL = 1e-4;
export const SOLVEFOR_INTERVAL_ABS_W = 1e-4;
export const SOLVEFOR_MAX_BISECTIONS = 40;

/**
 * CHF-margin resolution (2026-08-17), RELATIVE TO THE CHF DENOMINATOR — a chfRatio band, never
 * an absolute flux: a burnout-signal (`over`) bracket terminates once ratio(hi) − ratio(lo) is
 * inside this band, landing `lo` (the feasible side) CONVERGED. The exit consumes the SAME
 * stashed chfRatio that measureBurnout decides `over` from (FloodedChfDiagnostics — burnout.ts),
 * so a future effective-CHF multiplier rescales the verdict and the exit together (the
 * composition invariant of record — docs/PLAN-v2.md, Amendment 2026-08-17). Derivation
 * (measured on the two committed CHF rigs; the closure's wall tolerance W_TOL_K = 0.05 K):
 *   - analytic permission via the Cooper slope q″ = (K·ΔT)^(1/0.33): ∂ln q″ =
 *     (1/0.33)·∂ΔT/ΔT ⇒ the Picard acceptance tolerance permits up to 9.1e-3 (synthetic rig,
 *     ΔT_wall 16.62 K) / 1.62e-2 (r1150 rig, ΔT_wall 9.33 K) relative flux uncertainty — an
 *     upper bound the band must stay BELOW;
 *   - measured warm-start displacement (the quantity the exit absorbs): ~1.2e-3 end-to-end —
 *     the sizing note of record (the b780640 report: the constant "must come out at or above
 *     that displacement") — up to 4.2e-3 over the adversarial single-hop warm-seed envelope;
 *   - frozen at 5e-3: above every measurement (19 % headroom), 0.55× the tightest analytic
 *     permission. Native twin: cryo::plate::kSolveForChfResolutionRel (solve_for.hpp carries
 *     the full derivation record, the gate-amendment rationale, and the knife-edge note).
 * SCOPE OF THE MEASURED HEADROOM (per-rig-family): established at ΔT_wall 9.3–16.6 K. The
 * analytic permission scales as 1/ΔT_wall, so the "band ≤ permission" ordering inverts for a
 * family with ΔT_wall ≳ 30 K — degradation is graceful (an earlier, coarser, still
 * feasible-side landing; the width() rule still bounds every bracket), never an invalid
 * landing. Re-measure the envelope when a new family shifts the operating superheat (e.g. a
 * jet-impingement effective-CHF multiplier).
 * THIRD RIG, measured 2026-08-18 (the jet arc's own F1 re-measure — recorded here because this is
 * where a reader looks, not only in the artifact): a dT_wall 20.11 K family. Its adversarial
 * single-hop worst case measured 5.433e-3 relative, ABOVE this band — but in a quantity this
 * family NEVER REALIZES (the warm-hop seed distance that produces it does not occur in the
 * search), while its REALIZED crossing displacement stays in-band. NO RETUNE: the constant is
 * unchanged and the breach is escalated, not absorbed. Full measurement and the escalation
 * record: validation/reports/jet-chf-tier1-<sha>.txt, section F1.
 * FOURTH RIG, measured 2026-08-19 (E12γ's from-cycle F1 re-measure; SUPERSEDES the third rig's
 * number as the population worst): an R290 COUPLED rig, dT_wall 16.96 K jet-absent / 19.58 K
 * from-cycle. Its adversarial jet-absent single-hop worst case measured 5.691905e-3 relative —
 * worse than the third rig's 5.433e-3, taking the band from 0.9202x to 0.8784x of the worst hop
 * (headroom -13.84 % rather than -8.66 %). It is the SAME never-realized quantity as above (a
 * warm-hop seed distance the search does not visit), and all three FROM-CYCLE quantities are
 * inside the band. NO RETUNE, and the escalation is UNCHANGED: E12 open item 3 stays open, now
 * sized against the worse number. The coupled-vs-plate protocol explanation offered for the delta
 * is an UNTESTED HYPOTHESIS — that measurement changed rig, protocol and engine at once. Full
 * record: validation/reports/jet-fromcycle-<sha>.txt, F1 (iv).
 */
export const SOLVEFOR_CHF_RESOLUTION_REL = 5e-3;

/** Clone the input with the designated rect's power replaced (all other rects shared).
 *  Exported (D-V5-1) — the coupled module builds each candidate plate input with it. */
export function withDesignatedPower(input: PlateSimInput, index: number, power: number): PlateSimInput {
  return {
    ...input,
    load: { sources: input.load.sources.map((r, i) => (i === index ? { ...r, power } : r)) },
  };
}

/**
 * Measure the designated source's junction temperature from a FORWARD result at probe power
 * `power`. A junction-bearing rect (lumped R″ or on-slab) reads the α decoration's own
 * label-matched `contactSources.junctionTempPeak` — the FULL-PRECISION f64 PEAK objective
 * (D-V4-1), bit-equal to what the returned result reports, with the D-E7-13 TEC cold-side
 * anchoring already applied by the decoration. A rect WITHOUT a decoration entry: R″ = 0
 * (D-E5-6, a base-temperature limit) and the objective is the rect's PEAK base temperature
 * over its loaded cells (v0.4 gate review MAJOR-1 — the "Max junction temperature" label
 * demands the max here too) recomputed from the PUBLISHED f32 field (`result.T` rounds on
 * publish by contract — the ≤ 1e-5 K rounding is documented and identical in both engines;
 * the tecStages Tc anchor mirrors the decoration for a usable-`tec` rect). A failed/empty
 * forward result yields NaN, which the orchestrator maps to SOLVEFOR_NOT_CONVERGED.
 */
export function measureJunction(result: PlateSimResult, rect: HeatSourceRect): number {
  // E8/α (D-E8-7 / D-E5-6 addendum): the source is JUNCTION-BEARING ⇔ it carries a lumped R″
  // (E5α) OR it is on-slab (E8α meshed) — BOTH cases produce a label-matched contactSources entry
  // whose junctionTemp is the full-precision f64 objective (with TEC cold-side anchoring already
  // applied). A meshed source (tim splits only, contactResistance absent) would formerly have
  // fallen through to the base-temperature objective (plan-review B2), silently reverting the
  // solve to the wrong limit; matching by the entry — not by `contactResistance != null` — fixes
  // it. An R″-absent off-slab source has no entry and correctly falls through to the base limit.
  if (result.contactSources) {
    for (const e of result.contactSources) {
      // D-V4-1: the objective is the PEAK junction temperature — the UI limit is "Max junction
      // temperature", and pre-V4 this fed the MEAN-anchored junctionTemp (the reported bug: a die
      // "achieved" 85 °C while the true peak was 118.7 °C). junctionTempPeak is the same f64 stack
      // value the returned result reports, so achievedJunctionTemp is bit-equal to the die's peak.
      if (e.label === rect.label) return e.junctionTempPeak;
    }
  }
  // R″-absent designated source: Tj ≡ the anchor (the R″ = 0 flux term vanishes, D-E5-6). This is a
  // BASE-temperature limit (no die stack above the plate) — and per the v0.4 gate review (lens 1
  // MAJOR-1 + lens 2 concurrence) it is PEAK-anchored too: the UI limit says "Max junction
  // temperature", and a mean-anchored bare-base limit would be the D-V4-1 bug class surviving in
  // the one path the fix did not touch (converged solve, hotspot over the limit). The peak is read
  // from the PUBLISHED f32 field over the same loaded cells (max-over-finite, the finalizeResult
  // TbasePeak seam: -Infinity seed, n === 0 ⇒ NaN). Affine compatibility is unchanged — a bare
  // SINGLE source has the uniform P = 0 field, so its peak is affine (same shared-intercept proof);
  // multi-source bare inputs already route to bisection via otherPoweredSource.
  if (rect.tec != null && tecSpecUsable(rect.tec) && result.tecStages) {
    for (const s of result.tecStages) {
      if (s.label === rect.label) return s.Tc;
    }
  }
  const grid = { ...result.grid, solid: result.solid };
  const cells = findLoadedCells(grid, rect);
  let maxT = -Infinity;
  let n = 0;
  for (const cell of cells) {
    const v = result.T[cell];
    if (Number.isFinite(v)) {
      if (v > maxT) maxT = v;
      n++;
    }
  }
  return n > 0 ? maxT : NaN;
}
/**
 * E5γ (D-E5-6): the public plate-solve entry. `solveFor` absent ⇒ the untouched forward
 * dispatcher (byte-identical). Present ⇒ solve for the designated source's allowable power
 * under `maxJunctionTemp`, returning the forward solve at that power. Probe solves run with
 * NO progress callback; only the final (returned) forward solve reports progress.
 */
export function runPlateSim(
  input: PlateSimInput,
  onProgress?: (pct: number | null, note: string) => void,
  satTable?: SatTable | null,
  liquidTable?: LiquidPropTable | null,
  scTable?: SupercriticalPropTable | null,
): PlateSimResult {
  assertWebPlateDiscretization(input.discretization);
  const spec = input.solveFor;
  if (!spec) return runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);

  // --- designation validation: the label must match EXACTLY ONE source ------------------
  const matches: number[] = [];
  input.load.sources.forEach((r, i) => {
    if (r.label === spec.label) matches.push(i);
  });
  if (matches.length !== 1 || !Number.isFinite(spec.maxJunctionTemp)) {
    const result = runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);
    result.warnings.push({
      code: 'SOLVEFOR_BAD_SOURCE',
      severity: 'critical',
      message: !Number.isFinite(spec.maxJunctionTemp)
        ? `solveFor is invalid: maxJunctionTemp (${spec.maxJunctionTemp} K) must be finite — solved forward at the input powers instead.`
        : `solveFor label "${spec.label}" matches ${matches.length} heat sources (must match exactly one) — solved forward at the input powers instead.`,
    });
    return result;
  }
  const index = matches[0];
  const rect = input.load.sources[index];
  const Tlimit = spec.maxJunctionTemp;

  // --- mode classification (STATIC, input-determined — D-E5-6 / D-V4-1) -----------------
  // The affine closed form applies only when the forward solve is guaranteed to be the pure
  // linear E0 CG (fact #5): a uniform-h wetted mode, no channels (a channels-present input
  // uses bisection even if it degrades to E0 at runtime — the fallback is data-dependent),
  // and no usable TEC (a TEC load is solved nonlinearly from the field, D-E7-20).
  const pureE0 =
    (input.wettedMode === 'internalChannels' || input.wettedMode === 'allExceptBase') &&
    input.channels === undefined &&
    !input.load.sources.some((r) => r.tec != null && tecSpecUsable(r.tec));
  // D-V4-1: with the PEAK objective the affine two-probe is EXACT only when the argmax cell of the
  // designated rect is P-invariant, which holds iff the P = 0 field is UNIFORM over that rect
  // (then the max is simply the max-slope cell for all P > 0). That uniformity holds iff the
  // designated source is the ONLY heat entering the plate at P = 0 — no other powered source and no
  // ambient gradient — so the P = 0 field is uniformly Tcoolant. With multiple powered sources (or
  // an ambient gradient) the intercept field is non-uniform, TbasePeak(P) = max_c[a_c + s_c·P] is
  // convex piecewise-linear, the argmax can switch, and the secant is inexact — conservative on
  // interpolation, UNSAFE (overshoots the limit) on extrapolation (observed: a multi-source meshed
  // die 7.3 K over its limit). Those inputs take the EXACT bisection instead. The conditions are
  // STATIC (input-determined, identical both engines) — no runtime tolerance boundary that could
  // classify differently across engines and break the ±2-solve gate. `power > 0` on a dropped rect
  // is a SAFE over-approximation (bisection when affine would also have been exact). NOTE: the OLD
  // mean objective (junctionTemp) was affine even multi-source — averaging is linear — so this
  // narrowing is specific to the peak objective this decision introduced.
  const otherPoweredSource = input.load.sources.some((r, i) => i !== index && r.power > 0);
  const ambientGradient = input.hAmbient !== undefined && input.hAmbient > 0;
  const affineExact = pureE0 && !otherPoweredSource && !ambientGradient;
  const method: SolveForResult['method'] = affineExact ? 'affine' : 'bisection';

  // D-V4-8: the pool-boiling burnout kind (undefined ⇒ non-pool ⇒ Tj-only, no bindingConstraint).
  // STATIC / input-determined (identical both engines) — pool modes never take the affine path.
  const poolKind = poolBurnoutKind(input);

  let solves = 0;
  /** A probe's junction objective + its pool-burnout state (`over` ⇒ burnt out; `evaluable` ⇒ the
   *  burnout bound could be computed; `chfRatio` = the SAME stashed ratio the `over` verdict was
   *  decided from, NaN off the flooded-CHF path — the CHF-resolution exit's signal). Non-pool
   *  probes are `{ over: false, evaluable: true, chfRatio: NaN }`. */
  const probe = (power: number): { Tj: number; over: boolean; evaluable: boolean; chfRatio: number; result: PlateSimResult } => {
    const diagnostics: ForwardPlateDiagnostics = {};
    const result = runPlateSimForward(
      withDesignatedPower(input, index, power),
      undefined,
      satTable,
      liquidTable,
      scTable,
      diagnostics,
    );
    solves++;
    const Tj = measureJunction(result, rect);
    const b =
      poolKind === undefined
        ? { over: false, evaluable: true, chfRatio: NaN }
        : measureBurnout(result, input, poolKind, diagnostics);
    return { Tj, over: b.over, evaluable: b.evaluable, chfRatio: b.chfRatio, result };
  };
  // feasible(P) = (Tj ≤ L) ∧ (below burnout). Bracketing keeps the strict Tj<L / bisection the ≤L
  // boundary the pre-V4.2 Tj-only paths used, AND-ing `!over`, so every non-pool (over===false) path
  // is byte-identical. Two helpers keep the two boundaries explicit.
  const bracketFeasible = (p: { Tj: number; over: boolean }): boolean => p.Tj < Tlimit && !p.over;

  /** Final verification forward solve at `power` — the RETURNED result (warnings ride through). D-V4-8:
   *  `bindingConstraint` is post-assigned (present-IFF a pool mode ran); an inevaluable pool burnout
   *  bound (all-invalid σ) appends SOLVEFOR_BURNOUT_UNBOUNDED so the Tj-only fallback is never silent. */
  const finish = (
    power: number,
    converged: boolean,
    extra?: SimWarning,
    bindingConstraint?: BindingConstraint,
  ): PlateSimResult => {
    const diagnostics: ForwardPlateDiagnostics = {};
    const result = runPlateSimForward(
      withDesignatedPower(input, index, power),
      onProgress,
      satTable,
      liquidTable,
      scTable,
      diagnostics,
    );
    solves++;
    const achieved = measureJunction(result, rect);
    // The burnout bound was requested (pool mode) but could not be evaluated at the returned solve
    // (qCHF non-finite / nothing submerged): the reported allowable is Tj-only — say so.
    if (poolKind !== undefined && Number.isFinite(achieved) && !measureBurnout(result, input, poolKind, diagnostics).evaluable) {
      result.warnings.push({
        code: 'SOLVEFOR_BURNOUT_UNBOUNDED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the pool-boiling burnout bound could not be evaluated ` +
          `(critical heat flux unavailable at the pool state) — the allowable power is limited by the ` +
          `junction temperature ONLY; verify it against the pool's dryout limit separately.`,
      });
    }
    if (extra) result.warnings.push(extra);
    const sfr: SolveForResult = { label: spec.label, method, solves, converged };
    // Finite-guarded post-assigns (D-E7-21: the golden canonicalizer throws on non-finite).
    if (Number.isFinite(power)) sfr.allowablePower = power;
    if (Number.isFinite(achieved)) sfr.achievedJunctionTemp = achieved;
    // Present-IFF a pool mode ran solve-for (the presence rule — non-pool solve-for stays byte-frozen).
    if (bindingConstraint !== undefined) sfr.bindingConstraint = bindingConstraint;
    result.solveForResult = sfr;
    return result;
  };

  /** Degenerate designation (non-finite probe / slope): forward at the INPUT powers. */
  const notConverged = (why: string): PlateSimResult => {
    const result = runPlateSimForward(input, onProgress, satTable, liquidTable, scTable);
    solves++;
    result.warnings.push({
      code: 'SOLVEFOR_NOT_CONVERGED',
      severity: 'warning',
      message: `solveFor("${spec.label}") could not determine an allowable power (${why}) — solved forward at the input powers instead.`,
    });
    result.solveForResult = { label: spec.label, method, solves, converged: false };
    return result;
  };

  const unreachable = (Tj0: number): PlateSimResult =>
    finish(
      0,
      true,
      {
        code: 'SOLVEFOR_LIMIT_UNREACHABLE',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the junction limit ${Tlimit.toFixed(2)} K is below the ` +
          `zero-power junction temperature ${Tj0.toFixed(2)} K — no positive power satisfies it; ` +
          `the allowable power is 0 W.`,
      },
      // The junction limit itself is unreachable ⇒ the junction binds (pool modes only).
      poolKind === undefined ? undefined : 'junction',
    );

  // --- shared leading probe at P = 0 -----------------------------------------------------
  // A NON-finite zero-probe does NOT fail the solve on the bisection path: a closure-driven
  // mode whose h scales with q″ (the bath's nucleate pool) has no Robin anchor at exactly
  // 0 W and legitimately cannot solve there — feasibility at 0 stays UNKNOWN and the
  // bracketing below detects unreachability as "no probe was ever feasible" instead.
  const t0 = probe(0);
  const zeroKnown = Number.isFinite(t0.Tj);
  if (zeroKnown && t0.Tj > Tlimit) return unreachable(t0.Tj);

  if (method === 'affine') {
    // The pure-E0 forward is well-posed at 0 W (the uniform-h Robin set always anchors), so a
    // non-finite zero probe here is a genuine degeneracy (dropped/excluded designated rect).
    if (!zeroKnown) return notConverged('the zero-power junction temperature is not finite');
    // Two probes + superposition (fact #5): junctionTempPeak(P) is affine on THIS classified path.
    // D-V4-1: the classification above admits `affine` only when the designated rect is the sole
    // heat entering the plate at P = 0 (no other powered source, no ambient gradient), so the P = 0
    // field is uniformly Tcoolant, the argmax cell is the max-slope cell for all P > 0 (P-invariant),
    // and the peak IS affine — the two-probe secant is exact. Multi-source / ambient-gradient inputs
    // were routed to the exact bisection below, so the convex-secant overshoot cannot occur here.
    const P1 = rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W;
    const t1 = probe(P1);
    if (!Number.isFinite(t1.Tj)) return notConverged(`the probe at ${P1.toFixed(1)} W is not finite`);
    const slope = (t1.Tj - t0.Tj) / (P1 - 0);
    if (!Number.isFinite(slope) || slope <= 0)
      return notConverged(`the junction temperature does not increase with power (slope ${slope} K/W)`);
    const pStar = (Tlimit - t0.Tj) / slope;
    if (!Number.isFinite(pStar)) return notConverged('the closed-form power is not finite');
    if (pStar > SOLVEFOR_POWER_CAP_W) {
      // Review NOTE-2 (γ adversarial review): the SAME over-range semantics as the bisection
      // bracket cap — an over-range limit reports the cap as a LOWER BOUND, not converged,
      // instead of a physically absurd "converged" closed-form power.
      return finish(SOLVEFOR_POWER_CAP_W, false, {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the closed-form allowable power exceeds the ` +
          `${SOLVEFOR_POWER_CAP_W.toExponential(0)} W cap — the reported allowable power is a lower bound.`,
      });
    }
    return finish(pStar, true);
  }

  // --- generic deterministic bisection (every non-pure-E0 path) --------------------------
  // D-V4-8: feasibility is (Tj ≤ L) ∧ (below burnout). For a pool mode `bindingConstraint` is
  // classified from the FINAL infeasible upper bracket `hiProbe`: junction over ⇒ 'junction',
  // else the pool-burnout kind ('chf'/'filmBoiling'). junction-first tie-break is deterministic.
  const classify = (hiP: { Tj: number; over: boolean }): BindingConstraint | undefined =>
    poolKind === undefined ? undefined : hiP.Tj > Tlimit ? 'junction' : poolKind;

  let lo = 0; // invariant once loFeasible: feasible(lo) (Tj ≤ Tlimit ∧ below burnout)
  let loFeasible = zeroKnown; // zeroKnown ⇒ Tj(0) ≤ Tlimit ∧ (0 W never burns out) — feasible
  // CHF-resolution exit: the stashed chfRatio AT `lo` (NaN off the flooded-CHF path / when
  // inevaluable). Follows every lo update.
  let loRatio = t0.chfRatio;
  // Review NOTE-3 (γ adversarial review): the initial bracket is clamped to the cap so the
  // 1e6 W invariant holds even when the authored power exceeds it (and the cap-reached
  // NOT_CONVERGED message stays accurate — it reports the cap, never the authored power).
  let hi = Math.min(rect.power > 0 ? rect.power : SOLVEFOR_DEFAULT_HI_W, SOLVEFOR_POWER_CAP_W);
  let th = probe(hi);
  if (!Number.isFinite(th.Tj)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  while (bracketFeasible(th) && hi < SOLVEFOR_POWER_CAP_W) {
    lo = hi;
    loFeasible = true;
    loRatio = th.chfRatio;
    hi = Math.min(hi * 2, SOLVEFOR_POWER_CAP_W);
    th = probe(hi);
    if (!Number.isFinite(th.Tj)) return notConverged(`the probe at ${hi.toFixed(1)} W is not finite`);
  }
  if (bracketFeasible(th)) {
    // Even the 1e6 W cap stays feasible: report the cap as a LOWER BOUND, not converged.
    return finish(
      hi,
      false,
      {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): the junction limit is not reached even at the ` +
          `${SOLVEFOR_POWER_CAP_W.toExponential(0)} W bracketing cap — the reported allowable ` +
          `power is a lower bound.`,
      },
      // Feasible all the way to the cap ⇒ nothing bound within range; the junction was the target.
      poolKind === undefined ? undefined : 'junction',
    );
  }
  // Bracketed: feasible(lo) and infeasible(hi). Retain the infeasible upper probe for the
  // bindingConstraint classification (no extra solve). Pure interval bisection — midpoint
  // probes, no interpolation. Termination: the interval width, OR (2026-08-17, both engines)
  // the CHF-MARGIN RESOLUTION EXIT — on a burnout-signal (`over`) bracket, once the span of the
  // stashed chfRatio across the bracket is inside SOLVEFOR_CHF_RESOLUTION_REL both endpoints are
  // the same operating point as far as the flooded closure resolves its CHF margin, and `lo`
  // (the feasible side) is the honest CONVERGED landing — further probing would bisect the
  // closure's own noise (the pool warm-start negative result's mechanism). The ratios are the
  // SAME stashed values the `over` verdicts were decided from, so over(hi) ⇒ ratio(hi) ≥ 1 and
  // feasible lo ⇒ ratio(lo) < 1: the landing's ratio sits in (1 − band, 1). An inevaluable
  // endpoint (NaN — the SOLVEFOR_BURNOUT_UNBOUNDED degeneracy) falls through to the width()
  // rule. Native twin: chfResolved in simulate.cpp (identical guards, identical constant).
  let hiProbe: { Tj: number; over: boolean; chfRatio: number } = th;
  let iter = 0;
  const width = (): number => Math.max(SOLVEFOR_INTERVAL_REL * hi, SOLVEFOR_INTERVAL_ABS_W);
  const chfResolved = (): boolean => {
    if (poolKind !== 'chf' || !hiProbe.over) return false;
    if (!Number.isFinite(loRatio) || !Number.isFinite(hiProbe.chfRatio)) return false;
    return hiProbe.chfRatio - loRatio < SOLVEFOR_CHF_RESOLUTION_REL;
  };
  while (hi - lo > width() && !chfResolved() && iter < SOLVEFOR_MAX_BISECTIONS) {
    const mid = 0.5 * (lo + hi);
    const tm = probe(mid);
    if (!Number.isFinite(tm.Tj)) return notConverged(`the probe at ${mid.toFixed(3)} W is not finite`);
    if (tm.Tj <= Tlimit && !tm.over) {
      lo = mid;
      loFeasible = true;
      loRatio = tm.chfRatio;
    } else {
      hi = mid;
      hiProbe = tm;
    }
    iter++;
  }
  if (!loFeasible) {
    // lo never left 0 and Tj(0) was unknowable (the zero-flux closure refusal above): no probe
    // above 0 W ever met the limit — the allowable power is 0, the definite infimum answer.
    // The returned solve at 0 W may itself refuse (the same zero-flux degeneracy); the
    // finite-guarded achievedJunctionTemp is then absent.
    return finish(
      0,
      true,
      {
        code: 'SOLVEFOR_LIMIT_UNREACHABLE',
        severity: 'warning',
        message:
          `solveFor("${spec.label}"): no probed power above 0 W keeps the junction under ` +
          `${Tlimit.toFixed(2)} K — no positive power satisfies it; the allowable power is 0 W.`,
      },
      classify(hiProbe),
    );
  }
  if (hi - lo > width() && !chfResolved()) {
    // Unreachable with the fixed policy (<= 34 halvings from the 1e6 W cap to the 1e-4 W
    // floor) — kept as a hard determinism guard. Guarded by !chfResolved() too (the coupled
    // tjResolved pattern): a resolution-exit landing is CONVERGED, not a give-up.
    return finish(
      lo,
      false,
      {
        code: 'SOLVEFOR_NOT_CONVERGED',
        severity: 'warning',
        message: `solveFor("${spec.label}"): the bisection iteration cap was reached; the reported allowable power is the best feasible iterate.`,
      },
      classify(hiProbe),
    );
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies BOTH the limit and the burnout bound —
  // reached because the POWER bracket closed (width()) or because the chfRatio span closed inside
  // the closure's own CHF-margin resolution (chfResolved).
  return finish(lo, true, undefined, classify(hiProbe));
}

