// ============================================================================================
// sat_interp_test — Fritsch–Carlson monotone-cubic interpolator, on a small SYNTHETIC table
// (no CoolProp calls). Verifies:
//   1. On-knot exactness: at(P[i]) reproduces the knot value for every column.
//   2. Off-knot vs hand-computed Hermite: a probe between two knots equals the cubic-Hermite
//      value computed independently from the FC tangents (fcTangents is exposed for this).
//   3. Monotonicity preserved: a strictly-increasing column stays non-decreasing off-knot; a
//      column with an interior extremum does not overshoot (FC flattens the tangent there).
//   4. C¹ smoothness across a knot: the symmetric-difference slope just left and just right of an
//      interior knot agree (a monotone-cubic Hermite is C¹, so the one-sided slopes coincide in
//      the small-h limit).
//   5. Clamp flags sticky: below-range and above-range queries set clampedLow/clampedHigh and
//      those stay set (cumulative) for the rest of the interpolator's life.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <vector>

#include "cryo/types.hpp"
#include "sat_interp.hpp"
#include "test_util.hpp"

namespace {

// Build a synthetic SatTable with a chosen P grid and, per column, a chosen function of ln P.
// We only need a handful of columns to exercise the interpolator; fill all so at() is valid.
cryo::SatTable makeSynthetic(const std::vector<double>& P) {
  cryo::SatTable t;
  t.fluid = "SYNTH";
  t.Pcrit = 1e7;
  t.Tcrit = 400;
  t.molarMass = 0.1;
  t.P = P;
  const std::size_t n = P.size();
  auto fill = [&](std::vector<double>& col, auto fn) {
    col.resize(n);
    for (std::size_t i = 0; i < n; ++i) col[i] = fn(std::log(P[i]), i);
  };
  // Tbubble: strictly increasing, smooth in ln P.
  fill(t.Tbubble, [](double x, std::size_t) { return 200.0 + 10.0 * x; });
  // Tdew: same monotone increasing.
  fill(t.Tdew, [](double x, std::size_t) { return 200.0 + 10.0 * x; });
  // hF: increasing quadratic in x.
  fill(t.hF, [](double x, std::size_t) { return 1.0e5 + 3.0e4 * x + 500.0 * x * x; });
  // hG: increasing.
  fill(t.hG, [](double x, std::size_t) { return 4.0e5 + 1.0e4 * x; });
  // rhoF: decreasing (still monotone) — checks a monotone-decreasing column.
  fill(t.rhoF, [](double x, std::size_t) { return 1400.0 - 20.0 * x; });
  // rhoG: increasing.
  fill(t.rhoG, [](double x, std::size_t) { return 5.0 + 2.0 * x; });
  // A column with an interior LOCAL MAX (index-based) to test no-overshoot: values 0,1,2,1,0,...
  fill(t.muF, [](double, std::size_t i) {
    const double d = static_cast<double>(i);
    return 1.0e-4 * (2.0 - std::fabs(d - 2.0));  // peak at i==2
  });
  fill(t.muG, [](double x, std::size_t) { return 1.0e-5 + 1.0e-6 * x; });
  fill(t.kF, [](double x, std::size_t) { return 0.1 + 0.001 * x; });
  fill(t.kG, [](double x, std::size_t) { return 0.01 + 0.0001 * x; });
  fill(t.cpF, [](double x, std::size_t) { return 1300.0 + 5.0 * x; });
  fill(t.cpG, [](double x, std::size_t) { return 800.0 + 3.0 * x; });
  fill(t.sigma, [](double x, std::size_t) { return 0.015 - 0.0005 * x; });
  return t;
}

}  // namespace

