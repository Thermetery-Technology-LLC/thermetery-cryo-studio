// ============================================================================================
// tubes/defaultRoute.cpp — 1:1 transliteration of src/ui/workshop/tubes/defaultRoute.ts (123
// lines). See cryo/app/tubes/defaultRoute.hpp for the pinned sequence this mirrors.
// ============================================================================================
#include "cryo/app/tubes/defaultRoute.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::app::tubes {

namespace {

/// Lead-out tip: the point the mandatory straight lead-out reaches from a port.
Vec3 leadOutTip(const PortPose& pose, double leadOut) {
  Vec3 dir = pose.direction.clone();
  dir.normalize();
  Vec3 tip = pose.position.clone();
  tip.addScaledVector(dir, leadOut);
  return tip;
}

}  // namespace

std::vector<std::array<double, 3>> defaultRouteWaypoints(const DefaultRouteInput& input) {
  const PortPose& start = input.start;
  const PortPose& end = input.end;
  const double minBendRadius = input.minBendRadius;
  const double leadOut = input.leadOut;
  const double deckHeight = input.deckHeight.value_or(kDeckHeight);
  const std::vector<ObstacleBox>& obstacles = input.obstacles;
  const double tubeRadius = input.tubeRadius;
  // Minimum straight-segment length so a 90-degree fillet (setback = r) fits twice over.
  const double minSeg = 2 * minBendRadius;

  const Vec3 a = leadOutTip(start, leadOut);  // start lead-out tip
  const Vec3 b = leadOutTip(end, leadOut);    // end lead-out tip

  // Route over the deck only when it buys clearance: at least one lead-out tip must sit a full
  // riser below the deck (otherwise a straight tube between two already-elevated ports is fine
  // and a forced dogleg is just clutter)...
  bool needsLift = a.y < deckHeight - minSeg || b.y < deckHeight - minSeg;
  // ...UNLESS the direct low run would pierce a part box — then escalate to the deck dogleg,
  // whose traverse can detour (v2.1 avoidance).
  if (!needsLift && !obstacles.empty()) {
    const double inflate = tubeRadius + kAvoidClearance;
    for (const auto& o : obstacles) {
      if (segmentHitsBox(a, b, o, inflate)) {
        needsLift = true;
        break;
      }
    }
  }
  if (!needsLift) return {};

  // Deck sits at the assigned height, but never less than a full riser above the higher tip so
  // both vertical segments can carry their fillets.
  const double deck = std::max({deckHeight, a.y + minSeg, b.y + minSeg});

  // Horizontal separation of the two risers (the traverse length at deck level).
  const double traverse = std::hypot(b.x - a.x, b.z - a.z);
  if (traverse < minSeg) {
    // Tips nearly vertically aligned — a single lift avoids a hairpin traverse.
    return {{(a.x + b.x) / 2, deck, (a.z + b.z) / 2}};
  }

  // Full two-elbow dogleg: up to deck, traverse, down to the far lead-out tip — with the
  // traverse steered around any part box tall enough to reach this deck (corner waypoints on
  // the cheaper side; see collision.cpp).
  const std::vector<PtXZ> corners =
      traverseDetourXZ(PtXZ{a.x, a.z}, PtXZ{b.x, b.z}, deck, obstacles, tubeRadius);
  const std::array<double, 3> up = {a.x, deck, a.z};
  const std::array<double, 3> down = {b.x, deck, b.z};
  std::vector<std::array<double, 3>> result;
  result.push_back(up);
  for (const auto& c : corners) result.push_back({c.x, deck, c.z});
  result.push_back(down);
  return result;
}

}  // namespace cryo::app::tubes
