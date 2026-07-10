// ============================================================================================
// curves_test.cpp — three.js@0.185.1 parity gate for tubes/curves.cpp (R1): LineCurve3,
// ArcCurve3, CurvePath getLength/getPointsPath, and the non-consumer CurvePath
// getPoint/getTangent completeness surface.
//
// REFERENCE METHOD (contract requirement — stated here): the getPointsPath semantics
// (per-curve resolution with LineCurve3 → 1, consecutive-duplicate skip via EXACT Vector3
// equality, final-point append) were verified by reading node_modules/three/src/extras/core/
// CurvePath.js at the pinned 0.185.1, AND every expected value below was generated via node
// (repo-root node_modules junction) from that exact three build, using a verbatim JS mirror
// of src/ui/workshop/tubes/ArcCurve3.ts for the arc, printed at 17 significant digits.
//
// Tolerances follow the vec_math_test.cpp doctrine: trig-dependent values gate at 1e-14
// RELATIVE with a 5e-15 absolute floor (accepted V8 ↔ w64devkit libm ulp divergence);
// pure-IEEE-arithmetic values (line lerps, duplicate-skip outcomes, analytic lengths) are
// EXACT-equality checked — they are deterministic across both sides. The CurvePath
// getPoint/getTangent length-fraction values gate at 1e-12 ABSOLUTE instead: the web maps t
// through SAMPLED LineCurve3 lengths (three's LineCurve3 inherits the base 200-division chord
// sum) while the contract pins analytic lengths, so the mapping seam wobbles by ~1e-14 —
// recorded lane deviation, non-consumer surface per the contract.
// ============================================================================================
#include <cmath>
#include <cstdint>  // must precede curves.hpp: the [F] header names uint8_t without it
#include <memory>
#include <string>
#include <vector>

#include "cryo/app/tubes/ArcCurve3.hpp"
#include "cryo/app/tubes/curves.hpp"
#include "golden.hpp"

using namespace cryo::app::tubes;
using cryo::app::Vec3;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// JS Math.PI bit pattern (repo convention, e.g. primitives.cpp).
constexpr double kPi = 3.141592653589793;

void near(double actual, double expected, const std::string& what) {
  const double tol = std::fmax(5e-15, 1e-14 * std::fabs(expected));
  check(std::fabs(actual - expected) <= tol, what,
        "expected " + std::to_string(expected) + " got " + std::to_string(actual));
}

void nearVec(const Vec3& v, double ex, double ey, double ez, const std::string& what) {
  near(v.x, ex, what + ".x");
  near(v.y, ey, what + ".y");
  near(v.z, ez, what + ".z");
}

// Length-fraction-mapped CurvePath values (see header block for the 1e-12 rationale).
void nearLoose(double actual, double expected, const std::string& what) {
  check(std::fabs(actual - expected) <= 1e-12, what,
        "expected " + std::to_string(expected) + " got " + std::to_string(actual));
}

void nearLooseVec(const Vec3& v, double ex, double ey, double ez, const std::string& what) {
  nearLoose(v.x, ex, what + ".x");
  nearLoose(v.y, ey, what + ".y");
  nearLoose(v.z, ez, what + ".z");
}

void exactVec(const Vec3& v, double ex, double ey, double ez, const std::string& what) {
  check(v.x == ex && v.y == ey && v.z == ez, what,
        "expected (" + std::to_string(ex) + ", " + std::to_string(ey) + ", " +
            std::to_string(ez) + ") got (" + std::to_string(v.x) + ", " + std::to_string(v.y) +
            ", " + std::to_string(v.z) + ")");
}

}  // namespace

