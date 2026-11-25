// ============================================================================================
// duct_test.cpp (ctest plate::duct, labels cpu;plate) — E18 spec 2D acceptance tests 1 and 2 for
// the single-phase duct module (cryo/plate/channels/singlePhase/duct.hpp), step 2D.1.
//
// Test 1, formula check values: every check value of spec 2D's Formulas section, the Shah and
// London (1978) tabulated fully developed values (fRe_D and Nu at a = 0, 0.5, 1 and the circle
// within 0.5 %), the circle's apparent friction against Shah's (1978) developing-flow
// correlation (within 3 %), the Leveque coefficients 1.302 and 1.490, rectangular thermal-entry
// values for alpha 1, 0.5 and 0.25 (within 10 %), and the transition (continuous to 1e-9,
// nondecreasing over Re 2000-5000). Limits and continuity: the circle, gamma = 1 from both sides,
// the parallel-plate limit, the fully developed limits of the entrance terms, and the ends of
// each validity range.
//
// Test 2, shape from fixtures: ductShapeFromBins on channelGeodesic output of the module fixtures
// native/tests/fixtures/modules/geodesic/, extraLength dx.
//
// The rectangular thermal-entry reference values (kRectEntry) are the local Nu_x,H1 of the H1
// Graetz problem (fully developed velocity, thermally developing, axially uniform heat input,
// peripherally uniform wall temperature), x* = x / (Dh Re Pr). The Shah and London table
// (Wibulswas 1966) could not be consulted on the build machine, so they come from an independent
// finite-volume solution written for this step (cross-section 96 cells across the short side,
// backward Euler in x*; see the 2D.1 evidence entry). That solver reproduces the Shah and London
// fully developed values (square 3.6087 vs 3.6080, a = 0.5 4.124 vs 4.123, a = 0.25 5.332 vs 5.331)
// and the parallel-plate entry correlation (11.858 vs 11.858 at x* = 0.0025).
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "cryo/cycle/lineLoss.hpp"
#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/singlePhase/duct.hpp"
#include "golden.hpp"

using cryo::plate::ChannelBins;
using cryo::plate::ChannelGeodesicInput;
using cryo::plate::DuctShape;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::loadI32Array;
using cryo::testing::loadModuleCase;
namespace cp = cryo::plate;

