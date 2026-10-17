#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/plate/heat_region.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"
#include "simulate_prep.hpp"

namespace cp = cryo::plate;
namespace cc = cryo::conduction;
using cryo::testing::check;

namespace {
cryo::PlateSimInput fixture(bool component = true) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.060, 0.060, 0.008});
  in.voxelSize = 0.001;
  in.material = {"Copper", 390};
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  in.tolerance = 1e-12;
  cryo::SourceBodySpec b{"die", 0.020, 0.020, 0.020, 0.020, 0.002, 60};
  b.material = cryo::PlateMaterial{"Silicon", 130};
  if (component) b.component = 1;
  in.sourceBodies.push_back(b);
  in.interfaces.push_back({"die", "plate", 10});
  in.sourceBodyComponents = {in.mesh, cp::makeBoxMesh({0.020, 0.020, -0.002}, {0.040, 0.040, 0})};
  return in;
}

cryo::PlateSimInput steppedFixture() {
  auto in = fixture();
  in.mesh = cp::makeBoxMesh({0, 0, 0.001}, {0.006, 0.004, 0.002});
  const auto lower = cp::makeBoxMesh({0.003, 0, 0}, {0.006, 0.004, 0.001});
  in.mesh.positions.insert(in.mesh.positions.end(), lower.positions.begin(), lower.positions.end());
  in.sourceBodies[0].power = 6;
  in.sourceBodyComponents[1] = cp::makeBoxMesh({0.001, 0.001, 0}, {0.003, 0.003, 0.001});
  return in;
}

int count(const cryo::PlateSimResult& r, const char* code) {
  return static_cast<int>(std::count_if(r.warnings.begin(), r.warnings.end(),
      [code](const cryo::SimWarning& w) { return w.code == code; }));
}

bool sameField(const std::vector<float>& a, const std::vector<float>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::isnan(a[i]) && std::isnan(b[i])) continue;
    if (std::memcmp(&a[i], &b[i], sizeof(float)) != 0) return false;
  }
  return true;
}

void boxEquivalenceAndReplay() {
  auto in = fixture();
  const auto vox = cp::voxelize(in.mesh, in.voxelSize);
  const auto comp = cp::augmentGridForBodies(vox.grid, {&in.sourceBodies[0]}, in.sourceBodyComponents);
  auto analyticInput = fixture(false);
  const auto box = cp::augmentGridForBodies(vox.grid, {&analyticInput.sourceBodies[0]});
  check(comp.placements[0].status == cp::BodyPlacement::Placed, "component box placed");
  check(comp.placements[0].cells.size() == 800, "component box exactly 800 cells");
  check(comp.placements[0].matingCells.size() == 400, "component box exactly 400 mating faces");
  check(comp.placements[0].cells == box.placements[0].cells, "component and analytic body cell sets equal");
  check(comp.placements[0].matingNeighbours == box.placements[0].matingNeighbours,
        "component and analytic mate sets equal");
  check(comp.grid.solid == box.grid.solid && comp.grid.origin == box.grid.origin,
        "component and analytic lattice equal");
  auto cpu = cc::makeConductionBackend(cc::BackendPreference::Cpu, 1);
  const auto reference = cp::simulatePlate(analyticInput, std::nullopt, cpu.get());
  const auto result = cp::simulatePlate(in, std::nullopt, cpu.get());
  check(reference.ok && result.ok, "analytic and component solve");
  check(sameField(reference.T, result.T), "component/analytic every finite cell bitEqualF32");
  check(result.energyBalance.relError < 1e-8, "component energy balance < 1e-8");
  check(result.sourceBodies && result.sourceBodies->at(0).fidelity == "p1-in-matrix",
        "component p1 fidelity");
  for (int width : {8, 32, 64}) {
    auto backend = cc::makeConductionBackend(cc::BackendPreference::Cpu, width);
    const auto replay = cp::simulatePlate(in, std::nullopt, backend.get());
    check(replay.ok && sameField(result.T, replay.T), "component fixed-block thread replay " + std::to_string(width));
    check(replay.sourceBodies && result.sourceBodies &&
          replay.iterations == result.iterations && cryo::testing::bitEqualF64(
              {replay.Tmax, replay.TbaseAvg, replay.Rjc, replay.residual,
               replay.energyBalance.Qout, replay.energyBalance.relError,
               replay.sourceBodies->at(0).interfaceDrop},
              {result.Tmax, result.TbaseAvg, result.Rjc, result.residual,
               result.energyBalance.Qout, result.energyBalance.relError,
               result.sourceBodies->at(0).interfaceDrop}),
          "component f64 numerical results and iteration count replay exactly");
  }
}

