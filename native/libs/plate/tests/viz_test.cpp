// ============================================================================================
// viz_test — N4.4 CPU viz helpers (color ramps, surface voxels, LUT) vs the geometry.ts anchors.
// Ramps are deterministic ports; gated against hand-computed anchor values from the TS ramp
// definitions (the shaders sample these LUTs). No live window needed.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <vector>

#include "cryo/plate/viz.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace vz = cryo::plate::viz;

namespace {
void colorEq(const vz::Color3& a, double r, double g, double b, const std::string& what) {
  const bool ok = std::abs(a[0] - r) < 1e-12 && std::abs(a[1] - g) < 1e-12 && std::abs(a[2] - b) < 1e-12;
  ct::check(ok, what, "got [" + std::to_string(a[0]) + "," + std::to_string(a[1]) + "," + std::to_string(a[2]) + "]");
}
}  // namespace

int main() {
  // tempColor: blue -> cyan -> yellow -> red anchors.
  colorEq(vz::tempColor(0.0), 0, 0, 1, "tempColor(0)=blue");
  colorEq(vz::tempColor(1.0 / 3), 0, 1, 1, "tempColor(1/3)=cyan");
  colorEq(vz::tempColor(2.0 / 3), 1, 1, 0, "tempColor(2/3)=yellow");
  colorEq(vz::tempColor(1.0), 1, 0, 0, "tempColor(1)=red");
  ct::check(vz::tempColor(std::nan("")) == vz::Color3{0.35, 0.35, 0.4}, "tempColor(NaN)=gray");
  colorEq(vz::tempColor(-5.0), 0, 0, 1, "tempColor clamps low");
  colorEq(vz::tempColor(5.0), 1, 0, 0, "tempColor clamps high");

  // qualityColor: blue -> white -> red diverging.
  colorEq(vz::qualityColor(0.0), 0, 0, 1, "qualityColor(0)=blue");
  colorEq(vz::qualityColor(0.5), 1, 1, 1, "qualityColor(0.5)=white");
  colorEq(vz::qualityColor(1.0), 1, 0, 0, "qualityColor(1)=red");

  // channelColor: id<0 -> gray; deterministic golden-angle hue; in [0,1].
  ct::check(vz::channelColor(-1) == vz::Color3{0.35, 0.35, 0.4}, "channelColor(-1)=gray");
  for (int id = 0; id < 5; ++id) {
    const vz::Color3 c = vz::channelColor(id);
    ct::check(c[0] >= 0 && c[0] <= 1 && c[1] >= 0 && c[1] <= 1 && c[2] >= 0 && c[2] <= 1,
              "channelColor(" + std::to_string(id) + ") in [0,1]");
  }
  ct::check(vz::channelColor(0) == vz::channelColor(0), "channelColor deterministic");
  // hslToRgb(0,0.62,0.55) sanity: s>0 so not pure gray; hue 0 => red-dominant.
  const vz::Color3 c0 = vz::channelColor(0);
  ct::check(c0[0] > c0[1] && c0[0] > c0[2], "channelColor(0) hue≈0 red-dominant");

  // LUT: 256 entries, endpoints match the ramp.
  const auto lutT = vz::buildLut256(vz::tempColor);
  ct::check(lutT.size() == 256, "temp LUT 256");
  ct::check(lutT[0] == std::array<uint8_t, 4>{0, 0, 255, 255}, "temp LUT[0]=blue");
  ct::check(lutT[255] == std::array<uint8_t, 4>{255, 0, 0, 255}, "temp LUT[255]=red");
  const auto lutQ = vz::buildLut256(vz::qualityColor);
  ct::check(lutQ[0] == std::array<uint8_t, 4>{0, 0, 255, 255}, "quality LUT[0]=blue");
  ct::check(lutQ[128][0] > 250 && lutQ[128][1] > 250 && lutQ[128][2] > 250, "quality LUT mid≈white");

  // extractSurfaceVoxels on a 3x3x3 solid cube: all 27 solid; the single interior cell (13) is
  // NOT surface; the other 26 are. cumByLayer length nz+1, monotone.
  {
    std::vector<uint8_t> solid(27, 1);
    const vz::SurfaceVoxels sv = vz::extractSurfaceVoxels(3, 3, 3, solid);
    ct::check(sv.indices.size() == 26, "surface: 26 of 27 (center excluded)",
              "got " + std::to_string(sv.indices.size()));
    ct::check(sv.cumByLayer.size() == 4, "surface: cumByLayer nz+1");
    ct::check(sv.cumByLayer.front() == 0 && sv.cumByLayer.back() == 26, "surface: cum endpoints");
    // center linear index = 1 + 3*(1 + 3*1) = 13 must be absent.
    bool has13 = false;
    for (int32_t v : sv.indices) has13 = has13 || v == 13;
    ct::check(!has13, "surface: interior cell 13 excluded");
    // indices sorted ascending by construction.
    bool sorted = true;
    for (std::size_t i = 1; i < sv.indices.size(); ++i) sorted = sorted && sv.indices[i - 1] < sv.indices[i];
    ct::check(sorted, "surface: indices ascending");
  }
  // degenerate: empty grid returns empty + cumByLayer of zeros.
  {
    const vz::SurfaceVoxels sv = vz::extractSurfaceVoxels(0, 0, 0, {});
    ct::check(sv.indices.empty(), "surface: empty grid empty");
  }

  // probePoint: world point → containing-voxel T (CPU-side; no GPU readback).
  {
    cryo::VoxelGridInfo g;
    g.nx = 2; g.ny = 2; g.nz = 2; g.dx = 0.01; g.origin = {0.0, 0.0, 0.0};
    std::vector<float> T(8);
    for (int n = 0; n < 8; ++n) T[static_cast<std::size_t>(n)] = 300.0f + static_cast<float>(n);
    T[3] = std::nanf("");  // voxel (1,1,0) [idx 3] is void
    // center of voxel (0,0,0) → idx 0 → 300.
    ct::check(vz::probePoint(g, T, {0.005, 0.005, 0.005}) == 300.0, "probe voxel(0,0,0)=300");
    // center of voxel (1,0,1): idx = 1 + 2*(0 + 2*1) = 5 → 305.
    ct::check(vz::probePoint(g, T, {0.015, 0.005, 0.015}) == 305.0, "probe voxel(1,0,1)=305");
    // void voxel (1,1,0) → NaN.
    ct::check(std::isnan(vz::probePoint(g, T, {0.015, 0.015, 0.005})), "probe void voxel = NaN");
    // outside the grid (+x and -x) → NaN.
    ct::check(std::isnan(vz::probePoint(g, T, {0.025, 0.005, 0.005})), "probe outside +x = NaN");
    ct::check(std::isnan(vz::probePoint(g, T, {-0.001, 0.005, 0.005})), "probe below origin = NaN");
  }

  return ct::exitCode();
}
