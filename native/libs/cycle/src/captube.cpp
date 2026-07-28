// ============================================================================================
// captube.cpp — 1:1 transliteration of src/engine/cycle/captube.ts (plus one inert parameter).
//
// Arithmetic association preserved verbatim; Math.max/sqrt/pow → std::max/sqrt/pow.
// The lengthHX (suction-line heat exchange) parameter is a native-only extension that THIS
// FUNCTION deliberately ignores: as of E10α the SLHX physics is modeled by the ε-NTU closure
// in loopModel.cpp (evalCycleCore), whose state changes reach this correlation through
// subcoolK/rho3 — see the header for the model and the retired-π3 decision record.
// ============================================================================================
#include "cryo/cycle/captube.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::cycle {

namespace {
// JS Math.PI as the identical IEEE-754 double (see lineLoss.cpp).
constexpr double PI = 3.141592653589793;
}  // namespace

// captube.ts:19-31, exact transliteration.
double capTubeMassFlow(double diameter, double length, double lengthHX, double rho3, double Pc,
                       double Pe, double subcoolK) {
  // Ignored HERE by design (E10α): the SLHX effect enters via the ε-NTU state changes in
  // evalCycleCore (subcooling/rho3), not as a flow multiplier — see the header and the
  // CAPTUBE_HX_APPROX info warning.
  (void)lengthHX;
  const double A = (PI * diameter * diameter) / 4;
  const double dP = std::max(0.0, Pc - Pe);
  const double LD = std::max(1.0, length / diameter);
  return 0.7 * A * std::sqrt(rho3 * dP) * std::pow(LD, -0.48) *
         (1 + 0.1 * std::max(0.0, subcoolK));
}

}  // namespace cryo::cycle
