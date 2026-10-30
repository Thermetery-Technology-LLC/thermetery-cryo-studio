// ============================================================================================
// heat_region_test — E14/M1 heat regions inside a source body (D-E14-3/4/11/16/18).
//
// The lane's whole engine change is that one expression at simulate_prep.hpp
//     const double perCell = t.body->power / static_cast<double>(t.cells.size());
// becomes a PARTITION of the body's cell list. These gates are the M1 acceptance list:
//
//  (i)   absent ⇒ byte-identical — with `regions` empty the result carries NO loadPlacements
//        block. (The byte half of (i) — the CLI dump of plate-e13-two-dies-p1.design.json
//        unmoved before/after the branch, 48 goldens, ctest -LE gpu — is run outside this file
//        and recorded in the lane report; it cannot be expressed as an in-process assertion.)
//  (ii)  partition completeness on the PURE function: 800 = 72 claimed + 728 unclaimed (`==`).
//  (iii) conservation: Σ over the per-cell powers the prep pushes == the body power to 1e-12,
//        appliedPower == 100.0 (`==`), energyBalance.relError < 1e-8.
//  (iv)  THE DIMENSIONLESS GATE. For an N-layer body of footprint area A with adiabatic flanks
//        and bottom, summing the 3-D FV equation over a horizontal layer cancels every lateral
//        flux, leaving EXACTLY
//            mean(T_m) − mean(T_{m+1}) = F_m·dx/(k·A),   F_m = Σ_{i≤m} P_i
//        so T_0 − T_{N−1} = (P·dx/(k·A))·Σ_{m≤N−2} F_m. Uniform gives P(N−1)/2; all-power-in-
//        the-far-layer gives P(N-1); mating-layer-only gives 0. The RATIO far/uniform is
//        therefore EXACTLY 2 for every N, dx, k and A — a pure number with no material,
//        geometry or resolution left in it. Demonstrated over four (N, dx, k, A) combinations.
//  (v)   the shipped uniform closed form P·dx·(N−1)/(2kA) still holds, and ONE region covering
//        the whole body at 100 % of its power reproduces the uniform field — bit-for-bit, not
//        merely to 1e-9 K, because the partition's single perCell is the SAME double.
//  (vi)  realized-footprint readout on the reference two-die rig at dx = 1.0 and 0.5 mm.
//  (vii) junction payoff — the same 100 W concentrated into a centred 8×15 mm region.
//  (viii) refusals + warnings with exact multiplicities.
//  (x)   a second in-process run is bitEqualF32. (Thread-count byte-replay and GPU-vs-CPU are
//        CLI-level checks, recorded in the lane report.)
//
// COOLPROP-FREE. Rigs: the 20×20×6 mm single-channel waterblock (ihs_test / source_body_test)
// for the analytics, and the 60×60×8 mm sample cold plate with the two silicon dies of
// tests/fixtures/plate-e13-two-dies-p1.design.json for the realized numbers.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "cryo/plate/heat_region.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/transient.hpp"
#include "cryo/plate/voxelize.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// ---- rigs -----------------------------------------------------------------------------------

// 20×20×6 mm copper block, one enclosed 4 mm channel (the ihs_test / source_body_test rig).
cryo::PlateSimInput blockInput(double dx) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
  in.voxelSize = dx;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  return in;
}

// The reference two-die rig, built to match tests/fixtures/plate-e13-two-dies-p1.design.json
// field for field (60×60×8 mm sample cold plate, copper, h = 5000, Tcoolant = 250 K, two
// 16×30×2 mm silicon dies at 100 W with 17.5 / 55.0 K·mm²/W effective interfaces). The uniform
// Tmax it produces is pinned below against the CLI dump of that fixture.
cryo::PlateSimInput twoDieInput(double dx) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = dx;
  in.material = cryo::PlateMaterial{"copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 250.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  for (int n = 0; n < 2; ++n) {
    cryo::SourceBodySpec b;
    b.id = n == 0 ? "gpu-0" : "gpu-1";
    b.x = n == 0 ? 0.012 : 0.032;
    b.y = 0.015;
    b.w = 0.016;
    b.d = 0.030;
    b.h = 0.002;
    b.power = 100.0;
    b.material = cryo::PlateMaterial{"silicon", 150.0};
    in.sourceBodies.push_back(std::move(b));
  }
  cryo::InterfaceSpec a{"gpu-0", "plate", 5.0};
  a.timThicknessMm = 0.05;
  a.timK = 4.0;
  cryo::InterfaceSpec b{"gpu-1", "plate", 5.0};
  b.timThicknessMm = 0.20;
  b.timK = 4.0;
  in.interfaces.push_back(a);
  in.interfaces.push_back(b);
  return in;
}

