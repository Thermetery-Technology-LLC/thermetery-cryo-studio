// ============================================================================================
// cryo/plate/channels/singlePhase/warnings.hpp — single-phase waterblock SimWarning factories
// (1:1 port of src/engine/plate/channels/singlePhase/warnings.ts — E7β, D-E7-10).
//
// Codes FROZEN at β.0 and registered in warnings_registry.cpp. Messages are byte-pinned to the TS
// (toFixed(2) mirror) via the exposed-factory pattern so a message-parity test can lock them —
// warning MESSAGES are never gated (only codes), but the factories are exposed for byte-pinning.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/types.hpp"  // SimWarning

namespace cryo::plate {

/// LiquidPropTable build failure ⇒ uniform-h fallback (critical).
cryo::SimWarning spPropsRange(const std::string& fluid, const std::string& message);
/// A liquid-property lookup fell outside the tabulated band and clamped to the endpoint (info;
/// shares the SP_PROPS_RANGE code — review physics#1 / parity#4).
cryo::SimWarning spPropsRangeClamp(const std::string& fluid);
/// A local wall temperature crossed Tsat(P) — the coolant is boiling; single-phase h under-predicts (warning).
cryo::SimWarning spBoilingOnset(double peakWallT, double Tsat);
/// The exit ΔT is a large fraction of the available subcooling (info).
cryo::SimWarning spHighExitDt(double exitDtK, double subcoolingK);

}  // namespace cryo::plate
