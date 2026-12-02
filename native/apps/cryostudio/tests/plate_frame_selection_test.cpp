#include "ui/platelab/plate_frame_selection.hpp"

#include <cstdio>
#include <limits>

#include "ui/platelab/port_placement_model.hpp"

namespace {
int failures = 0;
void check(bool condition, const char* message) {
  if (!condition) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message); }
}
}  // namespace

int main() {
  using namespace cryostudio::ui;
  using cryostudio::OrbitBounds;
  using Point = std::array<double, 3>;
  PlateViewportGeometry geometry;
  geometry.bounds = OrbitBounds{Point{1, 2, 3}, Point{11, 22, 33}};
  geometry.inputRevision = 7;
  PlateViewportState state;
  PlateFrameSelectionCache cache;
  const auto frame = [&] { return plateFrameSelectionBounds(state, geometry, cache); };
  const auto expect = [&](Point lo, Point hi, const char* message) {
    check(frame() == OrbitBounds{lo, hi}, message);
  };
  std::vector<cryo::HeatSourceRect> loads{{.125, .25, .5, .75, 10, "die"}};
  std::vector<cryo::SourceBodySpec> bodies{{"package", 2, 3, 4, 5, 2, 1}};
  geometry.sourceRects = &loads;
  geometry.sourceBodies = &bodies;
  check(!frame(), "nothing selected");
  const auto select = [&](ViewportEditSelection object) {
    check(selectViewportEditObject(state.directEdit, object, loads, bodies, geometry.inputRevision),
          "select authored object");
  };
  for (int face = 0; face < 6; ++face) {
    loads[0].face = static_cast<cryo::LoadFaceDir>(face);
    select({false, 0, 0, face});
    const int normal = face / 2;
    const int u = normal == 0 ? 1 : 0, v = normal == 2 ? 1 : 2;
    auto lo = (*geometry.bounds)[0];
    lo[normal] = (*geometry.bounds)[face % 2][normal];
    lo[u] += .125; lo[v] += .25;
    auto hi = lo; hi[u] += .5; hi[v] += .75;
    expect(lo, hi, "six plate face planes follow the plate datum and tangent axes");
  }
  loads[0].face.reset();
  geometry.ihs = cryo::IhsBlockSpec{0, 0, 2, 2, 125};
  select({false, 0, 0, 4});
  expect({1.125, 2.25, 2.875}, {1.625, 3, 2.875}, "die attached to the IHS underside");
  ++geometry.inputRevision;
  check(!frame(), "stale selected edit is refused");
  select({false, 0, 0, 4});
  loads[0].label = "replacement";
  check(!frame(), "replaced selection is refused even with the same index");
  loads[0].label = "die";
  std::vector<PlacementQuad> quads(3);
  quads[0].sourceIndex = 1;
  quads[1].points = {Point{1, 2, 4}, Point{2, 2, 4}, Point{2, 3, 4}, Point{1, 3, 4}};
  quads[2].points = {Point{2, 2, 5}, Point{3, 2, 5}, Point{3, 3, 5}, Point{2, 3, 5}};
  check(plateFrameSelectionBounds(state, geometry, cache, &quads) ==
        OrbitBounds{Point{1, 2, 4}, Point{3, 3, 5}}, "realized stepped load excludes other source");
  quads.clear();
  check(!plateFrameSelectionBounds(state, geometry, cache, &quads), "empty realized placement");
  state.directEdit = {};
  state.selectedBodyId = "package";
  expect({3, 5, 1}, {7, 10, 3}, "analytic source body below mating plane");
  bodies[0].regions.push_back({"core", .5, .25, .125, 1, 1, .5, 3});
  state.selectedBodyId.reset();
  select({true, 0, 0, 0});
  expect({3.5, 5.25, 2.375}, {4.5, 6.25, 2.875}, "region depth down from box mating plane");
  quads.resize(3);
  for (auto& quad : quads) quad.region = true;
  quads[0].bodyIndex = 1;
  quads[1].points = {Point{3, 5, 2}, Point{4, 5, 2}, Point{4, 6, 2}, Point{3, 6, 2}};
  quads[2].points = {Point{3, 5, 3}, Point{4, 5, 3}, Point{4, 6, 3}, Point{3, 6, 3}};
  check(plateFrameSelectionBounds(state, geometry, cache, &quads) ==
        OrbitBounds{Point{3, 5, 2}, Point{4, 6, 3}}, "whole visible region depth excludes other body");
  std::vector<cryo::TriangleMesh> components(1);
  components[0].positions = {-2, 4, 10, 0, 6, 11, 2, 4, 12};
  geometry.bodies = &components;
  bodies[0].component = 0;
  expect({-1.5, 4.25, 11.375}, {-.5, 5.25, 11.875}, "region uses transformed component datum");
  state.directEdit = {};
  state.selectedBodyId = "package";
  expect({-2, 4, 10}, {2, 6, 12}, "tagged body uses transformed mesh");
  state.selectedBodyId.reset();
  geometry.selectedComponent = 0;
  expect({-2, 4, 10}, {2, 6, 12}, "geometry tree component");
  components[0].positions[0] = -4; ++geometry.inputRevision;
  expect({-4, 4, 10}, {2, 6, 12}, "transformed component updates in place");
  std::vector<int> hidden{0};
  geometry.hiddenBodies = &hidden;
  check(!frame(), "hidden imported component");
  geometry.hiddenBodies = nullptr;
  geometry.selectedComponent = 9;
  check(!frame(), "replaced component list");
  geometry.selectedComponent = 0;
  components[0].positions.clear(); ++geometry.inputRevision;
  check(!frame(), "empty component");
  components[0].positions.resize(9); components[0].positions[3] = std::numeric_limits<float>::quiet_NaN();
  ++geometry.inputRevision;
  check(!frame(), "malformed component");
  geometry.selectedComponent.reset();
  geometry.inlet = cryo::PortBox{{-1, 0, 1}, {1, 2, 3}};
  geometry.outlet = cryo::PortSphere{{2, 3, 4}, .5};
  state.selectedPort = PortEnd::Inlet;
  expect({0, 2, 4}, {2, 4, 6}, "inlet box follows plate datum");
  state.selectedPort = PortEnd::Outlet;
  expect({2.5, 4.5, 6.5}, {3.5, 5.5, 7.5}, "legacy spherical outlet");
  geometry.outlet = cryo::PortBox{};
  check(!frame(), "unconfigured zero-volume port");
  geometry.outlet.reset();
  check(!frame(), "absent port");
  state.selectedPort = PortEnd::Inlet;
  geometry.station = "1";
  check(!frame(), "station result has no base selection");
  geometry.station.reset(); geometry.bounds.reset();
  check(!frame(), "missing plate datum");
  return failures == 0 ? 0 : 1;
}