namespace {

constexpr double kPi = 3.141592653589793;

std::string num(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.12g", v);
  return buf;
}

void near(double got, double want, double absTol, const std::string& what) {
  check(std::fabs(got - want) <= absTol, what,
        "got " + num(got) + " want " + num(want) + " abs tol " + num(absTol));
}

void rel(double got, double want, double relTol, const std::string& what) {
  check(std::fabs(got / want - 1) <= relTol, what,
        "got " + num(got) + " want " + num(want) + " rel tol " + num(relTol) + " (rel err " +
            num(got / want - 1) + ")");
}

DuctShape rect(double alpha) {
  return cp::ductShapeFromGamma(1e-6, (1 + alpha) * (1 + alpha) / (4 * alpha));
}
DuctShape circle() { return cp::ductShapeFromGamma(1e-6, kPi / 4); }
DuctShape plates() { return cp::ductShapeFromGamma(1e-6, std::numeric_limits<double>::infinity()); }

// --- Test 1a: shape factor and equivalent aspect ratio ------------------------------------
void testShape() {
  // Spec check value: the straight 5 x 4 mm fixture, A_c = 20 mm^2, Dh_c = 4.444 mm, alpha 0.8.
  const double A = 20e-6;
  const double Dh = 4 * A / (2 * (5e-3 + 4e-3));
  near(cp::ductShapeFromGamma(A, A / (Dh * Dh)).alpha, 0.8, 1e-9, "shape: 5 x 4 mm alpha = 0.8");
  // The inverse of gamma = (1 + alpha)^2 / (4 alpha) over the whole range, small alpha included.
  for (double a : {1.0, 0.8, 0.5, 0.25, 0.1, 0.01, 1e-4, 1e-8})
    rel(rect(a).alpha, a, 1e-12, "shape: alpha round trip a=" + num(a));
  // Circle: gamma = pi/4 gives the circle's values exactly; below pi/4 clamps to them.
  for (double g : {kPi / 4, 0.7, 0.5, 0.0, -1.0, std::numeric_limits<double>::quiet_NaN()}) {
    const DuctShape s = cp::ductShapeFromGamma(1e-6, g);
    check(s.fReD == 64.0 && s.nuH1 == 4.364 && s.nuT == 3.657 && s.alpha == 1.0,
          "shape: gamma " + num(g) + " gives the circle's values");
  }
  // gamma = 1 is the square from both sides (continuity of the interpolation and the root).
  const DuctShape sq = cp::ductShapeFromGamma(1e-6, 1.0);
  check(sq.alpha == 1.0 && sq.fReD == cp::ductRectFReD(1.0) && sq.nuH1 == cp::ductRectNuH1(1.0) &&
            sq.nuT == cp::ductRectNuT(1.0),
        "shape: gamma = 1 is the square");
  const DuctShape below = cp::ductShapeFromGamma(1e-6, 1 - 1e-12);
  const DuctShape above = cp::ductShapeFromGamma(1e-6, 1 + 1e-12);
  for (const DuctShape* s : {&below, &above}) {
    rel(s->fReD, sq.fReD, 1e-4, "shape: fReD continuous at gamma = 1");
    rel(s->nuH1, sq.nuH1, 1e-4, "shape: nuH1 continuous at gamma = 1");
    rel(s->nuT, sq.nuT, 1e-4, "shape: nuT continuous at gamma = 1");
  }
  // Halfway between pi/4 and 1 is halfway between the circle's and the square's values.
  const DuctShape mid = cp::ductShapeFromGamma(1e-6, 0.5 * (1 + kPi / 4));
  rel(mid.fReD, 0.5 * (64 + sq.fReD), 1e-12, "shape: interpolation midpoint fReD");
  rel(mid.nuH1, 0.5 * (4.364 + sq.nuH1), 1e-12, "shape: interpolation midpoint nuH1");
  // Parallel-plate limit: gamma -> infinity, alpha -> 0, fRe_D -> 96, Nu -> 8.235 / 7.541.
  const DuctShape pp = plates();
  check(pp.alpha == 0.0 && pp.fReD == 96.0 && pp.nuH1 == 8.235 && pp.nuT == 7.541,
        "shape: gamma = +inf is the parallel-plate limit");
  const DuctShape wide = cp::ductShapeFromGamma(1e-6, 1e8);
  rel(wide.fReD, 96.0, 1e-6, "shape: gamma 1e8 approaches plates (fReD)");
  rel(wide.nuH1, 8.235, 1e-6, "shape: gamma 1e8 approaches plates (nuH1)");
  near(cp::ductShapeFromGamma(1e-6, 1.25).areaC, 1e-6, 0.0, "shape: areaC carried");
}

// --- Test 1b: fully developed laminar friction and Nusselt numbers -------------------------
void testFullyDeveloped() {
  // Spec check values, to the printed digits.
  near(cp::ductRectFReD(1.0), 56.9, 0.05, "fReD(1) = 56.9");
  near(cp::ductRectFReD(0.5), 62.2, 0.05, "fReD(0.5) = 62.2");
  near(cp::ductRectFReD(0.0), 96.0, 1e-12, "fReD(0) = 96");
  near(cp::ductRectFReD(0.1), 84.7, 0.05, "fReD(0.1) = 84.7");
  near(cp::ductRectNuH1(1.0), 3.61, 0.005, "NuH1(1) = 3.61");
  near(cp::ductRectNuT(1.0), 2.98, 0.005, "NuT(1) = 2.98");
  near(cp::ductRectNuH1(0.5), 4.13, 0.005, "NuH1(0.5) = 4.13");
  near(cp::ductRectNuT(0.5), 3.39, 0.005, "NuT(0.5) = 3.39");
  near(cp::ductRectNuH1(0.0), 8.235, 1e-12, "NuH1(0) = 8.235");
  near(cp::ductRectNuT(0.0), 7.541, 1e-12, "NuT(0) = 7.541");
  // Shah and London (1978) tabulated exact values (Darcy fRe = 4 x Fanning): within 0.5 %.
  struct Row { double a, fRe, nuH1, nuT; };
  const Row table[] = {{1.0, 4 * 14.22708, 3.60795, 2.97653},
                       {0.5, 4 * 15.54806, 4.12330, 3.39158},
                       {0.25, 4 * 18.23278, 5.33106, 4.43875},
                       {0.125, 4 * 20.58464, 6.49033, 5.59773},
                       {0.0, 96.0, 8.23529, 7.54060}};
  for (const Row& r : table) {
    const DuctShape s = r.a > 0 ? rect(r.a) : plates();
    rel(s.fReD, r.fRe, 0.005, "Shah-London fRe_D a=" + num(r.a));
    rel(s.nuH1, r.nuH1, 0.005, "Shah-London Nu_H1 a=" + num(r.a));
    rel(s.nuT, r.nuT, 0.005, "Shah-London Nu_T a=" + num(r.a));
  }
  const DuctShape c = circle();
  rel(c.fReD, 64.0, 0.005, "Shah-London circle fRe_D 64");
  rel(c.nuH1, 48.0 / 11.0, 0.005, "Shah-London circle Nu_H 48/11");
  rel(c.nuT, 3.65679, 0.005, "Shah-London circle Nu_T 3.65679");
  // The stated h lower bound on a square: Nu_T / Nu_H1 = 0.83.
  near(cp::ductRectNuT(1) / cp::ductRectNuH1(1), 0.83, 0.005, "Nu_T / Nu_H1 = 0.83 on a square");
  // Over the validity range 0 <= a <= 1, fRe_D and Nu_H1 fall monotonically as the duct squares
  // up. The Nu_T fit has a shallow minimum at a = 0.937 and rises 0.32 % to a = 1, inside its
  // 0.5 % agreement with the table; Nu_T never drives h (it is the stated lower bound only).
  bool mono = true;
  double nuTMin = cp::ductRectNuT(0.0);
  bool nuTWithin = true;
  for (int i = 0; i < 1000; ++i) {
    const double a0 = i / 1000.0, a1 = (i + 1) / 1000.0;
    mono = mono && cp::ductRectFReD(a1) < cp::ductRectFReD(a0) &&
           cp::ductRectNuH1(a1) < cp::ductRectNuH1(a0);
    nuTMin = std::min(nuTMin, cp::ductRectNuT(a1));
    nuTWithin = nuTWithin && cp::ductRectNuT(a1) > 0 && cp::ductRectNuT(a1) <= nuTMin * 1.005;
  }
  check(mono, "fRe_D and Nu_H1 decrease monotonically over 0 <= a <= 1");
  check(nuTWithin, "Nu_T is positive and monotone within 0.5 % over 0 <= a <= 1");
}

// --- Test 1c: laminar-equivalent Reynolds number and apparent friction ----------------------
void testFriction() {
  // Re*/Re = 64 / fRe_D: 1.125 (a = 1), 0.667 (a = 0), 1.0 (circle) — the Jones (1976) values.
  near(64.0 / rect(1.0).fReD, 1.125, 1e-3, "Re*/Re = 1.125 on a square");
  near(64.0 / plates().fReD, 2.0 / 3.0, 1e-12, "Re*/Re = 2/3 for parallel plates");
  near(64.0 / circle().fReD, 1.0, 0.0, "Re*/Re = 1 for a circle");
  // f_fd = churchillF(Re*) equals fRe_D / Re when laminar.
  for (const DuctShape& s : {circle(), rect(1.0), rect(0.25), plates()})
    for (double Re : {10.0, 100.0, 500.0, 1000.0})
      rel(cp::ductFullyDevelopedFriction(Re, 1e-3, s), s.fReD / Re, 1e-9,
          "f_fd = fRe_D/Re laminar, fRe " + num(s.fReD) + " Re " + num(Re));
  // Turbulent end: Jones' method, churchillF at Re* (here Re* = Re on the circle).
  rel(cp::ductFullyDevelopedFriction(1e5, 1e-3, circle()),
      cryo::cycle::churchillF(1e5, 1.5e-6 / 1e-3), 0.0, "f_fd = churchillF(Re) turbulent circle");
  rel(cp::ductFullyDevelopedFriction(1e5, 1e-3, plates()),
      cryo::cycle::churchillF(1e5 * 64 / 96, 1.5e-6 / 1e-3), 0.0, "f_fd uses Re* turbulent plates");

  // Circle apparent friction, Fanning f_app Re at x+ = x/(Dh Re): 37.9 and 22.2, within 3 % of
  // Shah's (1978) developing-flow correlation 38.55 and 21.7.
  const double Re = 1000, Dh = 1e-3;
  const DuctShape c = circle();
  for (double xp : {0.01, 0.05}) {
    const double x = xp * Dh * Re;
    const double fanningFRe = cp::ductApparentFrictionProduct(x, Re, Dh, c) / x * Re / 4;
    const double shah = 3.44 / std::sqrt(xp) +
                        (1.25 / (4 * xp) + 16 - 3.44 / std::sqrt(xp)) / (1 + 0.00021 / (xp * xp));
    near(fanningFRe, xp == 0.01 ? 37.9 : 22.2, 0.05, "apparent fRe check value x+=" + num(xp));
    near(shah, xp == 0.01 ? 38.55 : 21.7, 0.05, "Shah 1978 value x+=" + num(xp));
    rel(fanningFRe, shah, 0.03, "apparent fRe within 3 % of Shah 1978, x+=" + num(xp));
  }
  // x = 0: F(0) = 0, finite and continuous as x -> 0 (F ~ sqrt(x)); negative x and Re <= 0 give 0.
  check(cp::ductApparentFrictionProduct(0.0, Re, Dh, c) == 0.0, "F(0) = 0");
  check(cp::ductApparentFrictionProduct(-1.0, Re, Dh, c) == 0.0, "F(x < 0) = 0");
  check(cp::ductApparentFrictionProduct(0.1, 0.0, Dh, c) == 0.0, "F with Re = 0 is 0");
  const double tiny = cp::ductApparentFrictionProduct(1e-300, Re, Dh, c);
  check(std::isfinite(tiny) && tiny > 0 && tiny < 1e-150, "F finite and small at x -> 0");
  // Fully developed limit: dF/dx -> f_fd far downstream (x+ = 1 within 1e-3, x+ = 10 within 1e-5).
  for (const DuctShape& s : {circle(), rect(1.0), plates()}) {
    const double fFd = cp::ductFullyDevelopedFriction(Re, Dh, s);
    for (double xp : {1.0, 10.0}) {
      const double x = xp * Dh * Re, dx = 1e-3 * x;
      const double slope = (cp::ductApparentFrictionProduct(x + dx, Re, Dh, s) -
                            cp::ductApparentFrictionProduct(x, Re, Dh, s)) / dx;
      rel(slope, fFd, xp == 1.0 ? 1e-3 : 1e-5,
          "dF/dx -> f_fd, fRe " + num(s.fReD) + " x+=" + num(xp));
    }
  }
  // Turbulent (Re >= 4000): no developing term, F = f_fd x.
  for (double ReT : {4000.0, 1e4, 1e5}) {
    const double fFd = cp::ductFullyDevelopedFriction(ReT, Dh, rect(0.5));
    rel(cp::ductApparentFrictionProduct(0.02, ReT, Dh, rect(0.5)), fFd * 0.02, 1e-15,
        "F = f_fd x at Re " + num(ReT));
  }
  // Continuity in Re at both ends of the 2300-4000 developing-term weight.
  for (double ReE : {2300.0, 4000.0}) {
    const double a = cp::ductApparentFrictionProduct(0.02, ReE, Dh, rect(1.0));
    const double b = cp::ductApparentFrictionProduct(0.02, ReE * (1 + 1e-12), Dh, rect(1.0));
    rel(b, a, 1e-9, "F continuous in Re at " + num(ReE));
  }
  // Friction between bin edges is the difference of F: summing bins equals the whole length.
  double sum = 0;
  for (int j = 0; j < 50; ++j)
    sum += cp::ductApparentFrictionProduct((j + 1) * 1e-3, Re, Dh, rect(0.5)) -
           cp::ductApparentFrictionProduct(j * 1e-3, Re, Dh, rect(0.5));
  rel(sum, cp::ductApparentFrictionProduct(50e-3, Re, Dh, rect(0.5)), 1e-12,
      "bin increments of F telescope to F(L)");
}

// --- Test 1d: port losses ------------------------------------------------------------------
void testPorts() {
  const double G = 750.0, rho = 997.0;
  rel(cp::ductPortLossDP(G, rho, rho), 1.5 * G * G / (2 * rho), 1e-15,
      "ports, constant rho: 1.5 G_c^2/(2 rho)");
  rel(cp::ductPortLossDP(G, 1000.0, 980.0), 0.5 * G * G / 2000.0 + 1.0 * G * G / 1960.0, 1e-15,
      "ports: entrance at rho_in, exit at rho_out");
  check(cp::ductPortLossDP(0.0, rho, rho) == 0.0, "ports: no flow, no loss");
  // The tooltip is shown by Plate Lab, whose font does not load U+2212 MINUS SIGN.
  check(std::strstr(cp::kDuctModelTooltip, "\xE2\x88\x92") == nullptr,
        "tooltip uses an ASCII hyphen, not U+2212");
}

// --- Test 1e: Leveque entrance and laminar Nu ----------------------------------------------
void testEntrance() {
  const double Re = 1000, Pr = 5, Dh = 1e-3;
  const double L = Dh * Re * Pr;  // x = x* L
  // Local coefficient: Nu_x x*^(1/3) = 1.302 (circle), 1.490 (parallel plates).
  for (double xs : {1e-5, 1e-3, 0.1}) {
    const double x = xs * L;
    rel(cp::ductLevequeNu(Re, Pr, circle(), Dh, x, x) * std::cbrt(xs), 1.302, 1e-12,
        "Leveque local circle 1.302, x*=" + num(xs));
    near(cp::ductLevequeNu(Re, Pr, plates(), Dh, x, x) * std::cbrt(xs), 1.490, 5e-4,
         "Leveque local plates 1.490, x*=" + num(xs));
    // Mean from the inlet, x_a = 0: 1.953 x*^(-1/3) on the circle.
    rel(cp::ductLevequeNu(Re, Pr, circle(), Dh, 0.0, x) * std::cbrt(xs), 1.953, 1e-12,
        "Leveque mean from inlet circle 1.953, x*=" + num(xs));
  }
  // A narrow bin approaches the local value (the mean is consistent with its own local form).
  const double x0 = 2e-3 * L;
  rel(cp::ductLevequeNu(Re, Pr, rect(0.5), Dh, x0, x0 * (1 + 1e-7)),
      cp::ductLevequeNu(Re, Pr, rect(0.5), Dh, x0, x0), 1e-6, "narrow bin mean -> local value");
  // Bin means are length-weighted additive: two half bins average to the whole bin.
  const double xa = 1e-3 * L, xm = 3e-3 * L, xb = 7e-3 * L;
  const double whole = cp::ductLevequeNu(Re, Pr, rect(1.0), Dh, xa, xb);
  const double parts = ((xm - xa) * cp::ductLevequeNu(Re, Pr, rect(1.0), Dh, xa, xm) +
                        (xb - xm) * cp::ductLevequeNu(Re, Pr, rect(1.0), Dh, xm, xb)) /
                       (xb - xa);
  rel(parts, whole, 1e-12, "Leveque bin means are additive");
  // Spec check value: circle local x* = 0.01, blended 6.26, Shah-London's correlation 6.16.
  const double x = 0.01 * L;
  const double lam = cp::ductLaminarNu(Re, Pr, circle(), Dh, x, x);
  near(lam, 6.26, 0.005, "circle local Nu_lam at x* = 0.01 = 6.26");
  const double shahLondon = 4.364 + 8.68 * std::pow(1e3 * 0.01, -0.506) * std::exp(-41 * 0.01);
  near(shahLondon, 6.16, 0.005, "Shah-London circle Nu_x,H at x* = 0.01 = 6.16");
  rel(lam, shahLondon, 0.02, "circle local Nu_lam within 2 % of Shah-London at x* = 0.01");
  // Fully developed limit of the entrance correlation: Nu_lam -> Nu_H1 far downstream.
  for (const DuctShape& s : {circle(), rect(1.0), rect(0.25), plates()}) {
    rel(cp::ductLaminarNu(Re, Pr, s, Dh, 9 * L, 10 * L), s.nuH1, 1e-4,
        "Nu_lam -> Nu_H1 at x* = 10, fRe " + num(s.fReD));
    rel(cp::ductLaminarNu(Re, Pr, s, Dh, 99999 * L, 1e5 * L), s.nuH1, 1e-9,
        "Nu_lam -> Nu_H1 at x* = 1e5, fRe " + num(s.fReD));
    check(cp::ductLaminarNu(Re, Pr, s, Dh, 0.0, 1e-4 * L) >
              cp::ductLaminarNu(Re, Pr, s, Dh, 1e-4 * L, 2e-4 * L),
          "Nu_lam highest in the inlet bin, fRe " + num(s.fReD));
  }
  // Ends of the range: the inlet point is the entrance singularity; no flow leaves Nu_H1.
  check(std::isinf(cp::ductLevequeNu(Re, Pr, circle(), Dh, 0.0, 0.0)), "Leveque at x = 0 is +inf");
  check(std::isfinite(cp::ductLevequeNu(Re, Pr, circle(), Dh, 0.0, 1e-12)),
        "Leveque bin [0, dx] finite");
  check(cp::ductLevequeNu(0.0, Pr, circle(), Dh, 0.0, x) == 0.0, "Leveque with Re = 0 is 0");
  rel(cp::ductLaminarNu(0.0, Pr, rect(1.0), Dh, 0.0, x), rect(1.0).nuH1, 1e-14,
      "Nu_lam with Re = 0 is Nu_H1");

  // Rectangular thermal entry, local Nu_x,H1, against the H1 Graetz solution: within 10 %.
  struct Entry { double a, invXs, nu; };
  const Entry kRectEntry[] = {
      {1.0, 10, 3.639}, {1.0, 20, 3.844}, {1.0, 40, 4.353}, {1.0, 60, 4.798}, {1.0, 100, 5.518},
      {1.0, 200, 6.807}, {0.5, 10, 4.155}, {0.5, 20, 4.318}, {0.5, 40, 4.758}, {0.5, 60, 5.178},
      {0.5, 100, 5.888}, {0.5, 200, 7.190}, {0.25, 10, 5.348}, {0.25, 20, 5.430},
      {0.25, 40, 5.714}, {0.25, 60, 6.057}, {0.25, 100, 6.716}, {0.25, 200, 8.020}};
  for (const Entry& e : kRectEntry) {
    const double xe = L / e.invXs;
    rel(cp::ductLaminarNu(Re, Pr, rect(e.a), Dh, xe, xe), e.nu, 0.10,
        "rectangular entry a=" + num(e.a) + " 1/x*=" + num(e.invXs));
  }
}

// --- Test 1f: transition and turbulent blend -----------------------------------------------
void testTransition() {
  const double Dh = 1e-3;
  for (double Pr : {0.7, 2.0, 5.0, 50.0}) {
    for (const DuctShape& s : {circle(), rect(1.0), rect(0.25), plates()}) {
      // Fixed physical bin with x* = 1e-3 at Re = 2300 (a channel's own bin as Re changes).
      const double x = 1e-3 * Dh * 2300 * Pr;
      const double xa = 0.9 * x, xb = 1.1 * x;
      const std::string tag = " Pr " + num(Pr) + " fRe " + num(s.fReD);
      // Laminar branch is exactly the laminar Nu.
      check(cp::singlePhaseDuctNu(1500, Pr, s, Dh, xa, xb) ==
                cp::ductLaminarNu(1500, Pr, s, Dh, xa, xb),
            "laminar branch is Nu_lam" + tag);
      for (double ReE : {2300.0, 4000.0}) {
        const double at = cp::singlePhaseDuctNu(ReE, Pr, s, Dh, xa, xb);
        const double after = cp::singlePhaseDuctNu(ReE * (1 + 1e-13), Pr, s, Dh, xa, xb);
        near(after, at, 1e-9 * at, "transition continuous at Re " + num(ReE) + tag);
      }
      bool nondecreasing = true;
      double prev = cp::singlePhaseDuctNu(2000, Pr, s, Dh, xa, xb);
      for (int i = 1; i <= 3000; ++i) {
        const double v = cp::singlePhaseDuctNu(2000 + i, Pr, s, Dh, xa, xb);
        nondecreasing = nondecreasing && v >= prev;
        prev = v;
      }
      check(nondecreasing, "Nu nondecreasing in Re over 2000-5000 at x* = 1e-3" + tag);
      // The local value at x* = 1e-3 held fixed as Re varies (the point moves with Re) is
      // nondecreasing too for Pr >= 2 at this x*. Below 2300 it is constant (Re cancels from x*),
      // so a relative slack of 1e-14 absorbs the rounding of that cancellation. For Pr < 1.5 it
      // falls in total by up to 11 % (plates, Pr 0.7) over 2000-5000, because N_L falls as
      // x*_2300 = x* Re / 2300 grows while Gnielinski(4000, Pr) sits close to it; at x* = 1e-4 it
      // falls by 13-23 % for Pr 1-3. The fixed bin above is the reading the h field uses; the
      // figures are recorded in the 2D.1 evidence for [F].
      if (Pr >= 2) {
        nondecreasing = true;
        prev = -1;
        for (int i = 0; i <= 3000; ++i) {
          const double ReI = 2000 + i;
          const double xi = 1e-3 * Dh * ReI * Pr;
          const double v = cp::singlePhaseDuctNu(ReI, Pr, s, Dh, xi, xi);
          nondecreasing = nondecreasing && v >= prev * (1 - 1e-14);
          prev = v;
        }
        check(nondecreasing,
              "local Nu nondecreasing in Re over 2000-5000 at fixed x* = 1e-3" + tag);
      }
      // Turbulent: Gnielinski, floored by the laminar entrance value near the inlet.
      const double far = 1e3;
      check(cp::singlePhaseDuctNu(1e4, Pr, s, Dh, far, far + 1e-3) == cp::gnielinskiNu(1e4, Pr),
            "turbulent far downstream is Gnielinski" + tag);
      check(cp::singlePhaseDuctNu(1e4, Pr, s, Dh, 0.0, 1e-7) ==
                cp::ductLaminarNu(2300, Pr, s, Dh, 0.0, 1e-7),
            "turbulent at the inlet is floored by the laminar entrance value" + tag);
      // The entrance singularity (x_b = 0) is +inf on every Re branch, the transition band
      // included (no inf - inf there).
      for (double ReS : {2000.0, 3000.0, 4000.0, 5000.0}) {
        check(cp::singlePhaseDuctNu(ReS, Pr, s, Dh, 0.0, 0.0) ==
                  std::numeric_limits<double>::infinity(),
              "x_b = 0 gives +inf at Re " + num(ReS) + tag);
      }
    }
  }
}

// --- Test 2: shape from the geodesic fixtures ----------------------------------------------
ChannelBins binsOf(const std::string& id, double* dx, ChannelGeodesicInput* input = nullptr) {
  const nlohmann::json fx = loadModuleCase("geodesic", id);
  const nlohmann::json& in = fx.at("inputs");
  ChannelGeodesicInput inp;
  inp.nx = in.at("nx").get<int64_t>();
  inp.ny = in.at("ny").get<int64_t>();
  inp.nz = in.at("nz").get<int64_t>();
  inp.dx = in.at("dx").get<double>();
  inp.cells = loadI32Array(in.at("cells"));
  inp.inletCells = loadI32Array(in.at("inletCells"));
  inp.outletCells = loadI32Array(in.at("outletCells"));
  inp.faceSolidCell = loadI32Array(in.at("faceSolidCell"));
  inp.faceVoidCell = loadI32Array(in.at("faceVoidCell"));
  *dx = inp.dx;
  if (input) *input = inp;
  return cp::channelGeodesic(inp);
}

bool sameBits(const DuctShape& a, const DuctShape& b) { return std::memcmp(&a, &b, sizeof a) == 0; }

void testFixtures() {
  double dx = 0;
  // Straight 5 x 4 mm channel: A_c = 20 mm^2, alpha = 0.8 within 1e-9, though the binned A dips
  // to 13.3 mm^2 at the empty bin and reads 30 mm^2 at the ends.
  const ChannelBins straight = binsOf("geodesic-straight-channel", &dx);
  const DuctShape s = cp::ductShapeFromBins(straight, dx);
  rel(s.areaC, 20e-6, 1e-12, "fixture straight: A_c = 20 mm^2");
  near(s.alpha, 0.8, 1e-9, "fixture straight: alpha = 0.8");
  check(sameBits(s, cp::ductShapeFromBins(straight, dx)), "fixture straight: rerun bit-identical");
  // Serpentine, 1 mm square: fRe_D within 3 % of 56.9 and Nu_H1 within 4 % of 3.61.
  const ChannelBins serp = binsOf("geodesic-serpentine", &dx);
  check(!serp.branched, "fixture serpentine: not branched");
  const DuctShape sp = cp::ductShapeFromBins(serp, dx);
  rel(sp.fReD, 56.9, 0.03, "fixture serpentine: fRe_D within 3 % of 56.9");
  rel(sp.nuH1, 3.61, 0.04, "fixture serpentine: Nu_H1 within 4 % of 3.61");
  // Branched: the square's values.
  const ChannelBins br = binsOf("geodesic-branched", &dx);
  check(br.branched, "fixture branched: branched");
  const DuctShape b = cp::ductShapeFromBins(br, dx);
  check(b.alpha == 1.0 && b.fReD == cp::ductRectFReD(1.0) && b.nuH1 == cp::ductRectNuH1(1.0) &&
            b.nuT == cp::ductRectNuT(1.0),
        "fixture branched: square values");
  rel(b.areaC, br.volume / (br.L + dx), 0.0, "fixture branched: measured A_c kept");
  // extraLength: Adaptive passes 0, which divides the volume by L alone.
  rel(cp::ductShapeFromBins(straight, 0.0).areaC, straight.volume / straight.L, 0.0,
      "extraLength 0 divides by L");
}

// Test (f) of E18 2D.8 ([F] ruling 44): the spec 2D test 2 fixtures through the corrected shape,
// the section between the ports (ductSectionFromVoxels) and the leg count, still pass.
void testFixtureSections() {
  double dx = 0;
  ChannelGeodesicInput in;
  const ChannelBins straight = binsOf("geodesic-straight-channel", &dx, &in);
  const cp::DuctSection ss = cp::ductSectionFromVoxels(in, straight);
  const DuctShape s = cp::ductShapeFromSection(straight, dx, ss);
  check(ss.measured && s.legs == 1.0, "section straight: measured, one leg");
  rel(s.areaC, 20e-6, 1e-12, "section straight: A_c = 20 mm^2");
  near(s.alpha, 0.8, 1e-9, "section straight: alpha = 0.8");
  check(sameBits(s, cp::ductShapeFromSection(straight, dx, cp::ductSectionFromVoxels(in, straight))),
        "section straight: rerun bit-identical");
  const ChannelBins serp = binsOf("geodesic-serpentine", &dx, &in);
  const DuctShape sp = cp::ductShapeFromSection(serp, dx, cp::ductSectionFromVoxels(in, serp));
  check(sp.legs == 1.0, "section serpentine: one leg");
  rel(sp.fReD, 56.9, 0.03, "section serpentine: fRe_D within 3 % of 56.9");
  rel(sp.nuH1, 3.61, 0.04, "section serpentine: Nu_H1 within 4 % of 3.61");
  const ChannelBins br = binsOf("geodesic-branched", &dx, &in);
  const DuctShape b = cp::ductShapeFromSection(br, dx, cp::ductSectionFromVoxels(in, br));
  check(b.alpha == 1.0 && b.fReD == cp::ductRectFReD(1.0) && b.nuH1 == cp::ductRectNuH1(1.0) &&
            b.nuT == cp::ductRectNuT(1.0),
        "section branched: square values");
  std::printf("[duct] 2D.8 sections: straight A_c %s alpha %s; serpentine A_c %s legs %s fReD %s "
              "nuH1 %s; branched A_c %s legs %s\n",
              num(s.areaC).c_str(), num(s.alpha).c_str(), num(sp.areaC).c_str(),
              num(sp.legs).c_str(), num(sp.fReD).c_str(), num(sp.nuH1).c_str(),
              num(b.areaC).c_str(), num(b.legs).c_str());
}

// --- E18 2D.8 amendment, test (iii): singlePhaseDuctNu tends to Nu_dev far downstream ---------
// Nu_dev (singlePhaseDuctNuDeveloped) is the inlet port region's wall value on Uniform. Far down
// the channel the Leveque term vanishes, so the bin mean over [x, 1.001 x] must approach it in
// laminar flow (Nu_H1), in the transition (the blend with N_L = Nu_H1) and in turbulent flow
// (max(Gnielinski, Nu_H1)). The gap closes as x^(-5/3) in laminar flow; at x = 1e6 m and
// Dh = 4 mm it is below 1e-12 relative, so the check is 1e-9.
void testDevelopedNu() {
  const double Dh = 4e-3;
  for (const DuctShape& s : {rect(1.0), rect(0.25), circle()}) {
    for (double Pr : {0.7, 7.0}) {
      const std::string tag = " fRe " + num(s.fReD) + " Pr " + num(Pr);
      // Laminar, transition, turbulent.
      for (double Re : {800.0, 3000.0, 20000.0}) {
        const double dev = cp::singlePhaseDuctNuDeveloped(Re, Pr, s);
        const std::string t = " Re " + num(Re) + tag;
        double prevGap = std::numeric_limits<double>::infinity();
        bool closes = true;
        for (double x : {1.0, 1e2, 1e4, 1e6}) {
          const double gap = std::fabs(cp::singlePhaseDuctNu(Re, Pr, s, Dh, x, 1.001 * x) - dev);
          closes = closes && gap <= prevGap;
          prevGap = gap;
        }
        check(closes, "singlePhaseDuctNu approaches Nu_dev monotonically downstream" + t);
        rel(cp::singlePhaseDuctNu(Re, Pr, s, Dh, 1e6, 1.001e6), dev, 1e-9,
            "singlePhaseDuctNu at x = 1e6 m equals Nu_dev" + t);
      }
      // The branches by name: laminar Nu_H1; transition the blend with N_L = Nu_H1; turbulent
      // max(Gnielinski, Nu_H1).
      check(cp::singlePhaseDuctNuDeveloped(800, Pr, s) == s.nuH1, "Nu_dev laminar is Nu_H1" + tag);
      const double t = (3000.0 - 2300.0) / (4000.0 - 2300.0);
      rel(cp::singlePhaseDuctNuDeveloped(3000, Pr, s),
          s.nuH1 + t * (std::max(s.nuH1, cp::gnielinskiNu(4000, Pr)) - s.nuH1), 1e-15,
          "Nu_dev transition is the blend at N_L = Nu_H1" + tag);
      check(cp::singlePhaseDuctNuDeveloped(20000, Pr, s) ==
                std::max(cp::gnielinskiNu(20000, Pr), s.nuH1),
            "Nu_dev turbulent is max(Gnielinski, Nu_H1)" + tag);
      check(cp::singlePhaseDuctNuDeveloped(800, Pr, s) <
                cp::singlePhaseDuctNu(800, Pr, s, Dh, 0, 1e-3),
            "Nu_dev lies below the entrance bin's Nu" + tag);
    }
  }
}

}  // namespace

int main() {
  try {
    testShape();
    testFullyDeveloped();
    testFriction();
    testPorts();
    testEntrance();
    testTransition();
    testFixtures();
    testFixtureSections();  // E18 2D.8, test (f)
    testDevelopedNu();      // E18 2D.8 amendment, test (iii)
    std::printf("[duct] formula check values, limits, transition and fixture shapes\n");
  } catch (const std::exception& ex) {
    fail("duct_test threw", ex.what());
  }
  return exitCode();
}
