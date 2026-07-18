/**
 * M8.2 — parallel-channel flow split ([F]-tier).
 *
 * Solves ΔP_i(ṁ_i) = ΔP* for all fed channels with Σṁ_i = ṁ_total, where
 * ΔP_i is evaluated by the hydraulic march (prescribed lagged duty — design
 * D4). Damped secant-like updates against a weighted-target common ΔP:
 *
 *   init      ṁ_i = ṁ_total·Ā_i/ΣĀ            (mean-area weighted)
 *   iterate   slope_i = (ΔP_i(1.001·ṁ_i) − ΔP_i(ṁ_i))/(0.001·ṁ_i)   (fixed FD step)
 *             ΔP*     = Σ w_i·ΔP_i / Σ w_i,   w_i = 1/slope_i
 *             Δṁ_i    = 0.7·(ΔP* − ΔP_i)/slope_i, clamped to ±50% of ṁ_i
 *             floor   ṁ_i ≥ 0.02·ṁ_total/N, then rescale to Σ = ṁ_total
 *   exit      spread = (maxΔP − minΔP)/max(mean ΔP, 1 Pa) < 1e-3
 *             (data-deterministic tolerance exit — nothing finite-differences
 *             through the split itself; rulebook ARCHITECTURE-v2 §8), cap 12.
 *
 * LEDINEGG: two-phase ΔP(ṁ) at fixed duty can be NON-monotonic; a negative FD
 * slope at any iterate substitutes its magnitude (keeps the update
 * stabilizing) and marks `ledinegg` — the caller emits LEDINEGG_RISK, whose
 * wording is explicit that the converged split is ONE admissible solution and
 * real hardware may sit on a worse branch. No uniqueness pretense.
 *
 * Determinism: fixed relative FD step, fixed damping/clamps/floor, fixed cap,
 * ascending channel order everywhere; the tolerance exit depends only on
 * computed values. Non-convergence keeps the last iterate (caller emits
 * CHANNEL_SPLIT_NOT_CONVERGED).
 *
 * The evaluator is injected so couple.ts binds it to marchChannel with the
 * current duty pattern, and tests can drive synthetic ΔP(ṁ) shapes directly.
 */
import type { MarchResult } from './march';

/**
 * The split reads ONLY `dP` off each per-channel march result and hands the results back
 * verbatim, so it is generic over the march-result type `M` (the E7β single-phase orchestrator
 * reuses it with its own SinglePhaseMarchResult — D-E7-8). The default `M = MarchResult` keeps
 * every two-phase call site (couple.ts) and the flowSplit tests unchanged. Type-only
 * generalization — byte-identical arithmetic; the native twin templates the same way (β.3).
 */
export interface SplitOptions {
  /** Iteration cap. Fixed default 12 (never adaptive). */
  maxIterations?: number;
  /** Relative spread exit threshold. Default 1e-3. */
  spreadTol?: number;
  /**
   * Warm-start distribution (kg/s). Used instead of the mean-area init when
   * the length matches and every entry is finite and positive; rescaled to
   * Σ = ṁ_total. LOAD-BEARING under Ledinegg multiplicity: restarting from
   * the equal split every outer evaluation can hop between admissible
   * branches and inject large duty/wall swings into the CHT loop —
   * continuation from the previous solution keeps the split on one branch
   * (deterministically: the branch reachable from the initial equal split).
   */
  initialMdot?: Float64Array;
}

export interface SplitResult<M = MarchResult> {
  /** Converged (or last-iterate) per-channel mass flows, kg/s; Σ = ṁ_total. */
  mdot: Float64Array;
  /** March results at the returned ṁ_i (the states couple.ts consumes). */
  results: M[];
  /** Per-channel ΔP at the returned ṁ_i, Pa. */
  dP: Float64Array;
  /** Slope-weighted common ΔP target, Pa. */
  dPCommon: number;
  /** Final relative ΔP spread. */
  spread: number;
  iterations: number;
  converged: boolean;
  /** A negative ΔP–ṁ slope was encountered (multiplicity possible). */
  ledinegg: boolean;
  /** max(ṁ_i)/min(ṁ_i) — maldistribution indicator for the caller's warning. */
  ratio: number;
}

const DAMPING = 0.7;
const FD_REL_STEP = 1e-3;
const CLAMP_FRAC = 0.5;
const FLOOR_FRAC = 0.02;

