/**
 * Tube-route path construction (PLAN-v2 §3.2) — pure geometry, no React.
 *
 * buildRoute turns port poses + interior waypoints into a fillet-rounded
 * CurvePath (LineCurve3 straights + exact ArcCurve3 fillets) plus the
 * analytic developed centerline length that feeds LineSpec.length.
 *
 * Polyline: [portA, portA + dirA·leadOut, ...waypoints, portB + dirB·leadOut,
 * portB] — port directions point outward along the mandatory straight
 * lead-out (§2.4). At each interior vertex with turn angle θ the fillet of
 * radius r consumes a tangent setback t = r·tan(θ/2) from both adjacent
 * segments; if t would exceed half of either adjacent segment, r is clamped
 * to the feasible maximum and a violation is recorded (geometry stays valid,
 * physics still gets a length, the UI paints the bend red). Turns below 2°
 * are treated as collinear pass-throughs (no bend).
 *
 * developedLength = Σ shortened straights + Σ r·θ — exact/analytic, never a
 * sampled sum (ArcCurve3.getLength is analytic, so curve.getLength() agrees
 * to floating-point precision).
 *
 * Strict SI: meters and radians throughout.
 */
import { CurvePath, LineCurve3, Vector3 } from 'three';
import { ArcCurve3 } from './ArcCurve3';

/** Pose of a tube port in world space: anchor position + outward direction. */
export interface PortPose {
  position: Vector3;
  direction: Vector3;
}

export interface RouteInput {
  start: PortPose;
  end: PortPose;
  /** INTERIOR waypoints only — endpoints always derive from the port poses. */
  waypoints: Vector3[];
  /** Gauge minimum centerline bend radius, m. */
  minBendRadius: number;
  /** Mandatory straight lead-out at each port, m (§2.4). */
  leadOut: number;
}

export interface BendInfo {
  /** Polyline vertex the fillet rounds off. */
  vertex: Vector3;
  /** Turn angle θ, rad (0 = straight through). */
  angle: number;
  /** Achieved fillet radius, m (= minBendRadius unless clamped). */
  radius: number;
  /** false when the radius had to be clamped below minBendRadius. */
  ok: boolean;
}

export interface RouteViolation {
  /**
   * Index into RouteInput.waypoints of the offending vertex; −1 when the
   * bend sits at the start lead-out vertex, waypoints.length when it sits
   * at the end lead-out vertex.
   */
  waypointIndex: number;
  requiredRadius: number;
  achievedRadius: number;
}

export interface RouteGeometry {
  /** LineCurve3 straights + ArcCurve3 fillets, in traversal order. */
  curve: CurvePath<Vector3>;
  /** Σ shortened straights + Σ r·θ — exact/analytic, m. */
  developedLength: number;
  bends: BendInfo[];
  bendCount: number;
  /** Σ bend angles, rad (feeds LineSpec.totalBendAngle). */
  totalBendAngle: number;
  violations: RouteViolation[];
  /**
   * Per-leg decomposition in traversal order (M11): each leg is a straight
   * run (spanning collinear pass-throughs) plus its trailing fillet arc; the
   * final leg has bendAngle 0. Σ leg.bendAngle reproduces totalBendAngle in
   * identical float fold order; Σ(straightLength + bendRadius·bendAngle)
   * equals developedLength up to summation re-association (a few ulp) — the
   * exact aggregate identity the loader checks is established downstream in
   * deriveLineSpec, which derives the LineSpec scalars FROM the segments.
   */
  legs: RouteLeg[];
}

/** One leg of the developed route: a straight run + its trailing fillet arc. */
export interface RouteLeg {
  /** Shortened straight length preceding the arc, m. */
  straightLength: number;
  /** Trailing fillet angle, rad; 0 on the final leg (no arc). */
  bendAngle: number;
  /**
   * Trailing fillet radius, m; 0 on the final leg AND on near-180° degenerate
   * corners (which contribute a counted bend but no arc length).
   */
  bendRadius: number;
}

/** Turns below 2° are treated as collinear — no fillet, no bend counted. */
const MIN_BEND_ANGLE = (2 * Math.PI) / 180;

/** Geometric tolerance, m — vertices closer than this collapse. */
const EPS = 1e-9;

interface PolyVertex {
  p: Vector3;
  /** Original polyline index (0 = portA … waypoints at k+2) for violation mapping. */
  idx: number;
}

