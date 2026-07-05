/**
 * Tube-router geometry tests (PLAN-v2 §3.5) — all hand-calculable:
 *  - straight route: developedLength = |AB| + 2·leadOut (A/B = lead-out
 *    tips, i.e. the straight span between the mandatory port lead-outs),
 *    which equals the port-to-port distance; 0 bends
 *  - L-shape 1 m + 1 m, r = 50 mm → developedLength = 2 − 2·0.05 + (π/2)·0.05
 *    hand-exact
 *  - collinear waypoint adds no bend and no length
 *  - hairpin clamps the radius and reports a violation (geometry stays valid)
 *  - curve.getLength() vs analytic developedLength within 0.5%
 *  - turns below 2° are excluded (collinear pass-through)
 * Plus direct ArcCurve3 checks (endpoints, analytic length, tangents).
 */
import { describe, expect, it } from 'vitest';
import { Vector3 } from 'three';
import { ArcCurve3 } from './ArcCurve3';
import { buildRoute, type PortPose, type RouteInput } from './routeMath';

const R = 0.05; // minBendRadius, m (50 mm)
const LEAD = 0.1; // leadOut, m = max(2·minBendRadius, 30 mm) per §2.4

function pose(position: [number, number, number], direction: [number, number, number]): PortPose {
  return { position: new Vector3(...position), direction: new Vector3(...direction) };
}

function route(
  start: PortPose,
  end: PortPose,
  waypoints: [number, number, number][] = [],
  overrides: Partial<Pick<RouteInput, 'minBendRadius' | 'leadOut'>> = {},
): RouteInput {
  return {
    start,
    end,
    waypoints: waypoints.map((w) => new Vector3(...w)),
    minBendRadius: R,
    leadOut: LEAD,
    ...overrides,
  };
}

describe('ArcCurve3', () => {
  // Quarter circle: center origin, start at (r,0,0), sweeping toward +y.
  const r = 0.05;
  const arc = new ArcCurve3(
    new Vector3(0, 0, 0),
    new Vector3(1, 0, 0),
    new Vector3(0, 1, 0),
    r,
    Math.PI / 2,
  );

  it('hits the exact endpoints', () => {
    expect(arc.getPoint(0).distanceTo(new Vector3(r, 0, 0))).toBeLessThan(1e-15);
    expect(arc.getPoint(1).distanceTo(new Vector3(0, r, 0))).toBeLessThan(1e-15);
  });

  it('getLength is analytic r·θ', () => {
    expect(arc.getLength()).toBe(r * (Math.PI / 2));
  });

  it('is constant-speed: getPointAt equals getPoint', () => {
    for (const t of [0, 0.25, 0.5, 0.75, 1]) {
      expect(arc.getPointAt(t).distanceTo(arc.getPoint(t))).toBe(0);
    }
  });

  it('tangents are unit and match the sweep direction', () => {
    const t0 = arc.getTangent(0);
    expect(t0.distanceTo(new Vector3(0, 1, 0))).toBeLessThan(1e-15);
    const t1 = arc.getTangentAt(1);
    expect(t1.distanceTo(new Vector3(-1, 0, 0))).toBeLessThan(1e-15);
    expect(Math.abs(arc.getTangent(0.37).length() - 1)).toBeLessThan(1e-12);
  });
});