cryo::SourceBodySpec die(std::string id, double x, double y, double w, double d, double h,
                         double power) {
  cryo::SourceBodySpec b;
  b.id = std::move(id);
  b.x = x;
  b.y = y;
  b.w = w;
  b.d = d;
  b.h = h;
  b.power = power;
  return b;
}

cryo::HeatRegionSpec region(std::string id, double x, double y, double z, double w, double d,
                            double h, double power) {
  cryo::HeatRegionSpec g;
  g.id = std::move(id);
  g.x = x;
  g.y = y;
  g.z = z;
  g.w = w;
  g.d = d;
  g.h = h;
  g.power = power;
  return g;
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) n++;
  return n;
}

// The results panel (ui/platelab/results_panel_model.cpp, loadPlacements rows) ties a placement
// row to its warnings by finding `region "<key>"` (a heat region) or `source "<key>"` (a rect)
// inside the MESSAGE of SOURCE_BODY_REGION_EMPTY / LOAD_FOOTPRINT_QUANTIZED. These pins hold the
// engine's wording to that contract, so a reworded message fails here and not silently there.
bool messageHas(const cryo::PlateSimResult& r, const std::string& code, const std::string& needle) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code && w.message.find(needle) != std::string::npos) return true;
  return false;
}

// Shortest-round-trip-ish formatting: realized pins are read off these strings, so 6 decimals
// (std::to_string) is not enough to re-pin a K-scale temperature at 1e-6 relative.
std::string num(double v) {
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

// The eps-EXCLUSIVE column range the body fill selects (voxelize.cpp:527-530).
struct Cols {
  int64_t i0, i1, j0, j1;
};
Cols fillCols(double x, double w, double y, double d, double dx) {
  const double eps = 1e-9 * dx;
  return {static_cast<int64_t>(std::ceil((x + eps) / dx - 0.5)),
          static_cast<int64_t>(std::floor((x + w - eps) / dx - 0.5)),
          static_cast<int64_t>(std::ceil((y + eps) / dx - 0.5)),
          static_cast<int64_t>(std::floor((y + d - eps) / dx - 0.5))};
}

double layerMean(const cryo::PlateSimResult& r, const Cols& c, int64_t k) {
  const int64_t nx = r.grid.nx, ny = r.grid.ny;
  double sum = 0;
  int64_t n = 0;
  for (int64_t j = c.j0; j <= c.j1; ++j)
    for (int64_t i = c.i0; i <= c.i1; ++i) {
      const double v = r.T[static_cast<std::size_t>(i + nx * (j + ny * k))];
      if (std::isfinite(v)) {
        sum += v;
        n++;
      }
    }
  return n > 0 ? sum / static_cast<double>(n) : std::nan("");
}

const cryo::LoadPlacementResult* placement(const cryo::PlateSimResult& r, const std::string& key) {
  if (!r.loadPlacements.has_value()) return nullptr;
  for (const cryo::LoadPlacementResult& lp : *r.loadPlacements)
    if (lp.key == key) return &lp;
  return nullptr;
}

// ---- (i) absent ⇒ absent ----------------------------------------------------------------------

void absentIsAbsent() {
  cryo::PlateSimInput in = blockInput(1e-3);
  in.load.sources.push_back(cryo::HeatSourceRect{0.007, 0.007, 0.006, 0.006, 50.0, std::string("die")});
  const cryo::PlateSimResult rect = cp::simulatePlate(in, std::nullopt);
  ct::check(rect.ok, "absent: rect-only solve ok");
  ct::check(!rect.loadPlacements.has_value(),
            "absent: no loadPlacements block on a rect-only design (M1 records regions only)");

  cryo::PlateSimInput body = blockInput(1e-3);
  body.sourceBodies.push_back(die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 50.0));
  const cryo::PlateSimResult rb = cp::simulatePlate(body, std::nullopt);
  ct::check(rb.ok, "absent: body solve ok");
  ct::check(!rb.loadPlacements.has_value(),
            "absent: a body with NO regions emits no loadPlacements block");
  ct::check(countCode(rb, "BAD_HEAT_REGION") == 0 && countCode(rb, "SOURCE_BODY_REGION_EMPTY") == 0,
            "absent: no E14 warnings on a region-less body");
}

// ---- (ii)+(iii) the partition itself, on the pure function -------------------------------------

