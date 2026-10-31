#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/heat_region.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"
#include "simulate_prep.hpp"

namespace cp = cryo::plate;
namespace cc = cryo::conduction;
using cryo::testing::check;

namespace {
// M4 (iv) REALIZED on the first M4 run (CPU backend at width 1, 1 mm) and pinned EXACT at 1e-6
// relative, the M1 (vii) precedent (heat_region_test kRegionTmax1mm). Both peaks are f32 field
// values in [256, 512) K, so the rise is a multiple of 2^-15 K. The > 50 K floor stays beside the
// pin as the readable gate.
constexpr double kComponentRegionPeakHot = 364.39398193359375;
constexpr double kComponentRegionPeakUniform = 309.49603271484375;
constexpr double kComponentRegionRise = 54.89794921875;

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

// The importer's input: a little-endian binary STL holding every part's stored f32 triangles.
std::vector<uint8_t> binaryStl(const std::vector<cryo::TriangleMesh>& parts) {
  std::vector<uint8_t> bytes(80, 0);
  const auto put = [&bytes](const void* data, std::size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    bytes.insert(bytes.end(), p, p + n);
  };
  uint32_t count = 0;
  for (const auto& m : parts) count += static_cast<uint32_t>(m.positions.size() / 9);
  put(&count, sizeof(count));
  const float normal[3] = {0, 0, 0};
  const uint16_t attribute = 0;
  for (const auto& m : parts)
    for (std::size_t t = 0; t < m.positions.size(); t += 9) {
      put(normal, sizeof(normal));
      put(&m.positions[t], 9 * sizeof(float));
      put(&attribute, sizeof(attribute));
    }
  return bytes;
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
  check(result.sourceBodies && result.sourceBodies->at(0).cellCount == 800,
        "component result cellCount == 800");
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

// M4 (i) through the REAL producer rather than a hand-split list: one two-component STL (a
// 60x60x8 mm plate and a flush 20x20x2 mm box beneath it, authored in mm) -> parseSTL ->
// scaleMesh (the importer's mm -> m) -> splitComponents -> resolveSourceBodyComponents, the
// lowering's own chain. Split order, the plate-mesh rebuild and the box-field rewrite all feed
// the solve compared bit-for-bit against the analytic box.
void assemblySplitMatchesAnalyticBox() {
  const auto plateMm = cp::makeBoxMesh({0, 0, 0}, {60, 60, 8});
  const auto dieMm = cp::makeBoxMesh({20, 20, -2}, {40, 40, 0});
  const cryo::TriangleMesh assembly = cp::scaleMesh(cp::parseSTL(binaryStl({plateMm, dieMm})), 1e-3);
  const auto parts = cp::splitComponents(assembly);
  auto in = fixture();
  in.mesh = assembly;
  in.sourceBodyComponents.clear();
  in.sourceBodies[0].x = 7;  // stale analytic fields: the resolver must rewrite them from CAD
  in.sourceBodies[0].h = 9;
  cp::resolveSourceBodyComponents(in, parts);
  const auto reference = fixture(false);
  check(parts.size() == 2 && in.sourceBodyComponents.size() == 2 && !in.sourceBodyComponents[0] &&
            in.sourceBodyComponents[1] && in.sourceBodyComponents[1]->positions == parts[1].positions,
        "assembly: split component 1 is the tagged box, slot 0 stays untagged");
  check(in.mesh.positions == reference.mesh.positions,
        "assembly: the untagged component alone becomes the plate mesh (same f32 bits)");
  const cryo::SourceBodySpec& b = in.sourceBodies[0];
  check(std::abs(b.x - 0.020) < 1e-9 && std::abs(b.y - 0.020) < 1e-9 && std::abs(b.w - 0.020) < 1e-9 &&
            std::abs(b.d - 0.020) < 1e-9 && std::abs(b.h - 0.002) < 1e-9,
        "assembly: box fields rewritten from the component's CAD bounds");
  const auto vox = cp::voxelize(in.mesh, in.voxelSize);
  const auto comp = cp::augmentGridForBodies(vox.grid, {&in.sourceBodies[0]}, in.sourceBodyComponents);
  const auto box = cp::augmentGridForBodies(vox.grid, {&reference.sourceBodies[0]});
  check(comp.placements[0].cells.size() == 800 && comp.placements[0].cells == box.placements[0].cells &&
            comp.placements[0].matingNeighbours == box.placements[0].matingNeighbours,
        "assembly: 800 cells and 400 mates equal to the analytic box");
  auto cpu = cc::makeConductionBackend(cc::BackendPreference::Cpu, 1);
  const auto analytic = cp::simulatePlate(reference, std::nullopt, cpu.get());
  const auto result = cp::simulatePlate(in, std::nullopt, cpu.get());
  check(analytic.ok && result.ok && result.sourceBodies && result.sourceBodies->at(0).cellCount == 800,
        "assembly: split/resolved component solves with cellCount == 800");
  check(sameField(analytic.T, result.T), "assembly: bitEqualF32 to the analytic box on every finite cell");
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
  check(uniform.sourceBodies && uniform.sourceBodies->at(0).cellCount == 600 &&
            uniform.sourceBodies->at(0).fidelity == "p1-in-matrix",
        "L outline result reports 600 cells at p1-in-matrix fidelity");
  // The fixture's material and interface already force p1; the component outline alone must too.
  auto bare = in;
  bare.sourceBodies[0].material.reset();
  bare.interfaces.clear();
  const auto bareL = cp::simulatePlate(bare, std::nullopt, cpu.get());
  check(bareL.ok && bareL.sourceBodies && bareL.sourceBodies->at(0).cellCount == 600 &&
            bareL.sourceBodies->at(0).fidelity == "p1-in-matrix" &&
            bareL.energyBalance.relError < 1e-8,
        "bare L component (no material, no interface) is p1-in-matrix");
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
  // A full-depth region selects both layers under ANY depth datum. Half-depth regions pin the
  // CAD-top one: from the bbox max z down, so the plate-adjacent k = 1 layer here.
  const auto ownedCells = [](const cp::RegionPartition& p, const std::vector<int64_t>& cells) {
    std::vector<int64_t> owned;
    for (std::size_t n = 0; n < cells.size(); ++n)
      if (p.owner[n] == 0) owned.push_back(cells[n]);
    return owned;
  };
  const auto prism = [](int64_t k) {  // i, j in [20, 24) at one layer, (k, j, i) scan order
    std::vector<int64_t> cells;
    for (int64_t j = 20; j < 24; ++j)
      for (int64_t i = 20; i < 24; ++i) cells.push_back(i + 60 * j + 3600 * k);
    return cells;
  };
  auto halfBody = in.sourceBodies[0];
  halfBody.regions = {{"top", 0, 0, 0, 0.004, 0.004, 0.001, 60}};
  const auto halfLow = cp::partitionBodyRegions(aug.grid.nx, aug.grid.ny, aug.grid.dx, aug.addedLayers,
      halfBody, aug.placements[0].cells, aug.placements[0].regionDatum);
  check(halfLow.regionCellCount[0] == 16 && ownedCells(halfLow, aug.placements[0].cells) == prism(1),
        "lower component half-depth region selects only the plate-adjacent layer (k = 1)");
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
  check(cryo::testing::approxEqual(hotRegionPeak - uniformRegionPeak, kComponentRegionRise, 1e-6),
        "component selected-region rise pinned at the realized 54.89794921875 K (1e-6 rel)");
  check(cryo::testing::approxEqual(hotRegionPeak, kComponentRegionPeakHot, 1e-6) &&
            cryo::testing::approxEqual(uniformRegionPeak, kComponentRegionPeakUniform, 1e-6),
        "component selected-region hot/uniform peaks pinned at their realized values (1e-6 rel)");
  std::printf("component L selected-region peak rise: %.17g K (hot %.17g K, uniform %.17g K, %d cells)\n",
              hotRegionPeak - uniformRegionPeak, hotRegionPeak, uniformRegionPeak, regionCells);
  // Upper component: all of its outer faces must be adiabatic, including rows above the plate.
  auto upper = fixture();
  upper.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010});
  // Above the plate the CAD top is the face FARTHEST from the plate: a half-depth region selects
  // k = nz - 1 = 9, never the mating layer (the box-body mating-plane formula selects nothing).
  const auto upperVox = cp::voxelize(upper.mesh, upper.voxelSize);
  const auto upperAug =
      cp::augmentGridForBodies(upperVox.grid, {&upper.sourceBodies[0]}, upper.sourceBodyComponents);
  auto upperHalf = upper.sourceBodies[0];
  upperHalf.regions = {{"top", 0, 0, 0, 0.004, 0.004, 0.001, 60}};
  const auto halfHigh = cp::partitionBodyRegions(upperAug.grid.nx, upperAug.grid.ny, upperAug.grid.dx,
      upperAug.addedLayers, upperHalf, upperAug.placements[0].cells, upperAug.placements[0].regionDatum);
  check(upperAug.grid.nz == 10 && halfHigh.regionCellCount[0] == 16 &&
            ownedCells(halfHigh, upperAug.placements[0].cells) == prism(9),
        "upper component half-depth region selects the CAD-top layer (k = 9), not the mating layer");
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
  // D-E14-18 per landed cell: an analytic box body beside the component keeps the shipped
  // refusal for ITS side faces, and the component's own side face stays accepted.
  auto mixed = side;
  mixed.sourceBodies.push_back({"box", 0.045, 0.045, 0.006, 0.006, 0.002, 5});
  cryo::HeatSourceRect boxSide{0.046, -0.0018, 0.004, 0.001, 20, std::string("box side")};
  boxSide.face = cryo::LoadFaceDir::NegX;
  mixed.load.sources = {boxSide};
  const auto boxSideResult = cp::simulatePlate(mixed, std::nullopt, cpu.get());
  bool critical = false;
  for (const auto& w : boxSideResult.warnings)
    if (w.code == "LOAD_FACE_UNSUPPORTED") critical = w.severity == cryo::WarningSeverity::Critical;
  check(!boxSideResult.ok && count(boxSideResult, "LOAD_FACE_UNSUPPORTED") == 1 && critical,
        "box-body side face refuses even with a component placed in the same design");
  mixed.load.sources = {rect};
  const auto componentSideResult = cp::simulatePlate(mixed, std::nullopt, cpu.get());
  check(componentSideResult.ok && count(componentSideResult, "LOAD_FACE_UNSUPPORTED") == 0 &&
            componentSideResult.sourceBodies && componentSideResult.sourceBodies->size() == 2,
        "component side face stays supported beside a placed box body");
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
    check(!r.ok && count(r, "GRID_CAP_EXCEEDED_AFTER_AUGMENT") == 1,
          "equal-extent legacy box enforces the same post-augmentation cap");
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
    // The shipped box text is verbatim; a dropped COMPONENT also says its volume left the solve
    // (its triangles had already left the plate mesh).
    const auto s = cp::simulatePlate(mixed, std::nullopt);
    std::string text;
    for (const auto& w : s.warnings)
      if (w.code == "SOURCE_BODY_OVERLAP") text = w.message;
    check(text == (componentFirst
                       ? "Source body \"box\" overlaps an earlier body; not placed."
                       : "Source body \"die\" overlaps an earlier body; not placed. "
                         "Its volume is excluded from the solve."),
          "an overlap-dropped component says its volume is excluded; a dropped box is unchanged");
  }
}