int main() {
  // ---- LineCurve3: endpoints, fold order, analytic length (web ref set E) ----
  {
    const LineCurve3 line(Vec3(0.1, 0.2, 0.3), Vec3(0.4, 0.6, -0.5));
    // t = 0: (v2 − v1)·0 + v1 is exact; t = 1 takes the explicit copy branch — both endpoints
    // are bit-exact in three and here.
    exactVec(line.getPoint(0), 0.1, 0.2, 0.3, "line.getPoint(0)");
    exactVec(line.getPoint(1), 0.4, 0.6, -0.5, "line.getPoint(1)");
    // Interior lerp fold copy(v2).sub(v1).multiplyScalar(t).add(v1) — pure IEEE arithmetic,
    // bit-identical to the three ref.
    exactVec(line.getPoint(0.25), 0.17500000000000002, 0.29999999999999999,
             0.099999999999999978, "line.getPoint(0.25)");
    nearVec(line.getTangent(0.5), 0.31799936400190798, 0.42399915200254390,
            -0.84799830400508791, "line.getTangent(0.5)");
    // Contract-pinned analytic length == v1.distanceTo(v2) (web ref 0.94339811320566047; the
    // web LineCurve3's own—sampled—getLength() is 0.94339811320565969: recorded deviation).
    check(line.getLength() == line.v1().distanceTo(line.v2()), "line.getLength analytic");
    near(line.getLength(), 0.94339811320566047, "line.getLength value");
    // Curve.getPoints on a line: divisions+1 samples; getPoints(1) ⇒ [v1, v2].
    const std::vector<Vec3> two = line.getPoints(1);
    check(two.size() == 2, "line.getPoints(1) count", std::to_string(two.size()));
    exactVec(two[0], 0.1, 0.2, 0.3, "line.getPoints(1)[0]");
    exactVec(two[1], 0.4, 0.6, -0.5, "line.getPoints(1)[1]");
    check(line.getPoints(4).size() == 5, "line.getPoints(4) count");
  }

  // ---- ArcCurve3: quarter arc, non-unit basis ctor inputs (web ref set D) ----
  {
    const ArcCurve3 arc(Vec3(1, -2, 0.5), Vec3(0, 0, 2), Vec3(3, 0, 0), 2, kPi / 2);
    // Ctor copies + normalizes u and v (deterministic IEEE folds: |(0,0,2)| = 2 and
    // |(3,0,0)| = 3 are exact, 3·fl(1/3) rounds-to-even to exactly 1).
    exactVec(arc.u(), 0, 0, 1, "arc.u normalized");
    exactVec(arc.v(), 1, 0, 0, "arc.v normalized");
    exactVec(arc.center(), 1, -2, 0.5, "arc.center copied");
    // Analytic length r·θ — exact product, no sampled table.
    check(arc.getLength() == 2 * (kPi / 2), "arc.getLength analytic");
    near(arc.getLength(), 3.1415926535897931, "arc.getLength value");
    // getPoint: cos(0) = 1 and sin(0) = 0 are exact ⇒ start is bit-exact center + r·u.
    exactVec(arc.getPoint(0), 1, -2, 2.5, "arc.getPoint(0)");
    nearVec(arc.getPoint(0.25), 1.7653668647301797, -2.0, 2.3477590650225735,
            "arc.getPoint(0.25)");
    nearVec(arc.getPoint(0.6), 2.6180339887498949, -2.0, 1.6755705045849463,
            "arc.getPoint(0.6)");
    nearVec(arc.getPoint(1), 3.0, -2.0, 0.50000000000000011, "arc.getPoint(1)");
    // getTangent: −sin(a)·u + cos(a)·v.
    exactVec(arc.getTangent(0), 1, 0, 0, "arc.getTangent(0)");
    nearVec(arc.getTangent(0.25), 0.92387953251128674, 0.0, -0.38268343236508978,
            "arc.getTangent(0.25)");
    nearVec(arc.getTangent(0.6), 0.58778525229247314, 0.0, -0.80901699437494745,
            "arc.getTangent(0.6)");
    nearVec(arc.getTangent(1), 6.1232339957367660e-17, 0.0, -1.0, "arc.getTangent(1)");
    // Constant speed: getPointAt ≡ getPoint (base-class default per the contract).
    for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
      check(arc.getPointAt(t).distanceTo(arc.getPoint(t)) == 0.0,
            "arc.getPointAt(" + std::to_string(t) + ") == getPoint");
    }
  }

  // ---- CurvePath: L-shape fillet path — line, quarter arc (r = 0.05), line (web set A) ----
  {
    CurvePath path;
    path.add(std::make_shared<LineCurve3>(Vec3(0, 0, 0), Vec3(0.95, 0, 0)));
    path.add(std::make_shared<ArcCurve3>(Vec3(0.95, 0.05, 0), Vec3(0, -1, 0), Vec3(1, 0, 0),
                                         0.05, kPi / 2));
    path.add(std::make_shared<LineCurve3>(Vec3(1, 0.05, 0), Vec3(1, 1, 0)));

    // getLength = Σ sub-curve getLength() in add order — bit-identical to a manual fold.
    double sums = 0;
    for (const auto& c : path.curves()) sums += c->getLength();
    check(path.getLength() == sums, "path.getLength == add-order sum");
    // Web ref sums SAMPLED line lengths (see header block) — agreement to ~1e-15 relative.
    near(path.getLength(), 1.9785398163397447, "path.getLength value");

    // getPointsPath(4): line → 2 pts; arc → 5 pts with its first SKIPPED (bit-equal to the
    // line end) and its last also producing a skip of the next line's start (0.05 − r·cos(θ)
    // rounds back to 0.05 and 0.95 + 0.05 rounds to 1.0 — verified via node); final line
    // contributes only its end ⇒ 7 points, final point appended.
    const std::vector<Vec3> pts = path.getPointsPath(4);
    check(pts.size() == 7, "path.getPointsPath(4) count", std::to_string(pts.size()));
    if (pts.size() == 7) {
      exactVec(pts[0], 0, 0, 0, "A.pts[0]");
      exactVec(pts[1], 0.95, 0, 0, "A.pts[1]");
      nearVec(pts[2], 0.96913417161825444, 0.0038060233744356617, 0.0, "A.pts[2]");
      nearVec(pts[3], 0.98535533905932737, 0.014644660940672620, 0.0, "A.pts[3]");
      nearVec(pts[4], 0.99619397662556430, 0.030865828381745508, 0.0, "A.pts[4]");
      nearVec(pts[5], 1.0, 0.050000000000000003, 0.0, "A.pts[5]");
      exactVec(pts[6], 1, 1, 0, "A.pts[6]");
    }

    // Non-consumer CurvePath getPoint/getTangent (length-fraction mapping + central
    // difference) — endpoints are exact, interior values gate loose (header block).
    exactVec(path.getPoint(0), 0, 0, 0, "path.getPoint(0)");
    exactVec(path.getPoint(1), 1, 1, 0, "path.getPoint(1)");
    nearLooseVec(path.getPoint(0.25), 0.49463495408493624, 0.0, 0.0, "path.getPoint(0.25)");
    nearLooseVec(path.getPoint(0.75), 1.0, 0.50536504591506382, 0.0, "path.getPoint(0.75)");
    nearLooseVec(path.getTangent(0), 1.0, 0.0, 0.0, "path.getTangent(0)");
    nearLooseVec(path.getTangent(0.5), 0.70710678118655634, 0.70710678118653880, 0.0,
                 "path.getTangent(0.5)");
    nearLooseVec(path.getTangent(1), 0.0, 0.99999999999999989, 0.0, "path.getTangent(1)");
  }

  // ---- CurvePath: exact-duplicate skip + line resolution 1 (web set B) ----
  {
    CurvePath dup;
    dup.add(std::make_shared<LineCurve3>(Vec3(0, 0, 0), Vec3(1, 0, 0)));
    dup.add(std::make_shared<LineCurve3>(Vec3(1, 0, 0), Vec3(1, 1, 0)));
    // Lines sample at resolution 1 regardless of divisions = 12; the shared endpoint is an
    // exact duplicate and is skipped ⇒ 3 points.
    const std::vector<Vec3> pts = dup.getPointsPath(12);
    check(pts.size() == 3, "dup.getPointsPath(12) count", std::to_string(pts.size()));
    if (pts.size() == 3) {
      exactVec(pts[0], 0, 0, 0, "B.pts[0]");
      exactVec(pts[1], 1, 0, 0, "B.pts[1]");
      exactVec(pts[2], 1, 1, 0, "B.pts[2]");
    }
  }

  // ---- CurvePath: the duplicate rule is EXACT equality, not epsilon (web set C) ----
  {
    CurvePath ulp;
    ulp.add(std::make_shared<LineCurve3>(Vec3(0, 0, 0), Vec3(1, 0, 0)));
    ulp.add(std::make_shared<LineCurve3>(Vec3(1.0000000000000002, 0, 0), Vec3(2, 0, 0)));
    // A 1-ulp gap is NOT a duplicate — both junction points are kept ⇒ 4 points.
    const std::vector<Vec3> pts = ulp.getPointsPath(8);
    check(pts.size() == 4, "ulp.getPointsPath(8) count", std::to_string(pts.size()));
    if (pts.size() == 4) {
      exactVec(pts[1], 1.0, 0, 0, "C.pts[1]");
      exactVec(pts[2], 1.0000000000000002, 0, 0, "C.pts[2]");
    }
  }

  // ---- CurvePath: empty path is well-formed (degenerate route support) ----
  {
    const CurvePath empty;
    check(empty.getLength() == 0.0, "empty path getLength");
    check(empty.getPointsPath(8).empty(), "empty path getPointsPath");
  }

  return exitCode();
}
