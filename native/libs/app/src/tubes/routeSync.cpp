// ============================================================================================
// tubes/routeSync.cpp — 1:1 port of src/ui/workshop/tubes/routeSync.ts (132 lines), lane R2.
// The re-route + engine-writeback pass over every routed edge, per part move / graph change:
//   - autoRouted: regenerate the default dogleg for the current port poses and commit it to
//     the workshop store when it moved;
//   - manual: keep the authored interior waypoints — endpoints still re-derive from the
//     (possibly moved) port poses;
//   - EITHER WAY the engine LineSpec refreshes via the debounced writeback whenever the
//     freshly derived spec differs from edge.line; equal specs SKIP the write and cancel any
//     pending one (the anti-loop guard — see the web header for the two confirmed defects).
//
// DOUBLE precision, statement order verbatim (web line refs below). Strict SI: m, rad.
// ============================================================================================
#include "cryo/app/tubes/routeSync.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

#include "cryo/app/tubes/collision.hpp"
#include "cryo/app/tubes/deckHeights.hpp"
#include "cryo/app/tubes/defaultRoute.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/tubes/tubeParams.hpp"

namespace cryo::app::tubes {

namespace {

// Centerline sample count for detection: ~3 cm spacing, bounded (web :57-60). JS Math.round
// pinned as floor(x + 0.5) — half away from zero is unreachable for len ≥ 0.
int sampleCount(double developedLength) {
  return static_cast<int>(
      std::fmin(120.0, std::fmax(16.0, std::floor(developedLength / 0.03 + 0.5))));
}

}  // namespace

// web :62-132.
void syncRoutesToEngine(const RouteSyncArgs& args) {
  const std::vector<PartEdge>& edges = *args.edges;
  const OrderedRecord<TubeRoute>& routes = *args.routes;
  const std::vector<PartNode>& nodes = *args.nodes;
  const OrderedRecord<PartTransform>& transforms = *args.transforms;

  // Per-edge tube-deck heights, layered by segment role + loop so auto-routes never intersect
  // where they cross in plan view (web :71-73).
  const OrderedRecord<double> decks = assignDeckHeights(nodes, edges);
  // Part obstacle boxes (v2.1): auto-routes detour around them; every built geometry is
  // collision-tested against them afterwards (web :74-76).
  const std::vector<ObstacleBox> obstacles = partObstacles(nodes, transforms);
  std::vector<TubeSample> samples;
  for (const PartEdge& edge : edges) {
    const TubeRoute* route = routes.find(edge.id);
    if (route == nullptr) continue;
    const std::optional<EdgePorts> ports = edgePorts(edge, nodes, transforms);
    if (!ports.has_value()) continue;
    const TubeGauge* gauge = gaugeById(route->gaugeId);
    if (gauge == nullptr) gauge = gaugeById("3/8");

    std::vector<std::array<double, 3>> wps = route->waypoints;
    if (route->autoRouted && args.regenerateAutoRoutes) {  // E17 ruling 35: false keeps wps
      DefaultRouteInput input;
      input.start = ports->start;
      input.end = ports->end;
      input.minBendRadius = gauge->minBendRadius;
      input.leadOut = leadOutFor(gauge->minBendRadius);
      const double* deck = decks.find(edge.id);
      if (deck != nullptr) input.deckHeight = *deck;
      // A tube may legitimately hug its own two parts at the ports (web :93-94).
      for (const ObstacleBox& o : obstacles) {
        if (o.nodeId != edge.source && o.nodeId != edge.target) input.obstacles.push_back(o);
      }
      input.tubeRadius = gauge->od / 2;
      wps = defaultRouteWaypoints(input);
      // Commit iff the count differs or ANY coordinate moved > 1e-6 abs (web :97-107).
      bool changed = wps.size() != route->waypoints.size();
      if (!changed) {
        for (std::size_t i = 0; i < wps.size(); i++) {
          if (std::fabs(wps[i][0] - route->waypoints[i][0]) > 1e-6 ||
              std::fabs(wps[i][1] - route->waypoints[i][1]) > 1e-6 ||
              std::fabs(wps[i][2] - route->waypoints[i][2]) > 1e-6) {
            changed = true;
            break;
          }
        }
      }
      if (changed) {
        TubeRoute next = *route;  // {...route, waypoints: wps}
        next.waypoints = wps;
        args.setRoute(edge.id, next);
      }
    }

    RouteInput ri;
    ri.start = ports->start;
    ri.end = ports->end;
    ri.waypoints.reserve(wps.size());
    for (const std::array<double, 3>& w : wps) ri.waypoints.emplace_back(w[0], w[1], w[2]);
    ri.minBendRadius = gauge->minBendRadius;
    ri.leadOut = leadOutFor(gauge->minBendRadius);
    const RouteGeometry geom = buildRoute(ri);
    // ANTI-LOOP GUARD (web :117-121): converged ⇒ drop any pending stale write (e.g. a part
    // moved away and back within the debounce window).
    if (lineSpecEquals(deriveLineSpec(geom, *gauge), edge.line)) {
      args.writeback->cancel(edge.id);
    } else {
      args.writeback->schedule(edge.id, geom, *gauge, args.nowMs);
    }

    TubeSample sample;
    sample.edgeId = edge.id;
    sample.points = geom.curve.getPointsPath(sampleCount(geom.developedLength));
    sample.radius = gauge->od / 2;
    sample.endpointNodeIds = {edge.source, edge.target};
    samples.push_back(std::move(sample));
  }

  // web :131 `setCollisions?.(…)` — optional chaining short-circuits BEFORE evaluating the
  // argument, so detectCollisions runs only when a callback is present.
  if (args.setCollisions) args.setCollisions(detectCollisions(samples, obstacles));
}

}  // namespace cryo::app::tubes