describe('buildRoute — straight route', () => {
  // Face-to-face ports 1 m apart on the x-axis. The route is lead-out A
  // (LEAD) + straight span between the lead-out tips A' = (LEAD,0,0) and
  // B' = (1−LEAD,0,0) + lead-out B (LEAD): developedLength = |A'B'| + 2·leadOut,
  // which equals the port-to-port distance.
  const g = buildRoute(route(pose([0, 0, 0], [1, 0, 0]), pose([1, 0, 0], [-1, 0, 0])));

  it('developedLength = |AB| + 2·leadOut, 0 bends', () => {
    const tipA = new Vector3(LEAD, 0, 0);
    const tipB = new Vector3(1 - LEAD, 0, 0);
    expect(g.developedLength).toBeCloseTo(tipA.distanceTo(tipB) + 2 * LEAD, 12);
    expect(g.developedLength).toBeCloseTo(1, 12); // = port-to-port distance
    expect(g.bendCount).toBe(0);
    expect(g.bends).toEqual([]);
    expect(g.totalBendAngle).toBe(0);
    expect(g.violations).toEqual([]);
  });

  it('curve.getLength() agrees with the analytic length', () => {
    expect(g.curve.getLength()).toBeCloseTo(g.developedLength, 9);
  });

  it('curve starts at portA and ends at portB', () => {
    expect(g.curve.getPoint(0).distanceTo(new Vector3(0, 0, 0))).toBeLessThan(1e-9);
    expect(g.curve.getPoint(1).distanceTo(new Vector3(1, 0, 0))).toBeLessThan(1e-9);
  });
});

describe('buildRoute — L-shape 1 m + 1 m, r = 50 mm', () => {
  // portA (0,0,0)→+x, corner waypoint (1,0,0), portB (1,1,0) with outward −y:
  // both legs exactly 1 m, one 90° fillet.
  const g = buildRoute(
    route(pose([0, 0, 0], [1, 0, 0]), pose([1, 1, 0], [0, -1, 0]), [[1, 0, 0]]),
  );

  it('developedLength = 2 − 2·0.05 + (π/2)·0.05 hand-exact', () => {
    expect(g.developedLength).toBeCloseTo(2 - 2 * 0.05 + (Math.PI / 2) * 0.05, 12);
  });

  it('reports one ok 90° bend at the corner, no violations', () => {
    expect(g.bendCount).toBe(1);
    expect(g.bends[0].angle).toBeCloseTo(Math.PI / 2, 12);
    expect(g.bends[0].radius).toBe(R);
    expect(g.bends[0].ok).toBe(true);
    expect(g.bends[0].vertex.distanceTo(new Vector3(1, 0, 0))).toBeLessThan(1e-12);
    expect(g.totalBendAngle).toBeCloseTo(Math.PI / 2, 12);
    expect(g.violations).toEqual([]);
  });

  it('the fillet is tangent: arc endpoints sit at the setback points', () => {
    // t = r·tan(45°) = r ⇒ arc spans (1−0.05, 0, 0) → (1, 0.05, 0).
    expect(g.curve.getLength()).toBeCloseTo(g.developedLength, 9);
    expect(g.curve.getPoint(0).distanceTo(new Vector3(0, 0, 0))).toBeLessThan(1e-9);
    expect(g.curve.getPoint(1).distanceTo(new Vector3(1, 1, 0))).toBeLessThan(1e-9);
  });
});

describe('buildRoute — collinear waypoint', () => {
  const straight = buildRoute(route(pose([0, 0, 0], [1, 0, 0]), pose([2, 0, 0], [-1, 0, 0])));
  const withWaypoint = buildRoute(
    route(pose([0, 0, 0], [1, 0, 0]), pose([2, 0, 0], [-1, 0, 0]), [[1, 0, 0]]),
  );

  it('adds no bend and no length', () => {
    expect(withWaypoint.bendCount).toBe(0);
    expect(withWaypoint.totalBendAngle).toBe(0);
    expect(withWaypoint.violations).toEqual([]);
    expect(withWaypoint.developedLength).toBeCloseTo(straight.developedLength, 12);
    expect(withWaypoint.developedLength).toBeCloseTo(2, 12);
  });
});