void steppedAdjacencyAndRecovery() {
  // Plate occupies k=1 everywhere and k=0 only at x>=3. The source fills x=1,2;
  // y=1,2; k=0: four +z mates and two +x mates. No flat-layer shortcut can describe it.
  cp::VoxelGrid grid;
  grid.nx = 6; grid.ny = 4; grid.nz = 2; grid.dx = 0.001;
  grid.solid.assign(48, 0);
  for (int k = 0; k < 2; ++k)
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 6; ++i)
        if (k == 1 || i >= 3) grid.solid[static_cast<std::size_t>(i + 6*j + 24*k)] = 1;
  cryo::SourceBodySpec b;
  b.id = "step"; b.component = 0; b.power = 1;
  const std::vector<std::optional<cryo::TriangleMesh>> meshes = {
      cp::makeBoxMesh({0.001, 0.001, 0}, {0.003, 0.003, 0.001})};
  const auto aug = cp::augmentGridForBodies(grid, {&b}, meshes);
  check(aug.placements[0].cells == std::vector<int64_t>({7, 8, 13, 14}), "step cells hand enumerated");
  check(aug.placements[0].matingCells == std::vector<int64_t>({7, 8, 8, 13, 14, 14}),
        "step faces in cell/dir order");
  check(aug.placements[0].matingNeighbours == std::vector<int64_t>({31, 9, 32, 37, 15, 38}),
        "step mates hand enumerated including +x");
  auto step = steppedFixture();
  const auto solved = cp::simulatePlate(step, std::nullopt);
  check(solved.ok && solved.sourceBodies && solved.sourceBodies->at(0).cellCount == 4,
        "two-material step solves four component cells");
  check(solved.energyBalance.relError < 1e-8, "two-material step conserves power");
  // All six watts leave through six one-mm-square mating faces. Mean TIM drop is
  // (6 W / 6e-6 m2) * (10 K mm2/W) * 1e-6 = 10 K, despite different interface axes.
  check(solved.sourceBodies && std::abs(solved.sourceBodies->at(0).interfaceDrop - 10.0) < 1e-9,
        "real stepped interface drop matches analytic 10 K within 1e-9");

  // Manufactured two-face field: 0.01 and 0.02 W through different material pairs,
  // with Rf=10 K/W on each. The TIM mean is exactly 0.15 K, independent of half-cell k.
  cp::VoxelGrid g;
  g.nx = 2; g.ny = 3; g.nz = 1; g.dx = 0.001; g.solid.assign(6, 1);
  auto input = fixture();
  cp::simprep::BodyTrack track{&b, {0, 1}, {0, 1}};
  track.interfaceR = 10;
  track.matingNeighbours = {2, 3};
  track.cellK = cc::freezeField(std::vector<double>{100, 200, 400, 800, 390, 390});
  cc::ConductionSolution sol;
  sol.T.assign(6, 300);
  sol.T[0] = 300 + 0.01 * (1.0 / 0.16 + 10.0);
  sol.T[1] = 300 + 0.02 * (1.0 / 0.32 + 10.0);
  std::vector<cryo::SimWarning> warnings;
  const std::vector<cp::simprep::BodyTrack> tracks{track};
  const auto result = cp::simprep::finalizeResult(input, g, sol, {}, {}, {}, 0.03, 0, 0, 1e-6,
                                                warnings, std::nullopt, nullptr, &tracks);
  check(result.sourceBodies && std::abs(result.sourceBodies->at(0).interfaceDrop - 0.15) < 1e-9,
        "interface recovery uses per-face materials and explicit neighbour (0.15 K)");
}

