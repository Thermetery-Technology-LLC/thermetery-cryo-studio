// ============================================================================================
// defaultRoute_test.cpp (labels cpu;app) — transliteration of the `defaultRouteWaypoints`
// describe block in src/ui/workshop/tubes/defaultRoute.test.ts (114 lines). Same expected
// values/tolerances as the web suite, EXCEPT:
//   - "the default route builds without min-bend violations" calls buildRoute (routeMath.ts) to
//     check geom.violations/developedLength/curve.getLength() agreement — that is lane R1's
//     tubes/routeMath.cpp (buildRoute), not yet landed in this Wave-1 worktree. Omitted here;
//     R1 or the Wave gate should re-add it once routeMath.cpp exists (defaultRouteWaypoints
//     itself has no dependency on buildRoute and is fully covered by the other three cases).
//   - the sibling `resolveRoute` describe block exercises src/ui/workshop/tubes/resolveRoute.ts
//     (cryo/app/tubes/resolveRoute.hpp) — lane R2's Wave-2 deliverable, a different module
//     entirely. Intentionally NOT transliterated by this lane; R2 owns resolveRoute_test.cpp.
// ============================================================================================
#include <array>
#include <cmath>

#include "cryo/app/tubes/defaultRoute.hpp"
#include "cryo/app/tubes/gauges.hpp"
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
