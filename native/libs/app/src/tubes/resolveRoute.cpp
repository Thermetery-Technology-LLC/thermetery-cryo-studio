// ============================================================================================
// tubes/resolveRoute.cpp — 1:1 port of src/ui/workshop/tubes/resolveRoute.ts (50 lines).
// Shipped [F] at the Wave-1→2 seam (see portPose.cpp header — same reasoning: R2's routeSync
// and U1a's scene both consume it). Lane R2 owns the test transliteration (the resolveRoute
// describe block of defaultRoute.test.ts).
//
// Strict SI: meters.
// ============================================================================================
#include "cryo/app/tubes/resolveRoute.hpp"

#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/tubeParams.hpp"

namespace cryo::app::tubes {

std::optional<ResolvedRoute> resolveRoute(const PartEdge& edge, const TubeRoute& route,
                                          const std::vector<PartNode>& nodes,
                                          const OrderedRecord<PartTransform>& transforms) {
  const std::optional<EdgePorts> ports = edgePorts(edge, nodes, transforms);
  if (!ports.has_value()) return std::nullopt;
  // gaugeId falls back to a valid gauge if the stored id is unknown (sanitization should
  // prevent that, but the router must never throw) — web `gaugeById(id) ?? gaugeById('3/8')!`.
  const TubeGauge* gauge = gaugeById(route.gaugeId);
  if (gauge == nullptr) gauge = gaugeById("3/8");
  ResolvedRoute out;
  out.gauge = *gauge;
  out.waypoints.reserve(route.waypoints.size());
  for (const auto& w : route.waypoints) out.waypoints.emplace_back(w[0], w[1], w[2]);
  RouteInput input;
  input.start = ports->start;
  input.end = ports->end;
  input.waypoints = out.waypoints;
  input.minBendRadius = gauge->minBendRadius;
  input.leadOut = leadOutFor(gauge->minBendRadius);
  out.geometry = buildRoute(input);
  return out;
}

}  // namespace cryo::app::tubes
