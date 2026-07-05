// ============================================================================================
// cryo/plate/channels/warnings.hpp — E1 SimWarning constructors
// (1:1 port of src/engine/plate/channels/warnings.ts).
//
// Codes + severities are the interchange contract: the module + couple goldens gate on the
// ORDER-NORMALIZED MULTISET of (code, severity) pairs; message text is report-only. The code
// strings + severities live in warnings.cpp (E1_WARNING_CODES).
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/types.hpp"  // SimWarning

namespace cryo::plate {

/// Dryout risk on a channel. onsetS = first bin-midpoint s with x ≥ X_DRYOUT (null ⇒ exit-only),
/// exitOnly ⇒ warning severity (only the exit bin crossed X_EXIT_WARN), marginK the continuous
/// K-equivalent margin.
cryo::SimWarning dryoutRisk(int channelId, std::optional<double> onsetS, bool exitOnly,
                            double marginK);
cryo::SimWarning ledineggRisk(int channelId);
cryo::SimWarning flowMaldistribution(double ratio);
cryo::SimWarning splitNotConverged(double spread);
cryo::SimWarning outerNotConverged(double qResidual, int iterations);
cryo::SimWarning marchPressureFloor(int channelId);
cryo::SimWarning propsTableClamp(const std::string& fluid);
cryo::SimWarning correlationRange(double G, double Dh);
cryo::SimWarning resolutionLow(double minCrossSectionVoxels);
cryo::SimWarning topologyBranched(int channelId);
cryo::SimWarning kandlikarFflFallback(const std::string& fluid);

}  // namespace cryo::plate
