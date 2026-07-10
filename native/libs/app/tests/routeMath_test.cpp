// ============================================================================================
// routeMath_test.cpp — case-by-case transliteration of src/ui/workshop/tubes/
// routeMath.test.ts (the R1 test contract), same expected values and tolerances:
//  - straight route: developedLength = |AB| + 2·leadOut = port-to-port distance; 0 bends
//  - L-shape 1 m + 1 m, r = 50 mm → developedLength = 2 − 2·0.05 + (π/2)·0.05 hand-exact
//  - collinear waypoint adds no bend and no length
//  - hairpin clamps the radius and reports a violation (geometry stays valid)
//  - curve.getLength() vs analytic developedLength within 0.5%
//  - turns below 2° are excluded (collinear pass-through)
// Plus direct ArcCurve3 checks (endpoints, analytic length, tangents).
//
// Web Vector3 → cryo::app::Vec3; vitest expect(a).toBeCloseTo(x, d) → |x − a| < 0.5·10⁻ᵈ
// (replicated verbatim in closeTo below); toBe on numbers → exact ==. The web's
// arc.getTangentAt(1) call maps to getTangent(1): ArcCurve3.ts getTangentAt delegates to
// getTangent verbatim and the contract exposes only getTangent. A short supplementary block
// (clearly marked, not from the web file) covers the RouteLeg decomposition the contract
// header pins, with hand-derived values.
// ============================================================================================
#include <cmath>
#include <cstdint>  // must precede curves.hpp: the [F] header names uint8_t without it
#include <string>
#include <vector>

#include "cryo/app/tubes/ArcCurve3.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "golden.hpp"

using namespace cryo::app::tubes;
using cryo::app::Vec3;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// JS Math.PI bit pattern (repo convention).
constexpr double kPi = 3.141592653589793;

constexpr double kR = 0.05;    // minBendRadius, m (50 mm)
constexpr double kLead = 0.1;  // leadOut, m = max(2·minBendRadius, 30 mm) per §2.4

PortPose pose(double px, double py, double pz, double dx, double dy, double dz) {
  return {Vec3(px, py, pz), Vec3(dx, dy, dz)};
}

RouteInput route(const PortPose& start, const PortPose& end, std::vector<Vec3> waypoints = {}) {
  RouteInput in;
  in.start = start;
  in.end = end;
  in.waypoints = std::move(waypoints);
  in.minBendRadius = kR;
  in.leadOut = kLead;
  return in;
}

/// vitest expect(actual).toBeCloseTo(expected, digits): |expected − actual| < 0.5·10⁻ᵈⁱᵍⁱᵗˢ.
void closeTo(double actual, double expected, int digits, const std::string& what) {
  check(std::fabs(expected - actual) < std::pow(10.0, -digits) / 2.0, what,
        "expected " + std::to_string(expected) + " got " + std::to_string(actual));
}

}  // namespace

