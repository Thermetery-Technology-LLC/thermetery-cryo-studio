#pragma once
#include "cryo/plate/adaptive_plate.hpp"
#include "cryo/plate/stl.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace cryo::plate::revb {

inline bool validMesh(const TriangleMesh& mesh) {
  if (mesh.positions.size() != 70140 * 9 ||
      !std::all_of(mesh.positions.begin(), mesh.positions.end(), [](float p) { return std::isfinite(p); }))
    return false;
  const auto b = meshBounds(mesh);
  constexpr double lo[] = {-.036, -.036, 0}, hi[] = {.036, .036, .112};
  for (size_t d = 0; d < 3; ++d)
    if (std::abs(b.min[d] - lo[d]) > 1e-8 || std::abs(b.max[d] - hi[d]) > 1e-8) return false;
  return true;
}

inline PlateSimInput input(double minCell) {
  static const TriangleMesh mesh = [] {
    std::ifstream file(CRYO_E20_STL, std::ios::binary);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(file), {}};
    auto scaled = scaleMesh(parseSTL(bytes), .001);
    if (!validMesh(scaled)) throw std::runtime_error("Bad Rev B STL, units or orientation");
    return scaled;
  }();
  PlateSimInput in;
  in.mesh = mesh;
  in.material = {"Copper", 390, 8960, 385};
  in.Tcoolant = 77.355;
  in.hCoolant = 0;
  in.hAmbient = 0;
  in.wettedMode = WettedMode::Bath;
  in.load.sources.push_back(HeatSourceRect{.030, .030, .012, .012, 0, "marker"});
  DiscretizationSpec d;
  d.mode = DiscretizationMode::Adaptive;
  d.adaptive = AdaptiveDiscretizationPolicy{minCell, .004, 600000, 4, .2};
  in.discretization = d;
  BathSpec bath;
  bath.family = BathFamily::NucleatePool;
  bath.fluid = "Nitrogen";
  bath.loop = BathLoop::Open;
  bath.pressure = 101325;
  bath.poured.massKg = .100;
  bath.seal = PortSphere{{.036, .036, .112}, .030};
  in.bath = bath;
  return in;
}

}  // namespace cryo::plate::revb
