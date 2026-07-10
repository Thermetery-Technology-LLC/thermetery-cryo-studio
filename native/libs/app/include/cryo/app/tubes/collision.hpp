// ============================================================================================
// cryo/app/tubes/collision.hpp — 1:1 mirror of src/ui/workshop/tubes/collision.ts (325
// lines). N8.0 [F] contract; lane R3 implements src/tubes/collision.cpp statement-for-
// statement (slab tests, recursive plan-view detour, Ericson §5.1.9 seg-seg distance).
//
// Pinned constants (web :30-37): AVOID_CLEARANCE = 0.02; DETECT_CLEARANCE = 0.005;
// CORNER_EPS = 1e-3 (corners pushed outside the inflated box); T_EPS = 1e-9;
// MAX_DETOUR_DEPTH = 6; slab parallel-axis epsilon 1e-12 (segmentHitsBox); degenerate-
// segment epsilon 1e-18 (segSegDistance).
//
// Pinned semantics:
//   - partObstacles: conservative world AABBs for every placed part — rotation-hulled
//     extents ex = (|cos ry|·fp.width + |sin ry|·fp.depth)/2 (ez mirrored), bench-seated Y
//     span (footprints from workshop/parts.hpp PART_VISUALS data); parts without a transform
//     or footprint are skipped;
//   - segmentHitsBox(p, q, box, inflate): 3D slab clip of the OPEN segment; parallel-axis
//     outside ⇒ miss; boundary grazes are not hits;
//   - traverseDetourXZ(a, b, deck, obstacles, tubeRadius): boxes not reaching the deck
//     (deck > max.y + inflate || deck < min.y − inflate) are ignored; recursive detour with
//     corner waypoints on the cheaper side, depth-bounded by MAX_DETOUR_DEPTH;
//   - detectCollisions(tubes, obstacles): per tube, part hits against boxes excluding the
//     tube's OWN endpoint parts (inflate = radius + DETECT_CLEARANCE), one entry per hit box;
//     tube-tube via pairwise sampled seg-seg min distance < r1 + r2 + DETECT_CLEARANCE, one
//     entry PER PARTICIPANT, shared-endpoint tube pairs exempt. Output order = web iteration
//     order (tubes outer, obstacles/partners inner) — golden-relevant through --dump-workshop.
// ============================================================================================
#pragma once

#include <array>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::tubes {

inline constexpr double kAvoidClearance = 0.02;
inline constexpr double kDetectClearance = 0.005;

struct ObstacleBox {
  std::string nodeId;
  std::array<double, 3> min{0, 0, 0};
  std::array<double, 3> max{0, 0, 0};
};

struct PtXZ {
  double x{0};
  double z{0};
};

struct TubeSample {
  std::string edgeId;
  /// Sampled centerline (buildRoute curve.getPointsPath output).
  std::vector<Vec3> points;
  /// Tube outer radius, m.
  double radius{0};
  /// The tube's own endpoint parts — excluded from part-collision tests.
  std::array<std::string, 2> endpointNodeIds;
};

std::vector<ObstacleBox> partObstacles(const std::vector<PartNode>& nodes,
                                       const OrderedRecord<PartTransform>& transforms);

bool segmentHitsBox(const Vec3& p, const Vec3& q, const ObstacleBox& box, double inflate);

std::vector<PtXZ> traverseDetourXZ(const PtXZ& a, const PtXZ& b, double deck,
                                   const std::vector<ObstacleBox>& obstacles, double tubeRadius);

double segSegDistance(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2);

std::vector<TubeCollision> detectCollisions(const std::vector<TubeSample>& tubes,
                                            const std::vector<ObstacleBox>& obstacles);

}  // namespace cryo::app::tubes
