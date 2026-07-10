// ============================================================================================
// cryo/app/tubes/ArcCurve3.hpp — 1:1 mirror of src/ui/workshop/tubes/ArcCurve3.ts (73 lines).
// N8.0 [F] contract; lane R1 implements src/tubes/curves.cpp (same TU as the Curve subset).
//
// Exact circular arc: P(t) = center + r·cos(t·θ)·u + r·sin(t·θ)·v, t ∈ [0,1]. u points
// center→start, v is the start tangent (⊥ u, in-plane). Constant-speed by construction, so
// getPointAt delegates to getPoint and getLength() is the ANALYTIC r·θ — never a sampled
// table. CurvePath sums per-curve getLength(), which is what makes the router's
// developedLength invariant (curve.getLength() ≈ developedLength) hold to float precision —
// the M11 exactness chain hangs off this method; do not "improve" it.
//
// Ctor mirrors the web: center/u/v are copied, u and v NORMALIZED on construction.
// Tangent: d/ds P = −sin(a)·u + cos(a)·v (a = t·θ).
//
// File name deliberately keeps the web casing (doctrine: same file names, no re-bracketing).
// ============================================================================================
#pragma once

#include "cryo/app/tubes/curves.hpp"
#include "cryo/app/vec_math.hpp"

namespace cryo::app::tubes {

class ArcCurve3 final : public Curve {
 public:
  ArcCurve3(const Vec3& center, const Vec3& u, const Vec3& v, double radius, double angle);

  Vec3 getPoint(double t) const override;
  /// Analytic arc length r·θ — overrides any sampled sum.
  double getLength() const override;
  Vec3 getTangent(double t) const override;
  Type type() const override { return Type::Arc; }

  const Vec3& center() const { return center_; }
  const Vec3& u() const { return u_; }
  const Vec3& v() const { return v_; }
  double radius() const { return radius_; }
  double angle() const { return angle_; }

 private:
  Vec3 center_;
  Vec3 u_;  ///< unit, center → arc start
  Vec3 v_;  ///< unit tangent at start
  double radius_{0};
  double angle_{0};  ///< sweep, rad, ≥ 0
};

}  // namespace cryo::app::tubes
