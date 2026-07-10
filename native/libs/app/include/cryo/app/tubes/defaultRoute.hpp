// ============================================================================================
// cryo/app/tubes/defaultRoute.hpp — 1:1 mirror of src/ui/workshop/tubes/defaultRoute.ts (123
// lines). N8.0 [F] contract; lane R3 implements src/tubes/defaultRoute.cpp statement-for-
// statement.
//
// Auto-router: interior waypoints of a tidy axis-aligned dogleg. Pinned (web :76-123):
//   - minSeg = 2·minBendRadius; lead-out tips a/b = pose.position + normalize(dir)·leadOut;
//   - needsLift = a.y < deck − minSeg || b.y < deck − minSeg; if !needsLift and obstacles
//     exist, escalate iff the direct a→b run pierces any box inflated by
//     tubeRadius + AVOID_CLEARANCE;
//   - !needsLift ⇒ [] (direct lead-out-to-lead-out);
//   - deck = max(deckHeight, a.y + minSeg, b.y + minSeg);
//   - traverse = hypot(b.x − a.x, b.z − a.z); traverse < minSeg ⇒ single mid-lift waypoint
//     [(a.x+b.x)/2, deck, (a.z+b.z)/2];
//   - else [up, ...traverseDetourXZ corners at deck, down] with up = [a.x, deck, a.z],
//     down = [b.x, deck, b.z].
// DECK_HEIGHT = 0.35 m (the legacy shared default; per-route decks come from deckHeights).
// ============================================================================================
#pragma once

#include <array>
#include <optional>
#include <vector>

#include "cryo/app/tubes/collision.hpp"
#include "cryo/app/tubes/routeMath.hpp"

namespace cryo::app::tubes {

/// Standard tube-deck height above the bench plane, m.
inline constexpr double kDeckHeight = 0.35;

struct DefaultRouteInput {
  PortPose start;
  PortPose end;
  double minBendRadius{0};
  double leadOut{0};
  /// Tube-deck height for THIS route; absent = kDeckHeight.
  std::optional<double> deckHeight;
  /// Part obstacle boxes (caller excludes this tube's own two endpoint parts).
  std::vector<ObstacleBox> obstacles;
  /// Tube outer radius, m — avoidance inflation with kAvoidClearance.
  double tubeRadius{0};
};

/// Interior waypoints for the default dogleg (endpoints NOT included; may be empty).
std::vector<std::array<double, 3>> defaultRouteWaypoints(const DefaultRouteInput& input);

}  // namespace cryo::app::tubes
