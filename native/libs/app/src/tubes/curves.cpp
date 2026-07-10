// ============================================================================================
// tubes/curves.cpp — three.js@0.185.1 Curve / LineCurve3 / CurvePath<Vector3> subset +
// ArcCurve3 (R1): DOUBLE-precision 1:1 transliteration of
// node_modules/three/src/extras/core/{Curve,CurvePath}.js, extras/curves/LineCurve3.js and
// src/ui/workshop/tubes/ArcCurve3.ts (one TU per the curves.hpp contract).
//
// Verified against the pinned three@0.185.1 sources before implementing (contract header
// requirement): CurvePath.getPoints (getPointsPath here) uses a per-curve resolution
// (isLineCurve3 → 1, everything else in the router's curve set → `divisions`; no
// EllipseCurve/SplineCurve reachable), skips consecutive duplicates via Vector3.equals —
// EXACT component ==, never epsilon — and appends the final point through the same loop; the
// autoClose tail is dead code here (the router never closes a path). CurvePath.getPoint maps
// t by length fraction through getCurveLengths (cumulative per-curve getLength() in add
// order); CurvePath defines no own getTangent, so it inherits three's base Curve.getTangent
// central-difference stencil (delta = 1e-4, clamped to [0,1]) — both transliterated verbatim,
// both non-consumer-facing per the contract.
//
// RECORDED DEVIATION (contract-pinned): three's LineCurve3 does NOT override getLength — it
// inherits the base 200-division sampled chord sum, which for a straight segment differs
// from |v2−v1| by a few ulp (three@0.185.1: 0.94339811320565969 sampled vs
// 0.94339811320566047 analytic for the curves_test fixture line). The [F] contract pins the
// ANALYTIC v1.distanceTo(v2) as the M11 exactness anchor (CurvePath::getLength() ≈
// developedLength to float precision), so the analytic value is implemented here; the
// divergence from the web build is ≲1e-15 relative, far inside every tolerance gate that
// touches a length.
// ============================================================================================
// <cstdint> must precede the [F] contract header: curves.hpp names uint8_t (the Type enum
// base, :58) without including it — recorded in the R1 stuckReports for the [F] owner (the
// header cannot be modified by lane work); every consumer TU needs this pre-include.
#include <cstdint>

#include "cryo/app/tubes/curves.hpp"

#include <cmath>
#include <cstddef>
#include <vector>

#include "cryo/app/tubes/ArcCurve3.hpp"

