// ============================================================================================
// plate_geometry_test.cpp — transliteration of src/ui/platelab/geometry.test.ts for the ported
// subset (snapM, clamp, fluxWcm2, totalPower, centerPresetSources, junctionEstimates,
// proposePorts). SKIPPED (not ported; see plate_geometry.hpp scope note): extractSurfaceVoxels,
// tempColor, channelColor, qualityColor, channelProfileValue, finiteTempRange.
// ============================================================================================
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <variant>
#include <vector>

#include "cryo/app/plate_geometry.hpp"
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
    // 'returns the anchor-snapped delta unclamped for an empty selection'
    const HeatSourceRect anchor{0.01, 0.02, 0.01, 0.01, 100, std::nullopt};
    // on-grid anchor + grid-multiple deltas => snap is a value-preserving round trip.
    GroupDelta r = groupMoveDelta(anchor, {}, 0.003, -0.002, 0.06, 0.06);
    check(closeTo(r.dx, 0.003, 12), "groupMoveDelta empty: dx = anchor-snapped 0.003");
    check(closeTo(r.dy, -0.002, 12), "groupMoveDelta empty: dy = anchor-snapped -0.002");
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
    // 'an OFF-GRID anchor lands on the 0.5 mm grid, matching clamp(snapM(o.x + dxM), ...)'
    // x = 7.3 mm, drag +1.1 mm: single-rect result = snapM(8.4 mm) = 8.5 mm (ON grid).
    const HeatSourceRect m{0.0073, 0.0041, 0.01, 0.01, 100, std::nullopt};
    GroupDelta r = groupMoveDelta(m, {m}, 0.0011, 0.0011, 0.06, 0.06);
    check(closeTo(m.x + r.dx, 0.0085, 12), "groupMoveDelta off-grid: x lands 0.0085 (16.8->17)");
    check(closeTo(m.y + r.dy, 0.005, 12), "groupMoveDelta off-grid: y lands 0.005 (10.4->10)");
    // and the landing positions are exact grid multiples
    const double rx = (m.x + r.dx) / 0.0005;
    const double ry = (m.y + r.dy) / 0.0005;
    check(closeTo(rx, std::round(rx), 9), "groupMoveDelta off-grid: x is an exact grid multiple");
    check(closeTo(ry, std::round(ry), 9), "groupMoveDelta off-grid: y is an exact grid multiple");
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

  return exitCode();
}
