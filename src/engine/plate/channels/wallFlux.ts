/**
 * M7.3 — local wall-flux closure for saturated-boiling faces ([F]-tier).
 *
 * The local coupling at a wetted face is q″ = h(q″)·(Tw − Tf), where h is the
 * Gungor–Winterton coefficient. h depends on q″ TWICE: through the Cooper pool
 * term (∝ q″^0.67, sub-unity — benign) AND through the enhancement factor
 * E = 1 + 24000·Bo^1.16 + …, with Bo ∝ q″. That second dependence makes the
 * Picard slope d(h·ΔT)/dq″ exceed 1 exactly where boiling dominates, so plain
 * fixed-point substitution oscillates or diverges in the regime this product
 * cares most about (validation-panel finding; see docs/PLAN-E1-native.md
 * "Panel-synthesis corrections").
 *
 * Mandated solve (determinism rulebook, ARCHITECTURE-v2 §8): safeguarded
 * bisection on ln q″ with a FIXED 40 steps — this closure sits under the
 * flow-split's finite differences, so it must be smooth in its inputs and
 * byte-deterministic; 2⁻⁴⁰ of the ln-bracket is below f64 noise, and there is
 * no convergence branch to make the iterate count data-dependent.
 *
 * Bracket: [0.1·hL·ΔT, min(10 MW/m², 0.8·q_CHF_Zuber)].
 *  - The low end is always on the r<0 side: h ≥ E·hL and the Froude-corrected
 *    E stays above ~0.25 even at Fr = 1e-6, so h(q_lo)·ΔT > 0.1·hL·ΔT = q_lo.
 *  - If r(q_cap) < 0 the demanded flux exceeds the cap everywhere in range —
 *    the thermal-runaway signature. We clamp to q_cap and report chf: true;
 *    the caller emits DRYOUT_RISK (critical, marginK = 0). Never iterate past
 *    the correlation's validity; never NaN.
 *
 * The returned h is q″/ΔT (not h(q″)): at the root they agree to bracket
 * resolution, and q″/ΔT makes the conduction solver's Robin outflow reproduce
 * q″ exactly — the march↔FDM energy closure is exact by construction.
 */
import type { GWFactors, GungorWintertonInput } from './correlations';
import { gungorWinterton, gwFactors, zuberCHF } from './correlations';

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
   * Surface tension for the Zuber CHF bracket cap, N/m. ≤ 0 (e.g. the
   * SatTable's 0-fill for fluids without sigma) disables the CHF cap and the
   * hard 10 MW/m² cap alone bounds the bracket.
   */
  sigma: number;
}

export interface WallFluxResult {
  /** Converged wall heat flux, W/m² (clamped to the cap when chf). */
  qpp: number;
  /** Robin coefficient q″/ΔT, W/(m²·K); single-phase-like GW value when ΔT ≤ 0. */
  h: number;
  /** True when the demanded flux exceeded the CHF-derived cap (runaway). */
  chf: boolean;
  /** Factors at the returned q″ (for audits/diagnostics). */
  factors: GWFactors;
}

/**
 * Solve q″ = h_GW(q″)·(Tw − Tf) for one face. Deterministic: fixed 40
 * ln-bisections, no tolerance branch. ΔT ≤ 0 ⇒ q″ = 0 with the Bo = 0
 * convective coefficient (no boiling against the gradient, no NaN).
 */
export function solveWallFlux(inp: WallFluxInput): WallFluxResult {
  const dT = inp.Tw - inp.Tf;

  // Reusable GW input; only qpp mutates across evaluations (hot path: this
  // runs 40× per face per outer iteration — no per-eval allocation).
  const gw: GungorWintertonInput = { ...inp.state, qpp: 0 };

  if (dT <= 0) {
    const { h, factors } = gungorWinterton(gw); // qpp = 0 ⇒ Bo = 0, pool term 0
    return { qpp: 0, h, chf: false, factors };
  }

  const hL = gwFactors(gw).hL; // hL is qpp-independent
  const qLo = 0.1 * hL * dT;

  let qHi = Q_HARD_CAP;
  if (inp.sigma > 0) {
    const chfCap = 0.8 * zuberCHF(inp.state.rhoF, inp.state.rhoG, inp.state.hfg, inp.sigma);
    if (chfCap < qHi) qHi = chfCap;
  }

  const residual = (q: number): number => {
    gw.qpp = q;
    return q - gungorWinterton(gw).h * dT;
  };

  // Degenerate bracket (CHF cap at/below the minimal flux) or demand above the
  // cap across the whole range: runaway — clamp and flag.
  if (qHi <= qLo || residual(qHi) < 0) {
    gw.qpp = qHi;
    const { factors } = gungorWinterton(gw);
    return { qpp: qHi, h: qHi / dT, chf: true, factors };
  }

  // Fixed-count bisection on ln q. r(qLo) < 0 by the bracket argument above;
  // r(qHi) ≥ 0 checked. No early exit — the step count is part of the contract.
  let lo = Math.log(qLo);
  let hi = Math.log(qHi);
  for (let i = 0; i < WALL_FLUX_BISECTIONS; i++) {
    const mid = 0.5 * (lo + hi);
    if (residual(Math.exp(mid)) < 0) lo = mid;
    else hi = mid;
  }
  const q = Math.exp(0.5 * (lo + hi));
  gw.qpp = q;
  const { factors } = gungorWinterton(gw);
  return { qpp: q, h: q / dT, chf: false, factors };
}