int main() {
  // 6-knot log-spaced-ish grid (non-uniform so h[i] differ — exercises the weighted tangents).
  std::vector<double> P = {1.0e5, 1.4e5, 2.0e5, 3.0e5, 4.5e5, 6.0e5};
  cryo::SatTable t = makeSynthetic(P);
  cryo::SatInterp interp(t);

  // --- 1. On-knot exactness ---
  for (std::size_t i = 0; i < P.size(); ++i) {
    cryo::SatSample s = interp.at(P[i]);
    cryotest::checkRel(s.Tbubble, t.Tbubble[i], 1e-12, "on-knot Tbubble @" + std::to_string(i));
    cryotest::checkRel(s.hF, t.hF[i], 1e-12, "on-knot hF @" + std::to_string(i));
    cryotest::checkRel(s.rhoF, t.rhoF[i], 1e-12, "on-knot rhoF @" + std::to_string(i));
    cryotest::checkRel(s.sigma, t.sigma[i], 1e-12, "on-knot sigma @" + std::to_string(i));
    // hfg is a derived field.
    cryotest::checkRel(s.hfg, t.hG[i] - t.hF[i], 1e-12, "on-knot hfg @" + std::to_string(i));
  }

  // --- 2. Off-knot vs hand-computed Hermite for the hF column ---
  {
    // Recompute tangents in x = ln P exactly as the interpolator does.
    std::vector<double> x(P.size());
    for (std::size_t i = 0; i < P.size(); ++i) x[i] = std::log(P[i]);
    std::vector<double> mHF = cryo::fcTangents(x, t.hF);

    // Probe inside segment 2 (between knots 2 and 3): pick Pq at the geometric midpoint.
    const double Pq = std::exp(0.5 * (x[2] + x[3]));
    const double xq = std::log(Pq);
    const double hand =
        cryo::hermite(x[2], x[3], t.hF[2], t.hF[3], mHF[2], mHF[3], xq);
    cryo::SatSample s = interp.at(Pq);
    cryotest::checkRel(s.hF, hand, 1e-12, "off-knot hF matches hand-computed Hermite");
    // Off-knot value must lie strictly between the bracketing knots (monotone, no overshoot).
    cryotest::check(s.hF > t.hF[2] && s.hF < t.hF[3], "off-knot hF within bracketing knots");
  }

  // --- 3. Monotonicity / no-overshoot ---
  {
    // Increasing column hF: sample densely, assert non-decreasing.
    double prev = -1e300;
    bool mono = true;
    for (int k = 0; k <= 200; ++k) {
      const double x0 = std::log(P.front());
      const double x1 = std::log(P.back());
      const double Pq = std::exp(x0 + (x1 - x0) * k / 200.0);
      const double v = interp.at(Pq).hF;
      if (v < prev - 1e-6) mono = false;
      prev = v;
    }
    cryotest::check(mono, "hF non-decreasing off-knot (monotonicity preserved)");

    // muF has an interior peak at knot 2; assert NO value ever exceeds the peak knot value
    // (FC flattens the tangent at the extremum ⇒ no overshoot).
    const double peak = t.muF[2];
    double maxSeen = -1e300;
    for (int k = 0; k <= 400; ++k) {
      const double x0 = std::log(P.front());
      const double x1 = std::log(P.back());
      const double Pq = std::exp(x0 + (x1 - x0) * k / 400.0);
      maxSeen = std::max(maxSeen, interp.at(Pq).muF);
    }
    cryotest::check(maxSeen <= peak * (1.0 + 1e-9),
                    "muF interior peak not overshot (no overshoot at extremum)");
  }

  // --- 4. C¹ smoothness across an interior knot (symmetric-difference slope continuity) ---
  {
    // At interior knot 3, compare the slope just-left and just-right using symmetric differences
    // that straddle the knot. A C¹ Hermite has a continuous first derivative there, so the
    // left-approach and right-approach slopes converge to the same value as h→0.
    std::vector<double> x(P.size());
    for (std::size_t i = 0; i < P.size(); ++i) x[i] = std::log(P[i]);
    const double xk = x[3];
    const double eps = 1e-6;
    auto hFat = [&](double xv) { return interp.at(std::exp(xv)).hF; };
    const double slopeLeft = (hFat(xk) - hFat(xk - eps)) / eps;      // backward difference
    const double slopeRight = (hFat(xk + eps) - hFat(xk)) / eps;     // forward difference
    cryotest::checkRel(slopeLeft, slopeRight, 1e-3,
                       "C1: left/right slope agree at interior knot (d/dx hF continuous)");
  }

  // --- 5. Clamp flags sticky ---
  {
    cryo::SatInterp c(t);
    cryotest::check(!c.clampedLow() && !c.clampedHigh(), "clamp flags start clear");
    // In-range query: no flags.
    c.at(P[2]);
    cryotest::check(!c.clampedLow() && !c.clampedHigh(), "in-range query sets no clamp flag");
    // Below range ⇒ clampedLow set, and value == row-0 sample.
    cryo::SatSample lo = c.at(P.front() * 0.5);
    cryotest::check(c.clampedLow(), "below-range query sets clampedLow");
    cryotest::checkRel(lo.hF, t.hF.front(), 1e-12, "below-range clamps to row-0 hF");
    // A subsequent in-range query must NOT clear clampedLow (sticky).
    c.at(P[2]);
    cryotest::check(c.clampedLow(), "clampedLow stays set after later in-range query (sticky)");
    // Above range ⇒ clampedHigh set; clampedLow still set.
    cryo::SatSample hi = c.at(P.back() * 2.0);
    cryotest::check(c.clampedHigh(), "above-range query sets clampedHigh");
    cryotest::check(c.clampedLow(), "clampedLow still set (sticky, cumulative)");
    cryotest::checkRel(hi.hF, t.hF.back(), 1e-12, "above-range clamps to last-row hF");
  }

  return cryotest::summary("sat_interp_test");
}
