/**
 * M7.3/M8 — local wall-flux closure for saturated-boiling faces ([F]-tier).
 *
 * The local coupling at a wetted face is q″ = h(q″)·(Tw − Tf), with h the
 * Gungor–Winterton coefficient. GW gives h TWO flux dependencies:
 *   1. the Cooper pool term ∝ q″^0.67 — sub-unity, a clean contraction;
 *   2. the enhancement factor E = 1 + 24000·Bo^1.16 + …, Bo ∝ q″ —
 *      SUPERLINEAR (exponent 1.16 > 1).
 * Dependence (2) is poison inside a pointwise wall-temperature closure: in
 * boiling-dominated states (low G, high Bo — e.g. G ≈ 50 kg/m²s) the balance
 * q = h(q)·ΔT then has NO stable root — the RHS overtakes q from below, the
 * only crossing is the unstable runaway threshold, and h(ΔT) along it is
 * non-monotone. No outer scheme converges on that map (verified empirically
 * on the sample plate: Picard, tangent-Newton and Anderson all ring).
 *
 * RESOLUTION (documented model choice): Bo inside E and S is evaluated at the
 * LAGGED BIN FLUX — the under-relaxed duty state the outer loop already
 * maintains — not at the unknown q″. Physically, E's Bo term models bulk-flow
 * agitation by generated vapor: a channel/bin-scale quantity, not a local
 * wall-point one. The closure then solves
 *     q″ = [E_lag·hL + S_lag·h_pool(q″)]·ΔT
 * whose RHS is concave (Cooper 0.67) ⇒ a unique stable root, found by a
 * FIXED 40-step safeguarded bisection on ln q″ (determinism rulebook: this
 * sits under the flow-split's finite differences — smooth in inputs, no
 * convergence branch). At outer convergence Bo_lag equals the converged bin
 * flux, so the correlation is fully self-consistent. This refines the
 * validation panel's bisection mandate: bisection is kept, and the term that
 * made even bisection ill-posed is frozen at the lagged flux.
 *
 * Bracket [0.1·hL·ΔT, min(10 MW/m², 0.8·q_CHF_Zuber)]:
 *  - low end always on the r<0 side (h ≥ E_lag·hL with the Froude-corrected
 *    E_lag ≥ ~0.25 even at Fr = 1e-6);
 *  - r(q_cap) < 0 ⇒ demanded flux exceeds the cap everywhere — runaway; clamp
 *    to the cap and report chf: true (caller emits DRYOUT_RISK critical,
 *    marginK = 0). Never iterate past validity; never NaN.
 *
 * The returned h is q″/ΔT: at the root they agree to bracket resolution, and
 * q″/ΔT makes the conduction solver's Robin outflow reproduce q″ exactly —
 * march↔FDM energy closure is exact by construction.
 */
import type { GWFactors, GungorWintertonInput } from './correlations';
import { cooperPoolH, gwFactors, zuberCHF } from './correlations';

/** Hard flux cap when no usable CHF estimate exists, W/m². */
export const Q_HARD_CAP = 1e7;
/** Fixed bisection step count — never adaptive (determinism rulebook). */
export const WALL_FLUX_BISECTIONS = 40;

export interface WallFluxInput {
  /** Wall (solid-cell) temperature from the previous conduction solve, K. */
  Tw: number;
  /** Local fluid temperature (Tsat at the bin's pressure), K. */
  Tf: number;
  /** Gungor–Winterton state at this face's bin; qpp is the unknown here. */
  state: Omit<GungorWintertonInput, 'qpp'>;
  /**
   * Lagged bin heat flux for the E/S factors, W/m² (the outer loop's relaxed
   * duty state divided by the bin's wetted area). See the header — this is
   * what makes the closure well-posed in boiling-dominated states.
   */
  laggedQpp: number;
  /**
   * Surface tension for the Zuber CHF bracket cap, N/m. ≤ 0 (e.g. the
   * SatTable's 0-fill for fluids without sigma) disables the CHF cap and the
   * hard 10 MW/m² cap alone bounds the bracket.
   */
  sigma: number;
  /**
   * Pre-frozen E/S/hL bundle for this face's BIN. The GW factors are a pure
   * function of `state` (at the lagged flux) and never depend on ΔT, so a
   * caller that evaluates many faces of the same bin may compute the bundle
   * ONCE and pass it here — the solver then skips its own gwFactors call. When
   * absent the solver computes it internally (identical value); presence is a
   * pure hoist and MUST leave every output byte-identical.
   */
  factors?: GWFactors;
}

