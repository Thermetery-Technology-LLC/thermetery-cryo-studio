// ============================================================================================
// cryo/app/tubes/resolveRoute.hpp — 1:1 mirror of src/ui/workshop/tubes/resolveRoute.ts (50
// lines). N8.0 [F] contract; lane R2 implements src/tubes/resolveRoute.cpp.
//
// Resolve a stored TubeRoute into a routed RouteGeometry — shared by the tube layer
// (rendering + writeback) and the inspector so both compute the exact same geometry from the
// same inputs. gaugeId falls back to gaugeById("3/8") when unknown (sanitization should
// prevent that, but the router must never throw). nullopt when endpoints are unresolvable.
// leadOut = leadOutFor(gauge.minBendRadius).
// ============================================================================================
#pragma once

#include <optional>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::tubes {

struct ResolvedRoute {
  RouteGeometry geometry;
  TubeGauge gauge;
  /// Interior waypoints as Vec3 (endpoints excluded).
  std::vector<Vec3> waypoints;
};

std::optional<ResolvedRoute> resolveRoute(const PartEdge& edge, const TubeRoute& route,
                                          const std::vector<PartNode>& nodes,
                                          const OrderedRecord<PartTransform>& transforms);

}  // namespace cryo::app::tubes
