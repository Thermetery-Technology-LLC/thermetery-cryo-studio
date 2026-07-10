// ============================================================================================
// collision_test.cpp (labels cpu;app) — transliteration of
// src/ui/workshop/tubes/collision.test.ts (231 lines) + the defaultRoute escalation describe
// block that exercises collision.ts (segmentHitsBox/traverseDetourXZ) through
// defaultRouteWaypoints. Same expected values/tolerances as the web suite. Plain int main()
// (0 = pass), cryo_test_support helpers, no framework.
// ============================================================================================
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/collision.hpp"
#include "cryo/app/tubes/defaultRoute.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

ObstacleBox box(const std::string& nodeId, const std::array<double, 3>& min,
                const std::array<double, 3>& max) {
  ObstacleBox b;
  b.nodeId = nodeId;
  b.min = min;
  b.max = max;
  return b;
}

PortPose pose(double x, double y, double z, const std::array<double, 3>& dir) {
  PortPose p;
  p.position = Vec3(x, y, z);
  p.direction = Vec3(dir[0], dir[1], dir[2]);
  return p;
}

std::vector<Vec3> polyline(const std::vector<std::array<double, 3>>& pts) {
  std::vector<Vec3> out;
  for (const auto& p : pts) out.push_back(Vec3(p[0], p[1], p[2]));
  return out;
}

// node(id, kind) with default data (collision.test.ts node() fixture — compressor needs a
// refrigerant, everything else uses defaultPartData verbatim).
PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  if (kind == PartKind::Compressor) {
    std::get<CompressorData>(n.data).refrigerant = "R290";
  }
  return n;
}

// vitest toBeCloseTo(expected, precision): |received-expected| < 0.5 * 10^-precision.
bool closeTo(double a, double b, int precision) {
  return std::abs(a - b) < 0.5 * std::pow(10.0, -precision);
}

}  // namespace

