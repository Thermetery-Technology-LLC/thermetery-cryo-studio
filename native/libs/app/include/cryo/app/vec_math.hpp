// ============================================================================================
// cryo/app/vec_math.hpp — DOUBLE-precision transliteration of the three.js@0.185.1 math
// subset the Workshop 3D port consumes (N8.0 [F] contract + implementation).
//
// [F]-ONLY CONTRACT FILE (E3/N8.0). Header-only, fully implemented here so every N8 lane
// builds on one identical math kernel; port modules must not edit it.
//
// Binding doctrine (PLAN Phase E): the CPU router/store/scene port is a DOUBLE-precision 1:1
// transliteration of the web sources; "f32" applies to shaders/GPU buffers only (use the
// toFloat* adapters at the buffer boundary, never upstream). Method SEMANTICS mirror three.js
// verbatim — mutating, chainable (`v.sub(a).divideScalar(k)`), `clone()` for copies — so lane
// code transliterates statement-for-statement without re-bracketing. Algorithms are lifted
// from node_modules/three/src/math/{Vector3,Quaternion,Euler,Matrix4}.js at the pinned web
// version 0.185.1; byte-accurate reference values generated from that exact build are gated
// by tests/vec_math_test.cpp (app::vec_math).
//
// Scope: Vector3 op subset · Quaternion (EulerYXZ ↔ quat ↔ rotation-matrix) · Matrix4
// column-major (compose/decompose/lookAt/makePerspective/multiply/invert) · the
// PerspectiveCamera fov→frustum mapping. Euler order is ALWAYS 'YXZ' (the workshop's part
// transforms and camera use nothing else); no other order is implemented.
//
// Strict SI: meters, radians. No ImGui, no Vulkan, no JSON — pure math, ctest-able headless.
// ============================================================================================
#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// Vec3 — three.js Vector3 subset (mutating, chainable; clone() copies)
// --------------------------------------------------------------------------------------------

struct Vec3 {
  double x{0};
  double y{0};
  double z{0};

  constexpr Vec3() = default;
  constexpr Vec3(double x_, double y_, double z_) : x(x_), y(y_), z(z_) {}

  Vec3 clone() const { return *this; }
  Vec3& copy(const Vec3& v) { x = v.x; y = v.y; z = v.z; return *this; }
  Vec3& set(double x_, double y_, double z_) { x = x_; y = y_; z = z_; return *this; }

