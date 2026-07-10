// ============================================================================================
// gizmo_transform_test.cpp — case-for-case transliteration of
// src/ui/workshop/scene/gizmoTransform.test.ts (90 lines), U1a test contract.
//
// One web case is API-shaped and has no native counterpart: "writes into the provided out
// matrix (no allocation)" exercises the optional `out = new Matrix4()` parameter, a JS
// allocation-avoidance affordance; the native matrixFromTransform returns Mat4 by value
// (contract signature), so the case is recorded as N/A here.
//
// toBeCloseTo(v, digits) is vitest semantics: |actual − expected| < 0.5 · 10^−digits.
// ============================================================================================
#include <cmath>
#include <limits>

#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/gizmo_transform.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kPi = 3.141592653589793;

bool closeTo(double actual, double expected, int digits) {
  return std::abs(actual - expected) < 0.5 * std::pow(10.0, -digits);
}

PartTransform T(double x, double y, double z, double rotationY) {
  PartTransform t;
  t.position = {x, y, z};
  t.rotationY = rotationY;
  return t;
}

}  // namespace

int main() {
  // matrixFromTransform: encodes position with no scale.
  {
    const Mat4 m = matrixFromTransform(T(0.6, 0, -0.3, 0));
    Vec3 p;
    Quat q;
    Vec3 s;
    m.decompose(p, q, s);
    check(closeTo(p.x, 0.6, 12), "position x encoded");
    check(closeTo(p.y, 0, 12), "position y encoded");
    check(closeTo(p.z, -0.3, 12), "position z encoded");
    check(closeTo(s.x, 1, 12), "scale x is 1");
    check(closeTo(s.y, 1, 12), "scale y is 1");
    check(closeTo(s.z, 1, 12), "scale z is 1");
  }

  // matrixFromTransform: encodes a pure Y rotation (no X/Z tilt).
  {
    const Mat4 m = matrixFromTransform(T(0, 0, 0, kPi / 3));
    const EulerYXZ e = eulerYXZFromRotationMatrix(m);
    check(closeTo(e.y, kPi / 3, 10), "euler y is the rotation");
    check(closeTo(e.x, 0, 10), "euler x is 0");
    check(closeTo(e.z, 0, 10), "euler z is 0");
  }

  // (web case "writes into the provided out matrix" — N/A, see file header.)

  // transformFromMatrix: round-trips a bench-plane transform.
  {
    const PartTransform original = T(0.42, 0, -0.18, kPi / 4);
    const Mat4 m = matrixFromTransform(original);
    const PartTransform back = transformFromMatrix(m, 0, 0);
    check(closeTo(back.position[0], 0.42, 10), "round-trip x");
    check(closeTo(back.position[1], 0, 12), "round-trip y");
    check(closeTo(back.position[2], -0.18, 10), "round-trip z");
    check(closeTo(back.rotationY, kPi / 4, 10), "round-trip rotationY");
  }

  // transformFromMatrix: pins Y to the bench height even if the matrix carries a Y offset.
  {
    // Simulate a matrix that (wrongly) lifted the part off the bench (web:
    // new Matrix4().makeTranslation(0.5, 0.37, 0.25) — identity + translation).
    Mat4 m;
    m.setPosition(0.5, 0.37, 0.25);
    const PartTransform back = transformFromMatrix(m, 0, 0);
    check(back.position[1] == 0, "y pinned to benchY, not 0.37");
    check(closeTo(back.position[0], 0.5, 12), "x kept");
    check(closeTo(back.position[2], 0.25, 12), "z kept");
  }

  // transformFromMatrix: honours a non-zero bench height.
  {
    Mat4 m;
    m.setPosition(0.1, 0.9, 0.2);
    const PartTransform back = transformFromMatrix(m, 0.05, 0);
    check(back.position[1] == 0.05, "y pinned to non-zero benchY");
  }

  // transformFromMatrix: keeps only the Y component of a tilted rotation.
  {
    // A matrix rotated about X and Y — the gizmo should never produce this, but if it did
    // we must discard the tilt and keep the plane heading.
    Quat q;
    q.setFromEulerYXZ(0.3, kPi / 2, 0);
    Mat4 m;
    m.compose(Vec3(), q, Vec3(1, 1, 1));
    const PartTransform back = transformFromMatrix(m, 0, 0);
    check(closeTo(back.rotationY, kPi / 2, 8), "tilt discarded, heading kept");
  }

  // transformFromMatrix: falls back to previous rotation / bench Y on a non-finite matrix.
  {
    Mat4 m;
    m.elements[12] = std::numeric_limits<double>::quiet_NaN();  // corrupt X translation
    const PartTransform back = transformFromMatrix(m, 0.02, 1.23);
    check(back.position[0] == 0, "NaN X falls back to 0");
    check(back.position[1] == 0.02, "y is benchY");
    check(std::isfinite(back.rotationY), "rotationY stays finite");
  }

  return exitCode();
}
