// ============================================================================================
// plate_loop_split.hpp — E13/P2 parallel-BRANCH flow split (D-E13-15). HEADER-ONLY, COOLPROP-FREE.
//
// Solves ΔP_b(ṁ_b) = ΔP* over the parallel branches of one header with Σṁ_b = ṁ_total, where a
// branch "evaluation" is ONE FULL MARCH of that branch's series stations (plate_loop.cpp). It is
// deliberately NOT a fourth verbatim copy of plate/src/channels/flowSplit.cpp, whose constants and
// iteration counts are golden-pinned; the four recorded deviations are:
//
//   1. SEED/SECANT slope instead of flowSplit's 2-evaluation finite difference. A branch
//      evaluation costs N cold plate solves, so a per-iteration FD would double the price of the
//      whole loop. The seed is the Blasius-class model slope n·ΔP/ṁ (n = 1.75); a secant over the
//      previous iterate replaces it only once the step is worth differencing (|Δṁ_b| ≥ 5 %·ṁ_b) —
//      each ΔP is a Picard CHT accepted at Q_TOL_REL = 1 % / W_TOL_K = 0.05 K, so a secant over a
//      1 % step would be measuring the evaluator's own noise.
//   2. STRICT-negative Ledinegg. flowSplit flags s ≤ 0; a flat characteristic (an all-E0 manifold,
//      ΔP ≡ 0) is not a Ledinegg multiplicity, and flagging it would fire LOOP_LEDINEGG_RISK on
//      every uniform-h tray.
//   3. spreadTol 1e-2 (flowSplit: 1e-3) — a loop tolerance tighter than the evaluator's own 1 %
//      consistency is fiction. The analytic mock gates pass a tighter tol through SplitOptions.
//   4. `noHydraulics`: every branch ΔP == 0 at the FIRST evaluation ⇒ the equal split stands and
//      the caller says so (LOOP_SPLIT_NO_HYDRAULICS), rather than iterating a degenerate map.
//
// Kept verbatim from flowSplit: damping 0.7, ±50 % step clamp, 0.02·ṁ/n floor, relative slope
// floor, the slope-weighted common target, the PRE-update tolerance exit (so the returned
// mdot/dP are the consistent set), the cap break keeping the last evaluation, and the
// floor-then-exact-mass-rescale order.
//
// Determinism: ascending branch order everywhere, fixed constants (never adaptive), no history
// beyond the single previous iterate, no rand/chrono/threads (coupled::determinism_guard globs
// this file).
// ============================================================================================
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

#include "cryo/plate_loop.hpp"  // PlateLoopSplitOptions

