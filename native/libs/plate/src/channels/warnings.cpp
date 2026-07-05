// warnings.cpp — N4.2 [O] port target. STUB (foundation skeleton).
#include "cryo/plate/channels/warnings.hpp"

namespace cryo::plate {

cryo::SimWarning dryoutRisk(int /*channelId*/, std::optional<double> /*onsetS*/, bool /*exitOnly*/,
                            double /*marginK*/) {
  return {};
}
cryo::SimWarning ledineggRisk(int /*channelId*/) { return {}; }
cryo::SimWarning flowMaldistribution(double /*ratio*/) { return {}; }
cryo::SimWarning splitNotConverged(double /*spread*/) { return {}; }
cryo::SimWarning outerNotConverged(double /*qResidual*/, int /*iterations*/) { return {}; }
cryo::SimWarning marchPressureFloor(int /*channelId*/) { return {}; }
cryo::SimWarning propsTableClamp(const std::string& /*fluid*/) { return {}; }
cryo::SimWarning correlationRange(double /*G*/, double /*Dh*/) { return {}; }
cryo::SimWarning resolutionLow(double /*minCrossSectionVoxels*/) { return {}; }
cryo::SimWarning topologyBranched(int /*channelId*/) { return {}; }
cryo::SimWarning kandlikarFflFallback(const std::string& /*fluid*/) { return {}; }

}  // namespace cryo::plate
