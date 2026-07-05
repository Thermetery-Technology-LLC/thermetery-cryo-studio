// wallFlux.cpp — N4.2 [O] port target. STUB (foundation skeleton).
#include "cryo/plate/channels/wallFlux.hpp"

namespace cryo::plate {

FluxBisectionResult solveFluxBisection(const std::function<double(double)>& /*hOfQ*/, double /*dT*/,
                                       double /*qLo*/, double /*qHi*/) {
  return {};
}
WallFluxResult solveWallFlux(const WallFluxInput& /*inp*/) { return {}; }

}  // namespace cryo::plate
