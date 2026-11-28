// ============================================================================================
// cryo/app/tubes/routeSync.hpp — 1:1 mirror of src/ui/workshop/tubes/routeSync.ts (132
// lines). N8.0 [F] contract; lane R2 implements src/tubes/routeSync.cpp.
//
// The re-route + engine-writeback pass over every routed edge, per part move / graph change.
// Pinned (web :62-132), in order per pass:
//   1. decks = assignDeckHeights(nodes, edges); obstacles = partObstacles(nodes, transforms);
//   2. per edge IN EDGES ORDER: skip when no stored route or unresolvable ports; gauge =
//      gaugeById(id) ?? gaugeById("3/8");
//   3. autoRouted ⇒ regenerate defaultRouteWaypoints (deckHeight = decks[edge], obstacles
//      EXCLUDING the edge's own two endpoint parts, tubeRadius = od/2); commit via setRoute
//      ({...route, waypoints}) iff count differs or ANY coordinate moved > 1e-6 (abs). The
//      regeneration is skipped when RouteSyncArgs::regenerateAutoRoutes is false (E17 [F]
//      ruling 35, a native-only addition): the stored waypoints are used as they are and
//      setRoute is not called;
//   4. geom = buildRoute over the (possibly regenerated) waypoints;
//   5. ANTI-LOOP GUARD: lineSpecEquals(deriveLineSpec(geom, gauge), edge.line) ⇒
//      writeback->cancel(edge.id) (drop any pending stale write); else
//      writeback->schedule(edge.id, geom, gauge, nowMs);
//   6. collect TubeSample {edgeId, points = curve.getPointsPath(sampleCount(developedLength)),
//      radius = od/2, endpointNodeIds = [source, target]};
//   7. after the loop: setCollisions(detectCollisions(samples, obstacles)) via the callback
//      (the store action's structural no-op guard breaks feedback loops).
// sampleCount(len) = min(120, max(16, round(len/0.03))) with JS Math.round semantics —
// pin std::floor(len/0.03 + 0.5) (half away from zero is unreachable for len ≥ 0).
// ============================================================================================
#pragma once

#include <functional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::tubes {

struct RouteSyncArgs {
  const std::vector<PartEdge>* edges{nullptr};
  const OrderedRecord<TubeRoute>* routes{nullptr};
  const std::vector<PartNode>* nodes{nullptr};
  const OrderedRecord<PartTransform>* transforms{nullptr};
  /// Commit regenerated auto-route waypoints to the workshop store.
  std::function<void(const std::string&, const TubeRoute&)> setRoute;
  /// Shared debounced route→engine writeback (schedule needs the caller's clock).
  RouteWriteback* writeback{nullptr};
  double nowMs{0};
  /// Receive the freshly detected collision list (optional).
  std::function<void(std::vector<TubeCollision>)> setCollisions;
  /// E17 [F] ruling 35 (native-only, no web twin). true (the default, and every existing
  /// caller): step 3 regenerates each autoRouted tube's waypoints. false: step 3 is skipped,
  /// so the stored waypoints are used as they are and setRoute is never called; steps 4 to 7
  /// (geometry, anti-loop guard and line write, samples, collisions) run unchanged. A history
  /// restore passes false: it reproduces the routes its entry holds and only derives lines.
  bool regenerateAutoRoutes{true};
};

void syncRoutesToEngine(const RouteSyncArgs& args);

}  // namespace cryo::app::tubes