namespace cryo::coupled::detail {

inline constexpr double kLoopSplitDamping = 0.7;
inline constexpr double kLoopSplitClampFrac = 0.5;
inline constexpr double kLoopSplitFloorFrac = 0.02;
inline constexpr double kLoopSplitSeedExponent = 1.75;      ///< ΔP ∝ ṁ^n seed slope (Blasius class).
inline constexpr double kLoopSplitSecantMinRelStep = 0.05;  ///< secant needs |Δṁ_i| ≥ 5 %·ṁ_i, else the seed.
inline constexpr double kLoopSplitSpreadTol = 1e-2;         ///< the evaluator is a CHT accepted at Q_TOL_REL 1 %.
inline constexpr double kLoopSplitSlopeFloorRel = 1e-9;
inline constexpr int kLoopSplitMaxIterations = 12;

struct LoopSplitResult {
  std::vector<double> mdot;
  std::vector<double> dP;
  double dPCommon{0};
  double spread{0};
  double ratio{1};
  int iterations{0};
  bool converged{false};
  bool ledinegg{false};      ///< a STRICTLY negative slope was seen (flat ≠ Ledinegg).
  bool noHydraulics{false};  ///< every branch ΔP == 0 at the first evaluation.
  bool aborted{false};       ///< an evaluation returned nullopt (failed / cancelled).
};

/// evalBranchDP(i, mdot) → ΔP (Pa), or nullopt to abort (the last consistent iterate is kept).
using LoopBranchEvaluator = std::function<std::optional<double>(int branch, double mdot)>;

inline LoopSplitResult splitLoopBranches(double mdotTotal, int branches,
                                         const LoopBranchEvaluator& evalBranchDP,
                                         const PlateLoopSplitOptions& opts) {
  LoopSplitResult out;
  const int n = branches;
  if (n <= 0) {  // unreachable from the lane (validate() refuses an empty loop first)
    out.aborted = true;
    return out;
  }
  const int cap = opts.maxIterations.has_value() ? *opts.maxIterations : kLoopSplitMaxIterations;
  const double tol = opts.spreadTol.has_value() ? *opts.spreadTol : kLoopSplitSpreadTol;

  const std::size_t nu = static_cast<std::size_t>(n);
  out.mdot.assign(nu, 0.0);
  out.dP.assign(nu, 0.0);

  // Trivial single-branch assignment — zero iterations by contract (the flowSplit n == 1 rule);
  // a 1 × M loop is a pure series march and its ΔP is whatever the march reports.
  if (n == 1) {
    out.mdot[0] = mdotTotal;
    const std::optional<double> d = evalBranchDP(0, mdotTotal);
    out.aborted = !d.has_value();
    out.dP[0] = d.value_or(0.0);
    out.dPCommon = out.dP[0];
    out.spread = 0;
    out.ratio = 1;
    out.iterations = 0;
    out.converged = !out.aborted;
    out.noHydraulics = !out.aborted && out.dP[0] == 0;
    return out;
  }

  // Warm start (continuation) when a valid previous distribution is given; otherwise the EQUAL
  // split (branches are whole plates, not channels — there is no mean-area proxy to weight by).
  const std::optional<std::vector<double>>& init = opts.initialMdot;
  bool warmValid = init.has_value() && init->size() == nu;
  if (warmValid) {
    for (std::size_t i = 0; i < nu; i++) {
      if (!((*init)[i] > 0) || !std::isfinite((*init)[i])) {
        warmValid = false;
        break;
      }
    }
  }
  if (warmValid) {
    double s = 0;
    for (std::size_t i = 0; i < nu; i++) s += (*init)[i];
    for (std::size_t i = 0; i < nu; i++) out.mdot[i] = (mdotTotal * (*init)[i]) / s;
  } else {
    for (std::size_t i = 0; i < nu; i++) out.mdot[i] = mdotTotal / n;
  }

  const double floorM = (kLoopSplitFloorFrac * mdotTotal) / n;
  std::vector<double> prevM(nu, 0.0);
  std::vector<double> prevDP(nu, 0.0);
  std::vector<double> slope(nu, 0.0);
  bool havePrev = false;

  for (int k = 0; k < cap; k++) {
    out.iterations = k + 1;

    // One full branch evaluation per branch, ascending. A nullopt aborts the whole split and the
    // iterate as it stands is returned (the caller publishes the stations it did solve).
    for (std::size_t i = 0; i < nu; i++) {
      const std::optional<double> r = evalBranchDP(static_cast<int>(i), out.mdot[i]);
      if (!r.has_value()) {
        out.aborted = true;
        out.converged = false;
        return out;
      }
      out.dP[i] = *r;
    }

    double dPMin = std::numeric_limits<double>::infinity();
    double dPMax = -std::numeric_limits<double>::infinity();
    double dPMean = 0;
    for (std::size_t i = 0; i < nu; i++) {
      const double d = out.dP[i];
      if (d < dPMin) dPMin = d;
      if (d > dPMax) dPMax = d;
      dPMean += d;
    }
    dPMean /= n;
    if (k == 0 && dPMax == 0) out.noHydraulics = true;

    // Seed (Blasius-class model) or secant slope, then the relative slope floor.
    for (std::size_t i = 0; i < nu; i++) {
      const double m = out.mdot[i];
      double s = (kLoopSplitSeedExponent * out.dP[i]) / m;
      if (havePrev && std::fabs(m - prevM[i]) >= kLoopSplitSecantMinRelStep * m) {
        s = (out.dP[i] - prevDP[i]) / (m - prevM[i]);
      }
      if (s < 0) {  // STRICT: s == 0 is a flat characteristic, not a Ledinegg multiplicity
        out.ledinegg = true;
        s = -s;     // magnitude surrogate keeps the update stabilizing (the flowSplit rule)
      }
      const double sFloor = (kLoopSplitSlopeFloorRel * std::max(out.dP[i], 1.0)) / m;
      slope[i] = std::max(s, sFloor);
    }

    // Slope-weighted common target and the PRE-update tolerance exit.
    double wSum = 0;
    double wdSum = 0;
    for (std::size_t i = 0; i < nu; i++) {
      const double w = 1 / slope[i];
      wSum += w;
      wdSum += w * out.dP[i];
    }
    out.dPCommon = wdSum / wSum;
    out.spread = (dPMax - dPMin) / std::max(dPMean, 1.0);
    if (out.spread < tol) {
      out.converged = true;
      break;
    }
    if (k == cap - 1) break;  // last evaluation stands as the returned iterate

    prevM = out.mdot;
    prevDP = out.dP;
    havePrev = true;

    // Damped, clamped update toward the common ΔP; floor + exact-mass rescale.
    for (std::size_t i = 0; i < nu; i++) {
      double dm = (kLoopSplitDamping * (out.dPCommon - out.dP[i])) / slope[i];
      const double clampM = kLoopSplitClampFrac * out.mdot[i];
      if (dm > clampM) dm = clampM;
      else if (dm < -clampM) dm = -clampM;
      out.mdot[i] += dm;
      if (out.mdot[i] < floorM) out.mdot[i] = floorM;
    }
    double sum = 0;
    for (std::size_t i = 0; i < nu; i++) sum += out.mdot[i];
    const double scale = mdotTotal / sum;
    for (std::size_t i = 0; i < nu; i++) out.mdot[i] *= scale;
  }

  double mMin = std::numeric_limits<double>::infinity();
  double mMax = 0;
  for (std::size_t i = 0; i < nu; i++) {
    if (out.mdot[i] < mMin) mMin = out.mdot[i];
    if (out.mdot[i] > mMax) mMax = out.mdot[i];
  }
  out.ratio = mMax / mMin;
  return out;
}

}  // namespace cryo::coupled::detail
