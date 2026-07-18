// ============================================================================================
// cryo/plate/channels/supercritical/warnings.hpp — the E7ζ supercritical SimWarning factories
// (1:1 port of src/engine/plate/channels/supercritical/warnings.ts — D-E7-28/29, EXPERIMENTAL).
// Messages byte-pinned to the TS (toFixed/toExponential mirrors). Codes are the gated surface;
// the six-code set is frozen at ζ.0 and registered in warnings_registry.cpp.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/types.hpp"  // SimWarning

namespace cryo::plate {

cryo::SimWarning scExperimental();
cryo::SimWarning scSubcriticalPressure(double pressure, double Pcrit);
cryo::SimWarning scDeteriorationRisk(double sbo, double sboCrit);
cryo::SimWarning scPseudocriticalCrossed(double Tpc);
cryo::SimWarning scPropsRange(const std::string& fluid, const std::string& message);
cryo::SimWarning scPropsRangeClamp(const std::string& fluid);
cryo::SimWarning scLowRe(double reMin);

}  // namespace cryo::plate