void partitionCompleteness() {
  const double dx = 1e-3;
  // A 20×20×2 mm die on the block's underside: 20×20 columns × 2 layers = 800 cells at dx = 1 mm.
  cryo::SourceBodySpec b = die("die", 0.0, 0.0, 0.020, 0.020, 0.002, 100.0);
  b.regions.push_back(region("hot", 0.007, 0.007, 0.0, 0.006, 0.006, 0.002, 60.0));

  const cryo::TriangleMesh mesh =
      cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
  const cp::VoxelizeOutcome vox = cp::voxelize(mesh, dx, std::nullopt, std::nullopt);
  ct::check(vox.ok, "partition: rig voxelizes");
  std::vector<const cryo::SourceBodySpec*> bodies{&b};
  const cp::BodyAugmentation aug = cp::augmentGridForBodies(vox.grid, bodies);
  ct::check(aug.placements[0].status == cp::BodyPlacement::Placed, "partition: body placed");
  const std::vector<int64_t>& cells = aug.placements[0].cells;
  ct::check(static_cast<int64_t>(cells.size()) == 800,
            "partition: 20×20×2 mm die at dx = 1 mm is 800 voxels",
            "got " + std::to_string(cells.size()));

  const cp::RegionPartition part = cp::partitionBodyRegions(aug.grid.nx, aug.grid.ny, aug.grid.dx,
                                                            aug.addedLayers, b, cells);
  ct::check(part.ok(), "partition: no refusal on one in-bounds region");
  ct::check(part.regionCellCount[0] == 72, "partition: a 6×6 mm full-depth region claims 72 cells",
            "got " + std::to_string(part.regionCellCount[0]));
  ct::check(part.unclaimedCount == 728, "partition: 728 cells remain unclaimed",
            "got " + std::to_string(part.unclaimedCount));
  ct::check(part.regionCellCount[0] + part.unclaimedCount == 800,
            "partition: claimed + unclaimed == every body cell (a PARTITION, not a mask)");
  ct::check(part.regionColumnCount[0] == 36, "partition: 36 distinct footprint columns",
            "got " + std::to_string(part.regionColumnCount[0]));
  ct::check(part.regionDepthSpan[0] == 2, "partition: the full-depth region spans both layers");

  // (iii) Σ over the per-cell powers the prep pushes as Neumann sources == the body power.
  double sum = 0;
  for (double v : part.cellPower) sum += v;
  ct::check(std::abs(sum - 100.0) <= 1e-12,
            "partition: Σ per-cell power == the body power to 1e-12", "got " + num(sum));
  ct::check(part.appliedPower == 100.0, "partition: appliedPower == 100.0 exactly");
  ct::check(part.droppedPower == 0.0, "partition: nothing dropped");
  // 60 W over 72 cells, 40 W over 728 — the remainder is the body's leftover, spread uniformly.
  ct::check(part.cellPower[static_cast<std::size_t>(0)] == 40.0 / 728.0,
            "partition: an unclaimed cell carries the remainder perCell");

  // The same rig through the full solve: conservation end to end.
  cryo::PlateSimInput in = blockInput(dx);
  in.sourceBodies.push_back(b);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "partition: solve ok");
  ct::check(r.totalPower == 100.0, "partition: appliedPower == 100.0 (`==`)");
  ct::check(r.energyBalance.relError < 1e-8, "partition: energy balance relError < 1e-8",
            "got " + num(r.energyBalance.relError));
  ct::check(r.sourceBodies.has_value() && (*r.sourceBodies)[0].cellCount == 800,
            "partition: the body readout still counts every cell");
  const cryo::LoadPlacementResult* lp = placement(r, "hot");
  ct::check(lp != nullptr, "partition: a loadPlacements row for the region");
  if (lp != nullptr) {
    ct::check(lp->kind == "region", "partition: kind == region");
    ct::check(lp->cellCount == 72, "partition: row cellCount == 72");
    ct::check(lp->appliedPower == 60.0, "partition: row appliedPower == 60 W");
    ct::check(lp->depthSpanCells == 2, "partition: row depthSpanCells == 2");
    ct::check(std::abs(lp->landedArea - 36e-6) < 1e-15, "partition: landedArea == 36 mm²");
    ct::check(countCode(r, "LOAD_FOOTPRINT_QUANTIZED") == 0,
              "partition: a grid-aligned 6×6 mm region is not quantization-warned");
  }
}

// ---- (iv) the dimensionless gate ----------------------------------------------------------------

// Run one (N, dx, k, A) case three ways and return the three layer-mean spans.
struct SpanTriple {
  double uniform, far, mating;
  bool ok;
};

