// ============================================================================================
// plate_geometry_test.cpp — transliteration of src/ui/platelab/geometry.test.ts for the ported
// subset (snapM, clamp, fluxWcm2, totalPower, centerPresetSources, junctionEstimates,
// proposePorts). SKIPPED (not ported; see plate_geometry.hpp scope note): extractSurfaceVoxels,
// tempColor, channelColor, qualityColor, channelProfileValue, finiteTempRange.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/plate_geometry.hpp"
#include "cryo/plate/channels/label.hpp"  // resolveChannelPorts — E18 2B.3 probe-feeds case
#include "cryo/plate/sample.hpp"          // generateWaterblockMesh — E18 2B.3 probe cases
#include "cryo/plate/stl.hpp"             // meshBounds, translateMesh
#include "cryo/plate/voxelize.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::HeatSourceRect;
using cryo::PortBox;
using cryo::VoxelGridInfo;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

// toBeCloseTo(expected, digits): |actual - expected| < 0.5 * 10^-digits
bool closeTo(double actual, double expected, int digits) {
  return std::abs(actual - expected) < 0.5 * std::pow(10, -digits);
}

bool finiteVal(double v) { return std::isfinite(v); }

// ---- E18 2B.3 probe fixtures ------------------------------------------------------------------

using Bounds = std::array<std::array<double, 3>, 2>;
using P3 = std::array<double, 3>;

Bounds boundsOf(const cryo::TriangleMesh& m) {
  const cryo::plate::MeshBounds b = cryo::plate::meshBounds(m);
  return Bounds{b.min, b.max};
}

void quadInto(std::vector<float>& t, const P3& a, const P3& b, const P3& c, const P3& d) {
  for (const P3* v : {&a, &b, &c, &a, &c, &d})
    for (double x : *v) t.push_back(static_cast<float>(x));
}

// An X×Y×Z slab with a rectangular hole [hx0,hx1]×[hy0,hy1] cut down from the top face to
// zFloor. zFloor = 0 makes a through slot (the bottom face gets the same hole); zFloor > 0 makes
// a blind pocket open at the top (an "open bore" with a floor).
cryo::TriangleMesh slabWithHole(double X, double Y, double Z, double hx0, double hx1, double hy0,
                                double hy1, double zFloor) {
  std::vector<float> t;
  // outer walls
  quadInto(t, {0, 0, 0}, {X, 0, 0}, {X, 0, Z}, {0, 0, Z});
  quadInto(t, {0, Y, 0}, {0, Y, Z}, {X, Y, Z}, {X, Y, 0});
  quadInto(t, {0, 0, 0}, {0, 0, Z}, {0, Y, Z}, {0, Y, 0});
  quadInto(t, {X, 0, 0}, {X, Y, 0}, {X, Y, Z}, {X, 0, Z});
  // a horizontal face at height z with the hole cut out of it
  const auto ring = [&](double z) {
    quadInto(t, {0, 0, z}, {X, 0, z}, {X, hy0, z}, {0, hy0, z});
    quadInto(t, {0, hy1, z}, {X, hy1, z}, {X, Y, z}, {0, Y, z});
    quadInto(t, {0, hy0, z}, {hx0, hy0, z}, {hx0, hy1, z}, {0, hy1, z});
    quadInto(t, {hx1, hy0, z}, {X, hy0, z}, {X, hy1, z}, {hx1, hy1, z});
  };
  ring(Z);
  if (zFloor > 0) {
    quadInto(t, {0, 0, 0}, {0, Y, 0}, {X, Y, 0}, {X, 0, 0});              // full bottom
    quadInto(t, {hx0, hy0, zFloor}, {hx1, hy0, zFloor}, {hx1, hy1, zFloor},
             {hx0, hy1, zFloor});                                          // pocket floor
  } else {
    ring(0);
  }
  // hole walls from zFloor up to the top
  quadInto(t, {hx0, hy0, zFloor}, {hx1, hy0, zFloor}, {hx1, hy0, Z}, {hx0, hy0, Z});
  quadInto(t, {hx0, hy1, zFloor}, {hx0, hy1, Z}, {hx1, hy1, Z}, {hx1, hy1, zFloor});
  quadInto(t, {hx0, hy0, zFloor}, {hx0, hy0, Z}, {hx0, hy1, Z}, {hx0, hy1, zFloor});
  quadInto(t, {hx1, hy0, zFloor}, {hx1, hy1, zFloor}, {hx1, hy1, Z}, {hx1, hy0, Z});
  return cryo::TriangleMesh{std::move(t)};
}

// E18 2A.7 (frame-and-ports F1-2B-02): the reviewer's stepped plate. A 40 x 20 x 10 mm plate
// with a 10 x 20 x 3 mm raised block on top at x 0-10 (bbox max z 13), and a closed channel
// cavity x 15-35, y 5-15, z 3-7 mm under the 10 mm lid. Millimetres in, metres out. The
// `endEars` variant adds the same raised block at x 30-40 too, so the lid between the two blocks
// is a face between ears, walled in along x but open along y.
cryo::TriangleMesh steppedPlate(bool endEars) {
  constexpr double k = 1e-3;
  std::vector<float> t;
  const auto q = [&](P3 a, P3 b, P3 c, P3 d) {
    for (P3* v : {&a, &b, &c, &d})
      for (double& x : *v) x *= k;
    quadInto(t, a, b, c, d);
  };
  const double xr = endEars ? 30 : 40;  // where the lid ends on +x
  q({0, 0, 0}, {0, 20, 0}, {40, 20, 0}, {40, 0, 0});        // bottom
  q({10, 0, 10}, {xr, 0, 10}, {xr, 20, 10}, {10, 20, 10});  // lid top z = 10
  q({10, 0, 10}, {10, 20, 10}, {10, 20, 13}, {10, 0, 13});  // step riser x = 10
  q({0, 0, 13}, {10, 0, 13}, {10, 20, 13}, {0, 20, 13});    // block top z = 13
  q({0, 0, 0}, {0, 0, 13}, {0, 20, 13}, {0, 20, 0});        // -x
  q({0, 0, 0}, {40, 0, 0}, {40, 0, 10}, {0, 0, 10});        // -y lower
  q({0, 0, 10}, {10, 0, 10}, {10, 0, 13}, {0, 0, 13});      // -y upper, first block
  q({0, 20, 0}, {0, 20, 10}, {40, 20, 10}, {40, 20, 0});    // +y lower
  q({0, 20, 10}, {0, 20, 13}, {10, 20, 13}, {10, 20, 10});  // +y upper, first block
  if (endEars) {
    q({30, 0, 10}, {30, 0, 13}, {30, 20, 13}, {30, 20, 10});  // second riser x = 30
    q({30, 0, 13}, {40, 0, 13}, {40, 20, 13}, {30, 20, 13});  // second block top
    q({40, 0, 0}, {40, 20, 0}, {40, 20, 13}, {40, 0, 13});    // +x, full height
    q({30, 0, 10}, {40, 0, 10}, {40, 0, 13}, {30, 0, 13});    // -y upper, second block
    q({30, 20, 10}, {30, 20, 13}, {40, 20, 13}, {40, 20, 10});  // +y upper, second block
  } else {
    q({40, 0, 0}, {40, 20, 0}, {40, 20, 10}, {40, 0, 10});  // +x
  }
  // The closed channel, its faces turned inward.
  q({15, 5, 3}, {35, 5, 3}, {35, 15, 3}, {15, 15, 3});
  q({15, 5, 7}, {15, 15, 7}, {35, 15, 7}, {35, 5, 7});
  q({15, 5, 3}, {15, 5, 7}, {35, 5, 7}, {35, 5, 3});
  q({15, 15, 3}, {35, 15, 3}, {35, 15, 7}, {15, 15, 7});
  q({15, 5, 3}, {15, 15, 3}, {15, 15, 7}, {15, 5, 7});
  q({35, 5, 3}, {35, 5, 7}, {35, 15, 7}, {35, 15, 3});
  return cryo::TriangleMesh{std::move(t)};
}

