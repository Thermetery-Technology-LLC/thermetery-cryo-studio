// ============================================================================================
// vec_math_test.cpp — three.js@0.185.1 parity gate for cryo/app/vec_math.hpp (N8.0 [F]).
//
// Every expected array below was generated from the web app's OWN three.js build (node, repo
// root, three@0.185.1 — see the header of vec_math.hpp) at 17 significant digits. The gate
// tolerance is 1e-14 RELATIVE (1e-15 absolute near zero): far tighter than any physical
// meaning, loose enough for the accepted-and-recorded libm ulp divergence between V8 and
// w64devkit libm (doctrine: byte goldens are native self-goldens, cross-side numerics are
// tolerance-gated).
// ============================================================================================
#include <cmath>
#include <string>

#include "cryo/app/vec_math.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

void near(double actual, double expected, const std::string& what) {
  // Absolute floor 5e-15: near-zero matrix entries are pure cancellation garbage whose
  // magnitude is a few ulp of the O(4) camera-distance inputs (1 ulp at 4.0 ≈ 8.9e-16) and
  // differs per libm — e.g. the inverse-view translation-x term (V8 9.5e-16 vs GCC −2e-16).
  const double tol = std::fmax(5e-15, 1e-14 * std::fabs(expected));
  check(std::fabs(actual - expected) <= tol, what,
        "expected " + std::to_string(expected) + " got " + std::to_string(actual));
}

void nearQuat(const Quat& q, const double (&e)[4], const std::string& what) {
  near(q.x, e[0], what + ".x");
  near(q.y, e[1], what + ".y");
  near(q.z, e[2], what + ".z");
  near(q.w, e[3], what + ".w");
}

void nearMat(const Mat4& m, const double (&e)[16], const std::string& what) {
  for (int i = 0; i < 16; ++i) near(m.elements[i], e[i], what + "[" + std::to_string(i) + "]");
}

}  // namespace