namespace cryo::app::tubes {

namespace {

/// three.js CurvePath.getCurveLengths(): cumulative per-curve getLength() in add order. The
/// web caches the array on the (mutable) path; route geometry is immutable once built, so a
/// recomputation folds bit-identically and no cache is carried. Free function because the
/// [F] contract class exposes no such member.
std::vector<double> getCurveLengths(const std::vector<std::shared_ptr<Curve>>& curves) {
  std::vector<double> lengths;
  double sums = 0;
  for (std::size_t i = 0, l = curves.size(); i < l; i++) {
    sums += curves[i]->getLength();
    lengths.push_back(sums);
  }
  return lengths;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// Curve (three.js extras/core/Curve.js)
// --------------------------------------------------------------------------------------------

std::vector<Vec3> Curve::getPoints(int divisions) const {
  std::vector<Vec3> points;
  for (int d = 0; d <= divisions; d++) {
    points.push_back(getPoint(static_cast<double>(d) / divisions));
  }
  return points;
}

// --------------------------------------------------------------------------------------------
// LineCurve3 (three.js extras/curves/LineCurve3.js)
// --------------------------------------------------------------------------------------------

Vec3 LineCurve3::getPoint(double t) const {
  Vec3 point;
  if (t == 1) {
    point.copy(v2_);
  } else {
    point.copy(v2_).sub(v1_);
    point.multiplyScalar(t).add(v1_);
  }
  return point;
}

// Contract-pinned analytic length; three inherits the sampled base sum here (see the header
// block's recorded deviation).
double LineCurve3::getLength() const { return v1_.distanceTo(v2_); }

Vec3 LineCurve3::getTangent(double /*t*/) const {
  // three: optionalTarget.subVectors(this.v2, this.v1).normalize().
  return Vec3().copy(v2_).sub(v1_).normalize();
}

// --------------------------------------------------------------------------------------------
// CurvePath (three.js extras/core/CurvePath.js)
// --------------------------------------------------------------------------------------------

double CurvePath::getLength() const {
  const std::vector<double> lens = getCurveLengths(curves_);
  // three reads lens[lens.length − 1] (undefined on an empty path); the contract's
  // empty-but-well-formed degenerate geometry needs a defined 0 here.
  return lens.empty() ? 0.0 : lens.back();
}

Vec3 CurvePath::getPoint(double t) const {
  // Non-consumer completeness (contract): three maps t by length fraction over the
  // cumulative sub-curve lengths, then delegates to the sub-curve's getPointAt.
  const double d = t * getLength();
  const std::vector<double> curveLengths = getCurveLengths(curves_);
  std::size_t i = 0;
  while (i < curveLengths.size()) {
    if (curveLengths[i] >= d) {
      const double diff = curveLengths[i] - d;
      const Curve& curve = *curves_[i];
      const double segmentLength = curve.getLength();
      const double u = segmentLength == 0 ? 0 : 1 - diff / segmentLength;
      return curve.getPointAt(u);
    }
    i++;
  }
  return Vec3();  // web: null — unreachable for t ∈ [0,1] on a non-empty path
}

Vec3 CurvePath::getTangent(double t) const {
  // three.js base Curve.getTangent central difference (CurvePath defines no override).
  const double delta = 0.0001;
  double t1 = t - delta;
  double t2 = t + delta;
  if (t1 < 0) t1 = 0;
  if (t2 > 1) t2 = 1;
  const Vec3 pt1 = getPoint(t1);
  const Vec3 pt2 = getPoint(t2);
  return Vec3().copy(pt2).sub(pt1).normalize();
}

std::vector<Vec3> CurvePath::getPointsPath(int divisions) const {
  std::vector<Vec3> points;
  Vec3 last;
  bool hasLast = false;
  for (std::size_t i = 0; i < curves_.size(); i++) {
    const Curve& curve = *curves_[i];
    // Subset of three's resolution dispatch: LineCurve3 → 1, everything else (ArcCurve3
    // only) → divisions.
    const int resolution = curve.type() == Type::Line ? 1 : divisions;
    const std::vector<Vec3> pts = curve.getPoints(resolution);
    for (std::size_t j = 0; j < pts.size(); j++) {
      const Vec3& point = pts[j];
      // three: if (last && last.equals(point)) continue — Vector3.equals is EXACT ==;
      // "ensures no consecutive points are duplicates".
      if (hasLast && last.x == point.x && last.y == point.y && last.z == point.z) continue;
      points.push_back(point);
      last = point;
      hasLast = true;
    }
  }
  return points;
}

// --------------------------------------------------------------------------------------------
// ArcCurve3 (src/ui/workshop/tubes/ArcCurve3.ts)
// --------------------------------------------------------------------------------------------

ArcCurve3::ArcCurve3(const Vec3& center, const Vec3& u, const Vec3& v, double radius,
                     double angle)
    : center_(center.clone()),
      u_(u.clone().normalize()),
      v_(v.clone().normalize()),
      radius_(radius),
      angle_(angle) {}

Vec3 ArcCurve3::getPoint(double t) const {
  const double a = t * angle_;
  return Vec3()
      .copy(center_)
      .addScaledVector(u_, radius_ * std::cos(a))
      .addScaledVector(v_, radius_ * std::sin(a));
}

double ArcCurve3::getLength() const { return radius_ * angle_; }

Vec3 ArcCurve3::getTangent(double t) const {
  const double a = t * angle_;
  return Vec3()
      .set(0, 0, 0)
      .addScaledVector(u_, -std::sin(a))
      .addScaledVector(v_, std::cos(a));
}

}  // namespace cryo::app::tubes
