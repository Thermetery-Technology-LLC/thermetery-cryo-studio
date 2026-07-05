// ============================================================================================
// lineLoss.cpp — 1:1 transliteration of src/engine/cycle/lineLoss.ts.
//
// Pure line-loss correlations. Arithmetic association preserved verbatim (no re-bracketing);
// `double` everywhere; module-private constants/functions (BEND_LE_OVER_D, MIN_BEND_ANGLE,
// equivalentLength) live in the anonymous namespace exactly as the TS module keeps them
// un-exported.
// ============================================================================================
#include "cryo/cycle/lineLoss.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::cycle {

namespace {

// JS Math.PI is the IEEE-754 double nearest π; this literal is the identical bit pattern so
// the arithmetic below matches V8 exactly.
constexpr double PI = 3.141592653589793;

// lineLoss.ts:26 — Crane TP-410 equivalent-length ratio Le/D for a ~90° fillet bend.
constexpr double BEND_LE_OVER_D = 15;

// lineLoss.ts:30 — Bends below this turn angle contribute no equivalent length, rad. (2°)
constexpr double MIN_BEND_ANGLE = (2 * PI) / 180;

// lineLoss.ts:59-70 — Equivalent length of a line including bends, m. (module-private)
double equivalentLength(const cryo::LineSpec& line) {
  const double D = line.innerDiameter;
  double bendEq;
  if (line.totalBendAngle.has_value()) {
    // Angles below the router's dead-band contribute nothing.
    const double angle = *line.totalBendAngle >= MIN_BEND_ANGLE ? *line.totalBendAngle : 0;
    bendEq = BEND_LE_OVER_D * D * (angle / (PI / 2));
  } else {
    bendEq = BEND_LE_OVER_D * D * line.bendCount;
  }
  return line.length + bendEq;
}

}  // namespace

// lineLoss.ts:40-52
double churchillF(double Re, double relRough) {
  // Guard the Re → 0 limit: below this the flow is effectively stagnant and
  // the laminar term dominates; clamp to avoid Infinity·0 in the algebra.
  const double re = Re > 1e-6 ? Re : 1e-6;
  const double a = std::pow(
      2.457 * std::log(1 / (std::pow(7 / re, 0.9) + 0.27 * relRough)), 16);
  const double b = std::pow(37530 / re, 16);
  return 8 * std::pow(std::pow(8 / re, 12) + 1 / std::pow(a + b, 1.5), 1.0 / 12);
}

// lineLoss.ts:80-95
double singlePhaseDP(double mdot, const cryo::LineSpec& line, double rho, double mu) {
  const double D = line.innerDiameter;
  const double Leq = equivalentLength(line);
  if (Leq <= 0 || mdot <= 0 || rho <= 0 || D <= 0) return 0;

  const double A = (PI * D * D) / 4;
  const double Re = (4 * mdot) / (PI * mu * D);
  const double f = churchillF(Re, DRAWN_COPPER_ROUGHNESS / D);
  const double v = mdot / (rho * A);
  return f * (Leq / D) * 0.5 * rho * v * v;
}

// lineLoss.ts:104-121
double twoPhaseDP(double mdot, const cryo::LineSpec& line, double rhoF, double rhoG, double muF,
                  double muG, double x) {
  const double q = std::min(1.0, std::max(0.0, x));
  // Homogeneous mixture density: 1/ρ_h = x/ρg + (1−x)/ρf.
  const double invRho = q / rhoG + (1 - q) / rhoF;
  const double rhoH = invRho > 0 ? 1 / invRho : rhoF;
  // McAdams viscosity: 1/μ_h = x/μg + (1−x)/μf.
  const double invMu = q / muG + (1 - q) / muF;
  const double muH = invMu > 0 ? 1 / invMu : muF;
  return singlePhaseDP(mdot, line, rhoH, muH);
}

// lineLoss.ts:130-136
double ziviVoidFraction(double x, double rhoG, double rhoF) {
  const double q = std::min(1.0, std::max(0.0, x));
  if (q <= 0) return 0;
  if (q >= 1) return 1;
  const double ratio = ((1 - q) / q) * std::pow(rhoG / rhoF, 2.0 / 3);
  return 1 / (1 + ratio);
}

// lineLoss.ts:144-147
double ziviMeanDensity(double x, double rhoG, double rhoF) {
  const double alpha = ziviVoidFraction(x, rhoG, rhoF);
  return alpha * rhoG + (1 - alpha) * rhoF;
}

}  // namespace cryo::cycle