function buildPolyline(input: RouteInput): PolyVertex[] {
  const dirA = input.start.direction.clone().normalize();
  const dirB = input.end.direction.clone().normalize();
  const pts: PolyVertex[] = [];
  const push = (p: Vector3, idx: number) => {
    const last = pts[pts.length - 1];
    if (!last || last.p.distanceTo(p) > EPS) pts.push({ p: p.clone(), idx });
  };
  push(input.start.position, 0);
  push(input.start.position.clone().addScaledVector(dirA, input.leadOut), 1);
  input.waypoints.forEach((w, k) => push(w, k + 2));
  push(input.end.position.clone().addScaledVector(dirB, input.leadOut), input.waypoints.length + 2);
  push(input.end.position, input.waypoints.length + 3);
  return pts;
}

export function buildRoute(input: RouteInput): RouteGeometry {
  const pts = buildPolyline(input);
  const curve = new CurvePath<Vector3>();
  const bends: BendInfo[] = [];
  const violations: RouteViolation[] = [];
  const legs: RouteLeg[] = [];
  let developedLength = 0;
  let totalBendAngle = 0;
  let legStraight = 0;

  if (pts.length < 2) {
    // Degenerate (coincident ports, zero lead-out): empty but well-formed.
    return { curve, developedLength: 0, bends, bendCount: 0, totalBendAngle: 0, violations, legs };
  }

  let cursor = pts[0].p;
  const addLine = (to: Vector3) => {
    const len = cursor.distanceTo(to);
    if (len > EPS) {
      curve.add(new LineCurve3(cursor.clone(), to.clone()));
      developedLength += len;
      legStraight += len;
    }
    cursor = to;
  };

  for (let i = 1; i < pts.length - 1; i++) {
    const prev = pts[i - 1].p;
    const vert = pts[i].p;
    const next = pts[i + 1].p;
    const lenPrev = prev.distanceTo(vert);
    const lenNext = vert.distanceTo(next);
    const dIn = vert.clone().sub(prev).divideScalar(lenPrev);
    const dOut = next.clone().sub(vert).divideScalar(lenNext);
    const theta = Math.acos(Math.min(1, Math.max(-1, dIn.dot(dOut))));

    if (theta < MIN_BEND_ANGLE) {
      addLine(vert); // collinear pass-through — no bend
      continue;
    }

    // Fillet: tangent setback t = r·tan(θ/2), consumed from both segments.
    // (tan argument clamped shy of π/2 so an exact 180° reversal degrades to
    // a zero-radius kink instead of Infinity/NaN.)
    const tanHalf = Math.tan(Math.min(theta, Math.PI - 1e-6) / 2);
    const tMax = Math.min(lenPrev, lenNext) / 2;
    let radius = input.minBendRadius;
    let setback = radius * tanHalf;
    let ok = true;
    if (setback > tMax + EPS) {
      radius = tMax / tanHalf;
      setback = tMax;
      ok = false;
      violations.push({
        waypointIndex: pts[i].idx - 2,
        requiredRadius: input.minBendRadius,
        achievedRadius: radius,
      });
    }

    bends.push({ vertex: vert.clone(), angle: theta, radius, ok });
    totalBendAngle += theta;

    if (radius <= EPS) {
      addLine(vert); // near-180° degenerate: sharp corner, zero arc length
      // Counted bend, but no arc contributes to developedLength — bendRadius 0
      // keeps the leg's length contribution equal to what was actually added.
      legs.push({ straightLength: legStraight, bendAngle: theta, bendRadius: 0 });
      legStraight = 0;
      continue;
    }

    const arcStart = vert.clone().addScaledVector(dIn, -setback);
    const arcEnd = vert.clone().addScaledVector(dOut, setback);
    addLine(arcStart);
    // Center sits along the corner bisector at distance r/cos(θ/2) from the
    // vertex; basis u points center→arcStart, v = incoming tangent.
    const bisector = dOut.clone().sub(dIn).normalize();
    const center = vert.clone().addScaledVector(bisector, radius / Math.cos(theta / 2));
    const uBasis = arcStart.clone().sub(center).divideScalar(radius);
    curve.add(new ArcCurve3(center, uBasis, dIn, radius, theta));
    developedLength += radius * theta;
    cursor = arcEnd;
    legs.push({ straightLength: legStraight, bendAngle: theta, bendRadius: radius });
    legStraight = 0;
  }
  addLine(pts[pts.length - 1].p);
  if (legStraight > 0) legs.push({ straightLength: legStraight, bendAngle: 0, bendRadius: 0 });

  return { curve, developedLength, bends, bendCount: bends.length, totalBendAngle, violations, legs };
}
