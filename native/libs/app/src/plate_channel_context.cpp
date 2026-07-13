// ============================================================================================
// plate_channel_context.cpp — 1:1 port of src/domain/graph/plateChannelContext.ts.
// ============================================================================================
#include "cryo/app/plate_channel_context.hpp"

#include <variant>

#include "cryo/app/compile.hpp"

namespace cryo::app {

std::optional<PlateChannelCycleContext> selectPlateChannelCycleContext(
    const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges,
    const SystemResult* cycleResult) {
  if (cycleResult == nullptr || !cycleResult->ok || cycleResult->loops.empty()) {
    return std::nullopt;
  }
  const LoopResult& loop = cycleResult->loops[0];

  // compileGraph owns graph traversal, cascade role ordering, orphan exclusion,
  // and expansion-device selection.
  const CompileOutput compiled = compileGraph(nodes, edges);
  const LoopSpec* compiledLoop = nullptr;
  if (compiled.spec.has_value()) {
    for (const LoopSpec& candidate : compiled.spec->loops) {
      if (candidate.id == loop.loopId) {
        compiledLoop = &candidate;
        break;
      }
    }
  }

  std::optional<double> txvSuperheat;
  if (compiledLoop != nullptr && std::holds_alternative<ExpansionTxv>(compiledLoop->expansion)) {
    txvSuperheat = std::get<ExpansionTxv>(compiledLoop->expansion).superheat;
  }
  return PlateChannelCycleContext{loop.loopId, loop.Qevap, txvSuperheat};
}

}  // namespace cryo::app