void shapedRegionsAndWetting() {
  auto in = fixture();
  cryo::TriangleMesh shape = cp::makeBoxMesh({0.020, 0.020, -0.002}, {0.040, 0.030, 0});
  const auto wing = cp::makeBoxMesh({0.020, 0.030, -0.002}, {0.030, 0.040, 0});
  shape.positions.insert(shape.positions.end(), wing.positions.begin(), wing.positions.end());
  in.sourceBodyComponents[1] = shape;
  const auto vox = cp::voxelize(in.mesh, in.voxelSize);
  const auto aug = cp::augmentGridForBodies(vox.grid, {&in.sourceBodies[0]}, in.sourceBodyComponents);
  check(aug.placements[0].cells.size() == 600, "L outline exactly 600 cells");
  auto cpu = cc::makeConductionBackend(cc::BackendPreference::Cpu, 1);
  const auto uniform = cp::simulatePlate(in, std::nullopt, cpu.get());
  check(uniform.ok && uniform.energyBalance.relError < 1e-8, "L outline solves and conserves power");
  in.sourceBodies[0].regions.push_back({"hot", 0, 0, 0, 0.004, 0.004, 0.002, 60});
  // Deliberately stale analytic coordinates must not move a component region.
  in.sourceBodies[0].x = 7; in.sourceBodies[0].y = 8;
  auto part = cp::partitionBodyRegions(aug.grid.nx, aug.grid.ny, aug.grid.dx, aug.addedLayers,
      in.sourceBodies[0], aug.placements[0].cells, aug.placements[0].regionDatum);
  check(part.regionCellCount[0] == 32, "component region selects exactly 4*4*2 CAD-local cells");
  for (std::size_t n = 0; n < part.owner.size(); ++n) {
    const int64_t c = aug.placements[0].cells[n];
    const bool expected = c % 60 >= 20 && c % 60 < 24 && (c / 60) % 60 >= 20 && (c / 60) % 60 < 24;
    check((part.owner[n] == 0) == expected, "component region exact hand-enumerated ownership");
  }
  const auto hot = cp::simulatePlate(in, std::nullopt, cpu.get());
  check(hot.ok && hot.loadPlacements && hot.loadPlacements->at(0).cellCount == 32,
        "component region result places 32 cells");
  double hotRegionPeak = -INFINITY, uniformRegionPeak = -INFINITY;
  int regionCells = 0;
  // Independently enumerate the selected 4x4x2 CAD-local prism. Compare those same
  // published field cells in both solves, rather than substituting a global Tmax.
  for (int k = 0; k < 2; ++k)
    for (int j = 20; j < 24; ++j)
      for (int i = 20; i < 24; ++i) {
        const auto c = static_cast<std::size_t>(i + 60 * j + 60 * 60 * k);
        check(std::isfinite(hot.T[c]) && std::isfinite(uniform.T[c]),
              "component region comparison cells have finite temperatures");
        hotRegionPeak = std::max(hotRegionPeak, static_cast<double>(hot.T[c]));
        uniformRegionPeak = std::max(uniformRegionPeak, static_cast<double>(uniform.T[c]));
        ++regionCells;
      }
  check(regionCells == 32 && hotRegionPeak > uniformRegionPeak + 50.0,
        "component selected-region peak exceeds uniform same-region peak by > 50 K");
  check(hot.Tmax > uniform.Tmax + 50.0, "component global hotspot exceeds uniform peak by > 50 K");
  std::printf("component L selected-region peak rise: %.12g K (hot %.12g K, uniform %.12g K, %d cells)\n",
              hotRegionPeak - uniformRegionPeak, hotRegionPeak, uniformRegionPeak, regionCells);
  // Upper component: all of its outer faces must be adiabatic, including rows above the plate.
  auto upper = fixture();
  upper.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010});
  const auto prep = cp::simprep::preparePlate(upper, std::nullopt, [](double, const std::string&) {});
  check(!prep.refusal && prep.anyComponentBody, "upper component prepared");
  if (!prep.refusal) {
    const auto& bodyCells = prep.bodyTracks[0].cells;
    for (int64_t c : prep.faces.wetted)
      check(!std::binary_search(bodyCells.begin(), bodyCells.end(), c), "upper component has no wetted outer face");
    check(prep.bodyTracks[0].matingNeighbours.size() == 400, "upper component has 400 -z interfaces");
  }
  cryo::HeatSourceRect plateTop{0.002, 0.002, 0.004, 0.004, 20, std::string("plate top")};
  plateTop.face = cryo::LoadFaceDir::PosZ;
  upper.load.sources.push_back(plateTop);
  const auto upperResult = cp::simulatePlate(upper, std::nullopt, cpu.get());
  check(upperResult.ok && count(upperResult, "LOAD_FACE_UNWETTED") == 1,
        "upper component plus plate face load reports wetting change");
  bool correctDelta = false;
  for (const auto& warning : upperResult.warnings)
    if (warning.code == "LOAD_FACE_UNWETTED" && warning.message.find("16 wetted face(s)") != std::string::npos)
      correctDelta = true;
  check(correctDelta, "face-load wetting delta excludes component-owned adiabatic faces");
  upper.load.sources.clear();
  upper.load.sources.push_back({0.022, 0.022, 0.004, 0.004, 20, std::string("opposite underside")});
  const auto opposite = cp::simulatePlate(upper, std::nullopt, cpu.get());
  check(opposite.ok && count(opposite, "SOURCE_BODY_RECT_OVERLAP") == 0,
        "underside rect sharing an upper component XY footprint still charges plate cells");
  auto side = fixture();
  cryo::HeatSourceRect rect{0.022, -0.0018, 0.004, 0.001, 20, std::string("component side")};
  rect.face = cryo::LoadFaceDir::NegX;
  side.load.sources.push_back(rect);
  const auto sideResult = cp::simulatePlate(side, std::nullopt, cpu.get());
  check(sideResult.ok && count(sideResult, "LOAD_FACE_UNSUPPORTED") == 0,
        "component-owned side face is supported");
  check(sideResult.loadPlacements && sideResult.loadPlacements->at(0).cellCount == 4,
        "component side face selects four cells");
  check(sideResult.energyBalance.relError < 1e-8, "component side face conserves power");
}

