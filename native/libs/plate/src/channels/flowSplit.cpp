// flowSplit.cpp — N4.2 [O] port target. STUB (foundation skeleton).
#include "cryo/plate/channels/flowSplit.hpp"

namespace cryo::plate {

SplitResult splitFlow(double /*mdotTotal*/, const std::vector<double>& /*meanAreas*/,
                      const std::function<MarchResult(int, double)>& /*evalChannel*/,
                      const SplitOptions& /*opts*/) {
  return {};
}

}  // namespace cryo::plate
