// ============================================================================================
// cryo/app/plate_channel_context.hpp — pure Plate channel-result cycle-context selector.
//
// 1:1 mirror of src/domain/graph/plateChannelContext.ts. The graph compiler owns circuit
// identity; renderers consume this scalar projection and never scan for a "first TXV".
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"

namespace cryo::app {

struct PlateChannelCycleContext {
  std::string loopId;
  double loopQevap{0};
  /// nullopt when the coupled loop is unresolved or uses a capillary tube.
  std::optional<double> txvSuperheat;
};

std::optional<PlateChannelCycleContext> selectPlateChannelCycleContext(
    const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges,
    const SystemResult* cycleResult);

}  // namespace cryo::app