int main() {
  // ---- ArcCurve3: quarter circle, center origin, start (r,0,0), sweeping toward +y ----
  {
    const double r = 0.05;
    const ArcCurve3 arc(Vec3(0, 0, 0), Vec3(1, 0, 0), Vec3(0, 1, 0), r, kPi / 2);

    // hits the exact endpoints
    check(arc.getPoint(0).distanceTo(Vec3(r, 0, 0)) < 1e-15, "arc endpoint t=0");
    check(arc.getPoint(1).distanceTo(Vec3(0, r, 0)) < 1e-15, "arc endpoint t=1");

    // getLength is analytic r·θ
    check(arc.getLength() == r * (kPi / 2), "arc.getLength analytic");

    // is constant-speed: getPointAt equals getPoint
    for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
      check(arc.getPointAt(t).distanceTo(arc.getPoint(t)) == 0.0,
            "arc constant-speed t=" + std::to_string(t));
    }

    // tangents are unit and match the sweep direction
    check(arc.getTangent(0).distanceTo(Vec3(0, 1, 0)) < 1e-15, "arc tangent t=0");
    check(arc.getTangent(1).distanceTo(Vec3(-1, 0, 0)) < 1e-15, "arc tangent t=1");
    check(std::fabs(arc.getTangent(0.37).length() - 1) < 1e-12, "arc tangent unit t=0.37");
  }

  // ---- buildRoute — straight route ----
  // Face-to-face ports 1 m apart on the x-axis. The route is lead-out A (LEAD) + straight
  // span between the lead-out tips A' = (LEAD,0,0) and B' = (1−LEAD,0,0) + lead-out B (LEAD):
  // developedLength = |A'B'| + 2·leadOut, which equals the port-to-port distance.
  {
    const RouteGeometry g =
        buildRoute(route(pose(0, 0, 0, 1, 0, 0), pose(1, 0, 0, -1, 0, 0)));

    const Vec3 tipA(kLead, 0, 0);
    const Vec3 tipB(1 - kLead, 0, 0);
    closeTo(g.developedLength, tipA.distanceTo(tipB) + 2 * kLead, 12, "straight dev length");
    closeTo(g.developedLength, 1, 12, "straight dev == port distance");
    check(g.bendCount == 0, "straight bendCount", std::to_string(g.bendCount));
    check(g.bends.empty(), "straight bends empty");
    check(g.totalBendAngle == 0.0, "straight totalBendAngle");
    check(g.violations.empty(), "straight violations empty");

    closeTo(g.curve.getLength(), g.developedLength, 9, "straight curve length");

    check(g.curve.getPoint(0).distanceTo(Vec3(0, 0, 0)) < 1e-9, "straight starts at portA");
    check(g.curve.getPoint(1).distanceTo(Vec3(1, 0, 0)) < 1e-9, "straight ends at portB");
  }

  // ---- buildRoute — L-shape 1 m + 1 m, r = 50 mm ----
  // portA (0,0,0)→+x, corner waypoint (1,0,0), portB (1,1,0) with outward −y: both legs
  // exactly 1 m, one 90° fillet.
  {
    const RouteGeometry g = buildRoute(
        route(pose(0, 0, 0, 1, 0, 0), pose(1, 1, 0, 0, -1, 0), {Vec3(1, 0, 0)}));

    closeTo(g.developedLength, 2 - 2 * 0.05 + (kPi / 2) * 0.05, 12, "L dev hand-exact");

    check(g.bendCount == 1, "L bendCount", std::to_string(g.bendCount));
    closeTo(g.bends[0].angle, kPi / 2, 12, "L bend angle");
    check(g.bends[0].radius == kR, "L bend radius == R");
    check(g.bends[0].ok, "L bend ok");
    check(g.bends[0].vertex.distanceTo(Vec3(1, 0, 0)) < 1e-12, "L bend vertex");
    closeTo(g.totalBendAngle, kPi / 2, 12, "L totalBendAngle");
    check(g.violations.empty(), "L violations empty");

    // The fillet is tangent: t = r·tan(45°) = r ⇒ arc spans (1−0.05, 0, 0) → (1, 0.05, 0).
    closeTo(g.curve.getLength(), g.developedLength, 9, "L curve length");
    check(g.curve.getPoint(0).distanceTo(Vec3(0, 0, 0)) < 1e-9, "L starts at portA");
    check(g.curve.getPoint(1).distanceTo(Vec3(1, 1, 0)) < 1e-9, "L ends at portB");

    // SUPPLEMENTARY (not in the web file): RouteLeg decomposition per the contract header —
    // one leg per counted bend {straight run since previous leg, θ, r}, final leg only for a
    // trailing straight run. Hand values: 0.1 + 0.85 before the arc, 0.85 + 0.1 after.
    check(g.legs.size() == 2, "L legs count", std::to_string(g.legs.size()));
    if (g.legs.size() == 2) {
      closeTo(g.legs[0].straightLength, 0.95, 12, "L leg0 straight");
      closeTo(g.legs[0].bendAngle, kPi / 2, 12, "L leg0 angle");
      check(g.legs[0].bendRadius == kR, "L leg0 radius");
      closeTo(g.legs[1].straightLength, 0.95, 12, "L leg1 straight");
      check(g.legs[1].bendAngle == 0.0 && g.legs[1].bendRadius == 0.0, "L leg1 final");
    }
  }

  // ---- buildRoute — collinear waypoint ----
  {
    const RouteGeometry straight =
        buildRoute(route(pose(0, 0, 0, 1, 0, 0), pose(2, 0, 0, -1, 0, 0)));
    const RouteGeometry withWaypoint = buildRoute(
        route(pose(0, 0, 0, 1, 0, 0), pose(2, 0, 0, -1, 0, 0), {Vec3(1, 0, 0)}));

    // adds no bend and no length
    check(withWaypoint.bendCount == 0, "collinear bendCount");
    check(withWaypoint.totalBendAngle == 0.0, "collinear totalBendAngle");
    check(withWaypoint.violations.empty(), "collinear violations empty");
    closeTo(withWaypoint.developedLength, straight.developedLength, 12, "collinear dev match");
    closeTo(withWaypoint.developedLength, 2, 12, "collinear dev == 2");
  }

  // ---- buildRoute — sub-2° turns are excluded ----
  // Waypoint offset h = 8 mm over ~0.97 m legs ⇒ turn ≈ 0.94° at the waypoint and ≈ 0.47°
  // at each lead-out tip — all below the 2° threshold.
  {
    const double h = 0.008;
    const RouteGeometry g = buildRoute(
        route(pose(0, 0, 0, 1, 0, 0), pose(2, 0, 0, -1, 0, 0), {Vec3(1, h, 0)}));

    // counts no bends and keeps the exact polyline length
    check(g.bendCount == 0, "sub2deg bendCount", std::to_string(g.bendCount));
    check(g.totalBendAngle == 0.0, "sub2deg totalBendAngle");
    check(g.violations.empty(), "sub2deg violations empty");
    const double leg = std::hypot(1 - kLead, h);  // lead-out tip → waypoint
    closeTo(g.developedLength, 2 * kLead + 2 * leg, 12, "sub2deg dev length");
    closeTo(g.curve.getLength(), g.developedLength, 9, "sub2deg curve length");

    // a turn just above 2° is counted
    // h = 25.4 mm ⇒ ≈ 3° at the waypoint, still < 2° at the lead-out tips.
    const RouteGeometry g2 = buildRoute(
        route(pose(0, 0, 0, 1, 0, 0), pose(2, 0, 0, -1, 0, 0), {Vec3(1, 0.0254, 0)}));
    check(g2.bendCount == 1, "3deg bendCount", std::to_string(g2.bendCount));
    check(g2.bends[0].ok, "3deg bend ok");
    check(g2.bends[0].angle > (2 * kPi) / 180, "3deg angle above threshold");
  }

  // ---- buildRoute — hairpin clamps the radius and reports a violation ----
  // Out 1 m along +x, back to a port only 100 mm above the start: the turn at the waypoint
  // is ≈ 173.7°, so the required setback r·tan(θ/2) ≈ 0.9 m vastly exceeds half of either
  // ~0.9 m adjacent segment.
  {
    const RouteGeometry g = buildRoute(
        route(pose(0, 0, 0, 1, 0, 0), pose(0, 0.1, 0, 1, 0, 0), {Vec3(1, 0, 0)}));

    // records exactly one violation at the waypoint
    check(g.violations.size() == 1, "hairpin violations count",
          std::to_string(g.violations.size()));
    const RouteViolation& v = g.violations[0];
    check(v.waypointIndex == 0, "hairpin violation index", std::to_string(v.waypointIndex));
    check(v.requiredRadius == kR, "hairpin required radius");
    check(v.achievedRadius > 0, "hairpin achieved > 0");
    check(v.achievedRadius < kR, "hairpin achieved < R");

    // clamps the bend to the feasible maximum and marks it not-ok
    std::vector<BendInfo> bad;
    for (const BendInfo& b : g.bends) {
      if (!b.ok) bad.push_back(b);
    }
    check(bad.size() == 1, "hairpin bad-bend count", std::to_string(bad.size()));
    if (bad.size() == 1) {
      check(bad[0].radius == g.violations[0].achievedRadius, "hairpin clamped radius");
      // Clamped setback t = r·tan(θ/2) must fit in half the shorter adjacent segment
      // (0.9 m lead-out tip → waypoint).
      const double t = bad[0].radius * std::tan(bad[0].angle / 2);
      check(t <= 0.45 + 1e-9, "hairpin setback bound");
      closeTo(t, 0.45, 9, "hairpin setback value");
    }

    // geometry stays valid: finite length, endpoints honored
    check(std::isfinite(g.developedLength), "hairpin dev finite");
    check(g.developedLength > 0, "hairpin dev positive");
    check(g.curve.getPoint(0).distanceTo(Vec3(0, 0, 0)) < 1e-9, "hairpin starts at portA");
    check(g.curve.getPoint(1).distanceTo(Vec3(0, 0.1, 0)) < 1e-9, "hairpin ends at portB");
    closeTo(g.curve.getLength(), g.developedLength, 9, "hairpin curve length");
  }

  // ---- buildRoute — curve.getLength() vs analytic developedLength ----
  // 3D dogleg: two 90° bends in different planes (xy then yz).
  {
    const RouteGeometry g = buildRoute(route(pose(0, 0, 0, 1, 0, 0),
                                             pose(0.5, 0.5, 0.5, 0, 0, -1),
                                             {Vec3(0.5, 0, 0), Vec3(0.5, 0.5, 0)}));

    // agrees within 0.5%
    const double sampled = g.curve.getLength();
    check(std::fabs(sampled - g.developedLength) / g.developedLength < 0.005,
          "dogleg length agreement");

    // developedLength is the hand value 1.5 − 4·0.05 + 2·(π/2)·0.05
    closeTo(g.developedLength, 1.5 - 4 * 0.05 + kPi * 0.05, 12, "dogleg dev hand value");
    check(g.bendCount == 2, "dogleg bendCount", std::to_string(g.bendCount));
    closeTo(g.totalBendAngle, kPi, 12, "dogleg totalBendAngle");
    check(g.violations.empty(), "dogleg violations empty");
  }

  // ---- SUPPLEMENTARY (not in the web file): degenerate + final-leg rules the contract
  // header pins ----
  {
    // Coincident ports, zero lead-out ⇒ pts.size() < 2 ⇒ empty but well-formed.
    RouteInput in;
    in.start = pose(0.5, 0.5, 0.5, 1, 0, 0);
    in.end = pose(0.5, 0.5, 0.5, -1, 0, 0);
    in.minBendRadius = kR;
    in.leadOut = 0;
    const RouteGeometry g = buildRoute(in);
    check(g.curve.curves().empty(), "degenerate curve empty");
    check(g.developedLength == 0.0, "degenerate dev length");
    check(g.bendCount == 0 && g.bends.empty(), "degenerate bends");
    check(g.totalBendAngle == 0.0, "degenerate totalBendAngle");
    check(g.violations.empty() && g.legs.empty(), "degenerate violations/legs");

    // Straight route: a single final leg {full length, 0, 0} (legStraight > 0 at the end).
    const RouteGeometry s =
        buildRoute(route(pose(0, 0, 0, 1, 0, 0), pose(1, 0, 0, -1, 0, 0)));
    check(s.legs.size() == 1, "straight legs count", std::to_string(s.legs.size()));
    if (s.legs.size() == 1) {
      closeTo(s.legs[0].straightLength, 1, 12, "straight leg length");
      check(s.legs[0].bendAngle == 0.0 && s.legs[0].bendRadius == 0.0, "straight leg final");
    }
  }

  return exitCode();
}