int main() {
  // ---- Vector3 basics (self-evident identities; no reference needed) ----
  {
    Vec3 v(1, 2, 3);
    near(v.clone().sub(Vec3(0.5, 0.5, 0.5)).dot(Vec3(1, 1, 1)), 4.5, "sub/dot");
    near(Vec3(3, 4, 0).length(), 5.0, "length");
    near(Vec3(1, 2, 3).distanceTo(Vec3(4, 6, 3)), 5.0, "distanceTo");
    Vec3 c = Vec3().crossVectors(Vec3(1, 0, 0), Vec3(0, 1, 0));
    near(c.z, 1.0, "cross z");
    Vec3 zero;
    zero.normalize();  // three: zero stays zero (divide by || 1)
    near(zero.length(), 0.0, "normalize zero");
    Vec3 asv = Vec3(1, 1, 1).addScaledVector(Vec3(2, 0, -2), 0.5);
    near(asv.x, 2.0, "addScaledVector x");
    near(asv.z, 0.0, "addScaledVector z");
  }

  // ---- Quaternion.setFromEuler YXZ (three.js refs) ----
  {
    const double e1[4] = {0.10582853428747291, 0.35136803548816009, -0.14371374164799117,
                          0.91906865109701708};
    nearQuat(Quat().setFromEulerYXZ(0.3, 0.7, -0.2), e1, "quat euler(0.3,0.7,-0.2)");
    const double e2[4] = {-0.16947800098580706, 0.79907238210840881, 0.49473486332366323,
                          0.29664448477186295};
    nearQuat(Quat().setFromEulerYXZ(-1.1, 2.4, 0.05), e2, "quat euler(-1.1,2.4,0.05)");
    const double e3[4] = {0.0, 0.57859091417350750, 0.0, 0.81561789707918064};
    nearQuat(Quat().setFromEulerYXZ(0, 1.234, 0), e3, "quat euler(0,1.234,0)");
    const double e4[4] = {0.47314678925581499, -0.52548274549875873, 0.52548274549875873,
                          0.47314678925581510};
    nearQuat(Quat().setFromEulerYXZ(1.5707963267948966, -1.0471975511965976, 0.6283185307179586),
             e4, "quat euler(pi/2,-pi/3,pi/5)");
  }

  // ---- Matrix4.compose (three.js refs, column-major) ----
  const double mA[16] = {0.62160996827066439, 0.0, -0.78332690962748341, 0.0,
                         0.0, 1.0, 0.0, 0.0,
                         0.78332690962748341, 0.0, 0.62160996827066439, 0.0,
                         0.59999999999999998, 0.0, 1.2000000000000000, 1.0};
  const double mB[16] = {-0.21758207451077971, 0.55338721660408652, 0.80400287894432743, 0.0,
                         -0.089851088705930782, 0.80888385167502530, -0.58106255804150253, 0.0,
                         -0.97189753714573435, -0.19866933079506119, -0.12627618259789997, 0.0,
                         -0.29999999999999999, 0.14999999999999999, 0.40000000000000002, 1.0};
  {
    Mat4 a;
    a.compose(Vec3(0.6, 0, 1.2), Quat().setFromEulerYXZ(0, 0.9, 0), Vec3(1, 1, 1));
    nearMat(a, mA, "compose A");
    Mat4 b;
    b.compose(Vec3(-0.3, 0.15, 0.4), Quat().setFromEulerYXZ(0.2, -1.7, 0.6), Vec3(1, 1, 1));
    nearMat(b, mB, "compose B");
  }

  // ---- decompose + Euler YXZ round trip (three.js refs: pos, eulerYXZ, scale) ----
  {
    const double rtA[9] = {0.59999999999999998, 0.0, 1.2000000000000000,
                           0.0, 0.90000000000000002, 0.0,
                           1.0, 1.0, 1.0};
    const double rtB[9] = {-0.29999999999999999, 0.14999999999999999, 0.40000000000000002,
                           0.20000000000000001, -1.6999999999999997, 0.59999999999999964,
                           0.99999999999999978, 1.0, 0.99999999999999978};
    const double* rts[2] = {rtA, rtB};
    const double* mats[2] = {mA, mB};
    for (int k = 0; k < 2; ++k) {
      Mat4 m;
      for (int i = 0; i < 16; ++i) m.elements[i] = mats[k][i];
      Vec3 p, s;
      Quat q;
      m.decompose(p, q, s);
      const EulerYXZ e = eulerYXZFromQuaternion(q);
      const std::string tag = k == 0 ? "rt A" : "rt B";
      near(p.x, rts[k][0], tag + " pos.x");
      near(p.y, rts[k][1], tag + " pos.y");
      near(p.z, rts[k][2], tag + " pos.z");
      near(e.x, rts[k][3], tag + " euler.x");
      near(e.y, rts[k][4], tag + " euler.y");
      near(e.z, rts[k][5], tag + " euler.z");
      near(s.x, rts[k][6], tag + " scale.x");
      near(s.y, rts[k][7], tag + " scale.y");
      near(s.z, rts[k][8], tag + " scale.z");
    }
  }

  // ---- lookAt basis (three.js ref; the workshop default camera pose) ----
  {
    const double e[16] = {0.73480344462748803, 0.0, -0.67828010273306594, 0.0,
                          -0.30069662814668824, 0.89636232961822304, -0.32575468049224554, 0.0,
                          0.60798473301949840, 0.44332220116005089, 0.65865012743778995, 0.0,
                          0.0, 0.0, 0.0, 1.0};
    Mat4 m;
    m.lookAt(Vec3(2.4, 1.9, 2.6), Vec3(0, 0.15, 0), Vec3(0, 1, 0));
    nearMat(m, e, "lookAt");
  }

  // ---- PerspectiveCamera projection (fov 45, near 0.05, far 100; three.js refs) ----
  {
    const double e169[16] = {1.3579951288348662, 0, 0, 0,
                             0, 2.4142135623730954, 0, 0,
                             0, 0, -1.0010005002501250, -1.0,
                             0, 0, -0.10005002501250625, 0};
    nearMat(perspectiveProjection(45, 16.0 / 9.0, 0.05, 100), e169, "proj 16:9");
    const double e15[16] = {1.6094757082487301, 0, 0, 0,
                            0, 2.4142135623730954, 0, 0,
                            0, 0, -1.0010005002501250, -1.0,
                            0, 0, -0.10005002501250625, 0};
    nearMat(perspectiveProjection(45, 1.5, 0.05, 100), e15, "proj 1.5");
  }

  // ---- camera matrixWorld + matrixWorldInverse for the default pose (three.js refs) ----
  {
    const double world[16] = {0.73480344462748781, 0.0, -0.67828010273306605, 0.0,
                              -0.30069662814668824, 0.89636232961822271, -0.32575468049224549, 0.0,
                              0.60798473301949851, 0.44332220116005089, 0.65865012743778972, 0.0,
                              2.3999999999999999, 1.8999999999999999, 2.6000000000000001, 1.0};
    const double inv[16] = {0.73480344462748770, -0.30069662814668824, 0.60798473301949840, 0.0,
                            -2.7755575615628907e-17, 0.89636232961822260, 0.44332220116005083, 0.0,
                            -0.67828010273306583, -0.32575468049224543, 0.65865012743778961, 0.0,
                            9.5409791178724370e-16, -0.13445434944273316, -4.0139658727891456, 1.0};
    const Vec3 eye(2.4, 1.9, 2.6);
    const Vec3 target(0, 0.15, 0);
    nearMat(cameraWorldMatrix(eye, target), world, "camera world");
    // Absolute-only compare for the inverse's near-zero terms (1e-16-scale garbage differs
    // per libm; the 1e-15 absolute floor in near() covers exactly this).
    nearMat(cameraViewMatrix(eye, target), inv, "camera view");
  }

  // ---- invert() sanity: M × M⁻¹ = I ----
  {
    Mat4 m;
    for (int i = 0; i < 16; ++i) m.elements[i] = mB[i];
    Mat4 mi = m.clone().invert();
    Mat4 prod;
    prod.multiplyMatrices(m, mi);
    for (int i = 0; i < 16; ++i) {
      const double expect = (i % 5 == 0) ? 1.0 : 0.0;
      near(prod.elements[i], expect, "M*Minv[" + std::to_string(i) + "]");
    }
  }

  // ---- transformPoint / transformDirection / applyMatrix4 ----
  {
    Mat4 m;
    for (int i = 0; i < 16; ++i) m.elements[i] = mA[i];
    // compose A is a pure Y-rotation (0.9) + translation [0.6, 0, 1.2]:
    // rotateY(0.9) of (1,0,0) = (cos0.9, 0, -sin0.9), + translation.
    const Vec3 p = transformPoint(m, Vec3(1, 0, 0));
    near(p.x, std::cos(0.9) + 0.6, "transformPoint x");
    near(p.y, 0.0, "transformPoint y");
    near(p.z, -std::sin(0.9) + 1.2, "transformPoint z");
    const Vec3 d = transformDirection(m, Vec3(1, 0, 0));
    near(d.x, std::cos(0.9), "transformDirection x");
    near(d.z, -std::sin(0.9), "transformDirection z");
    // applyMatrix4 on an affine matrix (w = 1) must agree with transformPoint.
    const Vec3 ap = applyMatrix4(Vec3(1, 0, 0), m);
    near(ap.x, p.x, "applyMatrix4 affine x");
    near(ap.z, p.z, "applyMatrix4 affine z");
  }

  return exitCode();
}
