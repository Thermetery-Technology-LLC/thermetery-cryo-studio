// ============================================================================================
// captube.cpp — adiabatic base model mirrors src/engine/cycle/captube.ts.
//
// Arithmetic association preserved verbatim; Math.max/sqrt/pow → std::max/sqrt/pow.
// The lengthHX (suction-line heat exchange) factor is a native-only extension — see the
// header for its ASHRAE source. It multiplies by exactly 1.0 when lengthHX <= 0, so the
// adiabatic path stays bit-identical to the web engine.
// ============================================================================================
#include "cryo/cycle/captube.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::cycle {

namespace {
// JS Math.PI as the identical IEEE-754 double (see lineLoss.cpp).
constexpr double PI = 3.141592653589793;
}  // namespace

// captube.ts:19-31 (adiabatic terms); the π3 factor is native-only.
double capTubeMassFlow(double diameter, double length, double lengthHX, double rho3, double Pc,
                       double Pe, double subcoolK) {
  const double A = (PI * diameter * diameter) / 4;
  const double dP = std::max(0.0, Pc - Pe);
  const double LD = std::max(1.0, length / diameter);
  // π3 = L_hx/D_c, clamped to [1, L/D]: the heated section cannot exceed the tube, and
  // π3 = 1 ⇒ pow(1, k) == 1.0 exactly ⇒ the factor is inert for an adiabatic tube.
  const double LhxD = std::clamp(lengthHX / diameter, 1.0, LD);
  return 0.7 * A * std::sqrt(rho3 * dP) * std::pow(LD, -0.48) *
         std::pow(LhxD, kPi3HxLengthExponent) * (1 + 0.1 * std::max(0.0, subcoolK));
}

}  // namespace cryo::cycle
