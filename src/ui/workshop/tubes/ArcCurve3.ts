/**
 * Exact circular arc as a THREE.Curve<Vector3> (PLAN-v2 §3.2).
 *
 * The arc is defined by its center, an orthonormal in-plane basis
 * (`u` points from the center to the arc start, `v` is the tangent
 * direction at the start), the radius and the sweep angle:
 *
 *   P(t) = center + r·cos(t·θ)·u + r·sin(t·θ)·v,   t ∈ [0, 1]
 *
 * This parametrization is constant-speed by construction, so
 * `getPointAt` delegates to `getPoint` and `getLength()` is the exact
 * analytic value r·θ — no sampled arc-length table. CurvePath sums
 * per-curve `getLength()`, which is what makes the router's
 * `developedLength` invariant (`curve.getLength() ≈ developedLength`)
 * hold to floating-point precision.
 *
 * Strict SI: all lengths in meters, angles in radians.
 */
import { Curve, Vector3 } from 'three';

export class ArcCurve3 extends Curve<Vector3> {
  override readonly type: string = 'ArcCurve3';
  /** Arc center, m. */
  readonly center: Vector3;
  /** Unit vector from center toward the arc start point. */
  readonly u: Vector3;
  /** Unit tangent at the arc start (⊥ u, in the arc plane). */
  readonly v: Vector3;
  /** Arc radius, m. */
  readonly radius: number;
  /** Sweep angle, rad (≥ 0). */
  readonly angle: number;

  constructor(center: Vector3, u: Vector3, v: Vector3, radius: number, angle: number) {
    super();
    this.center = center.clone();
    this.u = u.clone().normalize();
    this.v = v.clone().normalize();
    this.radius = radius;
    this.angle = angle;
  }

  override getPoint(t: number, optionalTarget: Vector3 = new Vector3()): Vector3 {
    const a = t * this.angle;
    return optionalTarget
      .copy(this.center)
      .addScaledVector(this.u, this.radius * Math.cos(a))
      .addScaledVector(this.v, this.radius * Math.sin(a));
  }

  /** Constant-speed parametrization ⇒ arc-length param equals t. */
  override getPointAt(t: number, optionalTarget: Vector3 = new Vector3()): Vector3 {
    return this.getPoint(t, optionalTarget);
  }

  /** Analytic arc length r·θ — overrides the base class's sampled sum. */
  override getLength(): number {
    return this.radius * this.angle;
  }

  /** Analytic unit tangent d/ds P = −sin(a)·u + cos(a)·v. */
  override getTangent(t: number, optionalTarget: Vector3 = new Vector3()): Vector3 {
    const a = t * this.angle;
    return optionalTarget
      .set(0, 0, 0)
      .addScaledVector(this.u, -Math.sin(a))
      .addScaledVector(this.v, Math.cos(a));
  }

  override getTangentAt(t: number, optionalTarget: Vector3 = new Vector3()): Vector3 {
    return this.getTangent(t, optionalTarget);
  }
}