bool boxNear(const PortBox& b, const P3& mn, const P3& mx, double tol) {
  for (std::size_t i = 0; i < 3; ++i)
    if (!(std::abs(b.min[i] - mn[i]) <= tol) || !(std::abs(b.max[i] - mx[i]) <= tol)) return false;
  return true;
}

std::string boxText(const std::optional<PortBox>& b) {
  if (!b) return "no box";
  std::string s = "min(";
  for (double v : b->min) s += std::to_string(v * 1e3) + " ";
  s += ") max(";
  for (double v : b->max) s += std::to_string(v * 1e3) + " ";
  return s + ") mm";
}

// E18 2A.7 ([F] amendment B): one axis-aligned rectangle on the plane `axis` = c, spanning
// [u0, u1] x [v0, v1] on the two other axes in ascending order, its normal along +axis when
// `normal` > 0 and along -axis otherwise. Millimetres in, metres out.
void faceMm(std::vector<float>& t, int axis, double c, double u0, double u1, double v0, double v1,
            int normal) {
  const std::size_t ax = static_cast<std::size_t>(axis);
  const std::size_t ua = axis == 0 ? 1 : 0;
  const std::size_t va = axis == 2 ? 1 : 2;
  const auto at = [&](double u, double v) {
    P3 p{};
    p[ax] = c * 1e-3;
    p[ua] = u * 1e-3;
    p[va] = v * 1e-3;
    return p;
  };
  P3 a = at(u0, v0), b = at(u1, v0), cc = at(u1, v1), d = at(u0, v1);
  const P3 e1{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
  const P3 e2{cc[0] - a[0], cc[1] - a[1], cc[2] - a[2]};
  const P3 n{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
  if ((n[ax] > 0) != (normal > 0)) std::swap(b, d);  // flip the winding to the asked normal
  quadInto(t, a, b, cc, d);
}

// A closed box cavity [lo, hi] (mm), its faces turned into the cavity.
void cavityMm(std::vector<float>& t, const P3& lo, const P3& hi) {
  for (int axis = 0; axis < 3; ++axis) {
    const std::size_t ax = static_cast<std::size_t>(axis);
    const std::size_t ua = axis == 0 ? 1 : 0;
    const std::size_t va = axis == 2 ? 1 : 2;
    faceMm(t, axis, lo[ax], lo[ua], hi[ua], lo[va], hi[va], +1);
    faceMm(t, axis, hi[ax], lo[ua], hi[ua], lo[va], hi[va], -1);
  }
}

// The reviewer's rimmed plate (amendment B4): a 40 x 20 x 10 mm base, a rim 2 mm wide around it
// at z 10-13 mm, so the lid at z 10 is a recess walled in on all four sides, and (with `channel`)
// a closed channel x 15-35, y 5-15, z 3-7 mm under it.
cryo::TriangleMesh rimmedPlate(bool channel) {
  std::vector<float> t;
  faceMm(t, 2, 0, 0, 40, 0, 20, -1);   // bottom
  faceMm(t, 0, 0, 0, 20, 0, 13, -1);   // -x
  faceMm(t, 0, 40, 0, 20, 0, 13, +1);  // +x
  faceMm(t, 1, 0, 0, 40, 0, 13, -1);   // -y
  faceMm(t, 1, 20, 0, 40, 0, 13, +1);  // +y
  faceMm(t, 2, 13, 0, 40, 0, 2, +1);   // rim top, four strips
  faceMm(t, 2, 13, 0, 40, 18, 20, +1);
  faceMm(t, 2, 13, 0, 2, 2, 18, +1);
  faceMm(t, 2, 13, 38, 40, 2, 18, +1);
  faceMm(t, 0, 2, 2, 18, 10, 13, +1);  // rim inner walls, facing the recess
  faceMm(t, 0, 38, 2, 18, 10, 13, -1);
  faceMm(t, 1, 2, 2, 38, 10, 13, +1);
  faceMm(t, 1, 18, 2, 38, 10, 13, -1);
  faceMm(t, 2, 10, 2, 38, 2, 18, +1);  // the recessed lid
  if (channel) cavityMm(t, {15, 5, 3}, {35, 15, 7});
  return cryo::TriangleMesh{std::move(t)};
}

// A flat 40 x 20 x 10 mm plate with the closed channel x 15-35, y 5-15, z 3-7 mm and an open bore
// x 16-21, y 7.5-12.5 mm from the top face (the bbox plane) down into the channel's roof.
cryo::TriangleMesh boredPlate() {
  std::vector<float> t;
  faceMm(t, 2, 0, 0, 40, 0, 20, -1);
  faceMm(t, 0, 0, 0, 20, 0, 10, -1);
  faceMm(t, 0, 40, 0, 20, 0, 10, +1);
  faceMm(t, 1, 0, 0, 40, 0, 10, -1);
  faceMm(t, 1, 20, 0, 40, 0, 10, +1);
  faceMm(t, 2, 10, 0, 16, 0, 20, +1);  // top, around the bore mouth
  faceMm(t, 2, 10, 21, 40, 0, 20, +1);
  faceMm(t, 2, 10, 16, 21, 0, 7.5, +1);
  faceMm(t, 2, 10, 16, 21, 12.5, 20, +1);
  faceMm(t, 0, 16, 7.5, 12.5, 7, 10, +1);  // bore walls
  faceMm(t, 0, 21, 7.5, 12.5, 7, 10, -1);
  faceMm(t, 1, 7.5, 16, 21, 7, 10, +1);
  faceMm(t, 1, 12.5, 16, 21, 7, 10, -1);
  faceMm(t, 2, 3, 15, 35, 5, 15, +1);      // channel floor
  faceMm(t, 2, 7, 15, 16, 5, 15, -1);      // channel roof, around the bore
  faceMm(t, 2, 7, 21, 35, 5, 15, -1);
  faceMm(t, 2, 7, 16, 21, 5, 7.5, -1);
  faceMm(t, 2, 7, 16, 21, 12.5, 15, -1);
  faceMm(t, 0, 15, 5, 15, 3, 7, +1);       // channel walls
  faceMm(t, 0, 35, 5, 15, 3, 7, -1);
  faceMm(t, 1, 5, 15, 35, 3, 7, +1);
  faceMm(t, 1, 15, 15, 35, 3, 7, -1);
  return cryo::TriangleMesh{std::move(t)};
}

// A plate on two rails: base x 0-40, y 0-20, z 2-12 mm on rails at y 0-3 and 17-20 mm, z 0-2 mm,
// with a closed channel x 5-35, y 6-14, z 5-9 mm. Its -z face between the rails lies 2 mm above
// the bbox plane, and the air under it escapes along x.
cryo::TriangleMesh railedPlate() {
  std::vector<float> t;
  for (const int side : {0, 1}) {
    const double x = side == 0 ? 0 : 40;
    const int n = side == 0 ? -1 : +1;
    faceMm(t, 0, x, 0, 20, 2, 12, n);
    faceMm(t, 0, x, 0, 3, 0, 2, n);
    faceMm(t, 0, x, 17, 20, 0, 2, n);
  }
  faceMm(t, 2, 12, 0, 40, 0, 20, +1);   // top
  faceMm(t, 2, 0, 0, 40, 0, 3, -1);     // rail bottoms
  faceMm(t, 2, 0, 0, 40, 17, 20, -1);
  faceMm(t, 2, 2, 0, 40, 3, 17, -1);    // the base's bottom face between the rails
  faceMm(t, 1, 0, 0, 40, 0, 12, -1);    // -y
  faceMm(t, 1, 20, 0, 40, 0, 12, +1);   // +y
  faceMm(t, 1, 3, 0, 40, 0, 2, +1);     // rail inner walls
  faceMm(t, 1, 17, 0, 40, 0, 2, -1);
  cavityMm(t, {5, 6, 5}, {35, 14, 9});
  return cryo::TriangleMesh{std::move(t)};
}

// A plate with mounting ears: base x 4-44, y 0-20, z 0-10 mm, ears x 0-4 and 44-48 mm at y 0-3
// and 17-20 mm (full height), and a closed channel x 9-39, y 6-14, z 3-7 mm. Each end face (x 4
// and x 44) lies between two ears, 4 mm inside the bbox plane, and the air there escapes along z.
cryo::TriangleMesh earedPlate() {
  std::vector<float> t;
  const std::array<std::array<double, 4>, 5> rects{{
      {4, 44, 0, 20}, {0, 4, 0, 3}, {0, 4, 17, 20}, {44, 48, 0, 3}, {44, 48, 17, 20}}};
  for (const auto& r : rects) {
    faceMm(t, 2, 10, r[0], r[1], r[2], r[3], +1);
    faceMm(t, 2, 0, r[0], r[1], r[2], r[3], -1);
  }
  faceMm(t, 1, 0, 0, 48, 0, 10, -1);
  faceMm(t, 1, 20, 0, 48, 0, 10, +1);
  for (const double y0 : {0.0, 17.0}) {
    faceMm(t, 0, 0, y0, y0 + 3, 0, 10, -1);   // ear outer ends
    faceMm(t, 0, 48, y0, y0 + 3, 0, 10, +1);
  }
  faceMm(t, 0, 4, 3, 17, 0, 10, -1);    // the end faces between the ears
  faceMm(t, 0, 44, 3, 17, 0, 10, +1);
  for (const double x0 : {0.0, 44.0}) {
    faceMm(t, 1, 3, x0, x0 + 4, 0, 10, +1);   // ear inner walls
    faceMm(t, 1, 17, x0, x0 + 4, 0, 10, -1);
  }
  cavityMm(t, {9, 6, 3}, {39, 14, 7});
  return cryo::TriangleMesh{std::move(t)};
}

}  // namespace

int main() {
  // ============================================================================
  // describe('snapM')
  // ============================================================================
  {
    // 'snaps to 0.5 mm grid'
    check(closeTo(snapM(0.01234), 0.0125, 9), "snapM(0.01234) ~ 0.0125");
    check(closeTo(snapM(0.01224), 0.012, 9), "snapM(0.01224) ~ 0.012");
    check(snapM(0) == 0, "snapM(0) == 0 exact");
    check(closeTo(snapM(-0.00026), -0.0005, 9), "snapM(-0.00026) ~ -0.0005");
  }
  {
    // 'supports custom step'
    check(closeTo(snapM(0.0107, 0.001), 0.011, 9), "snapM(0.0107, 0.001) ~ 0.011");
  }
  {
    // Contract-pinned negative-half case (D-E3/N7.0b: plate_geometry.hpp snapM comment):
    // JS Math.round(-0.5) rounds UP (toward +Inf) to -0 === 0, NOT std::round's -1.
    // std::floor(q + 0.5) with q = -0.5 gives floor(0.0) = 0 exactly.
    check(snapM(-0.00025) == 0.0, "snapM(-0.00025) == 0.0 exactly (negative half rounds UP)");
  }

  // ============================================================================
  // describe('clamp')
  // ============================================================================
  {
    // 'clamps to range'
    check(clamp(5, 0, 3) == 3, "clamp(5,0,3) == 3");
    check(clamp(-1, 0, 3) == 0, "clamp(-1,0,3) == 0");
    check(clamp(2, 0, 3) == 2, "clamp(2,0,3) == 2");
  }

  // ============================================================================
  // describe('fluxWcm2 / totalPower')
  // ============================================================================
  {
    // 'computes W/cm² from SI rect': 400 W over 30×30 mm = 9 cm² -> 44.44 W/cm²
    const HeatSourceRect s{0, 0, 0.03, 0.03, 400, std::nullopt};
    check(closeTo(fluxWcm2(s), 400.0 / 9, 6), "fluxWcm2: 400W/9cm2 ~ 44.44");
  }
  {
    // 'returns NaN for degenerate rects'
    const HeatSourceRect s{0, 0, 0, 0.01, 10, std::nullopt};
    check(!finiteVal(fluxWcm2(s)) && std::isnan(fluxWcm2(s)), "fluxWcm2: degenerate rect -> NaN");
  }
  {
    // 'sums power'
    const std::vector<HeatSourceRect> sources{
        {0, 0, 0.01, 0.01, 150, std::nullopt},
        {0, 0, 0.01, 0.01, 250, std::nullopt},
    };
    check(totalPower(sources) == 400, "totalPower: sums to 400 exact");
  }
  {
    // E13/P2 (D-E13-18): the footprint overload a 3-D source body uses. The rect overload
    // FORWARDS to it, so the two can never drift — pinned as bit equality, not closeTo.
    const HeatSourceRect s{0, 0, 0.03, 0.03, 400, std::nullopt};
    check(fluxWcm2(400.0, 0.03, 0.03) == fluxWcm2(s),
          "fluxWcm2(P, w, d): the rect overload forwards (bit-identical)");
    // A 16 × 30 mm die at 100 W = 4.8 cm² -> 20.833… W/cm².
    check(closeTo(fluxWcm2(100.0, 0.016, 0.03), 100.0 / 4.8, 9),
          "fluxWcm2(P, w, d): 100 W over a 16 x 30 mm die ~ 20.83 W/cm2");
    check(std::isnan(fluxWcm2(100.0, 0.0, 0.03)) && std::isnan(fluxWcm2(100.0, 0.016, -1.0)),
          "fluxWcm2(P, w, d): a non-positive footprint is NaN");
  }

  // ============================================================================
  // describe('centerPresetSources')
  // ============================================================================
  {
    const std::vector<HeatSourceRect> src{{0.005, 0.01, 0.01, 0.01, 100, std::nullopt}};

    // 'centers a smaller preset on a larger plate'
    {
      CenteredPreset r = centerPresetSources(src, 0.04, 0.04, 0.06, 0.06);
      check(r.fits, "centerPresetSources smaller-on-larger: fits == true");
      check(!r.sources.empty() && closeTo(r.sources[0].x, 0.015, 9),
            "centerPresetSources smaller-on-larger: x ~ 0.015");
      check(!r.sources.empty() && closeTo(r.sources[0].y, 0.02, 9),
            "centerPresetSources smaller-on-larger: y ~ 0.02");
      check(!r.sources.empty() && r.sources[0].w == 0.01,
            "centerPresetSources smaller-on-larger: w untouched");
      check(!r.sources.empty() && r.sources[0].power == 100,
            "centerPresetSources smaller-on-larger: power untouched");
    }

    // 'flags a preset larger than the plate and does not mutate input'
    {
      CenteredPreset r = centerPresetSources(src, 0.08, 0.04, 0.06, 0.06);
      check(!r.fits, "centerPresetSources larger-than-plate: fits == false");
      check(!r.sources.empty() && closeTo(r.sources[0].x, 0.005 - 0.01, 9),
            "centerPresetSources larger-than-plate: negative offset x");
      check(src[0].x == 0.005, "centerPresetSources larger-than-plate: input untouched");
    }

    // 'treats exact fit as fitting'
    check(centerPresetSources(src, 0.06, 0.06, 0.06, 0.06).fits,
          "centerPresetSources exact fit: fits == true");
  }

  // ============================================================================
  // describe('junctionEstimates')
  // 4×4×2 grid, 1 mm voxels, origin at world 0, mesh bbox min at world 0.
  // ============================================================================
  {
    VoxelGridInfo grid;
    grid.nx = 4;
    grid.ny = 4;
    grid.nz = 2;
    grid.dx = 0.001;
    grid.origin = {0, 0, 0};
    const size_t n = 4 * 4 * 2;

    // 'averages the lowest solid voxel under the rect'
    {
      std::vector<uint8_t> solid(n, 1);
      std::vector<float> T(n, 0.0f);
      // bottom layer (k=0): T = 300 + i + 10*j, top layer: 999 (must be ignored)
      for (int j = 0; j < 4; j++) {
        for (int i = 0; i < 4; i++) {
          T[static_cast<size_t>(i + 4 * j)] = static_cast<float>(300 + i + 10 * j);
          T[static_cast<size_t>(i + 4 * (j + 4))] = 999.0f;
        }
      }
      const std::vector<HeatSourceRect> sources{
          {0, 0, 0.002, 0.002, 100, std::string("die")},
      };
      auto est = junctionEstimates(grid, solid, T, {0, 0, 0}, sources);
      check(est.size() == 1, "junctionEstimates averages: 1 estimate");
      if (!est.empty()) {
        // columns (0,0),(1,0),(0,1),(1,1) -> T = 300, 301, 310, 311 -> mean 305.5
        check(est[0].label == "die", "junctionEstimates averages: label == die");
        check(est[0].columns == 4, "junctionEstimates averages: columns == 4");
        check(closeTo(est[0].meanT, 305.5, 6), "junctionEstimates averages: meanT ~ 305.5");
      }
    }

    // 'skips void bottom cells and uses the next solid voxel up'
    {
      std::vector<uint8_t> solid(n, 1);
      solid[0] = 0;  // column (0,0) void at k=0
      std::vector<float> T(n, std::numeric_limits<float>::quiet_NaN());
      T[1] = 350;   // (1,0,0)
      T[4] = 352;   // (0,1,0)
      T[5] = 354;   // (1,1,0)
      T[0 + 16] = 400;  // (0,0,1) - lowest solid in column (0,0)
      const std::vector<HeatSourceRect> sources{
          {0, 0, 0.002, 0.002, 100, std::nullopt},
      };
      auto est = junctionEstimates(grid, solid, T, {0, 0, 0}, sources);
      check(est.size() == 1, "junctionEstimates skip-void: 1 estimate");
      if (!est.empty()) {
        check(est[0].columns == 4, "junctionEstimates skip-void: columns == 4");
        check(closeTo(est[0].meanT, (350 + 352 + 354 + 400) / 4.0, 6),
              "junctionEstimates skip-void: meanT ~ average");
        check(est[0].label == "source 1", "junctionEstimates skip-void: label fallback 'source 1'");
      }
    }

    // 'respects mesh bbox offset from grid origin'
    {
      std::vector<uint8_t> solid(n, 1);
      std::vector<float> T(n, 0.0f);
      for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) T[static_cast<size_t>(i + 4 * j)] = static_cast<float>(300 + i + 10 * j);
      // bbox min at world (0.001, 0.001): source at local (0,0) covers world [0.001, 0.002]
      const std::vector<HeatSourceRect> sources{
          {0, 0, 0.001, 0.001, 50, std::nullopt},
      };
      auto est = junctionEstimates(grid, solid, T, {0.001, 0.001, 0}, sources);
      check(est.size() == 1, "junctionEstimates bbox-offset: 1 estimate");
      if (!est.empty()) {
        check(est[0].columns == 1, "junctionEstimates bbox-offset: columns == 1 (only column 1,1)");
        check(closeTo(est[0].meanT, 311, 6), "junctionEstimates bbox-offset: meanT ~ 311");
      }
    }

    // 'returns NaN mean for a rect off the grid'
    {
      std::vector<uint8_t> solid(n, 1);
      std::vector<float> T(n, 300.0f);
      const std::vector<HeatSourceRect> sources{
          {0.05, 0.05, 0.001, 0.001, 50, std::nullopt},
      };
      auto est = junctionEstimates(grid, solid, T, {0, 0, 0}, sources);
      check(est.size() == 1, "junctionEstimates off-grid: 1 estimate");
      if (!est.empty()) {
        check(est[0].columns == 0, "junctionEstimates off-grid: columns == 0");
        check(std::isnan(est[0].meanT), "junctionEstimates off-grid: meanT is NaN");
      }
    }
  }

  // ============================================================================
  // describe('proposePorts')
  // ============================================================================
  {
    // 'bands the longest horizontal axis (x) and writes plate-local box coords'
    const std::array<double, 3> bMin{0.01, 0.02, 0.03};
    const std::array<double, 3> bMax{0.11, 0.06, 0.04};
    auto p = proposePorts(bMin, bMax);
    check(p.has_value(), "proposePorts x-axis: has value");
    if (p.has_value()) {
      check(std::holds_alternative<PortBox>(p->inlet), "proposePorts x-axis: inlet is box");
      check(std::holds_alternative<PortBox>(p->outlet), "proposePorts x-axis: outlet is box");
      const auto& inlet = std::get<PortBox>(p->inlet);
      const auto& outlet = std::get<PortBox>(p->outlet);
      check(inlet.min[0] == 0 && inlet.min[1] == 0 && inlet.min[2] == 0,
            "proposePorts x-axis: inlet.min == [0,0,0]");
      check(closeTo(inlet.max[0], 0.006, 9), "proposePorts x-axis: inlet.max[0] ~ 0.006");
      check(closeTo(inlet.max[1], 0.04, 9), "proposePorts x-axis: inlet.max[1] ~ 0.04 (full y)");
      check(closeTo(inlet.max[2], 0.01, 9), "proposePorts x-axis: inlet.max[2] ~ 0.01 (full z)");
      check(closeTo(outlet.min[0], 0.1 - 0.006, 9), "proposePorts x-axis: outlet.min[0] ~ 0.094");
      check(closeTo(outlet.min[1], 0, 9), "proposePorts x-axis: outlet.min[1] ~ 0");
      check(closeTo(outlet.max[0], 0.1, 9), "proposePorts x-axis: outlet.max[0] ~ 0.1");
      check(closeTo(outlet.max[1], 0.04, 9), "proposePorts x-axis: outlet.max[1] ~ 0.04");
      check(closeTo(outlet.max[2], 0.01, 9), "proposePorts x-axis: outlet.max[2] ~ 0.01");
    }
  }
  {
    // 'chooses y when it is the longer horizontal axis and ignores z thickness'
    const std::array<double, 3> bMin{0, 0, 0};
    const std::array<double, 3> bMax{0.03, 0.2, 0.05};
    auto p = proposePorts(bMin, bMax);
    check(p.has_value(), "proposePorts y-axis: has value");
    if (p.has_value()) {
      check(std::holds_alternative<PortBox>(p->inlet), "proposePorts y-axis: inlet is box");
      check(std::holds_alternative<PortBox>(p->outlet), "proposePorts y-axis: outlet is box");
      const auto& inlet = std::get<PortBox>(p->inlet);
      const auto& outlet = std::get<PortBox>(p->outlet);
      const double band = 0.2 * 0.06;
      check(closeTo(inlet.max[1], band, 9), "proposePorts y-axis: inlet.max[1] ~ band (banded on y)");
      check(closeTo(inlet.max[0], 0.03, 9), "proposePorts y-axis: inlet.max[0] ~ 0.03 (full x)");
      check(closeTo(outlet.min[1], 0.2 - band, 9), "proposePorts y-axis: outlet.min[1] ~ 0.2-band");
    }
  }
  {
    // 'returns null for degenerate horizontal extent'
    const std::array<double, 3> bMin{0, 0, 0};
    const std::array<double, 3> bMax{0, 0, 0.01};
    check(!proposePorts(bMin, bMax).has_value(), "proposePorts degenerate: nullopt");
  }

  // ============================================================================
  // describe('rectsIntersect')
  // ============================================================================
  {
    const RectXYWD a{0, 0, 10, 10};

    // 'detects overlap and nesting'
    check(rectsIntersect(a, RectXYWD{5, 5, 10, 10}), "rectsIntersect: partial overlap");
    check(rectsIntersect(a, RectXYWD{2, 2, 3, 3}), "rectsIntersect: b inside a");
    check(rectsIntersect(RectXYWD{2, 2, 3, 3}, a), "rectsIntersect: a contains b (order-free)");

    // 'returns false when separated on either axis'
    check(!rectsIntersect(a, RectXYWD{11, 0, 5, 5}), "rectsIntersect: gap in x -> false");
    check(!rectsIntersect(a, RectXYWD{0, 11, 5, 5}), "rectsIntersect: gap in y -> false");

    // 'counts edge and corner touching as intersecting (inclusive rule)'
    check(rectsIntersect(a, RectXYWD{10, 0, 5, 5}), "rectsIntersect: right edge touches");
    check(rectsIntersect(a, RectXYWD{10, 10, 5, 5}), "rectsIntersect: corner touches");
    check(rectsIntersect(a, RectXYWD{-5, 0, 5, 5}), "rectsIntersect: left edge touches");
  }

  // ============================================================================
  // describe('groupMoveDelta')
  // ============================================================================
  {
    // An empty selection leaves the exact delta unclamped.
    const HeatSourceRect anchor{0.01, 0.02, 0.01, 0.01, 100, std::nullopt};
    // The anchor does not impose a movement grid.
    GroupDelta r = groupMoveDelta(anchor, {}, 0.003, -0.002, 0.06, 0.06);
    check(closeTo(r.dx, 0.003, 12), "groupMoveDelta empty: dx = exact 0.003");
    check(closeTo(r.dy, -0.002, 12), "groupMoveDelta empty: dy = exact -0.002");
  }
  {
    // 'single member reproduces the plain single-rect move clamp'
    const HeatSourceRect m{0.01, 0.02, 0.01, 0.01, 100, std::nullopt};
    // in-range delta passes through (snap round-trip => FP tolerance)
    GroupDelta thru = groupMoveDelta(m, {m}, 0.005, -0.005, 0.06, 0.06);
    check(closeTo(thru.dx, 0.005, 12), "groupMoveDelta single: dx in-range 0.005");
    check(closeTo(thru.dy, -0.005, 12), "groupMoveDelta single: dy in-range -0.005");
    // clamp at the far edge: x can grow to plateW - w - x = 0.04; y to -0.02 (down to 0)
    GroupDelta far = groupMoveDelta(m, {m}, 0.1, -0.1, 0.06, 0.06);
    check(closeTo(far.dx, 0.04, 9), "groupMoveDelta single: dx clamps far to 0.04");
    check(closeTo(far.dy, -0.02, 9), "groupMoveDelta single: dy clamps far to -0.02");
    // clamp at the near edge (x down to 0 => dx = -0.01)
    GroupDelta near = groupMoveDelta(m, {m}, -0.1, 0.1, 0.06, 0.06);
    check(closeTo(near.dx, -0.01, 9), "groupMoveDelta single: dx clamps near to -0.01");
    check(closeTo(near.dy, 0.03, 9), "groupMoveDelta single: dy up to plateD-d-y = 0.03");
  }
  {
    // An arbitrary authored anchor keeps precision under continuous movement.
    const HeatSourceRect m{0.0073, 0.0041, 0.01, 0.01, 100, std::nullopt};
    GroupDelta r = groupMoveDelta(m, {m}, 0.0011, 0.0011, 0.06, 0.06);
    check(closeTo(m.x + r.dx, 0.0084, 12), "group movement preserves exact x delta");
    check(closeTo(m.y + r.dy, 0.0052, 12), "group movement preserves exact y delta");
    const auto still = groupMoveDelta(m, {m}, 0, 0, 0.06, 0.06);
    check(still.dx == 0 && still.dy == 0, "zero-delta group move preserves off-grid anchor");
  }
  {
    // 'clamps to the tightest member on each axis without deforming'
    const HeatSourceRect A{0, 0, 0.01, 0.01, 1, std::nullopt};
    const HeatSourceRect B{0.02, 0.03, 0.01, 0.01, 1, std::nullopt};
    // rightward: B allows +(0.06-0.01-0.02)=0.03; A allows +0.05 -> min 0.03
    check(closeTo(groupMoveDelta(A, {A, B}, 0.1, 0, 0.06, 0.06).dx, 0.03, 9),
          "groupMoveDelta tightest: dx clamps to B's 0.03");
    // downward (y): B allows +(0.06-0.01-0.03)=0.02; A allows +0.05 -> min 0.02
    check(closeTo(groupMoveDelta(A, {A, B}, 0, 0.1, 0.06, 0.06).dy, 0.02, 9),
          "groupMoveDelta tightest: dy clamps to B's 0.02");
    // leftward/up: A at 0 blocks any negative move -> clamp to 0
    GroupDelta blocked = groupMoveDelta(A, {A, B}, -0.1, -0.1, 0.06, 0.06);
    check(closeTo(blocked.dx, 0, 9), "groupMoveDelta tightest: dx blocked at 0 (A pinned)");
    check(closeTo(blocked.dy, 0, 9), "groupMoveDelta tightest: dy blocked at 0 (A pinned)");
  }
  {
    // 'clamps both axes simultaneously for a partial-range delta'
    const HeatSourceRect A{0.005, 0.005, 0.01, 0.01, 1, std::nullopt};
    const HeatSourceRect B{0.04, 0.045, 0.01, 0.01, 1, std::nullopt};
    // x: B allows +0.01 (from 0.02); y: B allows +0.005 (from 0.02)
    GroupDelta r = groupMoveDelta(A, {A, B}, 0.02, 0.02, 0.06, 0.06);
    check(closeTo(r.dx, 0.01, 9), "groupMoveDelta both-axes: dx clamped 0.02->0.01");
    check(closeTo(r.dy, 0.005, 9), "groupMoveDelta both-axes: dy clamped 0.02->0.005");
  }

  // ============================================================================
  // describe('marqueeHits')
  // 60×60 mm plate (Dmm = 60). Source 0 at plate-local (10mm,10mm,10×10mm):
  // svg AABB = { x: 10, y: 60 − 20 = 40, w: 10, d: 10 }.
  // ============================================================================
  {
    const std::vector<HeatSourceRect> src{
        {0.01, 0.01, 0.01, 0.01, 100, std::nullopt},
        {0.04, 0.045, 0.01, 0.01, 50, std::nullopt},
    };

    // 'selects via the y-FLIPPED svg AABB (a band at raw plate-y misses)'
    check((marqueeHits(RectXYWD{8, 38, 14, 14}, src, 60) == std::vector<int>{0}),
          "marqueeHits: y-flipped band hits source 0");
    check(marqueeHits(RectXYWD{8, 8, 6, 6}, src, 60).empty(),
          "marqueeHits: unflipped plate-y band hits nothing");

    // 'edge contact counts (inclusive rule) and multi-hit bands select every member'
    check((marqueeHits(RectXYWD{0, 40, 10, 5}, src, 60) == std::vector<int>{0}),
          "marqueeHits: band right edge grazes source 0's left edge");
    check((marqueeHits(RectXYWD{0, 0, 60, 60}, src, 60) == std::vector<int>{0, 1}),
          "marqueeHits: full-plate band selects both (ascending)");

    // 'a hairline source is still selectable through its 0.1 mm minimum visual extent'
    const std::vector<HeatSourceRect> hair{{0.01, 0.01, 0, 0, 10, std::nullopt}};
    // Rendered AABB = { x: 10, y: 60 − 10 = 50, w: 0.1, d: 0.1 }; band grazes only via min extent.
    check(marqueeHits(RectXYWD{10.05, 49, 2, 2}, hair, 60).size() == 1,
          "marqueeHits: hairline source selectable via 0.1 mm min visual extent");
  }

  // ============================================================================
  // E18 2B.3 — portBoxFromFacePick (spec 2B acceptance test 5, "Probe builds the expected box")
  // Waterblock 60×20×8 mm, channel x 2-58, y 7.5-12.5, z 2-6 mm; 5 mm footprint; ±1e-9 m.
  // ============================================================================
  {
    using cryo::LoadFaceDir;
    constexpr double mm = 1e-3;
    constexpr double tol = 1e-9;
    const cryo::TriangleMesh wb = cryo::plate::generateWaterblockMesh(
        60 * mm, 20 * mm, 8 * mm, 5 * mm, 2 * mm, 58 * mm, 2 * mm, 6 * mm);
    const Bounds wbB = boundsOf(wb);
    const double fp = 5 * mm;

    // +z at (5, 10): lid 8→6 mm, void 6→2 mm ⇒ depth 2 + min(2, 2.5) = 4 mm ⇒ z 4-8 mm.
    const PortPickResult top =
        portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, {5 * mm, 10 * mm, 8 * mm}, fp, fp);
    check(top.box.has_value() && top.refusal == PortPickRefusal::None && top.reason.empty() &&
              boxNear(*top.box, {2.5 * mm, 7.5 * mm, 4 * mm}, {7.5 * mm, 12.5 * mm, 8 * mm}, tol),
          "probe +z (5,10): box x 2.5-7.5, y 7.5-12.5, z 4-8 mm", boxText(top.box));
    check(top.crossings.size() == 4 && std::abs(top.voidStart - 2 * mm) <= tol &&
              std::abs(top.voidEnd - 6 * mm) <= tol && std::abs(top.depth - 4 * mm) <= tol,
          "probe +z (5,10): four crossings, void [2, 6] mm below the face, depth 4 mm");

    // -x at (y 10, z 4): wall 0→2 mm, void 2→58 mm ⇒ depth 2 + min(28, 2.5) = 4.5 mm. The ray
    // passes through the diagonal of the outer -x quad and of the channel end-wall quads, where
    // one or both triangles may report the hit; either way it must read as 4 crossings.
    const PortPickResult side =
        portBoxFromFacePick(wb, wbB, LoadFaceDir::NegX, {0, 10 * mm, 4 * mm}, fp, fp);
    check(side.box.has_value() &&
              boxNear(*side.box, {0, 7.5 * mm, 1.5 * mm}, {4.5 * mm, 12.5 * mm, 6.5 * mm}, tol),
          "probe -x (y 10, z 4): box x 0-4.5 mm (y 7.5-12.5, z 1.5-6.5)", boxText(side.box));
    check(side.crossings.size() == 4,
          "probe -x: crossings on quad diagonals read as 4 (0, 2, 58, 60 mm)");

    // +z at y = 1: solid all the way down ⇒ refused "no cavity".
    const PortPickResult noCav =
        portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, {5 * mm, 1 * mm, 8 * mm}, fp, fp);
    check(!noCav.box && noCav.refusal == PortPickRefusal::NoCavity &&
              noCav.reason == "No cavity under this point. Pick a face over a channel.",
          "probe +z at y = 1: refused no cavity", noCav.reason);

    // -z at (5, 10): floor 0→2 mm, void 2→6 mm ⇒ depth 4 mm ⇒ z 0-4 mm.
    const PortPickResult bottom =
        portBoxFromFacePick(wb, wbB, LoadFaceDir::NegZ, {5 * mm, 10 * mm, 0}, fp, fp);
    check(bottom.box.has_value() &&
              boxNear(*bottom.box, {2.5 * mm, 7.5 * mm, 0}, {7.5 * mm, 12.5 * mm, 4 * mm}, tol),
          "probe -z (5,10): box z 0-4 mm", boxText(bottom.box));

    // A mesh with a through slot (x 20-40, y 7.5-12.5, open top and bottom) ⇒ refused
    // "through the plate".
    const cryo::TriangleMesh slot =
        slabWithHole(60 * mm, 20 * mm, 8 * mm, 20 * mm, 40 * mm, 7.5 * mm, 12.5 * mm, 0);
    const PortPickResult through = portBoxFromFacePick(slot, boundsOf(slot), LoadFaceDir::PosZ,
                                                       {30 * mm, 10 * mm, 8 * mm}, fp, fp);
    check(!through.box && through.refusal == PortPickRefusal::ThroughPlate &&
              through.reason ==
                  "The cavity under this point runs through the plate. Pick a closed channel.",
          "probe +z over a through slot: refused through the plate", through.reason);
    // The same slot probed from -z: the first void reaches the far (+z) face, so it refuses too.
    const PortPickResult throughBelow = portBoxFromFacePick(
        slot, boundsOf(slot), LoadFaceDir::NegZ, {30 * mm, 10 * mm, 0}, fp, fp);
    check(throughBelow.refusal == PortPickRefusal::ThroughPlate,
          "probe -z under a through slot: refused through the plate");

    // ---- beyond the five spec picks: the rest of the sizing rule ----

    // Open bore: a blind pocket (x 20-40, y 7.5-12.5, z 4-8 mm, open at the top). The probe starts
    // on the bbox plane, so a click down the bore anchors at the mouth: void [0, 4] mm, depth
    // 0 + min(2, 2.5) = 2 mm ⇒ z 6-8 mm. The ray runs through the pocket floor's quad diagonal
    // ((20, 7.5)-(40, 12.5) mm), so both of its triangles report the hit and the merge must fold
    // them into one crossing or parity breaks (the no-merge negative control fails here).
    const cryo::TriangleMesh pocket =
        slabWithHole(60 * mm, 20 * mm, 8 * mm, 20 * mm, 40 * mm, 7.5 * mm, 12.5 * mm, 4 * mm);
    const PortPickResult bore = portBoxFromFacePick(pocket, boundsOf(pocket), LoadFaceDir::PosZ,
                                                    {30 * mm, 10 * mm, 4 * mm}, fp, fp);
    check(bore.box.has_value() && bore.crossings.size() == 2 && std::abs(bore.voidStart) <= tol &&
              std::abs(bore.voidEnd - 4 * mm) <= tol &&
              boxNear(*bore.box, {27.5 * mm, 7.5 * mm, 6 * mm}, {32.5 * mm, 12.5 * mm, 8 * mm}, tol),
          "probe +z down an open bore: box anchored at the mouth, z 6-8 mm", boxText(bore.box));

    // Depth cap from the footprint: a 2 mm footprint reaches 2 + min(2, 1) = 3 mm ⇒ z 5-8 mm.
    const PortPickResult narrow = portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ,
                                                      {5 * mm, 10 * mm, 8 * mm}, 2 * mm, 2 * mm);
    check(narrow.box.has_value() &&
              boxNear(*narrow.box, {4 * mm, 9 * mm, 5 * mm}, {6 * mm, 11 * mm, 8 * mm}, tol),
          "probe +z, 2 mm footprint: depth capped at min(w,h)/2 past the roof (z 5-8 mm)",
          boxText(narrow.box));

    // Overhanging footprint: 30 mm wide around x = 5 mm is trimmed to the bbox (x 0-20 mm), not
    // shifted; w runs along x and h along y on a z face.
    const PortPickResult wide = portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ,
                                                    {5 * mm, 10 * mm, 8 * mm}, 30 * mm, fp);
    check(wide.box.has_value() &&
              boxNear(*wide.box, {0, 7.5 * mm, 4 * mm}, {20 * mm, 12.5 * mm, 8 * mm}, tol),
          "probe +z, 30 mm footprint: clamped to the bbox, x 0-20 mm", boxText(wide.box));

    // Odd crossing parity (an open mesh: the waterblock without its bottom face) ⇒ unreadable.
    cryo::TriangleMesh open = wb;
    open.positions.erase(open.positions.begin(), open.positions.begin() + 18);
    const PortPickResult unreadable = portBoxFromFacePick(open, wbB, LoadFaceDir::PosZ,
                                                          {5 * mm, 10 * mm, 8 * mm}, fp, fp);
    check(!unreadable.box && unreadable.refusal == PortPickRefusal::Unreadable &&
              unreadable.reason == "Geometry unreadable here. Pick a nearby point." &&
              unreadable.crossings.size() == 3,
          "probe on an open mesh: odd parity refused, geometry unreadable here");

    // Invalid picks: non-positive footprint, a point off the plate in the face plane, NaN.
    check(portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, {5 * mm, 10 * mm, 8 * mm}, 0, fp)
                  .refusal == PortPickRefusal::InvalidPick,
          "probe: zero-width footprint refused");
    check(portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, {70 * mm, 10 * mm, 8 * mm}, fp, fp)
                  .refusal == PortPickRefusal::InvalidPick,
          "probe: point outside the bbox in the face plane refused");
    check(portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, {kNaN, 10 * mm, 8 * mm}, fp, fp)
                  .refusal == PortPickRefusal::InvalidPick,
          "probe: non-finite point refused");
    // A pick on the bbox max edge given in double precision: x = 60 mm lies a few nm past the f32
    // mesh extent (the bbox is read back from f32), inside the 1e-7 m acceptance tolerance. The
    // ray is clamped into the bbox, so it runs down the outer edge through the lid and floor
    // ([0, 8] mm, solid all the way) and refuses "no cavity", not "through the plate".
    check(60 * mm > wbB[1][0] && 20 * mm > wbB[1][1],
          "probe edge picks: the double edge lies past the f32 bbox max (the case is live)");
    for (const P3& edge : {P3{60 * mm, 10 * mm, 8 * mm}, P3{5 * mm, 20 * mm, 8 * mm},
                           P3{60 * mm, 20 * mm, 8 * mm}}) {
      const PortPickResult e = portBoxFromFacePick(wb, wbB, LoadFaceDir::PosZ, edge, fp, fp);
      check(!e.box && e.refusal == PortPickRefusal::NoCavity && e.crossings.size() == 2 &&
                std::abs(e.crossings[0]) <= tol && std::abs(e.crossings[1] - 8 * mm) <= tol,
            "probe +z on the bbox max edge: ray clamped, crossings [0, 8] mm, refused no cavity",
            e.reason);
    }

    check(std::string(portPickRefusalText(PortPickRefusal::None)).empty(),
          "portPickRefusalText(None) is empty");

    // Plate-local frame (E18 2B.1): the same picks on a centred, lifted copy give the same
    // plate-local box. Tolerance 1e-8 m: translateMesh stores each vertex back to f32, which moves
    // coordinates of up to 30 mm by up to half an f32 ulp (about 1.9e-9 m) each.
    const P3 shift{-30 * mm, -10 * mm, 3 * mm};
    const cryo::TriangleMesh moved = cryo::plate::translateMesh(wb, shift[0], shift[1], shift[2]);
    const Bounds movedB = boundsOf(moved);
    const PortPickResult movedTop = portBoxFromFacePick(
        moved, movedB, LoadFaceDir::PosZ, {5 * mm + shift[0], 10 * mm + shift[1], 0}, fp, fp);
    check(movedTop.box.has_value() && top.box.has_value() &&
              boxNear(*movedTop.box, top.box->min, top.box->max, 1e-8),
          "probe on a translated waterblock: same plate-local box", boxText(movedTop.box));

    // The probed boxes are real ports: inlet at (5, 10), outlet at (55, 10) feed channel 0 through
    // resolveChannelPorts on the 0.5 mm voxelization, in both frames, with no critical warning.
    for (int frame = 0; frame < 2; ++frame) {
      const cryo::TriangleMesh& m = frame == 0 ? wb : moved;
      const Bounds& b = frame == 0 ? wbB : movedB;
      const P3 off = frame == 0 ? P3{0, 0, 0} : shift;
      const PortPickResult in = portBoxFromFacePick(m, b, LoadFaceDir::PosZ,
                                                    {5 * mm + off[0], 10 * mm + off[1], 0}, fp, fp);
      const PortPickResult out = portBoxFromFacePick(
          m, b, LoadFaceDir::PosZ, {55 * mm + off[0], 10 * mm + off[1], 0}, fp, fp);
      const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(m, 0.0005);
      check(in.box && out.box && vox.ok, "probe feeds: both picks sized and the plate voxelizes");
      if (!in.box || !out.box || !vox.ok) continue;
      const cryo::plate::ResolveChannelPortsResult r = cryo::plate::resolveChannelPorts(
          vox.grid, *in.box, *out.box, cryo::plate::meshBounds(m).min);
      bool critical = false;
      for (const cryo::SimWarning& wn : r.ports.warnings)
        if (wn.severity == cryo::WarningSeverity::Critical) critical = true;
      check(r.ports.fedChannelIds == std::vector<int32_t>{0} && !critical,
            frame == 0 ? "probe feeds: probed ports feed channel 0 (origin frame)"
                       : "probe feeds: probed ports feed channel 0 (translated frame)");
    }
  }

  // ============================================================================
  // E18 2A.7 (frame-and-ports F1-2B-02): a pick on a face below the bbox plane. Before 2A.7 the
  // probe read the 3 mm of air above the lid as an open bore and put the box at plate-local
  // z 11.5-13 mm, outside the plate; the check then reported a leak and asked to widen the box.
  // The probe now starts on the picked face (crossing 3 mm below the bbox plane), finds the
  // channel under the lid (6-10 mm below the plane) and sizes the box over that void, from its
  // roof to depth 6 + min(2, 2.5) = 8 mm: plate-local z 5-7 mm. Both ports feed the channel with
  // no critical warning. (A box that also spanned the lid, z 5-10 mm, borders the exterior air
  // above the lid in the voxel grid and reports CHANNEL_PORT_LEAK.)
  // ============================================================================
  {
    using cryo::LoadFaceDir;
    constexpr double mm = 1e-3;
    constexpr double tol = 1e-9;
    for (const bool ears : {false, true}) {
      const cryo::TriangleMesh m = steppedPlate(ears);
      const Bounds b = boundsOf(m);
      const std::string label = ears ? "lid between ears" : "stepped lid";
      check(std::abs(b[1][2] - 13 * mm) < 1e-8, label + ": the bbox top is the raised block");
      const PortPickResult in =
          portBoxFromFacePick(m, b, LoadFaceDir::PosZ, {18 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      const PortPickResult out =
          portBoxFromFacePick(m, b, LoadFaceDir::PosZ, {28 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      check(in.box && boxNear(*in.box, {15.5 * mm, 7.5 * mm, 5 * mm}, {20.5 * mm, 12.5 * mm, 7 * mm}, tol),
            label + ": the inlet box sits in the channel under the picked lid, z 5-7 mm", boxText(in.box));
      check(out.box && boxNear(*out.box, {25.5 * mm, 7.5 * mm, 5 * mm}, {30.5 * mm, 12.5 * mm, 7 * mm}, tol),
            label + ": the outlet box sits in the channel under the picked lid, z 5-7 mm", boxText(out.box));
      check(in.crossings.size() == 4 && std::abs(in.crossings[0] - 3 * mm) < 1e-8 &&
                std::abs(in.voidStart - 6 * mm) < 1e-8 && std::abs(in.voidEnd - 10 * mm) < 1e-8,
            label + ": the void is the channel under the lid, not the air above it");
      if (!in.box || !out.box) continue;
      const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(m, 0.0005);
      check(vox.ok, label + ": the plate voxelizes");
      if (!vox.ok) continue;
      const cryo::plate::ResolveChannelPortsResult r = cryo::plate::resolveChannelPorts(
          vox.grid, *in.box, *out.box, cryo::plate::meshBounds(m).min);
      bool critical = false;
      for (const cryo::SimWarning& wn : r.ports.warnings)
        if (wn.severity == cryo::WarningSeverity::Critical) critical = true;
      check(r.ports.fedChannelIds.size() == 1 && !critical,
            label + ": the picked ports feed the channel with no critical warning");
    }
    // A lower face with solid all the way down is refused as before (no cavity), not boxed in air.
    const cryo::TriangleMesh m = steppedPlate(false);
    const PortPickResult solid = portBoxFromFacePick(m, boundsOf(m), LoadFaceDir::PosZ,
                                                     {38 * mm, 2 * mm, 10 * mm}, 2 * mm, 2 * mm);
    check(!solid.box && solid.refusal == PortPickRefusal::NoCavity,
          "stepped lid: a pick over solid lid is refused, no cavity", solid.reason);
  }

  // ============================================================================
  // E18 2A.7 ([F] amendment B): walled-in air above the first crossing. A recessed lid inside a
  // rim and an open bore both give a first crossing below the bbox plane with walls around it.
  // With a void under that crossing the click is refused (RecessOverCavity); with none the bore
  // reading stays. A lower face whose air is not walled in starts the probe on the face, on any
  // face direction.
  // ============================================================================
  {
    using cryo::LoadFaceDir;
    constexpr double mm = 1e-3;
    constexpr double tol = 1e-9;
    const auto feedsWithoutCritical = [](const cryo::TriangleMesh& m, const PortBox& in,
                                         const PortBox& out, std::string& detail) {
      const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(m, 0.0005);
      if (!vox.ok) {
        detail = "does not voxelize";
        return false;
      }
      const cryo::plate::ResolveChannelPortsResult r =
          cryo::plate::resolveChannelPorts(vox.grid, in, out, cryo::plate::meshBounds(m).min);
      bool critical = false;
      for (const cryo::SimWarning& wn : r.ports.warnings) {
        if (wn.severity == cryo::WarningSeverity::Critical) critical = true;
        detail += wn.code + " ";
      }
      detail += "fed=" + std::to_string(r.ports.fedChannelIds.size());
      return r.ports.fedChannelIds.size() == 1 && !critical;
    };
    {
      // B4: the reviewer's rig refuses with the new value and text (before: a box at z 11.5-13 mm,
      // in the air above the recessed lid, with no refusal).
      const cryo::TriangleMesh m = rimmedPlate(true);
      const Bounds b = boundsOf(m);
      const PortPickResult r =
          portBoxFromFacePick(m, b, LoadFaceDir::PosZ, {18 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      check(!r.box && r.refusal == PortPickRefusal::RecessOverCavity &&
                r.reason == portPickRefusalText(PortPickRefusal::RecessOverCavity) &&
                r.reason.find("Type the port box in the min x y z and max x y z fields") != std::string::npos,
            "recess over a channel: the pick is refused, a bore and a recessed lid cannot be told apart",
            boxText(r.box) + " " + r.reason);
      check(r.crossings.size() == 4 && std::abs(r.crossings[0] - 3 * mm) < 1e-8,
            "recess over a channel: the probe saw the lid 3 mm down and the channel under it");
    }
    {
      // B4: the same rig without the channel (a blind recess) keeps the bore reading: the box runs
      // from the bbox plane down the walled air, z 11.5-13 mm. The port check flags it: no channel
      // is behind it, so resolveChannelPorts feeds none and raises a critical warning.
      const cryo::TriangleMesh m = rimmedPlate(false);
      const Bounds b = boundsOf(m);
      const PortPickResult in =
          portBoxFromFacePick(m, b, LoadFaceDir::PosZ, {18 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      const PortPickResult out =
          portBoxFromFacePick(m, b, LoadFaceDir::PosZ, {28 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      check(in.box && in.refusal == PortPickRefusal::None &&
                boxNear(*in.box, {15.5 * mm, 7.5 * mm, 11.5 * mm}, {20.5 * mm, 12.5 * mm, 13 * mm}, tol),
            "blind recess: the bore reading stays, the box at the bbox plane, z 11.5-13 mm", boxText(in.box));
      if (in.box && out.box) {
        const cryo::plate::VoxelizeOutcome vox = cryo::plate::voxelize(m, 0.0005);
        check(vox.ok, "blind recess: the plate voxelizes");
        if (vox.ok) {
          const cryo::plate::ResolveChannelPortsResult r =
              cryo::plate::resolveChannelPorts(vox.grid, *in.box, *out.box, cryo::plate::meshBounds(m).min);
          bool critical = false;
          std::string codes;
          for (const cryo::SimWarning& wn : r.ports.warnings) {
            if (wn.severity == cryo::WarningSeverity::Critical) critical = true;
            codes += wn.code + " ";
          }
          std::printf("blind recess: port check says fed=%zu warnings: %s\n", r.ports.fedChannelIds.size(),
                      codes.c_str());
          check(r.ports.fedChannelIds.empty() && critical,
                "blind recess: the port check flags the box (no channel fed, a critical warning)", codes);
        }
      }
    }
    {
      // B4: an open bore from the bbox plane down to the channel floor, with solid under it,
      // still places the box at the bbox plane (no void under the first crossing).
      const cryo::TriangleMesh m = boredPlate();
      const PortPickResult r = portBoxFromFacePick(m, boundsOf(m), LoadFaceDir::PosZ,
                                                   {18.5 * mm, 10 * mm, 10 * mm}, 5 * mm, 5 * mm);
      check(r.box && r.refusal == PortPickRefusal::None && r.crossings.size() == 2 &&
                boxNear(*r.box, {16 * mm, 7.5 * mm, 7.5 * mm}, {21 * mm, 12.5 * mm, 10 * mm}, tol),
            "open bore: the box sits at the bbox plane, z 7.5-10 mm, down the bore", boxText(r.box));
    }
    {
      // B4: the lower-face rule on a -z pick (the bottom face between two rails).
      const cryo::TriangleMesh m = railedPlate();
      const Bounds b = boundsOf(m);
      const PortPickResult in =
          portBoxFromFacePick(m, b, LoadFaceDir::NegZ, {18 * mm, 10 * mm, 2 * mm}, 5 * mm, 5 * mm);
      const PortPickResult out =
          portBoxFromFacePick(m, b, LoadFaceDir::NegZ, {28 * mm, 10 * mm, 2 * mm}, 5 * mm, 5 * mm);
      check(in.box && boxNear(*in.box, {15.5 * mm, 7.5 * mm, 5 * mm}, {20.5 * mm, 12.5 * mm, 7 * mm}, tol),
            "-z between rails: the inlet box lies in the channel, z 5-7 mm", boxText(in.box));
      check(out.box && boxNear(*out.box, {25.5 * mm, 7.5 * mm, 5 * mm}, {30.5 * mm, 12.5 * mm, 7 * mm}, tol),
            "-z between rails: the outlet box lies in the channel, z 5-7 mm", boxText(out.box));
      std::string detail;
      check(in.box && out.box && feedsWithoutCritical(m, *in.box, *out.box, detail),
            "-z between rails: resolveChannelPorts feeds the channel with no critical warning", detail);
    }
    {
      // B4: the lower-face rule on side faces: each end face between two mounting ears (+x and -x).
      const cryo::TriangleMesh m = earedPlate();
      const Bounds b = boundsOf(m);
      const PortPickResult in =
          portBoxFromFacePick(m, b, LoadFaceDir::NegX, {4 * mm, 10 * mm, 5 * mm}, 3 * mm, 3 * mm);
      const PortPickResult out =
          portBoxFromFacePick(m, b, LoadFaceDir::PosX, {44 * mm, 10 * mm, 5 * mm}, 3 * mm, 3 * mm);
      check(in.box && boxNear(*in.box, {9 * mm, 8.5 * mm, 3.5 * mm}, {10.5 * mm, 11.5 * mm, 6.5 * mm}, tol),
            "-x end face between ears: the inlet box lies in the channel, x 9-10.5 mm", boxText(in.box));
      check(out.box && boxNear(*out.box, {37.5 * mm, 8.5 * mm, 3.5 * mm}, {39 * mm, 11.5 * mm, 6.5 * mm}, tol),
            "+x end face between ears: the outlet box lies in the channel, x 37.5-39 mm", boxText(out.box));
      std::string detail;
      check(in.box && out.box && feedsWithoutCritical(m, *in.box, *out.box, detail),
            "end faces between ears: resolveChannelPorts feeds the channel with no critical warning", detail);
    }
  }

  return exitCode();
}
