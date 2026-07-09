// ============================================================================================
// tubes/deleteTube.cpp — 1:1 port of src/ui/workshop/tubes/deleteTube.ts (27 lines), lane R2.
// Delete a tube = delete its graph edge, through the SAME removal path the 2D builder uses
// (AppState::deleteEdge — marks the cycle stale). The workshop route itself is pruned by
// syncToGraph via the view's graph subscription; the selection is cleared here as well so
// the flow works even without a mounted view (tests).
// ============================================================================================
#include "cryo/app/tubes/deleteTube.hpp"

#include <algorithm>

#include "cryo/app/app_state.hpp"

namespace cryo::app::tubes {

// web :19-27, pinned order: exists-check → writeback cancel (a LineSpec write for a deleted
// edge must never fire or be flushed later) → graph removal → selection GC → true.
bool deleteTubeEdge(AppState& app, WorkshopState& ws, const std::string& edgeId,
                    RouteWriteback* writeback) {
  const bool exists = std::any_of(app.edges.begin(), app.edges.end(),
                                  [&](const PartEdge& e) { return e.id == edgeId; });
  if (!exists) return false;
  if (writeback != nullptr) writeback->cancel(edgeId);
  app.deleteEdge(edgeId);
  // Clear the workshop selection iff it points at this edge id (ANY kind — web :25).
  if (ws.selected.has_value() && ws.selected->id == edgeId) select(ws, std::nullopt);
  return true;
}

}  // namespace cryo::app::tubes