SpanTriple spans(double dx, int layers, double bodyK, double side, double power) {
  SpanTriple out{0, 0, 0, false};
  const double h = static_cast<double>(layers) * dx;
  // Centre the body on the 20 mm block.
  const double x0 = (0.020 - side) / 2.0;
  const Cols c = fillCols(x0, side, x0, side, dx);

  auto run = [&](const std::vector<cryo::HeatRegionSpec>& regions) -> double {
    cryo::PlateSimInput in = blockInput(dx);
    cryo::SourceBodySpec b = die("die", x0, x0, side, side, h, power);
    if (bodyK != 390.0) b.material = cryo::PlateMaterial{"silicon", bodyK};
    b.regions = regions;
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    if (!r.ok) return std::nan("");
    // The body occupies augmented layers [0, layers); bottom = 0, mating (top) = layers − 1.
    return layerMean(r, c, 0) - layerMean(r, c, static_cast<int64_t>(layers) - 1);
  };

  out.uniform = run({});
  // ALL the power in the layer FARTHEST from the mating plane: depth [(N−1)·dx, N·dx].
  out.far = run({region("far", 0.0, 0.0, static_cast<double>(layers - 1) * dx, side, side, dx,
                        power)});
  // ALL the power in the MATING layer: depth [0, dx].
  out.mating = run({region("mate", 0.0, 0.0, 0.0, side, side, dx, power)});
  out.ok = std::isfinite(out.uniform) && std::isfinite(out.far) && std::isfinite(out.mating);
  return out;
}

void dimensionlessRatio() {
  struct Case {
    const char* name;
    double dx;
    int layers;
    double k;
    double side;
    double power;
  };
  // Four combinations that move N, dx, k AND A independently — the ratio must not notice.
  const Case cases[] = {
      {"N=2 dx=1mm k=390 A=36mm2", 1e-3, 2, 390.0, 0.006, 50.0},
      {"N=3 dx=1mm k=150 A=36mm2", 1e-3, 3, 150.0, 0.006, 50.0},
      {"N=4 dx=1mm k=150 A=64mm2", 1e-3, 4, 150.0, 0.008, 80.0},
      {"N=6 dx=0.5mm k=150 A=36mm2", 5e-4, 6, 150.0, 0.006, 50.0},
  };
  for (const Case& c : cases) {
    const SpanTriple s = spans(c.dx, c.layers, c.k, c.side, c.power);
    ct::check(s.ok, std::string("ratio[") + c.name + "]: all three solves ok");
    if (!s.ok) continue;
    // The shipped uniform closed form, as a sanity anchor on the denominator (acceptance (v)).
    const double A = c.side * c.side;
    const double expectUniform =
        c.power * c.dx * static_cast<double>(c.layers - 1) / (2.0 * c.k * A);
    ct::check(std::abs(s.uniform - expectUniform) < 5e-3,
              std::string("ratio[") + c.name + "]: uniform span matches P·dx·(N−1)/(2kA) to 5 mK",
              "got " + num(s.uniform) + " expected " + num(expectUniform));
    // THE gate: all-power-in-the-far-layer over uniform is EXACTLY 2, dimensionlessly.
    const double ratio = s.far / s.uniform;
    ct::check(std::abs(ratio - 2.0) <= 2.0 * 5e-4,
              std::string("ratio[") + c.name + "]: far/uniform == 2.000 (± 5e-4 rel, the plan band)",
              "got " + num(ratio));
    // REALIZED, and much tighter than the plan's 5e-4 band allowed for: 2, 2.0000003662110357,
    // 2.0000004577638117, 2.0000002197266178 — max 4.6e-7 relative. The plan expected 3-D edge
    // spreading NOT to cancel between the two profiles; the layer-mean derivation shows it
    // cancels EXACTLY (every lateral flux is internal or adiabatic), so what is left is the f32
    // quantization of `PlateSimResult::T`, averaged down over the footprint. Pinned at 1e-5 rel,
    // a ~20x margin over the realized worst case.
    ct::check(std::abs(ratio - 2.0) <= 2.0 * 1e-5,
              std::string("ratio[") + c.name + "]: far/uniform == 2 to the REALIZED 1e-5 rel",
              "got " + num(ratio));
    // ... and mating-layer-only is exactly 0: no flux crosses any internal body face. Exactly 0
    // in exact arithmetic; REALIZED 0 / 2.5e-6 / 3.4e-6 / -5.7e-6 K, which is the f32 field
    // quantization floor (one float ULP at 300 K is 3.05e-5 K) — the plan's 1e-9 K is not
    // reachable through an f32 result array at any solver tolerance.
    ct::check(std::abs(s.mating) <= 1e-5,
              std::string("ratio[") + c.name + "]: mating-layer-only span is 0 to 1e-5 K",
              "got " + num(s.mating));
  }
}