export function splitFlow<M extends { dP: number } = MarchResult>(
  mdotTotal: number,
  meanAreas: Float64Array,
  evalChannel: (i: number, mdot: number) => M,
  opts?: SplitOptions,
): SplitResult<M> {
  const n = meanAreas.length;
  const cap = opts?.maxIterations ?? 12;
  const tol = opts?.spreadTol ?? 1e-3;

  const mdot = new Float64Array(n);
  const dP = new Float64Array(n);
  const results: M[] = new Array(n);

  // Trivial single-channel assignment — zero iterations by contract.
  if (n === 1) {
    mdot[0] = mdotTotal;
    results[0] = evalChannel(0, mdotTotal);
    dP[0] = results[0].dP;
    return {
      mdot,
      results,
      dP,
      dPCommon: dP[0],
      spread: 0,
      iterations: 0,
      converged: true,
      ledinegg: false,
      ratio: 1,
    };
  }

  // Warm start (continuation) when a valid previous distribution is given;
  // otherwise the mean-area-weighted initial split.
  const init = opts?.initialMdot;
  let warmValid = init !== undefined && init.length === n;
  if (warmValid && init) {
    for (let i = 0; i < n; i++) {
      if (!(init[i] > 0) || !Number.isFinite(init[i])) {
        warmValid = false;
        break;
      }
    }
  }
  if (warmValid && init) {
    let s = 0;
    for (let i = 0; i < n; i++) s += init[i];
    for (let i = 0; i < n; i++) mdot[i] = (mdotTotal * init[i]) / s;
  } else {
    let areaSum = 0;
    for (let i = 0; i < n; i++) areaSum += meanAreas[i];
    for (let i = 0; i < n; i++) mdot[i] = (mdotTotal * meanAreas[i]) / areaSum;
  }

  let ledinegg = false;
  let converged = false;
  let spread = Number.POSITIVE_INFINITY;
  let dPCommon = 0;
  let iterations = 0;
  const floor = (FLOOR_FRAC * mdotTotal) / n;

  for (let k = 0; k < cap; k++) {
    iterations = k + 1;

    // Evaluate ΔP_i and its FD slope at the current iterate.
    const slope = new Float64Array(n);
    let dPMin = Number.POSITIVE_INFINITY;
    let dPMax = 0;
    let dPMean = 0;
    for (let i = 0; i < n; i++) {
      const r = evalChannel(i, mdot[i]);
      results[i] = r;
      dP[i] = r.dP;
      const dm = FD_REL_STEP * mdot[i];
      const rPlus = evalChannel(i, mdot[i] + dm);
      let s = (rPlus.dP - r.dP) / dm;
      if (s <= 0) {
        ledinegg = true;
        s = Math.abs(s); // magnitude surrogate keeps the update stabilizing
      }
      // Relative slope floor: never divide by ~0 (flat characteristic).
      const sFloor = (1e-9 * Math.max(r.dP, 1)) / mdot[i];
      slope[i] = Math.max(s, sFloor);
      if (r.dP < dPMin) dPMin = r.dP;
      if (r.dP > dPMax) dPMax = r.dP;
      dPMean += r.dP;
    }
    dPMean /= n;

    // Slope-weighted common target and the tolerance exit (pre-update, so the
    // returned mdot/results/dP are the consistent converged set).
    let wSum = 0;
    let wdSum = 0;
    for (let i = 0; i < n; i++) {
      const w = 1 / slope[i];
      wSum += w;
      wdSum += w * dP[i];
    }
    dPCommon = wdSum / wSum;
    spread = (dPMax - dPMin) / Math.max(dPMean, 1);
    if (spread < tol) {
      converged = true;
      break;
    }
    if (k === cap - 1) break; // last evaluation stands as the returned iterate

    // Damped, clamped update toward the common ΔP; floor + exact-mass rescale.
    for (let i = 0; i < n; i++) {
      let dm = (DAMPING * (dPCommon - dP[i])) / slope[i];
      const clamp = CLAMP_FRAC * mdot[i];
      if (dm > clamp) dm = clamp;
      else if (dm < -clamp) dm = -clamp;
      mdot[i] += dm;
      if (mdot[i] < floor) mdot[i] = floor;
    }
    let sum = 0;
    for (let i = 0; i < n; i++) sum += mdot[i];
    const scale = mdotTotal / sum;
    for (let i = 0; i < n; i++) mdot[i] *= scale;
  }

  let mMin = Number.POSITIVE_INFINITY;
  let mMax = 0;
  for (let i = 0; i < n; i++) {
    if (mdot[i] < mMin) mMin = mdot[i];
    if (mdot[i] > mMax) mMax = mdot[i];
  }

  return { mdot, results, dP, dPCommon, spread, iterations, converged, ledinegg, ratio: mMax / mMin };
}