void refusalsAndCaps() {
  for (int mode = 0; mode < 3; ++mode) {
    auto in = fixture();
    in.load.sources.push_back({0.002, 0.002, 0.004, 0.004, 10, std::string("plate")});
    if (mode == 0) in.sourceBodies[0].component = 99;
    if (mode == 1) in.sourceBodyComponents[1] = std::nullopt;
    if (mode == 2) in.sourceBodyComponents.clear();
    const auto result = cp::simulatePlate(in, std::nullopt);
    check(result.ok && count(result, "SOURCE_BODY_COMPONENT_UNRESOLVED") == 1,
          "missing/hidden/out-of-range component warns and continues");
    const auto prep = cp::simprep::preparePlate(in, std::nullopt, [](double, const std::string&) {});
    check(prep.droppedPower == 60, "unresolved component power fully dropped");
  }
  auto detached = fixture();
  detached.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, -0.005}, {0.040, 0.040, -0.003});
  auto r = cp::simulatePlate(detached, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_NOT_ADJACENT") == 1, "detached component refuses");
  auto partlyDetached = fixture();
  const auto island = cp::makeBoxMesh({0.010, 0.010, -0.006}, {0.012, 0.012, -0.004});
  partlyDetached.sourceBodyComponents[1]->positions.insert(
      partlyDetached.sourceBodyComponents[1]->positions.end(), island.positions.begin(), island.positions.end());
  r = cp::simulatePlate(partlyDetached, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_NOT_ADJACENT") == 1,
        "one attached part cannot hide another detached voxel island");
  auto lateral = fixture();
  lateral.sourceBodyComponents[1] = cp::makeBoxMesh({-0.002, 0.020, -0.002}, {0.020, 0.040, 0});
  r = cp::simulatePlate(lateral, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_OUTSIDE_GRID") == 1, "lateral clipping refuses explicitly");
  for (bool solid : {false, true}) {
    auto cap = fixture();
    if (solid) cap.maxSolidCells = 29000; else cap.maxTotalCells = 30000;
    r = cp::simulatePlate(cap, std::nullopt);
    check(!r.ok && count(r, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1, "component postaugment cap enforced");
    cap.sourceBodies[0].component.reset();
    r = cp::simulatePlate(cap, std::nullopt);
    check(r.ok, "equal-extent legacy box still succeeds with same cap");
    cap.sourceBodies[0].regions.push_back({"opt-in", 0, 0, 0, 0.001, 0.001, 0.001, 0});
    r = cp::simulatePlate(cap, std::nullopt);
    check(!r.ok && count(r, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1, "region opt-in enforces postaugment caps");
  }
  auto huge = fixture(false);
  huge.sourceBodies[0].h = 1e300;
  huge.sourceBodies[0].regions.push_back({"overflow", 0, 0, 0, 0.001, 0.001, 0.001, 1});
  r = cp::simulatePlate(huge, std::nullopt);
  check(!r.ok && count(r, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1,
        "huge region-body height refuses before integer conversion/allocation");
  // L's absent top-right quadrant is not an overlap merely because it lies in the CAD bbox.
  auto overlap = fixture();
  overlap.load.sources.push_back({0.021, 0.021, 0.002, 0.002, 10, std::string("overlap")});
  r = cp::simulatePlate(overlap, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_RECT_OVERLAP") == 1, "component actual-column rect overlap refuses");
  const auto wing = cp::makeBoxMesh({0.020, 0.030, -0.002}, {0.030, 0.040, 0});
  auto l = cp::makeBoxMesh({0.020, 0.020, -0.002}, {0.040, 0.030, 0});
  l.positions.insert(l.positions.end(), wing.positions.begin(), wing.positions.end());
  overlap.sourceBodyComponents[1] = l;
  overlap.load.sources[0].x = 0.035; overlap.load.sources[0].y = 0.035;
  r = cp::simulatePlate(overlap, std::nullopt);
  check(r.ok && count(r, "SOURCE_BODY_RECT_OVERLAP") == 0,
        "rect in absent L quadrant is not falsely rejected by CAD bbox");

  // Mixed analytic/component bodies retain input-order first-wins, not geometry-kind order.
  for (bool componentFirst : {true, false}) {
    auto mixed = fixture();
    auto box = mixed.sourceBodies[0]; box.id = "box"; box.component.reset();
    if (componentFirst) mixed.sourceBodies.push_back(box);
    else mixed.sourceBodies.insert(mixed.sourceBodies.begin(), box);
    const auto v = cp::voxelize(mixed.mesh, mixed.voxelSize);
    const auto a = cp::augmentGridForBodies(v.grid, {&mixed.sourceBodies[0], &mixed.sourceBodies[1]}, mixed.sourceBodyComponents);
    check(a.placements[0].status == cp::BodyPlacement::Placed &&
          a.placements[1].status == cp::BodyPlacement::Overlap,
          "mixed body overlap honors input order");
  }
}

void upperComponentPortBounds() {
  cp::VoxelGrid grid;
  grid.nx = 5; grid.ny = 5; grid.nz = 3; grid.dx = 0.001;
  grid.solid.assign(75, 1);
  for (int i = 0; i < 5; ++i) grid.solid[static_cast<std::size_t>(i + 5*2 + 25)] = 0;
  const cryo::PortRegion inlet = cryo::PortBox{{0, 0.001, 0}, {0.001, 0.004, 0.003}};
  const cryo::PortRegion outlet = cryo::PortBox{{0.004, 0.001, 0}, {0.005, 0.004, 0.003}};
  auto cls = cp::classifyVoidsSealed(grid, inlet, outlet);
  auto labels = cp::labelComponents(grid, cls);
  const auto before = cp::resolvePorts(grid, cls, labels.compId, labels.count, inlet, outlet);
  check(before.fedChannelIds.size() == 1 && before.warnings.empty(), "top-flush ports seal original plate");
  grid.nz = 4;
  grid.solid.resize(100, 0);
  grid.solid[2 + 5*3 + 75] = 1; // upper component, away from the two port mouths
  cls = cp::classifyVoidsSealed(grid, inlet, outlet);
  labels = cp::labelComponents(grid, cls);
  const auto withoutBound = cp::resolvePorts(grid, cls, labels.compId, labels.count, inlet, outlet);
  const auto bounded = cp::resolvePorts(grid, cls, labels.compId, labels.count, inlet, outlet, 0, 3);
  const auto leaks = [](const cp::ResolvePortsResult& r) {
    return std::count_if(r.warnings.begin(), r.warnings.end(), [](const auto& w) {
      return w.code == "CHANNEL_PORT_LEAK";
    });
  };
  check(leaks(withoutBound) == 2, "negative control: new room air falsely trips both top-flush ports");
  check(bounded.fedChannelIds == before.fedChannelIds && bounded.warnings.empty(),
        "original upper plate bound preserves channel identity and rejects false room-air leaks");
  // A real opening inside the plate remains a leak; the upper cutoff is not a blanket bypass.
  grid.solid[2 + 5*1 + 25] = 0;
  grid.solid[2 + 5*0 + 25] = 0;
  cls = cp::classifyVoidsSealed(grid, inlet, outlet);
  labels = cp::labelComponents(grid, cls);
  const auto leaking = cp::resolvePorts(grid, cls, labels.compId, labels.count, inlet, outlet, 0, 3);
  check(leaks(leaking) > 0, "real channel leak inside original plate is still detected");
}

int gpuParity() {
  auto gpu = cc::makeConductionBackend(cc::BackendPreference::Gpu);
  if (!gpu->fallbackReason().empty()) {
    std::printf("GPU component parity skipped: %s\n", gpu->fallbackReason().c_str());
    return 125;
  }
  auto cpu = cc::makeConductionBackend(cc::BackendPreference::Cpu, 1);
  for (int kind : {0, 1, 2}) {
    auto in = kind == 2 ? steppedFixture() : fixture();
    if (kind == 1)
      in.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010});
    if (kind != 2)
      in.sourceBodies[0].regions.push_back({"hot", 0, 0, 0, 0.004, 0.004, 0.002, 60});
    const auto a = cp::simulatePlate(in, std::nullopt, cpu.get());
    const auto b = cp::simulatePlate(in, std::nullopt, gpu.get());
    check(a.ok && b.ok && a.T.size() == b.T.size(), "component CPU and GPU both solve");
    if (!a.ok || !b.ok || a.T.size() != b.T.size()) continue;
    double error = 0;
    for (std::size_t c = 0; c < a.T.size(); ++c) {
      if (std::isnan(a.T[c]) && std::isnan(b.T[c])) continue;
      if (!std::isfinite(a.T[c]) || !std::isfinite(b.T[c])) error = INFINITY;
      else error = std::max(error, std::abs(static_cast<double>(a.T[c]) - b.T[c]));
    }
    check(error <= 1e-3, "component GPU/CPU field <= 1 mK");
    check(b.sourceBodies && b.sourceBodies->at(0).cellCount == (kind == 2 ? 4 : 800),
          "GPU parity uses the resolved component cell count");
    std::printf("component %s GPU/CPU max field error %.12g K\n",
                kind == 2 ? "stepped" : (kind == 1 ? "top" : "bottom"), error);
  }
  return cryo::testing::exitCode();
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--gpu") return gpuParity();
  boxEquivalenceAndReplay();
  steppedAdjacencyAndRecovery();
  shapedRegionsAndWetting();
  refusalsAndCaps();
  upperComponentPortBounds();
  return cryo::testing::exitCode();
}
