// ============================================================================================
// hx.cpp — 1:1 transliteration of src/engine/cycle/hx.ts.
//
// Number.isFinite(C) → std::isfinite(C); Infinity capacity ⇒ fixed-T reservoir (ε → 1).
// ============================================================================================
#include "cryo/cycle/hx.hpp"

#include <cmath>

namespace cryo::cycle {

// hx.ts:14-17
double hxHeatFlow(double UA, double C, double dT) {
  if (!std::isfinite(C)) return UA * dT;
  return (1 - std::exp(-UA / C)) * C * dT;
}

}  // namespace cryo::cycle
