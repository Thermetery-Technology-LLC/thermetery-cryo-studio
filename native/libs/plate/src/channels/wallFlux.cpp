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
 *
 * 1:1 transliteration of src/engine/plate/channels/wallFlux.ts. Every
 * Math.log/exp maps to std::log/std::exp with identical argument association;
 * no formula is re-bracketed (float association is observable).
 */
#include "cryo/plate/channels/wallFlux.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/plate/channels/correlations.hpp"

namespace cryo::plate {

/**
 * Generic fixed-count ln-bisection for q = h(q)·ΔT closures with concave
 * h(q). Exposed so the Kandlikar cross-check mode reuses the same
 * deterministic solve shape. Preconditions: residual(qLo) < 0 (caller's
 * bracket argument) and ΔT > 0; qHi ≤ qLo or residual(qHi) < 0 ⇒ runaway.
 */
FluxBisectionResult solveFluxBisection(const std::function<double(double)>& hOfQ, double dT,
                                       double qLo, double qHi) {
  const auto residual = [&](double q) -> double { return q - hOfQ(q) * dT; };
  if (qHi <= qLo || residual(qHi) < 0) return {qHi, true};
  double lo = std::log(qLo);
  double hi = std::log(qHi);
  for (int i = 0; i < WALL_FLUX_BISECTIONS; i++) {
    const double mid = 0.5 * (lo + hi);
    if (residual(std::exp(mid)) < 0)
      lo = mid;
    else
      hi = mid;
  }
  return {std::exp(0.5 * (lo + hi)), false};
}

/**
 * Solve q″ = [E_lag·hL + S_lag·h_pool(q″)]·(Tw − Tf) for one face.
 * Deterministic: fixed 40 ln-bisections, no tolerance branch. ΔT ≤ 0 ⇒
 * q″ = 0 with the lagged-flux GW coefficient (no boiling against the
 * gradient, no NaN).
 */
WallFluxResult solveWallFlux(const WallFluxInput& inp) {
  const double dT = inp.Tw - inp.Tf;

  // E/S/hL frozen at the lagged bin flux (see header). A caller may hand us the
  // per-bin bundle to skip the recompute (pure hoist — identical value).
  const double lag = std::max(0.0, inp.laggedQpp);
  GWFactors factors;
  if (inp.factors.has_value()) {
    factors = *inp.factors;
  } else {
    GungorWintertonInput lagState = inp.state;
    lagState.qpp = lag;
    factors = gwFactors(lagState);
  }
  const double E = factors.E;
  const double S = factors.S;
  const double hL = factors.hL;
  const auto poolOf = [&](double q) -> double { return cooperPoolH(inp.state.pr, inp.state.mGramsPerMol, q); };

  if (dT <= 0) {
    return {0, E * hL + S * poolOf(lag), false, factors};
  }

  const double qLo = 0.1 * hL * dT;
  double qHi = Q_HARD_CAP;
  if (inp.sigma > 0) {
    const double chfCap = 0.8 * zuberCHF(inp.state.rhoF, inp.state.rhoG, inp.state.hfg, inp.sigma);
    if (chfCap < qHi) qHi = chfCap;
  }

  const auto hOfQ = [&](double q) -> double { return E * hL + S * poolOf(q); };
  const FluxBisectionResult r = solveFluxBisection(hOfQ, dT, qLo, qHi);
  return {r.q, r.q / dT, r.runaway, factors};
}

}  // namespace cryo::plate
