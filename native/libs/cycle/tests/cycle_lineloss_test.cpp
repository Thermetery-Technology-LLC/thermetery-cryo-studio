// ============================================================================================
// cycle_lineloss_test — port of src/engine/cycle/lineLoss.test.ts, VERBATIM.
//
// Every input number, tolerance and assertion below is carried over 1:1 from lineLoss.test.ts
// (cited by line). vitest matchers map to cyctest as documented in cycle_test_util.hpp:
//   toBeLessThan(x)         → lessThan
//   toBe(x)   (numbers)     → exact (===)
//   toBeCloseTo(x, digits)  → closeTo
//   toBeGreaterThan(x)      → greaterThan
//   toBeLessThanOrEqual(x)  → lessThanOrEqual / greaterThanOrEqual
// ============================================================================================
#include <cmath>

#include "cryo/cycle/lineLoss.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"

using cryo::LineSpec;
using namespace cryo::cycle;

namespace {

// JS Math.PI as the identical IEEE-754 double (matches the tests' Math.PI usage).
constexpr double PI = 3.141592653589793;

// lineLoss.test.ts:13-15 — line(length, innerDiameter, extra={}): straight line (bendCount 0).
LineSpec line(double length, double innerDiameter) {
  LineSpec l;
  l.length = length;
  l.innerDiameter = innerDiameter;
  l.bendCount = 0;
  return l;
}
LineSpec lineBends(double length, double innerDiameter, double bendCount) {
  LineSpec l = line(length, innerDiameter);
  l.bendCount = bendCount;
  return l;
}
LineSpec lineAngle(double length, double innerDiameter, double bendCount, double totalBendAngle) {
  LineSpec l = lineBends(length, innerDiameter, bendCount);
  l.totalBendAngle = totalBendAngle;
  return l;
}

}  // namespace