  Vec3& add(const Vec3& v) { x += v.x; y += v.y; z += v.z; return *this; }
  Vec3& sub(const Vec3& v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
  Vec3& multiplyScalar(double s) { x *= s; y *= s; z *= s; return *this; }
  Vec3& divideScalar(double s) { return multiplyScalar(1.0 / s); }
  /// three.js Vector3.addScaledVector(v, s).
  Vec3& addScaledVector(const Vec3& v, double s) { x += v.x * s; y += v.y * s; z += v.z * s; return *this; }

  double dot(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
  double lengthSq() const { return x * x + y * y + z * z; }
  double length() const { return std::sqrt(lengthSq()); }
  double distanceTo(const Vec3& v) const { return std::sqrt(distanceToSquared(v)); }
  double distanceToSquared(const Vec3& v) const {
    const double dx = x - v.x, dy = y - v.y, dz = z - v.z;
    return dx * dx + dy * dy + dz * dz;
  }

  /// three.js Vector3.normalize(): divideScalar(length() || 1) — zero vector stays zero.
  Vec3& normalize() {
    double l = length();
    if (l == 0.0) l = 1.0;
    return divideScalar(l);
  }

  /// three.js Vector3.crossVectors(a, b) semantics, into *this.
  Vec3& crossVectors(const Vec3& a, const Vec3& b) {
    const double ax = a.x, ay = a.y, az = a.z;
    const double bx = b.x, by = b.y, bz = b.z;
    x = ay * bz - az * by;
    y = az * bx - ax * bz;
    z = ax * by - ay * bx;
    return *this;
  }
  Vec3& cross(const Vec3& v) { return crossVectors(*this, v); }

  Vec3& lerp(const Vec3& v, double alpha) {
    x += (v.x - x) * alpha;
    y += (v.y - y) * alpha;
    z += (v.z - z) * alpha;
    return *this;
  }
};

// --------------------------------------------------------------------------------------------
// Quat — three.js Quaternion subset (YXZ Euler in/out + rotation-matrix conversions)
// --------------------------------------------------------------------------------------------

struct Mat4;  // fwd

struct Quat {
  double x{0};
  double y{0};
  double z{0};
  double w{1};

  Quat clone() const { return *this; }

  /// three.js Quaternion.setFromEuler for order 'YXZ' (the only order the workshop uses:
  /// PartTransform rotationY and the gizmo's Euler(0, ry, 0, 'YXZ')).
  Quat& setFromEulerYXZ(double ex, double ey, double ez) {
    const double c1 = std::cos(ex / 2), c2 = std::cos(ey / 2), c3 = std::cos(ez / 2);
    const double s1 = std::sin(ex / 2), s2 = std::sin(ey / 2), s3 = std::sin(ez / 2);
    // three.js Quaternion.js case 'YXZ':
    x = s1 * c2 * c3 + c1 * s2 * s3;
    y = c1 * s2 * c3 - s1 * c2 * s3;
    z = c1 * c2 * s3 - s1 * s2 * c3;
    w = c1 * c2 * c3 + s1 * s2 * s3;
    return *this;
  }

  /// three.js Quaternion.setFromRotationMatrix (m assumed unscaled pure rotation).
  Quat& setFromRotationMatrix(const Mat4& m);
};

// --------------------------------------------------------------------------------------------
// EulerYXZ — the (x, y, z) angles of a 'YXZ' Euler (three.js Euler with order fixed)
// --------------------------------------------------------------------------------------------

struct EulerYXZ {
  double x{0};
  double y{0};
  double z{0};
};

// --------------------------------------------------------------------------------------------
// Mat4 — three.js Matrix4: elements[16] COLUMN-MAJOR (te[0]=m11 te[1]=m21 … te[12]=tx)
// --------------------------------------------------------------------------------------------

struct Mat4 {
  /// Column-major, identical to three.js Matrix4.elements layout.
  std::array<double, 16> elements{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

  Mat4 clone() const { return *this; }
  Mat4& copy(const Mat4& m) { elements = m.elements; return *this; }
  Mat4& identity() {
    elements = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    return *this;
  }

  Mat4& setPosition(double x, double y, double z) {
    elements[12] = x; elements[13] = y; elements[14] = z;
    return *this;
  }
  Mat4& setPosition(const Vec3& v) { return setPosition(v.x, v.y, v.z); }

  /// three.js Matrix4.compose(position, quaternion, scale) — verbatim element formulas.
  Mat4& compose(const Vec3& position, const Quat& q, const Vec3& scale) {
    auto& te = elements;
    const double x = q.x, y = q.y, z = q.z, w = q.w;
    const double x2 = x + x, y2 = y + y, z2 = z + z;
    const double xx = x * x2, xy = x * y2, xz = x * z2;
    const double yy = y * y2, yz = y * z2, zz = z * z2;
    const double wx = w * x2, wy = w * y2, wz = w * z2;
    const double sx = scale.x, sy = scale.y, sz = scale.z;

    te[0] = (1 - (yy + zz)) * sx;
    te[1] = (xy + wz) * sx;
    te[2] = (xz - wy) * sx;
    te[3] = 0;
    te[4] = (xy - wz) * sy;
    te[5] = (1 - (xx + zz)) * sy;
    te[6] = (yz + wx) * sy;
    te[7] = 0;
    te[8] = (xz + wy) * sz;
    te[9] = (yz - wx) * sz;
    te[10] = (1 - (xx + yy)) * sz;
    te[11] = 0;
    te[12] = position.x;
    te[13] = position.y;
    te[14] = position.z;
    te[15] = 1;
    return *this;
  }

  double determinant() const {
    const auto& te = elements;
    const double n11 = te[0], n21 = te[1], n31 = te[2], n41 = te[3];
    const double n12 = te[4], n22 = te[5], n32 = te[6], n42 = te[7];
    const double n13 = te[8], n23 = te[9], n33 = te[10], n43 = te[11];
    const double n14 = te[12], n24 = te[13], n34 = te[14], n44 = te[15];
    // three.js Matrix4.determinant() (cofactor expansion, verbatim grouping).
    return (
        n41 * (+n14 * n23 * n32 - n13 * n24 * n32 - n14 * n22 * n33 + n12 * n24 * n33 +
               n13 * n22 * n34 - n12 * n23 * n34) +
        n42 * (+n11 * n23 * n34 - n11 * n24 * n33 + n14 * n21 * n33 - n13 * n21 * n34 +
               n13 * n24 * n31 - n14 * n23 * n31) +
        n43 * (+n11 * n24 * n32 - n11 * n22 * n34 - n14 * n21 * n32 + n12 * n21 * n34 +
               n14 * n22 * n31 - n12 * n24 * n31) +
        n44 * (-n13 * n22 * n31 - n11 * n23 * n32 + n11 * n22 * n33 + n13 * n21 * n32 -
               n12 * n21 * n33 + n12 * n23 * n31));
  }

  /// three.js Matrix4.decompose(position, quaternion, scale). Handles negative determinant
  /// exactly like three (sx negated); the workshop only ever produces unit scale, but the
  /// gizmo sanitization path (transformFromMatrix) relies on this being total.
  void decompose(Vec3& position, Quat& quaternion, Vec3& scale) const;

  /// three.js Matrix4.multiplyMatrices(a, b) — *this = a × b.
  Mat4& multiplyMatrices(const Mat4& a, const Mat4& b) {
    const auto& ae = a.elements;
    const auto& be = b.elements;
    auto& te = elements;
    const double a11 = ae[0], a12 = ae[4], a13 = ae[8], a14 = ae[12];
    const double a21 = ae[1], a22 = ae[5], a23 = ae[9], a24 = ae[13];
    const double a31 = ae[2], a32 = ae[6], a33 = ae[10], a34 = ae[14];
    const double a41 = ae[3], a42 = ae[7], a43 = ae[11], a44 = ae[15];
    const double b11 = be[0], b12 = be[4], b13 = be[8], b14 = be[12];
    const double b21 = be[1], b22 = be[5], b23 = be[9], b24 = be[13];
    const double b31 = be[2], b32 = be[6], b33 = be[10], b34 = be[14];
    const double b41 = be[3], b42 = be[7], b43 = be[11], b44 = be[15];

    te[0] = a11 * b11 + a12 * b21 + a13 * b31 + a14 * b41;
    te[4] = a11 * b12 + a12 * b22 + a13 * b32 + a14 * b42;
    te[8] = a11 * b13 + a12 * b23 + a13 * b33 + a14 * b43;
    te[12] = a11 * b14 + a12 * b24 + a13 * b34 + a14 * b44;
    te[1] = a21 * b11 + a22 * b21 + a23 * b31 + a24 * b41;
    te[5] = a21 * b12 + a22 * b22 + a23 * b32 + a24 * b42;
    te[9] = a21 * b13 + a22 * b23 + a23 * b33 + a24 * b43;
    te[13] = a21 * b14 + a22 * b24 + a23 * b34 + a24 * b44;
    te[2] = a31 * b11 + a32 * b21 + a33 * b31 + a34 * b41;
    te[6] = a31 * b12 + a32 * b22 + a33 * b32 + a34 * b42;
    te[10] = a31 * b13 + a32 * b23 + a33 * b33 + a34 * b43;
    te[14] = a31 * b14 + a32 * b24 + a33 * b34 + a34 * b44;
    te[3] = a41 * b11 + a42 * b21 + a43 * b31 + a44 * b41;
    te[7] = a41 * b12 + a42 * b22 + a43 * b32 + a44 * b42;
    te[11] = a41 * b13 + a42 * b23 + a43 * b33 + a44 * b43;
    te[15] = a41 * b14 + a42 * b24 + a43 * b34 + a44 * b44;
    return *this;
  }
  Mat4& multiply(const Mat4& m) { return multiplyMatrices(*this, m); }
  Mat4& premultiply(const Mat4& m) { return multiplyMatrices(m, *this); }

  /// three.js Matrix4.invert() — full analytic inverse; singular → all-zero matrix (three
  /// semantics, no throw).
  Mat4& invert();

  /// three.js Matrix4.lookAt(eye, target, up): rotation-only view BASIS (position untouched)
  /// with the exact three.js degenerate-axis fallbacks. Camera matrixWorld = lookAt basis +
  /// setPosition(eye); the view matrix is its inverse (see viewMatrix helper below).
  Mat4& lookAt(const Vec3& eye, const Vec3& target, const Vec3& up) {
    auto& te = elements;
    Vec3 z_ = eye.clone().sub(target);
    if (z_.lengthSq() == 0.0) z_.z = 1;  // eye and target in the same position
    z_.normalize();
    Vec3 x_ = Vec3().crossVectors(up, z_);
    if (x_.lengthSq() == 0.0) {
      // up and z are parallel
      if (std::abs(up.z) == 1.0) z_.x += 0.0001;
      else z_.z += 0.0001;
      z_.normalize();
      x_.crossVectors(up, z_);
    }
    x_.normalize();
    Vec3 y_ = Vec3().crossVectors(z_, x_);
    te[0] = x_.x; te[4] = y_.x; te[8] = z_.x;
    te[1] = x_.y; te[5] = y_.y; te[9] = z_.y;
    te[2] = x_.z; te[6] = y_.z; te[10] = z_.z;
    return *this;
  }

  /// three.js Matrix4.makePerspective(left, right, top, bottom, near, far) — WebGL
  /// convention (z ∈ [-1, 1]). The Vulkan renderer adapts clip space AT THE GPU BOUNDARY
  /// (Y flip + depth remap in the pipeline/viewport, never here): CPU-side dumps and picking
  /// must reproduce the web numbers bit-for-bit.
  Mat4& makePerspective(double left, double right, double top, double bottom, double near_,
                        double far_) {
    auto& te = elements;
    const double x = 2 * near_ / (right - left);
    const double y = 2 * near_ / (top - bottom);
    const double a = (right + left) / (right - left);
    const double b = (top + bottom) / (top - bottom);
    const double c = -(far_ + near_) / (far_ - near_);
    const double d = (-2 * far_ * near_) / (far_ - near_);
    te[0] = x; te[4] = 0; te[8] = a;  te[12] = 0;
    te[1] = 0; te[5] = y; te[9] = b;  te[13] = 0;
    te[2] = 0; te[6] = 0; te[10] = c; te[14] = d;
    te[3] = 0; te[7] = 0; te[11] = -1; te[15] = 0;
    return *this;
  }
};

// --------------------------------------------------------------------------------------------
// Out-of-line pieces (need complete Mat4)
// --------------------------------------------------------------------------------------------

inline Quat& Quat::setFromRotationMatrix(const Mat4& m) {
  // three.js Quaternion.setFromRotationMatrix — trace method, verbatim branches.
  const auto& te = m.elements;
  const double m11 = te[0], m12 = te[4], m13 = te[8];
  const double m21 = te[1], m22 = te[5], m23 = te[9];
  const double m31 = te[2], m32 = te[6], m33 = te[10];
  const double trace = m11 + m22 + m33;
  if (trace > 0) {
    const double s = 0.5 / std::sqrt(trace + 1.0);
    w = 0.25 / s;
    x = (m32 - m23) * s;
    y = (m13 - m31) * s;
    z = (m21 - m12) * s;
  } else if (m11 > m22 && m11 > m33) {
    const double s = 2.0 * std::sqrt(1.0 + m11 - m22 - m33);
    w = (m32 - m23) / s;
    x = 0.25 * s;
    y = (m12 + m21) / s;
    z = (m13 + m31) / s;
  } else if (m22 > m33) {
    const double s = 2.0 * std::sqrt(1.0 + m22 - m11 - m33);
    w = (m13 - m31) / s;
    x = (m12 + m21) / s;
    y = 0.25 * s;
    z = (m23 + m32) / s;
  } else {
    const double s = 2.0 * std::sqrt(1.0 + m33 - m11 - m22);
    w = (m21 - m12) / s;
    x = (m13 + m31) / s;
    y = (m23 + m32) / s;
    z = 0.25 * s;
  }
  return *this;
}

inline void Mat4::decompose(Vec3& position, Quat& quaternion, Vec3& scale) const {
  // three.js Matrix4.decompose, verbatim (including the det<0 sx negation).
  const auto& te = elements;
  double sx = Vec3(te[0], te[1], te[2]).length();
  const double sy = Vec3(te[4], te[5], te[6]).length();
  const double sz = Vec3(te[8], te[9], te[10]).length();
  if (determinant() < 0) sx = -sx;

  position.x = te[12];
  position.y = te[13];
  position.z = te[14];

  Mat4 m1 = *this;
  const double invSX = 1.0 / sx;
  const double invSY = 1.0 / sy;
  const double invSZ = 1.0 / sz;
  m1.elements[0] *= invSX; m1.elements[1] *= invSX; m1.elements[2] *= invSX;
  m1.elements[4] *= invSY; m1.elements[5] *= invSY; m1.elements[6] *= invSY;
  m1.elements[8] *= invSZ; m1.elements[9] *= invSZ; m1.elements[10] *= invSZ;
  quaternion.setFromRotationMatrix(m1);

  scale.x = sx;
  scale.y = sy;
  scale.z = sz;
}

inline Mat4& Mat4::invert() {
  // three.js Matrix4.invert (analytic cofactor inverse; det == 0 → zero matrix).
  auto& te = elements;
  const double n11 = te[0], n21 = te[1], n31 = te[2], n41 = te[3];
  const double n12 = te[4], n22 = te[5], n32 = te[6], n42 = te[7];
  const double n13 = te[8], n23 = te[9], n33 = te[10], n43 = te[11];
  const double n14 = te[12], n24 = te[13], n34 = te[14], n44 = te[15];

  const double t11 = n23 * n34 * n42 - n24 * n33 * n42 + n24 * n32 * n43 - n22 * n34 * n43 -
                     n23 * n32 * n44 + n22 * n33 * n44;
  const double t12 = n14 * n33 * n42 - n13 * n34 * n42 - n14 * n32 * n43 + n12 * n34 * n43 +
                     n13 * n32 * n44 - n12 * n33 * n44;
  const double t13 = n13 * n24 * n42 - n14 * n23 * n42 + n14 * n22 * n43 - n12 * n24 * n43 -
                     n13 * n22 * n44 + n12 * n23 * n44;
  const double t14 = n14 * n23 * n32 - n13 * n24 * n32 - n14 * n22 * n33 + n12 * n24 * n33 +
                     n13 * n22 * n34 - n12 * n23 * n34;

  const double det = n11 * t11 + n21 * t12 + n31 * t13 + n41 * t14;
  if (det == 0) {
    elements = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    return *this;
  }
  const double detInv = 1.0 / det;

  te[0] = t11 * detInv;
  te[1] = (n24 * n33 * n41 - n23 * n34 * n41 - n24 * n31 * n43 + n21 * n34 * n43 +
           n23 * n31 * n44 - n21 * n33 * n44) * detInv;
  te[2] = (n22 * n34 * n41 - n24 * n32 * n41 + n24 * n31 * n42 - n21 * n34 * n42 -
           n22 * n31 * n44 + n21 * n32 * n44) * detInv;
  te[3] = (n23 * n32 * n41 - n22 * n33 * n41 - n23 * n31 * n42 + n21 * n33 * n42 +
           n22 * n31 * n43 - n21 * n32 * n43) * detInv;

  te[4] = t12 * detInv;
  te[5] = (n13 * n34 * n41 - n14 * n33 * n41 + n14 * n31 * n43 - n11 * n34 * n43 -
           n13 * n31 * n44 + n11 * n33 * n44) * detInv;
  te[6] = (n14 * n32 * n41 - n12 * n34 * n41 - n14 * n31 * n42 + n11 * n34 * n42 +
           n12 * n31 * n44 - n11 * n32 * n44) * detInv;
  te[7] = (n12 * n33 * n41 - n13 * n32 * n41 + n13 * n31 * n42 - n11 * n33 * n42 -
           n12 * n31 * n43 + n11 * n32 * n43) * detInv;

  te[8] = t13 * detInv;
  te[9] = (n14 * n23 * n41 - n13 * n24 * n41 - n14 * n21 * n43 + n11 * n24 * n43 +
           n13 * n21 * n44 - n11 * n23 * n44) * detInv;
  te[10] = (n12 * n24 * n41 - n14 * n22 * n41 + n14 * n21 * n42 - n11 * n24 * n42 -
            n12 * n21 * n44 + n11 * n22 * n44) * detInv;
  te[11] = (n13 * n22 * n41 - n12 * n23 * n41 - n13 * n21 * n42 + n11 * n23 * n42 +
            n12 * n21 * n43 - n11 * n22 * n43) * detInv;

  te[12] = t14 * detInv;
  te[13] = (n13 * n24 * n31 - n14 * n23 * n31 + n14 * n21 * n33 - n11 * n24 * n33 -
            n13 * n21 * n34 + n11 * n23 * n34) * detInv;
  te[14] = (n14 * n22 * n31 - n12 * n24 * n31 - n14 * n21 * n32 + n11 * n24 * n32 +
            n12 * n21 * n34 - n11 * n22 * n34) * detInv;
  te[15] = (n12 * n23 * n31 - n13 * n22 * n31 + n13 * n21 * n32 - n11 * n23 * n32 -
            n12 * n21 * n33 + n11 * n22 * n33) * detInv;
  return *this;
}

// --------------------------------------------------------------------------------------------
// Free helpers (the exact compositions the workshop consumes)
// --------------------------------------------------------------------------------------------

/// three.js Euler.setFromRotationMatrix(m, 'YXZ') — assumes unscaled pure rotation upper 3×3.
inline EulerYXZ eulerYXZFromRotationMatrix(const Mat4& m) {
  const auto& te = m.elements;
  const double m11 = te[0], m13 = te[8];
  const double m21 = te[1], m22 = te[5], m23 = te[9];
  const double m31 = te[2], m33 = te[10];
  EulerYXZ e;
  const double clamped = std::fmax(-1.0, std::fmin(1.0, m23));
  e.x = std::asin(-clamped);
  if (std::abs(m23) < 0.9999999) {
    e.y = std::atan2(m13, m33);
    e.z = std::atan2(m21, m22);
  } else {
    e.y = std::atan2(-m31, m11);
    e.z = 0;
  }
  return e;
}

/// three.js Euler.setFromQuaternion(q, 'YXZ'): builds the rotation matrix then extracts.
inline EulerYXZ eulerYXZFromQuaternion(const Quat& q) {
  Mat4 m;
  m.compose(Vec3(), q, Vec3(1, 1, 1));
  return eulerYXZFromRotationMatrix(m);
}

/// v' = M × [v, 1] with perspective divide OMITTED (affine use only — part/anchor transforms).
inline Vec3 transformPoint(const Mat4& m, const Vec3& v) {
  const auto& e = m.elements;
  return Vec3(e[0] * v.x + e[4] * v.y + e[8] * v.z + e[12],
              e[1] * v.x + e[5] * v.y + e[9] * v.z + e[13],
              e[2] * v.x + e[6] * v.y + e[10] * v.z + e[14]);
}

/// three.js Vector3.applyMatrix4 (WITH perspective divide) — projection use (dump/pick NDC).
inline Vec3 applyMatrix4(const Vec3& v, const Mat4& m) {
  const auto& e = m.elements;
  const double w = 1.0 / (e[3] * v.x + e[7] * v.y + e[11] * v.z + e[15]);
  return Vec3((e[0] * v.x + e[4] * v.y + e[8] * v.z + e[12]) * w,
              (e[1] * v.x + e[5] * v.y + e[9] * v.z + e[13]) * w,
              (e[2] * v.x + e[6] * v.y + e[10] * v.z + e[14]) * w);
}

/// three.js Vector3.transformDirection: upper-3×3 multiply + normalize.
inline Vec3 transformDirection(const Mat4& m, const Vec3& v) {
  const auto& e = m.elements;
  return Vec3(e[0] * v.x + e[4] * v.y + e[8] * v.z,
              e[1] * v.x + e[5] * v.y + e[9] * v.z,
              e[2] * v.x + e[6] * v.y + e[10] * v.z)
      .normalize();
}

/// Camera matrixWorld for an eye/target/up pose (three.js Object3D.lookAt on a camera:
/// lookAt basis + position). up is +Y unless a preset says otherwise.
inline Mat4 cameraWorldMatrix(const Vec3& eye, const Vec3& target,
                              const Vec3& up = Vec3(0, 1, 0)) {
  Mat4 m;
  m.lookAt(eye, target, up);
  m.setPosition(eye);
  return m;
}

/// Camera view matrix = matrixWorldInverse (three.js updateMatrixWorld → inverse).
inline Mat4 cameraViewMatrix(const Vec3& eye, const Vec3& target,
                             const Vec3& up = Vec3(0, 1, 0)) {
  Mat4 m = cameraWorldMatrix(eye, target, up);
  return m.invert();
}

/// three.js PerspectiveCamera.updateProjectionMatrix() for fov (DEGREES, three convention),
/// aspect, near, far — zoom 1, no view offset, no film offset.
inline Mat4 perspectiveProjection(double fovDeg, double aspect, double near_, double far_) {
  constexpr double kDeg2Rad = 3.141592653589793238462643383279502884 / 180.0;
  const double top = near_ * std::tan(kDeg2Rad * 0.5 * fovDeg);
  const double height = 2 * top;
  const double width = aspect * height;
  const double left = -0.5 * width;
  Mat4 m;
  return m.makePerspective(left, left + width, top, top - height, near_, far_);
}

// --------------------------------------------------------------------------------------------
// f32 boundary adapters (GPU buffers/shaders ONLY — never use upstream of the buffer write)
// --------------------------------------------------------------------------------------------

inline std::array<float, 16> toFloat(const Mat4& m) {
  std::array<float, 16> out{};
  for (std::size_t i = 0; i < 16; ++i) out[i] = static_cast<float>(m.elements[i]);
  return out;
}

inline std::array<float, 3> toFloat(const Vec3& v) {
  return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)};
}

}  // namespace cryo::app
