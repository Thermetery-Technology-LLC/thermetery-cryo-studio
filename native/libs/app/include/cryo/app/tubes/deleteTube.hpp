// ============================================================================================
// cryo/app/tubes/deleteTube.hpp — 1:1 mirror of src/ui/workshop/tubes/deleteTube.ts (27
// lines). N8.0 [F] contract; lane R2 implements src/tubes/deleteTube.cpp.
//
// Delete a tube = delete its graph edge, through the SAME removal path the 2D builder uses
// (AppState::deleteEdge — marks the cycle stale). Pinned order (web :19-27):
//   1. edge must exist (else return false);
//   2. writeback->cancel(edgeId) FIRST — a LineSpec write for a deleted edge must never fire;
//   3. remove the edge from the graph store;
//   4. clear the workshop selection iff it points at this edge id (any kind);
//   5. return true.
// The workshop route itself is pruned by syncToGraph via the view's graph subscription.
// ============================================================================================
#pragma once

#include <string>

#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app {
class AppState;  // app_state.hpp
}

namespace cryo::app::tubes {

/// Remove the edge behind a tube. Returns false when the edge doesn't exist.
bool deleteTubeEdge(AppState& app, WorkshopState& ws, const std::string& edgeId,
                    RouteWriteback* writeback);

}  // namespace cryo::app::tubes
