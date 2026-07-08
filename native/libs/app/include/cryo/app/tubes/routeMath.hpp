// ============================================================================================
// cryo/app/tubes/routeMath.hpp — 1:1 mirror of src/ui/workshop/tubes/routeMath.ts (218 lines).
// N8.0 [F] contract; lane R1 implements src/tubes/routeMath.cpp STATEMENT-FOR-STATEMENT
// (highest fold-order risk in N8 — no re-bracketing, no reassociation, same temporaries).
//
// buildRoute: port poses + interior waypoints → fillet-rounded CurvePath (LineCurve3
// straights + exact ArcCurve3 fillets) + analytic developedLength + per-leg decomposition.
//
// Pinned constants (web :101-104): MIN_BEND_ANGLE = 2π/180 (turns below 2° are collinear
// pass-throughs); EPS = 1e-9 m (vertices closer than EPS collapse in buildPolyline; straights
// shorter than EPS are skipped in addLine; radius ≤ EPS ⇒ sharp kink).
//
// Pinned semantics (web :112-218), all golden-relevant:
//   - polyline = [portA, portA + dirA·leadOut, ...waypoints, portB + dirB·leadOut, portB],
//     original indices 0/1/k+2/n+2/n+3 tracked for violation mapping (violation
//     waypointIndex = pts[i].idx − 2: −1 ⇒ start lead-out vertex, waypoints.size() ⇒ end
//     lead-out vertex);
//   - θ = acos(clamp(dIn·dOut, −1, 1)); tanHalf = tan(min(θ, π − 1e-6)/2); tMax =
//     min(lenPrev, lenNext)/2; setback = r·tanHalf; setback > tMax + EPS ⇒ clamp
//     r = tMax/tanHalf, record violation, ok = false;
//   - fillet center = vertex + bisector·(r/cos(θ/2)), bisector = normalize(dOut − dIn),
//     uBasis = (arcStart − center)/r, arc = ArcCurve3(center, uBasis, dIn, r, θ);
//   - developedLength accumulates straight lengths as they are ADDED (post-collapse) plus
//     r·θ per arc, in traversal order — this exact accumulation order is the fold R1 must
//     preserve; totalBendAngle accumulates += θ per counted bend (web :189);
//   - legs: one RouteLeg per counted bend {straightLength = run since the previous leg,
//     bendAngle = θ, bendRadius = r (0 for the near-180° kink)}; the FINAL leg
//     {legStraight, 0, 0} is pushed ONLY when legStraight > 0 (web :215) — a route ending
//     exactly at an arc end emits no zero-length final leg;
//   - pts.size() < 2 (coincident ports, zero lead-out) ⇒ empty-but-well-formed geometry
//     (all zeros, no curves).
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/app/tubes/curves.hpp"
#include "cryo/app/vec_math.hpp"

namespace cryo::app::tubes {

/// Pose of a tube port in world space: anchor position + outward direction.
struct PortPose {
  Vec3 position;
  Vec3 direction;
};

struct RouteInput {
  PortPose start;
  PortPose end;
  /// INTERIOR waypoints only — endpoints always derive from the port poses.
  std::vector<Vec3> waypoints;
  /// Gauge minimum centerline bend radius, m.
  double minBendRadius{0};
  /// Mandatory straight lead-out at each port, m.
  double leadOut{0};
};

struct BendInfo {
  Vec3 vertex;      ///< polyline vertex the fillet rounds off
  double angle{0};  ///< turn angle θ, rad
  double radius{0}; ///< achieved fillet radius, m (= minBendRadius unless clamped)
  bool ok{true};    ///< false when clamped below minBendRadius
};

struct RouteViolation {
  /// Index into RouteInput.waypoints; −1 = start lead-out vertex, waypoints.size() = end
  /// lead-out vertex.
  int waypointIndex{0};
  double requiredRadius{0};
  double achievedRadius{0};
};

/// One leg of the developed route: a straight run + its trailing fillet arc.
struct RouteLeg {
  double straightLength{0};  ///< shortened straight length preceding the arc, m
  double bendAngle{0};       ///< trailing fillet angle, rad; 0 on the final leg
  double bendRadius{0};      ///< trailing fillet radius, m; 0 on final leg AND near-180° kinks
};

struct RouteGeometry {
  /// LineCurve3 straights + ArcCurve3 fillets, in traversal order.
  CurvePath curve;
  /// Σ shortened straights + Σ r·θ — exact/analytic, m.
  double developedLength{0};
  std::vector<BendInfo> bends;
  int bendCount{0};
  /// Σ bend angles, rad (feeds LineSpec.totalBendAngle) — accumulated += θ per bend.
  double totalBendAngle{0};
  std::vector<RouteViolation> violations;
  /// Per-leg decomposition in traversal order (M11) — see header block for the final-leg rule.
  std::vector<RouteLeg> legs;
};

RouteGeometry buildRoute(const RouteInput& input);

}  // namespace cryo::app::tubes