describe('buildRoute — sub-2° turns are excluded', () => {
  // Waypoint offset h = 8 mm over ~0.97 m legs ⇒ turn ≈ 0.94° at the
  // waypoint and ≈ 0.47° at each lead-out tip — all below the 2° threshold.
  const h = 0.008;
  const g = buildRoute(
    route(pose([0, 0, 0], [1, 0, 0]), pose([2, 0, 0], [-1, 0, 0]), [[1, h, 0]]),
  );

  it('counts no bends and keeps the exact polyline length', () => {
    expect(g.bendCount).toBe(0);
    expect(g.totalBendAngle).toBe(0);
    expect(g.violations).toEqual([]);
    const leg = Math.hypot(1 - LEAD, h); // lead-out tip → waypoint
    expect(g.developedLength).toBeCloseTo(2 * LEAD + 2 * leg, 12);
    expect(g.curve.getLength()).toBeCloseTo(g.developedLength, 9);
  });

  it('a turn just above 2° is counted', () => {
    // h = 25.4 mm ⇒ ≈ 3° at the waypoint, still < 2° at the lead-out tips.
    const g2 = buildRoute(
      route(pose([0, 0, 0], [1, 0, 0]), pose([2, 0, 0], [-1, 0, 0]), [[1, 0.0254, 0]]),
    );
    expect(g2.bendCount).toBe(1);
    expect(g2.bends[0].ok).toBe(true);
    expect(g2.bends[0].angle).toBeGreaterThan((2 * Math.PI) / 180);
  });
});

describe('buildRoute — hairpin clamps the radius and reports a violation', () => {
  // Out 1 m along +x, back to a port only 100 mm above the start: the turn
  // at the waypoint is ≈ 173.7°, so the required setback r·tan(θ/2) ≈ 0.9 m
  // vastly exceeds half of either ~0.9 m adjacent segment.
  const g = buildRoute(
    route(pose([0, 0, 0], [1, 0, 0]), pose([0, 0.1, 0], [1, 0, 0]), [[1, 0, 0]]),
  );

  it('records exactly one violation at the waypoint', () => {
    expect(g.violations).toHaveLength(1);
    const v = g.violations[0];
    expect(v.waypointIndex).toBe(0);
    expect(v.requiredRadius).toBe(R);
    expect(v.achievedRadius).toBeGreaterThan(0);
    expect(v.achievedRadius).toBeLessThan(R);
  });

  it('clamps the bend to the feasible maximum and marks it not-ok', () => {
    const bad = g.bends.filter((b) => !b.ok);
    expect(bad).toHaveLength(1);
    expect(bad[0].radius).toBe(g.violations[0].achievedRadius);
    // Clamped setback t = r·tan(θ/2) must fit in half the shorter adjacent
    // segment (0.9 m lead-out tip → waypoint).
    const t = bad[0].radius * Math.tan(bad[0].angle / 2);
    expect(t).toBeLessThanOrEqual(0.45 + 1e-9);
    expect(t).toBeCloseTo(0.45, 9);
  });

  it('geometry stays valid: finite length, endpoints honored', () => {
    expect(Number.isFinite(g.developedLength)).toBe(true);
    expect(g.developedLength).toBeGreaterThan(0);
    expect(g.curve.getPoint(0).distanceTo(new Vector3(0, 0, 0))).toBeLessThan(1e-9);
    expect(g.curve.getPoint(1).distanceTo(new Vector3(0, 0.1, 0))).toBeLessThan(1e-9);
    expect(g.curve.getLength()).toBeCloseTo(g.developedLength, 9);
  });
});

describe('buildRoute — curve.getLength() vs analytic developedLength', () => {
  // 3D dogleg: two 90° bends in different planes (xy then yz).
  const g = buildRoute(
    route(pose([0, 0, 0], [1, 0, 0]), pose([0.5, 0.5, 0.5], [0, 0, -1]), [
      [0.5, 0, 0],
      [0.5, 0.5, 0],
    ]),
  );

  it('agrees within 0.5%', () => {
    const sampled = g.curve.getLength();
    expect(Math.abs(sampled - g.developedLength) / g.developedLength).toBeLessThan(0.005);
  });

  it('developedLength is the hand value 1.5 − 4·0.05 + 2·(π/2)·0.05', () => {
    expect(g.developedLength).toBeCloseTo(1.5 - 4 * 0.05 + Math.PI * 0.05, 12);
    expect(g.bendCount).toBe(2);
    expect(g.totalBendAngle).toBeCloseTo(Math.PI, 12);
    expect(g.violations).toEqual([]);
  });
});