// Resolution and CAD-geometry edges of the component arm: each either places honestly or
// refuses with its OWN reason, never with a neighbouring code's misleading text.
void componentGeometryEdges() {
  // f32(0.1) rounds UP, so a 100 mm plate's lattice edge (nx = 100) sits below the plate mesh's
  // own max x; a component flush with that edge carries the same f32 overshoot and must place.
  auto flush = fixture();
  flush.mesh = cp::makeBoxMesh({0, 0, 0}, {0.100, 0.100, 0.008});
  flush.sourceBodyComponents = {flush.mesh, cp::makeBoxMesh({0.080, 0.020, -0.002}, {0.100, 0.040, 0})};
  auto r = cp::simulatePlate(flush, std::nullopt);
  check(r.ok && count(r, "SOURCE_BODY_COMPONENT_OUTSIDE_GRID") == 0 && r.sourceBodies &&
            r.sourceBodies->at(0).cellCount == 800,
        "component flush with an f32-rounded-up +x plate edge places 800 cells");
  flush.sourceBodyComponents[1] = cp::makeBoxMesh({0.080, 0.020, -0.002}, {0.1015, 0.040, 0});
  r = cp::simulatePlate(flush, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_OUTSIDE_GRID") == 1,
        "a real +x protrusion past the plate lattice still refuses");
  // The +y max edge is a separate comparison in augmentComponentBodies, so it is pinned apart.
  flush.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.080, -0.002}, {0.040, 0.100, 0});
  r = cp::simulatePlate(flush, std::nullopt);
  check(r.ok && count(r, "SOURCE_BODY_COMPONENT_OUTSIDE_GRID") == 0 && r.sourceBodies &&
            r.sourceBodies->at(0).cellCount == 800,
        "component flush with an f32-rounded-up +y plate edge places 800 cells");
  flush.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.080, -0.002}, {0.040, 0.1015, 0});
  r = cp::simulatePlate(flush, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_OUTSIDE_GRID") == 1,
        "a real +y protrusion past the plate lattice still refuses");

  // The +z twin of the max-edge checks above. At dx = 0.25 mm f32(0.008) overshoots the plate's own
  // nz = 32 lattice top by 3.8e-10 m, MORE than dx·1e-6, so an absolute-eps test read a part flush
  // with the plate top (an insert in a cut-out) as an overhang and added an empty extra layer.
  // The plate's rounding absorbs it, so the part adds none; a real 0.5 mm overhang still adds two.
  {
    auto top = fixture();
    top.voxelSize = 0.00025;
    top.mesh = cp::makeBoxMesh({0, 0, 0}, {0.008, 0.020, 0.008});
    const auto rightHalf = cp::makeBoxMesh({0.012, 0, 0}, {0.020, 0.020, 0.008});
    top.mesh.positions.insert(top.mesh.positions.end(), rightHalf.positions.begin(),
                              rightHalf.positions.end());
    top.sourceBodyComponents = {top.mesh, cp::makeBoxMesh({0.008, 0.005, 0}, {0.012, 0.015, 0.008})};
    const auto topVox = cp::voxelize(top.mesh, top.voxelSize);
    const auto flushTop =
        cp::augmentGridForBodies(topVox.grid, {&top.sourceBodies[0]}, top.sourceBodyComponents);
    check(topVox.ok && topVox.grid.nz == 32 && !flushTop.capExceeded && flushTop.addedLayers == 0 &&
              flushTop.grid.nz == topVox.grid.nz,
          "component flush with an f32-rounded-up +z plate top adds no empty layer");
    top.sourceBodyComponents[1] = cp::makeBoxMesh({0.008, 0.005, 0}, {0.012, 0.015, 0.0085});
    const auto overTop =
        cp::augmentGridForBodies(topVox.grid, {&top.sourceBodies[0]}, top.sourceBodyComponents);
    check(!overTop.capExceeded && overTop.addedLayers == 0 && overTop.grid.nz == topVox.grid.nz + 2,
          "a real 0.5 mm +z overhang still adds its two layers above the plate");
  }

  // No cell centre strictly inside the part: below resolution, not detached. An alignment test,
  // not a thickness threshold: the flush 0.4 mm part below and a 0.8 mm fin between the column
  // centres at x = 20.5 and 21.5 mm are empty, while a 0.4 mm part straddling a centre is not.
  auto thin = fixture();
  thin.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, -0.0004}, {0.040, 0.040, 0});
  const auto tv = cp::voxelize(thin.mesh, thin.voxelSize);
  check(cp::augmentGridForBodies(tv.grid, {&thin.sourceBodies[0]}, thin.sourceBodyComponents)
                .placements[0].status == cp::BodyPlacement::ComponentEmpty,
        "sub-voxel component is empty, not detached");
  r = cp::simulatePlate(thin, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_EMPTY") == 1 &&
            count(r, "SOURCE_BODY_COMPONENT_NOT_ADJACENT") == 0,
        "sub-voxel component refuses with the resolution message");
  auto fin = fixture();
  fin.sourceBodyComponents[1] = cp::makeBoxMesh({0.0206, 0.020, -0.002}, {0.0214, 0.040, 0});
  r = cp::simulatePlate(fin, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_EMPTY") == 1 &&
            count(r, "SOURCE_BODY_COMPONENT_NOT_ADJACENT") == 0,
        "a 0.8 mm fin between two column centres is empty although wider than half a voxel");
  auto straddle = fixture();
  straddle.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, -0.0007}, {0.040, 0.040, -0.0003});
  const auto straddleAug = cp::augmentGridForBodies(tv.grid, {&straddle.sourceBodies[0]},
                                                    straddle.sourceBodyComponents);
  check(straddleAug.placements[0].status == cp::BodyPlacement::Placed &&
            straddleAug.placements[0].cells.size() == 400,
        "a 0.4 mm component straddling a cell centre is not empty");

  // h = 1.2 dx flush under the plate: the bbox spans two layers, but only the k = 1 centre
  // (-0.5 mm) lies inside (-1.2, 0) mm, so ONE layer is realized and the thin warning must fire.
  auto shallow = fixture();
  shallow.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, -0.0012}, {0.040, 0.040, 0});
  const auto shallowAug = cp::augmentGridForBodies(tv.grid, {&shallow.sourceBodies[0]},
                                                   shallow.sourceBodyComponents);
  check(shallowAug.placements[0].status == cp::BodyPlacement::Placed &&
            shallowAug.placements[0].layers == 1 && shallowAug.placements[0].cells.size() == 400,
        "1.2-voxel component reports the one layer it actually rasterized");
  r = cp::simulatePlate(shallow, std::nullopt);
  check(r.ok && count(r, "SOURCE_BODY_TOO_THIN") == 1, "1.2-voxel component warns SOURCE_BODY_TOO_THIN");
  r = cp::simulatePlate(fixture(), std::nullopt);
  check(r.ok && count(r, "SOURCE_BODY_TOO_THIN") == 0 && count(r, "MESH_PARITY") == 0,
        "two realized layers and a closed mesh stay silent");

  // Tagged triangles leave the plate mesh, so voxelize() never sees them: a stray one-sided
  // quad inside the die unbalances 16 columns and the component itself must report it.
  auto open = fixture();
  const auto stray = cp::makeBoxMesh({0.024, 0.024, -0.001}, {0.028, 0.028, -0.0005});
  open.sourceBodyComponents[1]->positions.insert(open.sourceBodyComponents[1]->positions.end(),
                                                 stray.positions.begin(), stray.positions.begin() + 18);
  const auto openAug = cp::augmentGridForBodies(tv.grid, {&open.sourceBodies[0]}, open.sourceBodyComponents);
  check(openAug.placements[0].parityColumns == 16, "non-watertight component counts its unbalanced columns");
  r = cp::simulatePlate(open, std::nullopt);
  bool named = false;
  for (const auto& w : r.warnings)
    if (w.code == "MESH_PARITY") named = w.message.find("\"die\"") != std::string::npos;
  check(count(r, "MESH_PARITY") == 1 && named, "non-watertight component reports MESH_PARITY by body");

  // CAD interference with the plate is its own refusal: dropping the part would remove its
  // volume from the solve, and "overlaps an earlier body" would name a body that is not there.
  auto embedded = fixture();
  embedded.sourceBodyComponents[1] = cp::makeBoxMesh({0.020, 0.020, -0.002}, {0.040, 0.040, 0.002});
  r = cp::simulatePlate(embedded, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_INTERSECTS_PLATE") == 1 &&
            count(r, "SOURCE_BODY_OVERLAP") == 0,
        "component interpenetrating the plate refuses with its own code");

  // Recorded boundary: interfaces mate only to the plate, so a die whose only contact is
  // another tagged body (here a lid) is a detached island even though the stack is connected.
  auto stacked = fixture();
  stacked.sourceBodies[0].id = "lid";
  cryo::SourceBodySpec die = stacked.sourceBodies[0];
  die.id = "die";
  die.component = 2;
  stacked.sourceBodies.push_back(die);
  stacked.sourceBodyComponents.push_back(cp::makeBoxMesh({0.025, 0.025, -0.004}, {0.035, 0.035, -0.002}));
  r = cp::simulatePlate(stacked, std::nullopt);
  check(!r.ok && count(r, "SOURCE_BODY_COMPONENT_NOT_ADJACENT") == 1,
        "stacked component touching only another body refuses (plate-contact rule)");
}

