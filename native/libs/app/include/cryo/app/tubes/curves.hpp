// ============================================================================================
// cryo/app/tubes/curves.hpp — three.js Curve / LineCurve3 / CurvePath<Vector3> SUBSET
// (N8.0 [F] contract; lane R1 implements src/tubes/curves.cpp).
//
// RECORDED CONTRACT ADDITION: the web imports these from the `three` package (no web source
// file mirrors this header). Only the subset the router actually consumes is reproduced:
//
//   Curve      — getPoint(t) [abstract], getPointAt(u), getLength(), getPoints(divisions),
//                getTangent(t). Base-class semantics (sampled arc-length tables in
//                getPointAt/getLength) are NOT needed: the only concrete curves are
//                LineCurve3 and ArcCurve3, both of which override getLength analytically and
//                are constant-speed (getPointAt ≡ getPoint).
//   LineCurve3 — getPoint(t) = v1.lerp(v2, t); getLength() = v1.distanceTo(v2);
//                getPoints(1) ⇒ [v1, v2].
//   CurvePath  — add(curve); curves() vector access (TubeMesh filters ArcCurve3 arcs);
//                getLength() = Σ sub-curve getLength() IN ADD ORDER (three sums via
//                getCurveLengths(); with analytic per-curve lengths this equals
//                developedLength to float precision — the M11 exactness anchor);
//                getPoints(divisions) — THE ROUTER-FACING SAMPLER (routeSync samples tube
//                centerlines with it): per three.js@0.185.1 CurvePath.getPoints, each
//                sub-curve contributes curve.getPoints(resolution) with resolution = 1 for
//                LineCurve3 and `divisions` otherwise, consecutive duplicate points are
//                skipped (Vector3.equals — EXACT ==, not epsilon), and the final point is
//                appended. R1 MUST verify this against node_modules/three/src/extras/core/
//                CurvePath.js at the pinned 0.185.1 before implementing (fold order and the
//                duplicate rule are golden-relevant through --dump-workshop tube samples).
//
// Ownership: CurvePath owns its children via shared_ptr (the web GC equivalence); RouteGeometry
// copies are shallow — geometry values are immutable once built (buildRoute never mutates a
// returned curve), which the lanes must preserve.
//
// DOUBLE precision throughout (doctrine); f32 only at GPU buffer writes.
// ============================================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "cryo/app/vec_math.hpp"

namespace cryo::app::tubes {

class Curve {
 public:
  virtual ~Curve() = default;

  /// P(t), t ∈ [0,1].
  virtual Vec3 getPoint(double t) const = 0;
  /// Arc-length parametrization. Both concrete curves are constant-speed ⇒ ≡ getPoint.
  virtual Vec3 getPointAt(double u) const { return getPoint(u); }
  virtual double getLength() const = 0;
  /// Unit tangent at t.
  virtual Vec3 getTangent(double t) const = 0;
  /// three.js Curve.getPoints: divisions+1 points at t = i/divisions, i = 0…divisions.
  std::vector<Vec3> getPoints(int divisions) const;
  /// Type tag for the ArcCurve3 filter (mirrors `c instanceof ArcCurve3` / LineCurve3
  /// resolution dispatch without RTTI).
  enum class Type : uint8_t { Line, Arc };
  virtual Type type() const = 0;
};

class LineCurve3 final : public Curve {
 public:
  LineCurve3(const Vec3& v1, const Vec3& v2) : v1_(v1), v2_(v2) {}
  Vec3 getPoint(double t) const override;
  double getLength() const override;
  Vec3 getTangent(double t) const override;
  Type type() const override { return Type::Line; }
  const Vec3& v1() const { return v1_; }
  const Vec3& v2() const { return v2_; }

 private:
  Vec3 v1_;
  Vec3 v2_;
};

class CurvePath final : public Curve {
 public:
  void add(std::shared_ptr<Curve> curve) { curves_.push_back(std::move(curve)); }
  const std::vector<std::shared_ptr<Curve>>& curves() const { return curves_; }

  /// Σ sub-curve getLength() in add order (analytic — see header block).
  double getLength() const override;
  /// three.js CurvePath.getPoints semantics (see header block) — NOT the base Curve rule.
  std::vector<Vec3> getPointsPath(int divisions) const;

  // CurvePath is only consumed through getLength/getPointsPath/curves(); the point-wise
  // Curve interface is implemented for completeness (three maps t by length fraction) but
  // no N8 consumer may rely on it (pinned: tessellation walks curves() directly).
  Vec3 getPoint(double t) const override;
  Vec3 getTangent(double t) const override;
  Type type() const override { return Type::Line; }

 private:
  std::vector<std::shared_ptr<Curve>> curves_;
};

}  // namespace cryo::app::tubes
