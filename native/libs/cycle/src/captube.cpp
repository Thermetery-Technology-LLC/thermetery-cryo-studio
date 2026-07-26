// ============================================================================================
// captube.cpp — 1:1 transliteration of src/engine/cycle/captube.ts.
//
// Arithmetic association preserved verbatim; Math.max/sqrt/pow → std::max/sqrt/pow.
// ============================================================================================
#include "cryo/cycle/captube.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::cycle {

namespace {
// JS Math.PI as the identical IEEE-754 double (see lineLoss.cpp).
constexpr double PI = 3.141592653589793;
}  // namespace

// captube.ts:19-31
double capTubeMassFlow(double diameter, double length, double rho3, double lengthHX, double Pc, double Pe,
                       double subcoolK) {
  const double A = (PI * diameter * diameter) / 4;
  const double dP = std::max(0.0, Pc - Pe);
  const double LD = std::max(1.0, length / diameter);
  const double LhxD = std::clamp(lengthHX / diameter, 1.0, LD);

  return 0.7 * A * std::sqrt(rho3 * dP) * std::pow(LD, -0.48) *
         std::pow(LhxD, 0.07751) * (1 + 0.1 * std::max(0.0, subcoolK));
}

}  // namespace cryo::cycle