export interface WallFluxResult {
  /** Converged wall heat flux, W/m² (clamped to the cap when chf). */
  qpp: number;
  /** Robin coefficient q″/ΔT, W/(m²·K); lagged-flux GW value when ΔT ≤ 0. */
  h: number;
  /** True when the demanded flux exceeded the CHF-derived cap (runaway). */
  chf: boolean;
  /** E/S factors at the lagged flux (audits/diagnostics). */
  factors: GWFactors;
}

/**
 * Generic fixed-count ln-bisection for q = h(q)·ΔT closures with concave
 * h(q). Exposed so the Kandlikar cross-check mode reuses the same
 * deterministic solve shape. Preconditions: residual(qLo) < 0 (caller's
 * bracket argument) and ΔT > 0; qHi ≤ qLo or residual(qHi) < 0 ⇒ runaway.
 */
export function solveFluxBisection(
  hOfQ: (q: number) => number,
  dT: number,
  qLo: number,
  qHi: number,
): { q: number; runaway: boolean } {
  const residual = (q: number): number => q - hOfQ(q) * dT;
  if (qHi <= qLo || residual(qHi) < 0) return { q: qHi, runaway: true };
  let lo = Math.log(qLo);
  let hi = Math.log(qHi);
  for (let i = 0; i < WALL_FLUX_BISECTIONS; i++) {
    const mid = 0.5 * (lo + hi);
    if (residual(Math.exp(mid)) < 0) lo = mid;
    else hi = mid;
  }
  return { q: Math.exp(0.5 * (lo + hi)), runaway: false };
}

/**
 * Solve q″ = [E_lag·hL + S_lag·h_pool(q″)]·(Tw − Tf) for one face.
 * Deterministic: fixed 40 ln-bisections, no tolerance branch. ΔT ≤ 0 ⇒
 * q″ = 0 with the lagged-flux GW coefficient (no boiling against the
 * gradient, no NaN).
 */
export function solveWallFlux(inp: WallFluxInput): WallFluxResult {
  const dT = inp.Tw - inp.Tf;

  // E/S/hL frozen at the lagged bin flux (see header). A caller may hand us the
  // per-bin bundle to skip the recompute (pure hoist — identical value).
  const lag = Math.max(0, inp.laggedQpp);
  const factors = inp.factors ?? gwFactors({ ...inp.state, qpp: lag });
  const { E, S, hL } = factors;
  const poolOf = (q: number): number => cooperPoolH(inp.state.pr, inp.state.mGramsPerMol, q);

  if (dT <= 0) {
    return { qpp: 0, h: E * hL + S * poolOf(lag), chf: false, factors };
  }

  const qLo = 0.1 * hL * dT;
  let qHi = Q_HARD_CAP;
  if (inp.sigma > 0) {
    const chfCap = 0.8 * zuberCHF(inp.state.rhoF, inp.state.rhoG, inp.state.hfg, inp.sigma);
    if (chfCap < qHi) qHi = chfCap;
  }

  const hOfQ = (q: number): number => E * hL + S * poolOf(q);
  const { q, runaway } = solveFluxBisection(hOfQ, dT, qLo, qHi);
  return { qpp: q, h: q / dT, chf: runaway, factors };
}