int main() {
  // ---- describe('churchillF') ----

  // lineLoss.test.ts:18-23 — reduces to 64/Re in the laminar regime (Re=500, within 2%).
  {
    const double f = churchillF(500, DRAWN_COPPER_ROUGHNESS / 0.01);
    const double laminar = 64.0 / 500;
    cyctest::lessThan(std::fabs(f - laminar) / laminar, 0.02, "churchillF laminar 64/Re @Re=500");
  }

  // lineLoss.test.ts:25-29 — matches Blasius at Re=1e5 (smooth pipe, f≈0.0180 ±3%).
  {
    const double f = churchillF(1e5, 0);
    cyctest::lessThan(std::fabs(f - 0.018) / 0.018, 0.03, "churchillF Blasius @Re=1e5");
  }

  // ---- describe('singlePhaseDP') ----

  // lineLoss.test.ts:33-48 — matches Hagen–Poiseuille exactly in laminar flow (to 0.5%).
  {
    const double D = 0.01;
    const double L = 1.0;
    const double mu = 1e-3;
    const double rho = 1000;
    const double Re = 100;
    const double mdot = (Re * PI * mu * D) / 4;

    const double dp = singlePhaseDP(mdot, line(L, D), rho, mu);

    // Hagen–Poiseuille: ΔP = 128·μ·L·Q / (π·D⁴), Q = mdot/ρ.
    const double Q = mdot / rho;
    const double dpHP = (128 * mu * L * Q) / (PI * std::pow(D, 4));
    cyctest::lessThan(std::fabs(dp - dpHP) / dpHP, 0.005, "singlePhaseDP Hagen-Poiseuille");
  }

  // lineLoss.test.ts:50-52 — is zero for a zero-length line with no bends.
  {
    cyctest::exact(singlePhaseDP(0.01, line(0, 0.01), 1000, 1e-3), 0,
                   "singlePhaseDP zero-length is 0");
  }

  // lineLoss.test.ts:54-69 — 4×90° bends add exactly 4·15·D of equivalent length.
  {
    const double D = 0.01;
    const double L = 2.0;
    const double mu = 1e-3;
    const double rho = 1000;
    const double mdot = 0.02;

    const double straight = singlePhaseDP(mdot, lineBends(L, D, 0), rho, mu);
    const double withBends = singlePhaseDP(mdot, lineBends(L, D, 4), rho, mu);

    const double expectedRatio = (L + 4 * 15 * D) / L;
    cyctest::closeTo(withBends / straight, expectedRatio, 10, "singlePhaseDP 4x90 bend ratio");
  }

  // lineLoss.test.ts:71-82 — totalBendAngle of 2π (four 90° bends) equals bendCount=4.
  {
    const double D = 0.01;
    const double L = 2.0;
    const double byCount = singlePhaseDP(0.02, lineBends(L, D, 4), 1000, 1e-3);
    const double byAngle =
        singlePhaseDP(0.02, lineAngle(L, D, 0, 4 * (PI / 2)), 1000, 1e-3);
    cyctest::closeTo(byAngle, byCount, 12, "singlePhaseDP totalBendAngle==bendCount");
  }

  // ---- describe('ziviVoidFraction') ----

  // lineLoss.test.ts:86-89 — hand case x=0.5, ρg/ρf=0.05 → α=0.8805.
  {
    const double alpha = ziviVoidFraction(0.5, 0.05, 1.0);
    cyctest::closeTo(alpha, 0.8805, 4, "ziviVoidFraction hand case 0.8805");
  }

  // lineLoss.test.ts:91-94 — is 0 at x=0 and 1 at x=1.
  {
    cyctest::exact(ziviVoidFraction(0, 0.05, 1.0), 0, "ziviVoidFraction x=0 is 0");
    cyctest::exact(ziviVoidFraction(1, 0.05, 1.0), 1, "ziviVoidFraction x=1 is 1");
  }

  // lineLoss.test.ts:96-105 — increases monotonically with quality.
  {
    const double rg = 20;
    const double rf = 1200;
    double prev = ziviVoidFraction(0.01, rg, rf);
    for (double x = 0.05; x <= 0.99; x += 0.05) {
      const double a = ziviVoidFraction(x, rg, rf);
      cyctest::greaterThan(a, prev, "ziviVoidFraction monotone increasing");
      prev = a;
    }
  }

  // ---- describe('ziviMeanDensity') ----

  // lineLoss.test.ts:109-114 — equals ρf at x=0 and ρg at x=1.
  {
    const double rg = 20;
    const double rf = 1200;
    cyctest::closeTo(ziviMeanDensity(0, rg, rf), rf, 6, "ziviMeanDensity x=0 == rhoF");
    cyctest::closeTo(ziviMeanDensity(1, rg, rf), rg, 6, "ziviMeanDensity x=1 == rhoG");
  }

  // lineLoss.test.ts:116-127 — bounded by [ρg, ρf] and monotonically decreasing in x.
  {
    const double rg = 20;
    const double rf = 1200;
    double prev = ziviMeanDensity(0, rg, rf);
    for (double x = 0.05; x <= 1; x += 0.05) {
      const double rho = ziviMeanDensity(x, rg, rf);
      cyctest::lessThanOrEqual(rho, prev, "ziviMeanDensity monotone decreasing");
      cyctest::greaterThanOrEqual(rho, rg - 1e-9, "ziviMeanDensity >= rhoG-1e-9");
      cyctest::lessThanOrEqual(rho, rf + 1e-9, "ziviMeanDensity <= rhoF+1e-9");
      prev = rho;
    }
  }

  // ---- describe('twoPhaseDP') ----

  // lineLoss.test.ts:131-145 — increases monotonically with quality.
  {
    const LineSpec l = line(3.0, 0.008);
    const double rhoF = 1200;
    const double rhoG = 20;
    const double muF = 200e-6;
    const double muG = 12e-6;
    const double mdot = 0.01;

    double prev = twoPhaseDP(mdot, l, rhoF, rhoG, muF, muG, 0.05);
    for (double x = 0.1; x <= 0.95; x += 0.05) {
      const double dp = twoPhaseDP(mdot, l, rhoF, rhoG, muF, muG, x);
      cyctest::greaterThan(dp, prev, "twoPhaseDP monotone increasing");
      prev = dp;
    }
  }

  // lineLoss.test.ts:147-149 — is zero for a zero-length line with no bends.
  {
    cyctest::exact(twoPhaseDP(0.01, line(0, 0.008), 1200, 20, 200e-6, 12e-6, 0.5), 0,
                   "twoPhaseDP zero-length is 0");
  }

  return cyctest::summary("cycle_lineloss_test");
}