// ---- (v) a whole-body region reproduces the uniform field ---------------------------------------

void wholeBodyRegionIsUniform() {
  cryo::PlateSimInput uni = blockInput(1e-3);
  uni.sourceBodies.push_back(die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 50.0));
  const cryo::PlateSimResult ru = cp::simulatePlate(uni, std::nullopt);

  cryo::PlateSimInput reg = blockInput(1e-3);
  cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 50.0);
  b.regions.push_back(region("all", 0.0, 0.0, 0.0, 0.006, 0.006, 0.003, 50.0));
  reg.sourceBodies.push_back(std::move(b));
  const cryo::PlateSimResult rr = cp::simulatePlate(reg, std::nullopt);

  ct::check(ru.ok && rr.ok, "whole: both solves ok");
  ct::check(ct::bitEqualF32(ru.T, rr.T),
            "whole: one region at 100 % over every body cell reproduces the uniform field "
            "BIT-for-bit (the partition's single perCell is the same double)");
  ct::check(std::abs(ru.Tmax - rr.Tmax) <= 1e-9, "whole: Tmax within 1e-9 K",
            "delta " + num(rr.Tmax - ru.Tmax));
  const cryo::LoadPlacementResult* lp = placement(rr, "all");
  ct::check(lp != nullptr && lp->cellCount == 108 && lp->depthSpanCells == 3,
            "whole: the placement row covers all 6×6×3 cells");
  ct::check(rr.totalPower == 50.0, "whole: appliedPower unchanged");
}

// ---- (vi)+(vii) realized footprint + junction payoff on the reference rig ------------------------

// The uniform two-die rig at dx = 1 mm, pinned against the CLI dump of
// tests/fixtures/plate-e13-two-dies-p1.design.json taken on this box before the M1 branch.
constexpr double kUniformTmax1mm = 275.8391334334542;      // REALIZED (pre-M1 CLI dump)
constexpr double kUniformDrop1mm = 11.458338062416042;     // REALIZED gpu-1 interfaceDrop, K
// The shrunken-die UPPER BOUND from the plan's "Why" (a smaller BODY, not a region).
constexpr double kShrunkenDieTmax1mm = 325.64617;
// REALIZED on the first M1 run on this box and pinned EXACT at 1e-6 relative (acceptance (vii)).
constexpr double kRegionTmax1mm = 295.47102484353917;
constexpr double kRegionTmax05mm = 293.94022839066122;
// REALIZED: the SHIPPED uniform baseline on this rig already balances to 4.79e-8, not the 1e-8
// the 20x20 die rig reaches (see partitionCompleteness). The honest gate on the reference rig is
// therefore a NON-REGRESSION one — concentrating the load must not make conservation worse — and
// the realized region value (3.51e-8) is in fact BETTER than the uniform baseline.
constexpr double kUniformRelError1mm = 4.79158413213554e-08;

