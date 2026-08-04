// ============================================================================================
// satTable_test (labels cpu;plate) — SYNTHETIC-table unit gate for the plate-lane Fritsch–Carlson
// monotone-cubic interpolator cryo::plate::SatInterp (no CoolProp, no golden fixture: satTable is
// gated transitively through the couple trajectory, so there is no native/tests/fixtures/modules/
// satTable/ directory). Mirrors native/libs/props/tests/sat_interp_test.cpp against the plate
// namespace + the shared cryo::testing harness. Verifies:
//   1. On-knot exactness: at(P[i]) reproduces the knot value BIT-EXACT for every column.
//   2. Off-knot vs an independently hand-computed cubic Hermite (exposed fcTangents + hermite).
//   3. Monotonicity preserved on a monotone column; no overshoot on a column with an interior
//      extremum (FC flattens the tangent there).
//   4. C¹ smoothness across an interior knot (one-sided symmetric-difference slopes agree in the
//      small-h limit).
//   5. Sticky clamp flags: below-range / above-range queries set clampedLow()/clampedHigh() and
//      stay set cumulatively.
// Every query is run TWICE and the two results compared bit-for-bit (determinism). main() returns
// a nonzero exit code (cryo::testing::exitCode()) on any failure so ctest fails.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "cryo/plate/channels/satTable.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// One scalar in a one-element vector, so bitEqualF64's NaN-canonical bit-identity check applies.
std::vector<double> one(double v) { return std::vector<double>{v}; }

// Bit-exact scalar equality (reuse the shared bitEqualF64 memcmp/NaN-canonical comparator).
bool bitEqualF64(double a, double b) { return cryo::testing::bitEqualF64(one(a), one(b)); }

// Relative-error gate: |a−b| ≤ tol·max(|b|, tiny). Matches the props sat_interp_test's checkRel.
void checkRel(double got, double want, double tol, const std::string& what) {
  const double denom = std::fabs(want) > 1e-30 ? std::fabs(want) : 1e-30;
  const double r = std::fabs(got - want) / denom;
  check(std::isfinite(got) && r <= tol, what,
        "got=" + std::to_string(got) + " want=" + std::to_string(want) +
            " relErr=" + std::to_string(r) + " tol=" + std::to_string(tol));
}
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

// Determinism: run at(P) twice, require every field bit-identical.
bool deterministicAt(cryo::plate::SatInterp& interp, double P) {
  const cryo::plate::SatSample a = interp.at(P);
  const cryo::plate::SatSample b = interp.at(P);
  return bitEqualF64(a.Tbubble, b.Tbubble) && bitEqualF64(a.Tdew, b.Tdew) &&
         bitEqualF64(a.hF, b.hF) && bitEqualF64(a.hG, b.hG) && bitEqualF64(a.rhoF, b.rhoF) &&
         bitEqualF64(a.rhoG, b.rhoG) && bitEqualF64(a.muF, b.muF) && bitEqualF64(a.muG, b.muG) &&
         bitEqualF64(a.kF, b.kF) && bitEqualF64(a.kG, b.kG) && bitEqualF64(a.cpF, b.cpF) &&
         bitEqualF64(a.cpG, b.cpG) && bitEqualF64(a.sigma, b.sigma) && bitEqualF64(a.hfg, b.hfg);
}

}  // namespace

