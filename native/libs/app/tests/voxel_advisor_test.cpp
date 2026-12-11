// ============================================================================================
// voxel_advisor_test.cpp — E14 (D-E14-24): the voxel-size advisor.
//
// Framework-free (cryo::testing check/exitCode). Every number below is a REALIZED value: it was
// produced by the first run of this test against voxel_advisor.cpp on 2026-09-26 and pinned
// here, with the hand-derivation beside it so a future reader can tell a deliberate change from
// a regression.
//
// Geometry of record for the cap cases: the 60 x 60 x 8 mm sample plate — the same rig the E14
// kickoff's resolution table and its "the solid cap binds first" risk bullet were measured on
// (PLAN-E14-kickoff.md, "Risks and model boundaries").
// ============================================================================================
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/voxel_advisor.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using cryo::app::MeshBoundsPair;
using cryo::app::recommendVoxelSize;
using cryo::app::VoxelCapToRaise;
using cryo::app::VoxelSizeRecommendation;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// ---- The structural ceiling (MAX_STRUCTURAL_CELLS, voxelize.hpp), pinned as a literal rather
// than included: cryo_plate is a PRIVATE dependency of cryo_app, so its headers do not reach this
// test. E19 no-cap: there is no default cap, so an absent key resolves to this ceiling; the advisor
// reports the caps it actually resolved, so a default reintroduced in the advisor fails this test.
constexpr int64_t kMaxStructuralCells = 2'147'483'647;

/// The 60 x 60 x 8 mm sample plate's bbox, meters.
MeshBoundsPair samplePlateBounds() {
  return MeshBoundsPair{std::array<double, 3>{0.0, 0.0, 0.0},
                        std::array<double, 3>{0.06, 0.06, 0.008}};
}

cryo::PlateSimInput baseInput(double voxelSize) {
  cryo::PlateSimInput in;
  in.voxelSize = voxelSize;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 6000.0;
  in.Tcoolant = 253.15;
  return in;
}

cryo::HeatSourceRect rect(const char* label, double x, double y, double w, double d, double p) {
  cryo::HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = p;
  r.label = std::string(label);
  return r;
}

cryo::SourceBodySpec body(const char* id, double x, double y, double w, double d, double h,
                          double p) {
  cryo::SourceBodySpec b;
  b.id = id;
  b.x = x;
  b.y = y;
  b.w = w;
  b.d = d;
  b.h = h;
  b.power = p;
  return b;
}

cryo::HeatRegionSpec region(const char* id, double x, double y, double z, double w, double d,
                            double h, double p) {
  cryo::HeatRegionSpec r;
  r.id = id;
  r.x = x;
  r.y = y;
  r.z = z;
  r.w = w;
  r.d = d;
  r.h = h;
  r.power = p;
  return r;
}

/// A degenerate two-triangle soup spanning the sample plate's bbox: meshBounds only scans
/// vertices, so this is enough to exercise the mesh-derived overload.
cryo::TriangleMesh sampleBoxMeshCorners() {
  cryo::TriangleMesh m;
  m.positions = {0.0f,  0.0f,  0.0f,   0.06f, 0.0f,  0.0f,   0.0f,  0.06f, 0.0f,
                 0.06f, 0.06f, 0.008f, 0.0f,  0.06f, 0.008f, 0.06f, 0.0f,  0.008f};
  return m;
}

/// The offer's value is written STRAIGHT into plate.voxelSize, so the pins are bit-exact: an
/// ulp of drift would make the applied number stop comparing equal to the number the card
/// printed (the reason floorToTwoSigFigs reconstructs through an exact power of ten).
bool exactly(double a, double b) { return a == b; }

}  // namespace