void realizedFootprintAndJunction() {
  // ---- dx = 1 mm ----------------------------------------------------------------------------
  const cryo::PlateSimResult uni = cp::simulatePlate(twoDieInput(1e-3), std::nullopt);
  ct::check(uni.ok, "rig: uniform two-die solve ok");
  ct::check(ct::approxEqual(uni.Tmax, kUniformTmax1mm, 1e-6),
            "rig: the uniform rig reproduces the fixture's CLI-dump Tmax",
            "got " + num(uni.Tmax) + " expected " + num(kUniformTmax1mm));
  ct::check(uni.sourceBodies.has_value() && (*uni.sourceBodies)[1].cellCount == 960,
            "rig: gpu-1 is 16×30×2 = 960 voxels");
  ct::check(!uni.loadPlacements.has_value(), "rig: uniform ⇒ no loadPlacements block");

  // A centred 8×15 mm region carrying ALL of gpu-1's 100 W, full depth.
  cryo::PlateSimInput hot = twoDieInput(1e-3);
  hot.sourceBodies[1].regions.push_back(
      region("gpu-1.hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.002, 100.0));
  const cryo::PlateSimResult r = cp::simulatePlate(hot, std::nullopt);
  ct::check(r.ok, "rig: region solve ok");
  ct::check(r.totalPower == 200.0, "rig: appliedPower still 200 W (`==`)");
  ct::check(r.energyBalance.relError <= kUniformRelError1mm,
            "rig: conservation is no worse than the SHIPPED uniform baseline (4.79e-8)",
            "got " + num(r.energyBalance.relError) + " baseline " + num(kUniformRelError1mm));
  ct::check(ct::approxEqual(uni.energyBalance.relError, kUniformRelError1mm, 1e-9),
            "rig: the uniform baseline relError matches the pre-M1 CLI dump",
            "got " + num(uni.energyBalance.relError));

  const cryo::LoadPlacementResult* lp = placement(r, "gpu-1.hot");
  ct::check(lp != nullptr, "rig: a placement row for the region");
  if (lp != nullptr) {
    // (vi) 8×15 mm authored = 120 mm²; the eps-EXCLUSIVE rule lands 8×14 = 112 columns at
    // dx = 1 mm — a −6.7 % ALIGNMENT loss that is invisible in every shipped readout.
    ct::check(lp->cellCount == 224, "rig@1mm: 112 columns × 2 layers = 224 cells",
              "got " + std::to_string(lp->cellCount));
    ct::check(std::abs(lp->landedArea - 112e-6) < 1e-15, "rig@1mm: landedArea == 112.0 mm²",
              "got " + num(lp->landedArea * 1e6));
    ct::check(ct::approxEqual(lp->fluxDensity, 100.0 / 112e-6, 1e-12),
              "rig@1mm: fluxDensity == 892857.1 W/m²", "got " + num(lp->fluxDensity));
    // The plan's 49.1071 K is q″_REGION·R″ — the junction-relevant LOCAL drop, which the new
    // readout finally makes computable. R″_eff for gpu-1 is 5 + 0.20/4·1e3 = 55 K·mm²/W.
    ct::check(std::abs(lp->fluxDensity * 55.0 * 1e-6 - 49.1071) < 5e-4,
              "rig@1mm: q″_region·R″ == 49.1071 K (the plan's (vi) number, recovered)",
              "got " + num(lp->fluxDensity * 55.0 * 1e-6));
    ct::check(countCode(r, "LOAD_FOOTPRINT_QUANTIZED") == 1,
              "rig@1mm: LOAD_FOOTPRINT_QUANTIZED fires once (−6.7 %)");
    ct::check(messageHas(r, "LOAD_FOOTPRINT_QUANTIZED", "region \"gpu-1.hot\""),
              "rig@1mm: the region's quantization text carries `region \"<key>\"` (UI match)");
  }
  // The body-mean interfaceDrop is INVARIANT under where inside the body the heat is made: all
  // 100 W still crosses the same 480 mating faces, so Σ G·ΔT·Rf / 480 is unchanged by
  // conservation. That is why the plan's 49.1071 K cannot be this field (see the lane report).
  ct::check(r.sourceBodies.has_value() &&
                std::abs((*r.sourceBodies)[1].interfaceDrop - kUniformDrop1mm) < 1e-5,
            "rig@1mm: the body-MEAN interface drop is conserved at 11.4583 K (realized delta "
            "1.6e-6 K — the solver residual floor, not a physical shift)",
            "got " + num(r.sourceBodies.has_value() ? (*r.sourceBodies)[1].interfaceDrop : 0.0));

  // (vii) the junction payoff, pinned EXACT and bracketed by the plan's two measured anchors.
  ct::check(ct::approxEqual(r.Tmax, kRegionTmax1mm, 1e-6), "rig@1mm: realized junction pinned",
            "got " + num(r.Tmax) + " pinned " + num(kRegionTmax1mm));
  ct::check(r.Tmax > kUniformTmax1mm && r.Tmax < kShrunkenDieTmax1mm,
            "rig@1mm: strictly between the uniform 275.839 K and the shrunken-die bound 325.646 K",
            "got " + num(r.Tmax));
  ct::check(r.Tmax - kUniformTmax1mm >= 5.0,
            "rig@1mm: concentrating the SAME 100 W raises the junction by ≥ 5 K",
            "rise " + num(r.Tmax - kUniformTmax1mm) + " K");

  // ---- dx = 0.5 mm: the SAME authored region now lands its full 120 mm² -----------------------
  cryo::PlateSimInput fine = twoDieInput(5e-4);
  fine.sourceBodies[1].regions.push_back(
      region("gpu-1.hot", 0.004, 0.0075, 0.0, 0.008, 0.015, 0.002, 100.0));
  const cryo::PlateSimResult rf = cp::simulatePlate(fine, std::nullopt);
  ct::check(rf.ok, "rig@0.5mm: solve ok");
  const cryo::LoadPlacementResult* lf = placement(rf, "gpu-1.hot");
  ct::check(lf != nullptr, "rig@0.5mm: a placement row");
  if (lf != nullptr) {
    ct::check(std::abs(lf->landedArea - 120e-6) < 1e-15, "rig@0.5mm: landedArea == 120.0 mm²",
              "got " + num(lf->landedArea * 1e6));
    ct::check(ct::approxEqual(lf->fluxDensity, 100.0 / 120e-6, 1e-12),
              "rig@0.5mm: fluxDensity == 833333.3 W/m²", "got " + num(lf->fluxDensity));
    ct::check(std::abs(lf->fluxDensity * 55.0 * 1e-6 - 45.8333) < 5e-4,
              "rig@0.5mm: q″_region·R″ == 45.8333 K (the plan's second (vi) number)",
              "got " + num(lf->fluxDensity * 55.0 * 1e-6));
    ct::check(lf->cellCount == 1920, "rig@0.5mm: 480 columns × 4 layers",
              "got " + std::to_string(lf->cellCount));
  }
  ct::check(countCode(rf, "LOAD_FOOTPRINT_QUANTIZED") == 0,
            "rig@0.5mm: the authored footprint lands exactly ⇒ silent");
  ct::check(ct::approxEqual(rf.Tmax, kRegionTmax05mm, 1e-6),
            "rig@0.5mm: realized junction pinned", "got " + num(rf.Tmax));

  // (x) a second in-process run is bit-for-bit the same result.
  const cryo::PlateSimResult again = cp::simulatePlate(hot, std::nullopt);
  ct::check(ct::bitEqualF32(r.T, again.T), "rig: a second in-process run is bitEqualF32");
  ct::check(again.loadPlacements.has_value() && r.loadPlacements.has_value() &&
                again.loadPlacements->size() == r.loadPlacements->size() &&
                (*again.loadPlacements)[0].fluxDensity == (*r.loadPlacements)[0].fluxDensity,
            "rig: the placement block replays identically");
}

// ---- (viii) refusals + warnings -----------------------------------------------------------------

void refusalsAndWarnings() {
  {  // Σ regions = 1.2 × the body power ⇒ refuse, loudly, without renormalising anything.
    cryo::PlateSimInput in = blockInput(1e-3);
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("a", 0.0, 0.0, 0.0, 0.003, 0.006, 0.003, 60.0));
    b.regions.push_back(region("b", 0.003, 0.0, 0.0, 0.003, 0.006, 0.003, 60.0));
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(!r.ok, "oversubscribed: ok == false");
    ct::check(countCode(r, "SOURCE_BODY_REGION_OVERSUBSCRIBED") == 1,
              "oversubscribed: ×1 critical");
    ct::check(countCode(r, "SOURCE_BODY_REGION_OVERLAP") == 0, "oversubscribed: no overlap code");
    ct::check(!r.loadPlacements.has_value(), "oversubscribed: a refusal reports no placements");
  }
  {  // Exactly Σ == body power is LEGAL (the slack is 1e-12 W, not a fudge factor).
    cryo::PlateSimInput in = blockInput(1e-3);
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("a", 0.0, 0.0, 0.0, 0.003, 0.006, 0.003, 50.0));
    b.regions.push_back(region("b", 0.003, 0.0, 0.0, 0.003, 0.006, 0.003, 50.0));
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "exact: Σ == body power solves");
    ct::check(countCode(r, "SOURCE_BODY_REGION_OVERSUBSCRIBED") == 0, "exact: no refusal");
    ct::check(r.totalPower == 100.0, "exact: the whole body power is applied");
    ct::check(r.loadPlacements.has_value() && r.loadPlacements->size() == 2,
              "exact: two placement rows");
  }
  {  // Two regions claiming one voxel ⇒ refuse (a partition is the only structure that makes
     // "Σ ≤ power" and "the remainder goes to the unclaimed cells" mean anything).
    cryo::PlateSimInput in = blockInput(1e-3);
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("a", 0.0, 0.0, 0.0, 0.004, 0.006, 0.003, 40.0));
    b.regions.push_back(region("b", 0.002, 0.0, 0.0, 0.004, 0.006, 0.003, 40.0));
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(!r.ok, "overlap: ok == false");
    ct::check(countCode(r, "SOURCE_BODY_REGION_OVERLAP") == 1, "overlap: ×1 critical");
  }
  {  // A 0.4 mm region at dx = 1 mm selects nothing: its watts are DROPPED, never silently
     // folded back into the body remainder.
    cryo::PlateSimInput in = blockInput(1e-3);
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("tiny", 0.0028, 0.0028, 0.0, 0.0004, 0.0004, 0.003, 30.0));
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "empty-region: the solve proceeds");
    ct::check(countCode(r, "SOURCE_BODY_REGION_EMPTY") == 1, "empty-region: ×1 warning");
    ct::check(messageHas(r, "SOURCE_BODY_REGION_EMPTY", "region \"tiny\""),
              "empty-region: the text carries `region \"<key>\"` (the UI row match)");
    ct::check(countCode(r, "POWER_DROPPED") == 1, "empty-region: POWER_DROPPED raised");
    ct::check(r.totalPower == 70.0, "empty-region: 30 W dropped, 70 W applied (`==`)",
              "got " + num(r.totalPower));
    const cryo::LoadPlacementResult* lp = placement(r, "tiny");
    ct::check(lp != nullptr && lp->cellCount == 0 && lp->appliedPower == 0.0 &&
                  lp->landedArea == 0.0 && lp->fluxDensity == 0.0,
              "empty-region: the placement row says plainly that it landed nothing");
  }
  {  // Malformed geometry ⇒ BAD_HEAT_REGION, skipped, watts stay with the remainder.
    cryo::PlateSimInput in = blockInput(1e-3);
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("bad", 0.0, 0.0, 0.0, 0.0, 0.006, 0.003, 30.0));  // w == 0
    b.regions.push_back(region("good", 0.0, 0.0, 0.0, 0.003, 0.006, 0.003, 30.0));
    in.sourceBodies.push_back(std::move(b));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "bad-region: the solve proceeds");
    ct::check(countCode(r, "BAD_HEAT_REGION") == 1, "bad-region: ×1 warning");
    ct::check(r.totalPower == 100.0, "bad-region: nothing dropped — the watts join the remainder");
    ct::check(r.loadPlacements.has_value() && r.loadPlacements->size() == 1,
              "bad-region: only the accepted region gets a row");
    // The public predicate the partition (and the authoring UI's power sum) shares.
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const cryo::HeatRegionSpec ok = region("ok", 0.0, 0.0, 0.0, 0.003, 0.006, 0.003, 30.0);
    cryo::HeatRegionSpec zeroPower = ok, negZ = ok, negPower = ok, badW = ok, nanX = ok, flat = ok;
    zeroPower.power = 0.0;
    negZ.z = -0.001;
    negPower.power = -1.0;
    badW.w = 0.0;
    nanX.x = nan;
    flat.h = 0.0;
    ct::check(cp::heatRegionGeometryValid(ok) && cp::heatRegionGeometryValid(zeroPower) &&
                  !cp::heatRegionGeometryValid(negZ) && !cp::heatRegionGeometryValid(negPower) &&
                  !cp::heatRegionGeometryValid(badW) && !cp::heatRegionGeometryValid(nanX) &&
                  !cp::heatRegionGeometryValid(flat) &&
                  !cp::heatRegionGeometryValid(in.sourceBodies[0].regions[0]) &&  // "bad": w == 0
                  cp::heatRegionGeometryValid(in.sourceBodies[0].regions[1]),     // "good"
              "bad-region: heatRegionGeometryValid matches the partition's skip rule");
  }
  {  // Regions + the transient march ⇒ the inherited E13 refusal (D-E14-18: E14 composes no new
     // mode interactions because the wall keys on `!sourceBodies.empty()`, not on body shape).
     cp::TransientInput tin;
    tin.plate = blockInput(1e-3);
    tin.plate.material = cryo::PlateMaterial{"Copper", 390.0, 8960.0, 385.0};
    cryo::SourceBodySpec b = die("die", 0.007, 0.007, 0.006, 0.006, 0.003, 100.0);
    b.regions.push_back(region("hot", 0.0, 0.0, 0.0, 0.003, 0.006, 0.003, 60.0));
    tin.plate.sourceBodies.push_back(std::move(b));
    cp::TransientSpec spec;
    spec.durationS = 1.0;
    spec.step.dtMaxS = 0.1;
    const cp::TransientResult tr = cp::runTransient(tin, spec);
    bool refused = false;
    for (const cryo::SimWarning& w : tr.warnings)
      if (w.code == "TRANSIENT_UNSUPPORTED_MODE") refused = true;
    ct::check(!tr.ok && refused, "transient: regions inherit the E13 body refusal");
  }
}

}  // namespace

int main() {
  absentIsAbsent();
  partitionCompleteness();
  dimensionlessRatio();
  wholeBodyRegionIsUniform();
  realizedFootprintAndJunction();
  refusalsAndWarnings();
  return ct::exitCode();
}