// D-E14-11 keys: a region row is keyed by its id, qualified only when that key was already
// emitted in the same block — by a rect, by another body's region, or by a qualified key.
void regionKeysStayUnique() {
  auto in = fixture(false);
  in.sourceBodies[0].regions = {{"hot", 0, 0, 0, 0.004, 0.004, 0.002, 10},
                                {"die2.hot", 0.010, 0.010, 0, 0.004, 0.004, 0.002, 10}};
  cryo::SourceBodySpec die2{"die2", 0.045, 0.045, 0.006, 0.006, 0.002, 5};
  die2.regions = {{"hot", 0, 0, 0, 0.0001, 0.0001, 0.002, 1}};  // finer than a voxel: empty
  in.sourceBodies.push_back(die2);
  cryo::HeatSourceRect top{0.002, 0.002, 0.004, 0.004, 5, std::string("hot")};
  top.face = cryo::LoadFaceDir::PosZ;
  in.load.sources.push_back(top);
  const auto r = cp::simulatePlate(in, std::nullopt);
  std::vector<std::string> keys;
  if (r.loadPlacements)
    for (const auto& row : *r.loadPlacements) keys.push_back(row.key);
  check(r.ok && keys == std::vector<std::string>({"hot", "die.hot", "die2.hot", "die2.hot#2"}),
        "colliding region keys are body-qualified, then numbered, in emission order");
  bool sameKey = false;
  for (const auto& w : r.warnings)
    if (w.code == "SOURCE_BODY_REGION_EMPTY")
      sameKey = w.message.find("region \"die2.hot#2\"") != std::string::npos;  // the UI's row match
  check(sameKey, "the region's warning text names the same qualified key as `region \"<key>\"`");
  auto plain = fixture(false);
  plain.sourceBodies[0].regions = {{"hot", 0, 0, 0, 0.004, 0.004, 0.002, 10}};
  const auto p = cp::simulatePlate(plain, std::nullopt);
  check(p.ok && p.loadPlacements && p.loadPlacements->at(0).key == "hot",
        "a non-colliding region keeps its bare id");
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

  // Ports that reach ABOVE the plate top (z <= 4.5 mm over a 3 mm plate). Unbounded, the seal
  // turns the region air above the plate into VOID_INTERNAL pockets that wet the plate's top
  // faces and raise CHANNEL_UNFED; bounded, the classification, labels, wetted faces and fed
  // channels equal the component-free nz = 3 grid's.
  const cryo::PortRegion tallInlet = cryo::PortBox{{0, 0.001, 0}, {0.001, 0.004, 0.0045}};
  const cryo::PortRegion tallOutlet = cryo::PortBox{{0.004, 0.001, 0}, {0.005, 0.004, 0.0045}};
  const auto wetted = [](const cp::VoxelGrid& g, const std::vector<uint8_t>& c) {
    const cc::GridView v{g.nx, g.ny, g.nz, g.dx, &g.solid};
    return cc::collectBoundaryFaces(v, c, cc::WettedMode::InternalChannels, 0, nullptr).wetted.size();
  };
  const auto internal = [](const std::vector<uint8_t>& c, std::size_t from) {
    return std::count(c.begin() + static_cast<std::ptrdiff_t>(from), c.end(), cc::VOID_INTERNAL);
  };
  cp::VoxelGrid flat = grid;
  flat.nz = 3;
  flat.solid.resize(75);
  const auto flatCls = cp::classifyVoidsSealed(flat, tallInlet, tallOutlet);
  const auto flatLabels = cp::labelComponents(flat, flatCls);
  const auto flatPorts = cp::resolvePorts(flat, flatCls, flatLabels.compId, flatLabels.count, tallInlet, tallOutlet);
  const auto looseCls = cp::classifyVoidsSealed(grid, tallInlet, tallOutlet);
  const auto looseLabels = cp::labelComponents(grid, looseCls);
  const auto loosePorts =
      cp::resolvePorts(grid, looseCls, looseLabels.compId, looseLabels.count, tallInlet, tallOutlet, 0, 3);
  check(internal(looseCls, 75) == 6 && looseLabels.count == 3 && wetted(grid, looseCls) == wetted(flat, flatCls) + 6 &&
            std::any_of(loosePorts.warnings.begin(), loosePorts.warnings.end(),
                        [](const auto& w) { return w.code == "CHANNEL_UNFED"; }),
        "negative control: an unbounded seal makes room-air channel pockets above the plate");
  const auto tallCls = cp::classifyVoidsSealed(grid, tallInlet, tallOutlet, 3);
  const auto tallLabels = cp::labelComponents(grid, tallCls);
  const auto tallPorts =
      cp::resolvePorts(grid, tallCls, tallLabels.compId, tallLabels.count, tallInlet, tallOutlet, 0, 3);
  check(internal(tallCls, 75) == 0 && std::equal(flatCls.begin(), flatCls.end(), tallCls.begin()),
        "bounded seal: no VOID_INTERNAL above the plate, plate rows classify as without the component");
  check(tallLabels.count == flatLabels.count && wetted(grid, tallCls) == wetted(flat, flatCls),
        "bounded seal: channel labels and wetted faces equal the component-free grid's");
  check(flatPorts.warnings.empty() && tallPorts.warnings.empty() &&
            tallPorts.fedChannelIds == flatPorts.fedChannelIds,
        "bounded seal: same fed channels, no unfed pocket and no leak");
  // A region cell ABOVE the plate is no leak neighbour either: it does not exist without the
  // component. A sphere around (2.5, 0.5, 3.6) mm holds that air cell (k = 3) but not the
  // exterior notch under it (k = 2), which only an unguarded (b) neighbour test would flag.
  cp::VoxelGrid notched = grid;
  notched.solid[2 + 5*0 + 50] = 0;
  notched.solid[0 + 5*2 + 25] = 1;  // the probe replaces the inlet: close that channel end
  const cryo::PortRegion probe = cryo::PortSphere{{0.0025, 0.0005, 0.0036}, 0.0004};
  const auto notchedCls = cp::classifyVoidsSealed(notched, probe, outlet, 3);
  const auto notchedLabels = cp::labelComponents(notched, notchedCls);
  check(cp::pointInRegion(probe, 0.0025, 0.0005, 0.0035) && !cp::pointInRegion(probe, 0.0025, 0.0005, 0.0025) &&
            notchedCls[2 + 50] == cc::VOID_OUTSIDE &&
            leaks(cp::resolvePorts(notched, notchedCls, notchedLabels.compId, notchedLabels.count, probe,
                                   outlet, 0, 3)) == 0,
        "an above-plate region cell beside an exterior notch is not a leak once bounded");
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
  assemblySplitMatchesAnalyticBox();
  steppedAdjacencyAndRecovery();
  shapedRegionsAndWetting();
  refusalsAndCaps();
  componentGeometryEdges();
  regionKeysStayUnique();
  upperComponentPortBounds();
  return cryo::testing::exitCode();
}