int main() {
  // ---- partObstacles -------------------------------------------------------------------------
  {
    // 'sits the box on the bench and hulls a rotated footprint conservatively'
    PartTransform t;
    t.position = {1, 0, 2};
    t.rotationY = 3.141592653589793 / 2;
    OrderedRecord<PartTransform> transforms;
    transforms.upsert("cond", t);
    std::vector<PartNode> nodes = {node("cond", PartKind::Condenser)};
    const std::vector<ObstacleBox> obs = partObstacles(nodes, transforms);
    check(obs.size() == 1, "partObstacles: one box");
    const ObstacleBox& o = obs[0];
    check(o.min[1] == 0.0, "partObstacles: min.y == 0");
    check(o.max[1] > 0.05, "partObstacles: max.y > footprint height 0.05");
    // 90-degree rotation swaps width/depth exactly (|cos|=0, |sin|=1).
    const double halfX = (o.max[0] - o.min[0]) / 2;
    const double halfZ = (o.max[2] - o.min[2]) / 2;
    check(closeTo(halfX, 0.09 / 2, 3), "partObstacles: halfX == condenser depth/2");
    check(closeTo(halfZ, 0.28 / 2, 3), "partObstacles: halfZ == condenser width/2");
  }
  {
    // 'skips nodes without a transform'
    std::vector<PartNode> nodes = {node("cond", PartKind::Condenser)};
    OrderedRecord<PartTransform> empty;
    check(partObstacles(nodes, empty).empty(), "partObstacles: skips untransformed nodes");
  }

  // ---- traverseDetourXZ -----------------------------------------------------------------------
  const ObstacleBox tall = box("p", {-0.1, 0, -0.1}, {0.1, 0.5, 0.1});  // reaches any deck <= 0.5+
  const double deck = 0.35;
  const double r = 0.005;

  {
    // 'returns [] when the straight traverse is clean'
    const ObstacleBox side = box("p", {-0.1, 0, 0.3}, {0.1, 0.5, 0.5});  // off to +z
    const auto corners = traverseDetourXZ(PtXZ{-1, 0}, PtXZ{1, 0}, deck, {side}, r);
    check(corners.empty(), "traverseDetourXZ: clean traverse -> []");
  }
  {
    // 'ignores boxes that never reach the deck'
    const ObstacleBox shortBox = box("p", {-0.1, 0, -0.1}, {0.1, 0.2, 0.1});  // top 0.2 << deck 0.35
    const auto corners = traverseDetourXZ(PtXZ{-1, 0}, PtXZ{1, 0}, deck, {shortBox}, r);
    check(corners.empty(), "traverseDetourXZ: short box ignored -> []");
  }
  {
    // 'detours around a blocking box and the result is collision-free'
    const auto corners = traverseDetourXZ(PtXZ{-1, 0}, PtXZ{1, 0}, deck, {tall}, r);
    check(corners.size() >= 2, "traverseDetourXZ: detour has >=2 corners");
    std::vector<std::array<double, 3>> pts = {{-1, deck, 0}};
    for (const auto& c : corners) pts.push_back({c.x, deck, c.z});
    pts.push_back({1, deck, 0});
    const std::vector<Vec3> path = polyline(pts);
    for (std::size_t i = 0; i + 1 < path.size(); ++i) {
      check(!segmentHitsBox(path[i], path[i + 1], tall, r + kAvoidClearance - 1e-4),
            "traverseDetourXZ: detour path clears the tall box");
    }
  }
  {
    // 'picks the shorter side'
    const ObstacleBox offset = box("p", {-0.1, 0, -0.3}, {0.1, 0.5, 0.05});  // bulk on -z side
    const auto corners = traverseDetourXZ(PtXZ{-1, 0}, PtXZ{1, 0}, deck, {offset}, r);
    for (const auto& c : corners) {
      check(c.z > 0, "traverseDetourXZ: picks the cheaper (+z) side");
    }
  }
  {
    // 'chains detours around two staggered boxes'
    const ObstacleBox b1 = box("a", {-0.5, 0, -0.1}, {-0.3, 0.5, 0.1});
    const ObstacleBox b2 = box("b", {0.3, 0, -0.1}, {0.5, 0.5, 0.1});
    const auto corners = traverseDetourXZ(PtXZ{-1, 0}, PtXZ{1, 0}, deck, {b1, b2}, r);
    check(corners.size() >= 4, "traverseDetourXZ: chained detour has >=4 corners");
    std::vector<std::array<double, 3>> pts = {{-1, deck, 0}};
    for (const auto& c : corners) pts.push_back({c.x, deck, c.z});
    pts.push_back({1, deck, 0});
    const std::vector<Vec3> path = polyline(pts);
    for (const auto& b : {b1, b2}) {
      for (std::size_t i = 0; i + 1 < path.size(); ++i) {
        check(!segmentHitsBox(path[i], path[i + 1], b, r + kAvoidClearance - 1e-4),
              "traverseDetourXZ: chained detour clears both boxes");
      }
    }
  }

  // ---- defaultRouteWaypoints escalation (direct route through a part) -------------------------
  {
    // Two ports at deck-ish height facing each other -> normally a direct route.
    const PortPose start = pose(-1, 0.4, 0, {1, 0, 0});
    const PortPose end = pose(1, 0.4, 0, {-1, 0, 0});
    const ObstacleBox blocker = box("mid", {-0.1, 0, -0.1}, {0.1, 0.6, 0.1});  // tall part in the way
    DefaultRouteInput noObstacleInput;
    noObstacleInput.start = start;
    noObstacleInput.end = end;
    noObstacleInput.minBendRadius = 0.03;
    noObstacleInput.leadOut = 0.06;
    noObstacleInput.deckHeight = 0.35;
    const auto noObstacle = defaultRouteWaypoints(noObstacleInput);
    check(noObstacle.empty(), "defaultRouteWaypoints: sanity, direct without the blocker");

    DefaultRouteInput input;
    input.start = start;
    input.end = end;
    input.minBendRadius = 0.03;
    input.leadOut = 0.06;
    input.deckHeight = 0.35;
    input.obstacles = {blocker};
    input.tubeRadius = 0.005;
    const auto wps = defaultRouteWaypoints(input);
    // Escalated to a dogleg (up + >=2 detour corners + down): the deck itself
    // (max(0.35, tip 0.4 + minSeg 0.06) = 0.46) is still inside the 0.6 m blocker's span, so the
    // clearance comes from the XZ detour.
    check(wps.size() >= 4, "defaultRouteWaypoints: escalated dogleg has >=4 waypoints");
    const double deckY = wps[0][1];
    check(closeTo(deckY, 0.46, 6), "defaultRouteWaypoints: deck == 0.46");
    std::vector<std::array<double, 3>> pts = {{-0.94, 0.4, 0}};
    for (const auto& w : wps) pts.push_back(w);
    pts.push_back({0.94, 0.4, 0});
    const std::vector<Vec3> path = polyline(pts);
    bool clean = true;
    for (std::size_t i = 0; i + 1 < path.size() && clean; ++i) {
      clean = !segmentHitsBox(path[i], path[i + 1], blocker, 0.005);
    }
    check(clean, "defaultRouteWaypoints: escalated path clears the blocker");
  }

  // ---- detectCollisions ------------------------------------------------------------------------
  const std::vector<ObstacleBox> boxes = {box("part1", {-0.1, 0, -0.1}, {0.1, 0.3, 0.1})};

  {
    // 'flags a tube passing through a part and names it'
    TubeSample tube;
    tube.edgeId = "e1";
    tube.radius = 0.005;
    tube.points = polyline({{-1, 0.15, 0}, {1, 0.15, 0}});
    tube.endpointNodeIds = {"a", "b"};
    const auto hits = detectCollisions({tube}, boxes);
    check(hits.size() == 1, "detectCollisions: one hit");
    check(hits.size() == 1 && hits[0].edgeId == "e1" &&
              hits[0].kind == TubeCollision::Kind::Part && hits[0].otherId == "part1",
          "detectCollisions: flags the passing tube by name");
  }
  {
    // "excludes the tube's own endpoint parts"
    TubeSample tube;
    tube.edgeId = "e1";
    tube.radius = 0.005;
    tube.points = polyline({{-1, 0.15, 0}, {1, 0.15, 0}});
    tube.endpointNodeIds = {"part1", "b"};
    const auto hits = detectCollisions({tube}, boxes);
    check(hits.empty(), "detectCollisions: excludes own endpoint parts");
  }
  {
    // 'exempts tube pairs that share an endpoint part (manifold convergence)'
    auto mk = [](const std::string& edgeId, double y, const std::array<std::string, 2>& ends) {
      TubeSample t;
      t.edgeId = edgeId;
      t.radius = 0.011;
      t.points = polyline({{-1, y, 0}, {1, y, 0}});
      t.endpointNodeIds = ends;
      return t;
    };
    // 5 mm apart — would collide, but both terminate on the cascade HX.
    const auto hits = detectCollisions(
        {mk("a", 0.35, {"hx", "comp"}), mk("b", 0.355, {"txv", "hx"})}, {});
    check(hits.empty(), "detectCollisions: shared-endpoint tube pair exempt");
  }
  {
    // 'flags tube-tube contact symmetrically and respects the threshold'. The web test uses
    // `endpointNodeIds: []` (no endpoints at all, readonly string[]); the native TubeSample
    // pins endpointNodeIds to a fixed array<string,2> (every real route has exactly two
    // endpoint parts), so "no endpoints in common with any other tube" is transliterated as
    // per-tube-unique placeholder ids rather than a shared "" sentinel (which would make two
    // different empty tubes spuriously collide on the shared-endpoint exemption).
    auto mk = [](const std::string& edgeId, double y) {
      TubeSample t;
      t.edgeId = edgeId;
      t.radius = 0.011;  // 7/8" OD
      t.points = polyline({{-1, y, 0}, {1, y, 0}});
      t.endpointNodeIds = {"__none:" + edgeId + ":0", "__none:" + edgeId + ":1"};
      return t;
    };
    // 30 mm apart (adjacent decks): clear — 22 mm radii sum + 5 mm slack = 27 mm.
    check(detectCollisions({mk("a", 0.35), mk("b", 0.38)}, {}).empty(),
          "detectCollisions: 30mm apart clear");
    // 20 mm apart: collision, one entry per tube.
    const auto hits = detectCollisions({mk("a", 0.35), mk("b", 0.37)}, {});
    check(hits.size() == 2, "detectCollisions: 20mm apart -> 2 entries");
    std::vector<std::string> pairs;
    for (const auto& h : hits) pairs.push_back(h.edgeId + "->" + h.otherId);
    std::sort(pairs.begin(), pairs.end());
    const std::vector<std::string> want = {"a->b", "b->a"};
    check(pairs == want, "detectCollisions: symmetric entries a->b/b->a");
    for (const auto& h : hits) {
      check(h.kind == TubeCollision::Kind::Tube, "detectCollisions: kind == tube");
    }
  }

  // ---- segSegDistance ---------------------------------------------------------------------------
  {
    // 'crossing segments -> 0-ish at the crossing gap'
    const double d = segSegDistance(Vec3(-1, 0, 0), Vec3(1, 0, 0), Vec3(0, 0.05, -1),
                                    Vec3(0, 0.05, 1));
    check(closeTo(d, 0.05, 6), "segSegDistance: crossing segments gap");
  }
  {
    // 'parallel segments -> lateral gap; degenerate points handled'
    check(closeTo(segSegDistance(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 0.2, 0), Vec3(1, 0.2, 0)),
                  0.2, 9),
          "segSegDistance: parallel lateral gap");
    check(closeTo(segSegDistance(Vec3(0, 0, 0), Vec3(0, 0, 0), Vec3(3, 4, 0), Vec3(3, 4, 0)), 5,
                  9),
          "segSegDistance: degenerate point-point distance");
  }

  return exitCode();
}
