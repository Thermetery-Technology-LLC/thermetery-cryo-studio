// ============================================================================================
// defaultRoute_test.cpp (labels cpu;app) — transliteration of the `defaultRouteWaypoints`
// describe block in src/ui/workshop/tubes/defaultRoute.test.ts (114 lines). Same expected
// values/tolerances as the web suite, EXCEPT:
//   - "the default route builds without min-bend violations" was omitted by lane R3 (it calls
//     buildRoute, which hadn't landed in that worktree) and RESTORED at the Wave-1 merge by
//     [F] once R1's tubes/routeMath.cpp existed — it is the cross-module case below.
//   - the sibling `resolveRoute` describe block exercises src/ui/workshop/tubes/resolveRoute.ts
//     (cryo/app/tubes/resolveRoute.hpp) — lane R2's Wave-2 deliverable, a different module
//     entirely. Intentionally NOT transliterated by this lane; R2 owns resolveRoute_test.cpp.
// ============================================================================================
#include <array>
#include <cmath>

#include "cryo/app/tubes/defaultRoute.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/tubes/tubeParams.hpp"
#include "cryo/app/vec_math.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

const TubeGauge* const kGauge = gaugeById("3/8");
const double kR = kGauge->minBendRadius;
const double kLead = leadOutFor(kR);

PortPose pose(const std::array<double, 3>& p, const std::array<double, 3>& d) {
  PortPose pp;
  pp.position = Vec3(p[0], p[1], p[2]);
  pp.direction = Vec3(d[0], d[1], d[2]);
  return pp;
}

// vitest toBeCloseTo(expected, precision): |received-expected| < 0.5 * 10^-precision.
bool closeTo(double a, double b, int precision) {
  return std::abs(a - b) < 0.5 * std::pow(10.0, -precision);
}

}  // namespace

int main() {
  check(kGauge != nullptr, "gaugeById(\"3/8\") resolves");

  {
    // 'two well-separated ground ports get a two-elbow deck-height dogleg'
    DefaultRouteInput input;
    input.start = pose({0, 0, 0}, {1, 0, 0});
    input.end = pose({1, 0, 0}, {-1, 0, 0});
    input.minBendRadius = kR;
    input.leadOut = kLead;
    const auto wps = defaultRouteWaypoints(input);
    check(wps.size() == 2, "defaultRouteWaypoints: two-elbow dogleg has 2 waypoints");
    for (const auto& w : wps) {
      check(closeTo(w[1], kDeckHeight, 9), "defaultRouteWaypoints: waypoint at deck height");
    }
  }

  {
    // 'very close ports fall back to a direct route (no waypoints)'
    DefaultRouteInput input;
    input.start = pose({0, 0.3, 0}, {1, 0, 0});
    input.end = pose({0.05, 0.3, 0}, {-1, 0, 0});
    input.minBendRadius = kR;
    input.leadOut = kLead;
    const auto wps = defaultRouteWaypoints(input);
    check(wps.empty(), "defaultRouteWaypoints: close ports -> direct route, no waypoints");
  }

  {
    // 'the default route builds without min-bend violations' (defaultRoute.test.ts:35-51 —
    // restored by [F] at the Wave-1 merge; see the header note).
    const PortPose start = pose({0, 0, 0}, {1, 0, 0});
    const PortPose end = pose({0.9, 0, 0.3}, {-1, 0, 0});
    DefaultRouteInput input;
    input.start = start;
    input.end = end;
    input.minBendRadius = kR;
    input.leadOut = kLead;
    const auto wps = defaultRouteWaypoints(input);
    RouteInput ri;
    ri.start = start;
    ri.end = end;
    for (const auto& w : wps) ri.waypoints.push_back(Vec3(w[0], w[1], w[2]));
    ri.minBendRadius = kR;
    ri.leadOut = kLead;
    const RouteGeometry geom = buildRoute(ri);
    check(geom.violations.empty(), "default route: no min-bend violations");
    check(geom.developedLength > 0, "default route: developedLength > 0");
    check(std::isfinite(geom.developedLength), "default route: developedLength finite");
    // curve length agrees with the analytic developed length.
    check(closeTo(geom.curve.getLength(), geom.developedLength, 6),
          "default route: curve.getLength() ~ developedLength");
  }

  {
    // 'ports whose lead-out tips nearly coincide get a single lift waypoint'
    // Both lead-outs point +x, so the tips share x and differ only slightly in z (traverse <
    // minSeg) — a two-elbow dogleg would hairpin, so one lift.
    DefaultRouteInput input;
    input.start = pose({0, 0, 0}, {1, 0, 0});
    input.end = pose({0, 0, 0.02}, {1, 0, 0});
    input.minBendRadius = kR;
    input.leadOut = kLead;
    const auto wps = defaultRouteWaypoints(input);
    check(wps.size() == 1, "defaultRouteWaypoints: near-coincident tips -> single lift waypoint");
    if (wps.size() == 1) {
      check(closeTo(wps[0][1], kDeckHeight, 9), "defaultRouteWaypoints: lift at deck height");
    }
  }

  return exitCode();
}
