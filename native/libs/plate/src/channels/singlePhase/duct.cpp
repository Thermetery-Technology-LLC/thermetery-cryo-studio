// ============================================================================================
// duct.cpp — single-phase duct-shape and entrance correlations (E18 spec 2D, step 2D.1).
// Model, sources and validity ranges: see the banner of cryo/plate/channels/singlePhase/duct.hpp.
// Native only (no web twin, by policy). Pure functions, fixed evaluation order, double only.
// ============================================================================================
#include "cryo/plate/channels/singlePhase/duct.hpp"

#include <algorithm>  // std::sort, std::min, std::max
#include <cmath>      // std::sqrt, std::cbrt, std::pow, std::isfinite
#include <limits>
#include <vector>

#include "cryo/cycle/lineLoss.hpp"               // churchillF
#include "cryo/plate/channels/correlations.hpp"  // gnielinskiNu

namespace cryo::plate {

namespace {

constexpr double kPi = 3.141592653589793;
constexpr double kCircleGamma = kPi / 4;  // A/Dh^2 of a circle

/// 1 + c1 a + c2 a^2 + c3 a^3 + c4 a^4 + c5 a^5, in Horner form.
double poly5(double a, double c1, double c2, double c3, double c4, double c5) {
  return 1 + a * (c1 + a * (c2 + a * (c3 + a * (c4 + a * c5))));
}

/// x^(2/3) for x >= 0.
double pow23(double x) {
  const double c = std::cbrt(x);
  return c * c;
}

/// Weight of the developing-flow term: 1 laminar, 0 turbulent, linear in Re between.
double laminarWeight(double Re) {
  if (Re <= kDuctReLaminar) return 1.0;
  if (Re >= kDuctReTurbulent) return 0.0;
  return (kDuctReTurbulent - Re) / (kDuctReTurbulent - kDuctReLaminar);
}

}  // namespace

// Shah and London (1978), rectangular ducts, fully developed laminar flow, 0 <= alpha <= 1.
double ductRectFReD(double alpha) {
  return 96 * poly5(alpha, -1.3553, 1.9467, -1.7012, 0.9564, -0.2537);
}
double ductRectNuH1(double alpha) {
  return 8.235 * poly5(alpha, -2.0421, 3.0853, -2.4765, 1.0578, -0.1861);
}
double ductRectNuT(double alpha) {
  return 7.541 * poly5(alpha, -2.610, 4.970, -5.119, 2.702, -0.548);
}

DuctShape ductShapeFromGamma(double areaC, double gamma) {
  DuctShape s;
  s.areaC = areaC;
  s.gamma = gamma;
  if (gamma >= 1) {
    // Rectangle: gamma = (1 + alpha)^2 / (4 alpha). The smaller root, written without the
    // cancellation of 2 gamma - 1 - 2 sqrt(gamma^2 - gamma) (the two roots multiply to 1).
    // gamma = +inf is the parallel-plate limit, alpha = 0.
    s.alpha =
        std::isfinite(gamma) ? 1 / (2 * gamma - 1 + 2 * std::sqrt(gamma * gamma - gamma)) : 0.0;
    s.fReD = ductRectFReD(s.alpha);
    s.nuH1 = ductRectNuH1(s.alpha);
    s.nuT = ductRectNuT(s.alpha);
    return s;
  }
  // pi/4 <= gamma < 1: between the square and the circle; below pi/4 (and for a NaN or
  // non-positive gamma) the circle's values.
  double t = 1.0;
  if (std::isfinite(gamma) && gamma > 0) t = std::min(1.0, (1 - gamma) / (1 - kCircleGamma));
  const double fSq = ductRectFReD(1.0);
  const double hSq = ductRectNuH1(1.0);
  const double tSq = ductRectNuT(1.0);
  s.alpha = 1.0;
  // (1 - t) v_square + t v_circle: exact at both ends (t = 0 square, t = 1 circle).
  s.fReD = (1 - t) * fSq + t * kDuctFReDCircle;
  s.nuH1 = (1 - t) * hSq + t * kDuctNuH1Circle;
  s.nuT = (1 - t) * tSq + t * kDuctNuTCircle;
  return s;
}

DuctShape ductShapeFromBins(const ChannelBins& bins, double extraLength) {
  const double length = bins.L + extraLength;
  const double areaC = length > 0 ? bins.volume / length : 0.0;

  // Dh_c: the median of the per-bin Dh (mean of the two middle values for an even count).
  std::vector<double> dh(bins.Dh);
  std::sort(dh.begin(), dh.end());
  double dhC = 0.0;
  const std::size_t n = dh.size();
  if (n > 0) dhC = (n % 2 == 1) ? dh[n / 2] : 0.5 * (dh[n / 2 - 1] + dh[n / 2]);

  const double gamma =
      dhC > 0 ? areaC / (dhC * dhC) : std::numeric_limits<double>::quiet_NaN();
  if (bins.branched) {
    // Leg counting fragments on branched cavities: the square's values, measured A_c and gamma.
    DuctShape s = ductShapeFromGamma(areaC, 1.0);
    s.gamma = gamma;
    return s;
  }
  return ductShapeFromGamma(areaC, gamma);
}

double ductFullyDevelopedFriction(double Re, double Dh, const DuctShape& shape) {
  // Jones (1976) laminar-equivalent Reynolds number; Churchill (1977) carries its own Re floor.
  const double reStar = Re * (kDuctFReDCircle / shape.fReD);
  return cryo::cycle::churchillF(reStar, kDuctRoughness / Dh);
}

double ductApparentFrictionProduct(double x, double Re, double Dh, const DuctShape& shape) {
  if (!(x > 0) || !(Re > 0)) return 0.0;
  const double fFd = ductFullyDevelopedFriction(Re, Dh, shape);
  const double dev = kDuctDevelopingC * laminarWeight(Re);
  const double devTerm = dev * dev * x * Dh / Re;
  const double fdTerm = fFd * x;
  return std::sqrt(devTerm + fdTerm * fdTerm);
}

double ductPortLossDP(double Gc, double rhoIn, double rhoOut) {
  const double g2 = Gc * Gc;
  return kPortKEntrance * g2 / (2 * rhoIn) + kPortKExit * g2 / (2 * rhoOut);
}

double ductLevequeNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB) {
  if (!(Re > 0) || !(Pr > 0) || !(Dh > 0)) return 0.0;
  if (!(xB > 0)) return std::numeric_limits<double>::infinity();
  const double coeff =
      kDuctLevequeH * std::cbrt(shape.fReD / kDuctFReDCircle) * std::cbrt(Dh * Re * Pr);
  const double a = std::max(0.0, xA);
  if (!(xB > a)) return coeff / std::cbrt(xB);  // local value at x_b
  // Bin mean of x^(-1/3) over [a, x_b]: 1.5 (x_b^(2/3) - a^(2/3)) / (x_b - a).
  return coeff * (1.5 * (pow23(xB) - pow23(a)) / (xB - a));
}

double ductLaminarNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                     double xB) {
  const double lev = ductLevequeNu(Re, Pr, shape, Dh, xA, xB);
  if (!std::isfinite(lev)) return lev;
  return std::pow(std::pow(shape.nuH1, kDuctNuBlendN) + std::pow(lev, kDuctNuBlendN),
                  1 / kDuctNuBlendN);
}

double singlePhaseDuctNu(double Re, double Pr, const DuctShape& shape, double Dh, double xA,
                         double xB) {
  if (Re <= kDuctReLaminar) return ductLaminarNu(Re, Pr, shape, Dh, xA, xB);
  const double nL = ductLaminarNu(kDuctReLaminar, Pr, shape, Dh, xA, xB);
  // The entrance singularity (x_b <= 0) gives +inf on every Re branch; the rewritten blend below
  // would turn it into inf - inf = NaN, so it returns here.
  if (!std::isfinite(nL)) return nL;
  if (Re <= kDuctReTurbulent) {
    const double t = (Re - kDuctReLaminar) / (kDuctReTurbulent - kDuctReLaminar);
    // (1 - t) N_L + t max(N_L, Gn(4000)), written as N_L + t (max - N_L): the same value, exact at
    // t = 0 and with no rounding wiggle when the max is N_L, so the blend is nondecreasing in t.
    return nL + t * (std::max(nL, gnielinskiNu(kDuctReTurbulent, Pr)) - nL);
  }
  return std::max(gnielinskiNu(Re, Pr), nL);
}

}  // namespace cryo::plate
