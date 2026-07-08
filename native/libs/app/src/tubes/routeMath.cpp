// ============================================================================================
// tubes/routeMath.cpp — buildRoute (R1): statement-for-statement DOUBLE-precision
// transliteration of src/ui/workshop/tubes/routeMath.ts:101-218 (highest fold-order risk in
// N8 — same statement order, same float fold order, same temporaries, no re-bracketing).
// See routeMath.hpp for the pinned-semantics inventory; every fold below carries its web
// line reference.
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (see tubes/curves.cpp — recorded in the R1 stuckReports).
#include <cstdint>

#include "cryo/app/tubes/routeMath.hpp"

#include <cmath>
#include <cstddef>
#include <memory>
#include <vector>

#include "cryo/app/tubes/ArcCurve3.hpp"
#include "cryo/app/tubes/curves.hpp"

namespace cryo::app::tubes {

namespace {

// JS Math.PI bit pattern (primitives.cpp convention). kMinBendAngle folds (2·π)/180 exactly
// like the web constant expression.
constexpr double kPi = 3.141592653589793;

/// Turns below 2° are treated as collinear — no fillet, no bend counted. (web :101)
constexpr double kMinBendAngle = (2.0 * kPi) / 180.0;

/// Geometric tolerance, m — vertices closer than this collapse. (web :104)
constexpr double kEps = 1e-9;

struct PolyVertex {
  Vec3 p;
  /// Original polyline index (0 = portA … waypoints at k+2) for violation mapping.
  int idx;
};

// web :112-126. Polyline = [portA, portA + dirA·leadOut, ...waypoints, portB + dirB·leadOut,
// portB]; push collapses vertices within EPS of the previous one (keeping the FIRST index).
std::vector<PolyVertex> buildPolyline(const RouteInput& input) {
  const Vec3 dirA = input.start.direction.clone().normalize();
  const Vec3 dirB = input.end.direction.clone().normalize();
  std::vector<PolyVertex> pts;
  const auto push = [&pts](const Vec3& p, int idx) {
    if (pts.empty() || pts.back().p.distanceTo(p) > kEps) pts.push_back({p.clone(), idx});
  };
  push(input.start.position, 0);
  push(input.start.position.clone().addScaledVector(dirA, input.leadOut), 1);
  for (std::size_t k = 0; k < input.waypoints.size(); k++) {
    push(input.waypoints[k], static_cast<int>(k) + 2);
  }
  push(input.end.position.clone().addScaledVector(dirB, input.leadOut),
       static_cast<int>(input.waypoints.size()) + 2);
  push(input.end.position, static_cast<int>(input.waypoints.size()) + 3);
  return pts;
}

}  // namespace

// web :128-218.
RouteGeometry buildRoute(const RouteInput& input) {
  const std::vector<PolyVertex> pts = buildPolyline(input);
  CurvePath curve;
  std::vector<BendInfo> bends;
  std::vector<RouteViolation> violations;
  std::vector<RouteLeg> legs;
  double developedLength = 0;
  double totalBendAngle = 0;
  double legStraight = 0;

  if (pts.size() < 2) {
    // Degenerate (coincident ports, zero lead-out): empty but well-formed. (web :138-141)
    RouteGeometry out;
    out.curve = std::move(curve);
    out.developedLength = 0;
    out.bends = std::move(bends);
    out.bendCount = 0;
    out.totalBendAngle = 0;
    out.violations = std::move(violations);
    out.legs = std::move(legs);
    return out;
  }

  Vec3 cursor = pts[0].p;
  // web :144-152 — straights shorter than EPS are skipped; developedLength and legStraight
  // accumulate the SAME len as it is added (the pinned accumulation order).
  const auto addLine = [&](const Vec3& to) {
    const double len = cursor.distanceTo(to);
    if (len > kEps) {
      curve.add(std::make_shared<LineCurve3>(cursor.clone(), to.clone()));
      developedLength += len;
      legStraight += len;
    }
    cursor = to;
  };

  for (std::size_t i = 1; i < pts.size() - 1; i++) {
    const Vec3& prev = pts[i - 1].p;
    const Vec3& vert = pts[i].p;
    const Vec3& next = pts[i + 1].p;
    const double lenPrev = prev.distanceTo(vert);
    const double lenNext = vert.distanceTo(next);
    const Vec3 dIn = vert.clone().sub(prev).divideScalar(lenPrev);
    const Vec3 dOut = next.clone().sub(vert).divideScalar(lenNext);
    const double theta = std::acos(std::fmin(1.0, std::fmax(-1.0, dIn.dot(dOut))));

    if (theta < kMinBendAngle) {
      addLine(vert);  // collinear pass-through — no bend
      continue;
    }

    // Fillet: tangent setback t = r·tan(θ/2), consumed from both segments.
    // (tan argument clamped shy of π/2 so an exact 180° reversal degrades to
    // a zero-radius kink instead of Infinity/NaN.)
    const double tanHalf = std::tan(std::fmin(theta, kPi - 1e-6) / 2);
    const double tMax = std::fmin(lenPrev, lenNext) / 2;
    double radius = input.minBendRadius;
    double setback = radius * tanHalf;
    bool ok = true;
    if (setback > tMax + kEps) {
      radius = tMax / tanHalf;
      setback = tMax;
      ok = false;
      violations.push_back({pts[i].idx - 2, input.minBendRadius, radius});
    }

    // Bend recorded + totalBendAngle accumulated BEFORE the radius ≤ EPS branch. (web
    // :188-189)
    bends.push_back({vert.clone(), theta, radius, ok});
    totalBendAngle += theta;

    if (radius <= kEps) {
      addLine(vert);  // near-180° degenerate: sharp corner, zero arc length
      // Counted bend, but no arc contributes to developedLength — bendRadius 0
      // keeps the leg's length contribution equal to what was actually added.
      legs.push_back({legStraight, theta, 0.0});
      legStraight = 0;
      continue;
    }

    const Vec3 arcStart = vert.clone().addScaledVector(dIn, -setback);
    const Vec3 arcEnd = vert.clone().addScaledVector(dOut, setback);
    addLine(arcStart);
    // Center sits along the corner bisector at distance r/cos(θ/2) from the
    // vertex; basis u points center→arcStart, v = incoming tangent.
    const Vec3 bisector = dOut.clone().sub(dIn).normalize();
    const Vec3 center = vert.clone().addScaledVector(bisector, radius / std::cos(theta / 2));
    const Vec3 uBasis = arcStart.clone().sub(center).divideScalar(radius);
    curve.add(std::make_shared<ArcCurve3>(center, uBasis, dIn, radius, theta));
    developedLength += radius * theta;
    cursor = arcEnd;
    legs.push_back({legStraight, theta, radius});
    legStraight = 0;
  }
  addLine(pts[pts.size() - 1].p);
  // Final leg pushed ONLY when a straight run remains — a route ending exactly at an arc end
  // emits no zero-length final leg. (web :215)
  if (legStraight > 0) legs.push_back({legStraight, 0.0, 0.0});

  RouteGeometry out;
  out.curve = std::move(curve);
  out.developedLength = developedLength;
  out.bendCount = static_cast<int>(bends.size());
  out.bends = std::move(bends);
  out.totalBendAngle = totalBendAngle;
  out.violations = std::move(violations);
  out.legs = std::move(legs);
  return out;
}

}  // namespace cryo::app::tubes