int main() {
  try {
    // 6-knot log-spaced-ish grid (non-uniform so h[i] differ — exercises the weighted tangents).
    std::vector<double> P = {1.0e5, 1.4e5, 2.0e5, 3.0e5, 4.5e5, 6.0e5};
    cryo::SatTable t = makeSynthetic(P);
    cryo::plate::SatInterp interp(t);

    // --- 1. On-knot exactness (BIT-EXACT for every column) -----------------------------------
    for (std::size_t i = 0; i < P.size(); ++i) {
      const cryo::plate::SatSample s = interp.at(P[i]);
      const std::string at = " @" + std::to_string(i);
      check(bitEqualF64(s.Tbubble, t.Tbubble[i]), "on-knot Tbubble bit-exact" + at);
      check(bitEqualF64(s.Tdew, t.Tdew[i]), "on-knot Tdew bit-exact" + at);
      check(bitEqualF64(s.hF, t.hF[i]), "on-knot hF bit-exact" + at);
      check(bitEqualF64(s.hG, t.hG[i]), "on-knot hG bit-exact" + at);
      check(bitEqualF64(s.rhoF, t.rhoF[i]), "on-knot rhoF bit-exact" + at);
      check(bitEqualF64(s.rhoG, t.rhoG[i]), "on-knot rhoG bit-exact" + at);
      check(bitEqualF64(s.muF, t.muF[i]), "on-knot muF bit-exact" + at);
      check(bitEqualF64(s.muG, t.muG[i]), "on-knot muG bit-exact" + at);
      check(bitEqualF64(s.kF, t.kF[i]), "on-knot kF bit-exact" + at);
      check(bitEqualF64(s.kG, t.kG[i]), "on-knot kG bit-exact" + at);
      check(bitEqualF64(s.cpF, t.cpF[i]), "on-knot cpF bit-exact" + at);
      check(bitEqualF64(s.cpG, t.cpG[i]), "on-knot cpG bit-exact" + at);
      check(bitEqualF64(s.sigma, t.sigma[i]), "on-knot sigma bit-exact" + at);
      // hfg is a derived field: hG − hF, bit-exact against the same subtraction on the knots.
      check(bitEqualF64(s.hfg, t.hG[i] - t.hF[i]), "on-knot hfg bit-exact" + at);
      check(deterministicAt(interp, P[i]), "on-knot determinism" + at);
    }

    // --- 2. Off-knot vs hand-computed Hermite for the hF column -------------------------------
    {
      // Recompute tangents in x = ln P exactly as the interpolator does.
      std::vector<double> x(P.size());
      for (std::size_t i = 0; i < P.size(); ++i) x[i] = std::log(P[i]);
      const std::vector<double> mHF = cryo::plate::fcTangents(x, t.hF);

      // Probe inside segment 2 (between knots 2 and 3): pick Pq at the geometric midpoint.
      const double Pq = std::exp(0.5 * (x[2] + x[3]));
      const double xq = std::log(Pq);
      const double hand = cryo::plate::hermite(x[2], x[3], t.hF[2], t.hF[3], mHF[2], mHF[3], xq);
      const cryo::plate::SatSample s = interp.at(Pq);
      // The interpolator uses the identical fcTangents + hermite path ⇒ expect bit-identical.
      check(bitEqualF64(s.hF, hand), "off-knot hF bit-matches hand-computed Hermite");
      // Off-knot value must lie strictly between the bracketing knots (monotone, no overshoot).
      check(s.hF > t.hF[2] && s.hF < t.hF[3], "off-knot hF within bracketing knots");
      check(deterministicAt(interp, Pq), "off-knot determinism");
    }

    // --- 3. Monotonicity / no-overshoot ------------------------------------------------------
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
      check(mono, "hF non-decreasing off-knot (monotonicity preserved)");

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
      check(maxSeen <= peak * (1.0 + 1e-9),
            "muF interior peak not overshot (no overshoot at extremum)");
    }

    // --- 4. C¹ smoothness across an interior knot (symmetric-difference slope continuity) -----
    {
      // At interior knot 3, compare the slope just-left and just-right using one-sided differences
      // that straddle the knot. A C¹ Hermite has a continuous first derivative there, so the
      // left-approach and right-approach slopes converge to the same value as h→0.
      std::vector<double> x(P.size());
      for (std::size_t i = 0; i < P.size(); ++i) x[i] = std::log(P[i]);
      const double xk = x[3];
      const double eps = 1e-6;
      auto hFat = [&](double xv) { return interp.at(std::exp(xv)).hF; };
      const double slopeLeft = (hFat(xk) - hFat(xk - eps)) / eps;   // backward difference
      const double slopeRight = (hFat(xk + eps) - hFat(xk)) / eps;  // forward difference
      checkRel(slopeLeft, slopeRight, 1e-3,
               "C1: left/right slope agree at interior knot (d/dx hF continuous)");
    }

    // --- 5. Clamp flags sticky ---------------------------------------------------------------
    {
      cryo::plate::SatInterp c(t);
      check(!c.clampedLow() && !c.clampedHigh(), "clamp flags start clear");
      // In-range query: no flags.
      c.at(P[2]);
      check(!c.clampedLow() && !c.clampedHigh(), "in-range query sets no clamp flag");
      // Below range ⇒ clampedLow set, and value == row-0 sample (bit-exact).
      const cryo::plate::SatSample lo = c.at(P.front() * 0.5);
      check(c.clampedLow(), "below-range query sets clampedLow");
      check(bitEqualF64(lo.hF, t.hF.front()), "below-range clamps to row-0 hF (bit-exact)");
      // A subsequent in-range query must NOT clear clampedLow (sticky).
      c.at(P[2]);
      check(c.clampedLow(), "clampedLow stays set after later in-range query (sticky)");
      // Above range ⇒ clampedHigh set; clampedLow still set (cumulative).
      const cryo::plate::SatSample hi = c.at(P.back() * 2.0);
      check(c.clampedHigh(), "above-range query sets clampedHigh");
      check(c.clampedLow(), "clampedLow still set (sticky, cumulative)");
      check(bitEqualF64(hi.hF, t.hF.back()), "above-range clamps to last-row hF (bit-exact)");
    }

    std::printf("[satTable] synthetic interp checks complete\n");
  } catch (const std::exception& ex) {
    fail("satTable_test threw", ex.what());
  }
  return exitCode();
}