int main() {
  // ==========================================================================================
  // (1) A BODY THINNER THAN 2 CELLS — the headline case: a 0.8 mm die on a 1 mm grid.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());

    check(r.hasRecommendation, "(1) a 0.8 mm body on a 1 mm grid fires the offer");
    // 0.8 mm smallest extent / 2 = 0.4 mm; already 2 significant figures.
    check(exactly(r.recommendedDx, 4e-4), "(1) recommendedDx == 0.0004 m (REALIZED)");
    check(r.limitingFeature == "source body \"gpu-1\"", "(1) limitingFeature (REALIZED)");
    check(r.reason ==
              "The smallest authored feature is source body \"gpu-1\", 0.8 mm across (height); "
              "two voxels through it needs 0.4 mm or finer.",
          "(1) reason string (REALIZED)", r.reason);
    // 60/0.4 = 150, 60/0.4 = 150, 8/0.4 = 20 -> 450,000 bbox cells; the body augments the grid
    // downward by ceil(0.8/0.4) = 2 layers over the full 150 x 150 footprint (+45,000).
    check(r.projectedTotalCells == 495'000, "(1) projectedTotalCells == 495,000 (REALIZED)");
    // 450,000 (the plate bbox upper bound) + 40 x 75 x 2 = 6,000 body cells.
    check(r.projectedSolidCells == 456'000, "(1) projectedSolidCells == 456,000 (REALIZED)");
    check(!r.exceedsCaps, "(1) no key: 456,000 solid / 495,000 total crosses no cap");
    check(r.capToRaise == VoxelCapToRaise::None, "(1) no cap to raise");
    check(r.totalCellsOverCap == 0 && r.solidCellsOverCap == 0, "(1) over-cap amounts are 0");
    check(r.activeTotalCap == kMaxStructuralCells,
          "(1) activeTotalCap == MAX_STRUCTURAL_CELLS with no key (E19 no-cap)");
    check(r.activeSolidCap == kMaxStructuralCells,
          "(1) activeSolidCap == MAX_STRUCTURAL_CELLS with no key (E19 no-cap)");
  }
  {
    // (1b) E19 no-cap: the same body on a 200 x 200 x 160 mm bounding box projects about 100M
    // cells at 0.4 mm. With no key there is no cap to cross.
    cryo::PlateSimInput in = baseInput(1e-3);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const MeshBoundsPair huge{std::array<double, 3>{0.0, 0.0, 0.0},
                              std::array<double, 3>{0.2, 0.2, 0.16}};
    const VoxelSizeRecommendation r = recommendVoxelSize(in, huge);
    check(r.hasRecommendation && exactly(r.recommendedDx, 4e-4),
          "(1b) the 0.8 mm body still recommends 0.4 mm");
    check(r.projectedTotalCells >= 100'000'000 && r.projectedSolidCells >= 100'000'000,
          "(1b) the projection is at least 100M cells",
          std::to_string(r.projectedTotalCells) + " total, " +
              std::to_string(r.projectedSolidCells) + " solid");
    check(!r.exceedsCaps && r.capToRaise == VoxelCapToRaise::None &&
              r.totalCellsOverCap == 0 && r.solidCellsOverCap == 0,
          "(1b) no key: a 100M-cell projection crosses no cap");
    check(r.activeTotalCap == kMaxStructuralCells && r.activeSolidCap == kMaxStructuralCells,
          "(1b) no key: the active caps are the structural ceiling");
  }
  {
    // (1c) E19 no-cap: a projection that saturates past the structural ceiling (a 2 m cube at
    // 0.4 mm) still crosses no cap with no key; the solver's own limit is not a cap the advisor
    // offers to raise.
    cryo::PlateSimInput in = baseInput(1e-3);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const MeshBoundsPair cube{std::array<double, 3>{0.0, 0.0, 0.0},
                              std::array<double, 3>{2.0, 2.0, 2.0}};
    const VoxelSizeRecommendation r = recommendVoxelSize(in, cube);
    check(r.projectedTotalCells == kMaxStructuralCells + 1,
          "(1c) the projection saturates past the structural ceiling",
          std::to_string(r.projectedTotalCells));
    check(!r.exceedsCaps && r.capToRaise == VoxelCapToRaise::None &&
              r.totalCellsOverCap == 0 && r.solidCellsOverCap == 0,
          "(1c) no key: a saturated projection crosses no cap");
  }

  // ==========================================================================================
  // (2) A REGION FINER THAN A VOXEL — the region, not its host body, sets the recommendation.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.maxTotalCells = 2'500'000;
    in.maxSolidCells = 600'000;
    cryo::SourceBodySpec b = body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.002, 100.0);
    b.regions.push_back(region("hot", 0.004, 0.004, 0.0, 0.003, 0.003, 0.0005, 60.0));
    in.sourceBodies.push_back(b);
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());

    check(r.hasRecommendation, "(2) a 0.5 mm-thick region on a 1 mm grid fires the offer");
    // The body's own smallest extent is 2 mm (-> 1 mm, NOT finer than the grid); the region's
    // 0.5 mm height wins: 0.5 / 2 = 0.25 mm.
    check(exactly(r.recommendedDx, 2.5e-4), "(2) recommendedDx == 0.00025 m (REALIZED)");
    check(r.limitingFeature == "heat region \"hot\" in source body \"gpu-1\"",
          "(2) limitingFeature names the region AND its body (REALIZED)", r.limitingFeature);
    check(r.reason ==
              "The smallest authored feature is heat region \"hot\" in source body \"gpu-1\", "
              "0.5 mm across (height); two voxels through it needs 0.25 mm or finer.",
          "(2) reason string (REALIZED)", r.reason);
    // 240 x 240 x 32 = 1,843,200 bbox cells; the 2 mm body augments by ceil(2/0.25) = 8 layers
    // over 240 x 240 (+460,800).
    check(r.projectedTotalCells == 2'304'000, "(2) projectedTotalCells == 2,304,000 (REALIZED)");
    // 1,843,200 + 64 x 120 x 8 = 61,440 body cells.
    check(r.projectedSolidCells == 1'904'640, "(2) projectedSolidCells == 1,904,640 (REALIZED)");
    // Total (2,304,000) still clears 2.5 M; solid (1,904,640) does NOT clear 600 k.
    check(r.exceedsCaps, "(2) the recommendation crosses a cap");
    check(r.capToRaise == VoxelCapToRaise::Solid, "(2) the SOLID cap is the one to raise");
    check(r.totalCellsOverCap == 0, "(2) total cap not crossed");
    check(r.solidCellsOverCap == 1'304'640, "(2) solid over by 1,304,640 cells (REALIZED)");
  }

  // ==========================================================================================
  // (3) A RECT NARROWER THAN 2 CELLS — a 2-D load map with no bodies at all.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.load.sources.push_back(rect("die", 0.020, 0.015, 0.0015, 0.030, 400.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());

    check(r.hasRecommendation, "(3) a 1.5 mm-wide rect on a 1 mm grid fires the offer");
    check(exactly(r.recommendedDx, 7.5e-4), "(3) recommendedDx == 0.00075 m (REALIZED)");
    check(r.limitingFeature == "heat source \"die\"", "(3) limitingFeature (REALIZED)");
    check(r.reason ==
              "The smallest authored feature is heat source \"die\", 1.5 mm across (width); "
              "two voxels through it needs 0.75 mm or finer.",
          "(3) reason string (REALIZED)", r.reason);
    // 80 x 80 x 11 = 70,400. No body and no slab -> no augmentation, so the solid projection is
    // the plate bbox upper bound alone and equals the total.
    check(r.projectedTotalCells == 70'400, "(3) projectedTotalCells == 70,400 (REALIZED)");
    check(r.projectedSolidCells == 70'400, "(3) projectedSolidCells == 70,400 (REALIZED)");
    check(!r.exceedsCaps, "(3) 70,400 clears both caps");
  }
  {
    // An UNLABELED rect falls back to its 1-based authoring index.
    cryo::PlateSimInput in = baseInput(1e-3);
    cryo::HeatSourceRect r1 = rect("", 0.040, 0.0, 0.0015, 0.030, 100.0);
    r1.label.reset();
    in.load.sources.push_back(rect("wide", 0.0, 0.0, 0.030, 0.030, 100.0));
    in.load.sources.push_back(r1);
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(r.limitingFeature == "heat source #2",
          "(3b) an unlabeled rect names its 1-based index (REALIZED)", r.limitingFeature);
  }

  // ==========================================================================================
  // (4) AN IHS SLAB UNDER 2 LAYERS — the E8 addedLayers >= 2 rule (simulate_prep.hpp:484)
  //     generalized: ceil(0.9 / 1.0) == 1 layer today, so the advisor offers the size that
  //     buys the second layer.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.ihsBlock = cryo::IhsBlockSpec{0.015, 0.015, 0.030, 0.030, 0.9};
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());

    check(r.hasRecommendation, "(4) a 0.9 mm slab on a 1 mm grid fires the offer");
    check(exactly(r.recommendedDx, 4.5e-4), "(4) recommendedDx == 0.00045 m (REALIZED)");
    check(r.limitingFeature == "the IHS slab", "(4) limitingFeature (REALIZED)");
    check(r.reason ==
              "The smallest authored feature is the IHS slab, 0.9 mm across (thickness); "
              "two voxels through it needs 0.45 mm or finer.",
          "(4) reason string (REALIZED)", r.reason);
    // 134 x 134 x 18 = 323,208 bbox cells. THREE added layers, not two, and deliberately so:
    // the projection mirrors augmentGridForIhs's PLAIN ceil(t/dx) (voxelize.cpp:463, no
    // epsilon), and 0.9 mm / 0.45 mm is 2.0000000000000004 in binary because quantizing DOWN
    // put dx one ulp below t/2. The rule the advisor promises is "at least 2 layers", so 3 is
    // safe — and pinning the engine's own arithmetic is the point of a projection. 3 x 17,956
    // = 53,868 added cells.
    check(r.projectedTotalCells == 377'076, "(4) projectedTotalCells == 377,076 (REALIZED)");
    // 323,208 + 67 x 67 x 3 = 13,467 slab cells.
    check(r.projectedSolidCells == 336'675, "(4) projectedSolidCells == 336,675 (REALIZED)");
    check(!r.exceedsCaps, "(4) clears both caps");
  }

  // ==========================================================================================
  // (5) THE NO-RECOMMENDATION CASE — the offer fires ONLY when recommendedDx < voxelSize.
  // ==========================================================================================
  {
    // Same 0.8 mm body as (1), but the grid is ALREADY 0.1 mm: the data does not need it finer.
    cryo::PlateSimInput in = baseInput(1e-4);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(!r.hasRecommendation, "(5) a grid FINER than the data needs never offers");
    check(exactly(r.recommendedDx, 4e-4),
          "(5) the computed minimum is still reported (0.0004 m) — only the gate is off");
  }
  {
    // Exactly at the boundary: 2 cells across the body is already satisfied. Strict `<`.
    cryo::PlateSimInput in = baseInput(4e-4);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(!r.hasRecommendation, "(5b) recommendedDx == voxelSize does NOT fire (strict <)");
  }
  {
    // Nothing authored at all -> no feature, no recommendation, no strings, no projection.
    cryo::PlateSimInput in = baseInput(1e-3);
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(!r.hasRecommendation, "(5c) an empty design never offers");
    check(exactly(r.recommendedDx, 0.0), "(5c) recommendedDx == 0");
    check(r.reason.empty() && r.limitingFeature.empty(), "(5c) no strings");
    check(r.projectedTotalCells == 0 && r.projectedSolidCells == 0, "(5c) no projection");
    check(r.activeTotalCap == kMaxStructuralCells && r.activeSolidCap == kMaxStructuralCells,
          "(5c) the caps are still reported (the structural ceiling with no key)");
  }
  {
    // A non-positive voxel size cannot be "too coarse" — the panel already warns about it.
    cryo::PlateSimInput in = baseInput(0.0);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(!r.hasRecommendation, "(5d) voxelSize == 0 never offers");
  }

  // ==========================================================================================
  // (6) A RECOMMENDATION THAT WOULD CROSS A CAP — which cap, and by how much.
  //     The plan's risk bullet says the SOLID cap binds first on this plate; it does.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.maxTotalCells = 2'500'000;
    in.maxSolidCells = 600'000;
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0007, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());

    check(r.hasRecommendation, "(6) a 0.7 mm body on a 1 mm grid fires the offer");
    check(exactly(r.recommendedDx, 3.5e-4), "(6) recommendedDx == 0.00035 m (REALIZED)");
    // 172 x 172 x 23 = 680,432 bbox cells (the plan's "~680 k total at 0.35 mm"), + 2 added
    // layers over 172 x 172 = 59,168.
    check(r.projectedTotalCells == 739'600, "(6) projectedTotalCells == 739,600 (REALIZED)");
    // 680,432 + 46 x 86 x 2 = 7,912 body cells.
    check(r.projectedSolidCells == 688'344, "(6) projectedSolidCells == 688,344 (REALIZED)");
    check(r.exceedsCaps, "(6) the offer crosses a cap");
    check(r.capToRaise == VoxelCapToRaise::Solid,
          "(6) the SOLID cap binds first on the 60 x 60 x 8 plate (plan risk bullet)");
    check(r.totalCellsOverCap == 0, "(6) 739,600 still clears the 2.5 M total cap");
    check(r.solidCellsOverCap == 88'344, "(6) solid over by 88,344 cells (REALIZED)");
  }
  {
    // A 120 x 120 x 20 mm plate at the same 0.35 mm crosses BOTH caps.
    cryo::PlateSimInput in = baseInput(1e-3);
    in.maxTotalCells = 2'500'000;
    in.maxSolidCells = 600'000;
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0007, 100.0));
    const MeshBoundsPair big{std::array<double, 3>{0.0, 0.0, 0.0},
                             std::array<double, 3>{0.12, 0.12, 0.02}};
    const VoxelSizeRecommendation r = recommendVoxelSize(in, big);
    // 343 x 343 x 58 = 6,823,642 bbox cells + 2 x 117,649 added layers.
    check(r.projectedTotalCells == 7'058'940, "(6b) projectedTotalCells == 7,058,940 (REALIZED)");
    check(r.projectedSolidCells == 6'831'554, "(6b) projectedSolidCells == 6,831,554 (REALIZED)");
    check(r.capToRaise == VoxelCapToRaise::Both, "(6b) BOTH caps would have to be raised");
    check(r.totalCellsOverCap == 4'558'940, "(6b) total over by 4,558,940 cells (REALIZED)");
    check(r.solidCellsOverCap == 6'231'554, "(6b) solid over by 6,231,554 cells (REALIZED)");
  }
  {
    // (6c) E19 no-cap: the advisor reads the design's keys and nothing else. A 150 x 150 x 20 mm
    // plate at the same 0.35 mm projects past 10M total and 5M solid cells (the removed defaults):
    // with no key it crosses no cap; with keys of 8,000,000 / 4,000,000, both below the projection,
    // it crosses both, by the projection minus the key.
    const MeshBoundsPair wide{std::array<double, 3>{0.0, 0.0, 0.0},
                              std::array<double, 3>{0.15, 0.15, 0.02}};
    cryo::PlateSimInput in = baseInput(1e-3);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0007, 100.0));
    const VoxelSizeRecommendation none = recommendVoxelSize(in, wide);
    check(none.projectedTotalCells > 10'000'000 && none.projectedSolidCells > 5'000'000,
          "(6c) the projection is past 10M total and 5M solid cells",
          std::to_string(none.projectedTotalCells) + " total, " +
              std::to_string(none.projectedSolidCells) + " solid");
    check(!none.exceedsCaps && none.capToRaise == VoxelCapToRaise::None &&
              none.totalCellsOverCap == 0 && none.solidCellsOverCap == 0,
          "(6c) no key: a projection past 10M / 5M crosses no cap");
    in.maxTotalCells = 8'000'000;
    in.maxSolidCells = 4'000'000;
    const VoxelSizeRecommendation r = recommendVoxelSize(in, wide);
    check(r.exceedsCaps && r.capToRaise == VoxelCapToRaise::Both,
          "(6c) keys below the projection: both caps would have to be raised");
    check(r.activeTotalCap == 8'000'000 && r.activeSolidCap == 4'000'000,
          "(6c) the keys are the active caps");
    check(r.totalCellsOverCap == none.projectedTotalCells - 8'000'000 &&
              r.solidCellsOverCap == none.projectedSolidCells - 4'000'000,
          "(6c) over by the projection minus the key",
          std::to_string(r.totalCellsOverCap) + " total, " +
              std::to_string(r.solidCellsOverCap) + " solid");
  }

  // ==========================================================================================
  // (7) QUANTIZATION — DOWN to 2 significant figures, never up.
  // ==========================================================================================
  {
    // 1.23 mm / 2 = 0.615 mm -> 0.61 mm (DOWN; 0.62 would under-resolve the feature).
    cryo::PlateSimInput in = baseInput(1e-3);
    in.load.sources.push_back(rect("odd", 0.0, 0.0, 0.00123, 0.030, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(exactly(r.recommendedDx, 6.1e-4), "(7) 0.615 mm quantizes DOWN to 0.61 mm (REALIZED)");
    check(r.reason ==
              "The smallest authored feature is heat source \"odd\", 1.23 mm across (width); "
              "two voxels through it needs 0.61 mm or finer.",
          "(7) reason carries both the measured extent and the rounded offer (REALIZED)",
          r.reason);
    check(r.projectedTotalCells == 137'214, "(7) 99 x 99 x 14 == 137,214 cells (REALIZED)");
  }
  {
    // A decade boundary: 20 mm / 2 = 10 mm stays 10 mm (two significant figures, not one).
    cryo::PlateSimInput in = baseInput(0.02);
    in.load.sources.push_back(rect("slab", 0.0, 0.0, 0.020, 0.040, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(exactly(r.recommendedDx, 0.01), "(7b) 10 mm quantizes to 10 mm (REALIZED)");
    check(r.hasRecommendation, "(7b) 10 mm < 20 mm fires");
    check(r.projectedTotalCells == 36, "(7b) 6 x 6 x 1 == 36 cells (REALIZED)");
  }

  // ==========================================================================================
  // (8) DETERMINISM OF THE MINIMUM — an exact tie keeps the FIRST feature in authoring order.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.load.sources.push_back(rect("first", 0.0, 0.0, 0.0015, 0.030, 100.0));
    in.load.sources.push_back(rect("second", 0.020, 0.0, 0.0015, 0.030, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in, samplePlateBounds());
    check(r.limitingFeature == "heat source \"first\"", "(8) a tie keeps the first authored");
  }

  // ==========================================================================================
  // (9) THE TWO OVERLOADS AGREE — mesh-derived bbox == the store's cached meshBounds.
  // ==========================================================================================
  {
    cryo::PlateSimInput in = baseInput(1e-3);
    in.mesh = sampleBoxMeshCorners();
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation fromMesh = recommendVoxelSize(in);
    const VoxelSizeRecommendation fromBounds = recommendVoxelSize(in, samplePlateBounds());
    check(fromMesh.projectedTotalCells == fromBounds.projectedTotalCells &&
              fromMesh.projectedSolidCells == fromBounds.projectedSolidCells,
          "(9) the mesh overload and the bounds overload project the same grid");
    check(fromMesh.projectedTotalCells == 495'000, "(9) ... and it is the (1) grid (REALIZED)");
  }
  {
    // No mesh and no bounds: the recommendation still stands, the projection stays absent.
    cryo::PlateSimInput in = baseInput(1e-3);
    in.sourceBodies.push_back(body("gpu-1", 0.020, 0.015, 0.016, 0.030, 0.0008, 100.0));
    const VoxelSizeRecommendation r = recommendVoxelSize(in);
    check(r.hasRecommendation && exactly(r.recommendedDx, 4e-4),
          "(9b) no mesh -> the offer still computes");
    check(r.projectedTotalCells == 0 && !r.exceedsCaps, "(9b) ... with no projection");
  }

  {
    auto in = baseInput(.002);
    auto bottom = body("bottom", 0, 0, 9, 9, 9, 60);
    auto top = bottom;
    bottom.component = 0; top.component = 1;
    in.sourceBodies = {bottom, top};
    in.sourceBodyComponents = {cryo::TriangleMesh{{.02f,.02f,-.002f,.04f,.04f,0.f}},
                              cryo::TriangleMesh{{.02f,.02f,.008f,.04f,.04f,.010f}}};
    const MeshBoundsPair bounds{{{0,0,0}, {.06,.06,.008}}};
    const auto r = recommendVoxelSize(in, bounds);
    // The f32 top vertices span slightly LESS than 2 mm. The advisor's existing round-DOWN
    // contract consequently offers 0.99 mm; it must not round up past the measured extent.
    check(exactly(r.recommendedDx, .00099), "component advisor uses CAD extent, not stale box dimensions");
    check(r.projectedTotalCells == 52'094,
          "component advisor accounts for BOTH directions from the rounded plate lattice (61*61*14)");
    const std::vector<std::optional<MeshBoundsPair>> exactBounds{
        MeshBoundsPair{{{.02,.02,-.002}, {.04,.04,0}}},
        MeshBoundsPair{{{.02,.02,.008}, {.04,.04,.010}}}};
    const auto cached = recommendVoxelSize(in, bounds, &exactBounds);
    check(exactly(cached.recommendedDx, .001) && cached.projectedTotalCells == 43'200,
          "cached component bounds avoid mesh copies and include both extension directions");
  }
  {
    // f32 noise is not an overhang. The plate's f32 top (0.008f = 0.00800000038 m) rounds to
    // nz = 8 at dx = 1 mm, so the synthetic lattice top is exactly 0.008; a component flush with
    // that f32 top overhangs it by 3.8e-10 m, below the engine's dx * 1e-6 gate
    // (augmentComponentBodies), and the engine adds NO layer. Neither may the advisor:
    // 60 * 60 * 8 = 28,800, where the ungated projection added a phantom 3,600-cell layer.
    auto in = baseInput(.001);
    auto die = body("die", 0, 0, 9, 9, 9, 60);
    die.component = 0;
    die.regions = {region("hot", 0, 0, 0, .002, .002, .002, 10)};
    in.sourceBodies = {die};
    in.sourceBodyComponents = {cryo::TriangleMesh{{.02f, .02f, .004f, .04f, .04f, .008f}}};
    const MeshBoundsPair bounds{{{0, 0, 0}, {.06, .06, static_cast<double>(.008f)}}};
    const auto r = recommendVoxelSize(in, bounds);
    check(exactly(r.recommendedDx, .001) && r.projectedTotalCells == 28'800,
          "a component flush with the plate's f32 top projects no upper layer (60*60*8)");
  }
  {
    // The same flush top at dx = 0.25 mm, where the 3.8e-10 m f32 overshoot EXCEEDS dx * 1e-6
    // (2.5e-10): an absolute-eps test projected a phantom 240 * 240 layer. The plate's own nz
    // (32) absorbs it, so the engine adds none (component_body_test) and neither may the advisor.
    // A real 0.5 mm overhang still projects its two layers (the engine's topDim - nz).
    auto in = baseInput(.001);
    auto die = body("die", 0, 0, 9, 9, 9, 60);
    die.component = 0;
    die.regions = {region("hot", 0, 0, 0, .0005, .0005, .0005, 10)};
    in.sourceBodies = {die};
    in.sourceBodyComponents = {cryo::TriangleMesh{{.02f, .02f, .004f, .04f, .04f, .008f}}};
    const MeshBoundsPair bounds{{{0, 0, 0}, {.06, .06, static_cast<double>(.008f)}}};
    const auto r = recommendVoxelSize(in, bounds);
    check(exactly(r.recommendedDx, .00025) && r.projectedTotalCells == 1'843'200,
          "a component flush with the plate's f32 top projects no upper layer at 0.25 mm (240*240*32)");
    in.sourceBodyComponents = {cryo::TriangleMesh{{.02f, .02f, .004f, .04f, .04f, .0085f}}};
    const auto over = recommendVoxelSize(in, bounds);
    check(exactly(over.recommendedDx, .00025) && over.projectedTotalCells == 1'958'400,
          "a real 0.5 mm overhang still projects its two upper layers at 0.25 mm (240*240*34)");
  }
  return exitCode();
}
