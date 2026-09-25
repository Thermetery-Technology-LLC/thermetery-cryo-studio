// ============================================================================================
// source_body_test — E13/P0 source-body vertical slice (D-E13-1..5). CoolProp-free; every solve
// runs on the small single-channel waterblock ihs_test uses (20×20×6 mm, enclosed channel ⇒
// internalChannels E0, dx = 1 mm), so the battery is sub-second.
//
// Gates (PLAN-E13-kickoff §Lanes, P0 acceptance):
//   (ii)  power conservation on a body case (energy balance)
//   (iii) the 1-D slab analytic: with adiabatic flanks + bottom and uniform q‴, the LAYER-MEAN
//         temperatures obey the 1-D relation EXACTLY in the discrete FV system —
//         mean(T_bottom layer) − mean(T_top layer) = P·dx·(N−1) / (2·k·A_footprint)
//         (sum the 3-D equation over each horizontal layer: lateral fluxes vanish through the
//         adiabatic flanks, leaving the 1-D chain with per-layer generation P/N)
//   (vi)  two identical dies under one plate rank by junctionTemp according to their interface R″
//   plus the refusal / warning cardinalities and the absent ⇒ no-block presence rule. Byte-identity
//   of every existing result with bodies absent is the whole plate golden battery's job.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// 20×20×6 mm block, one 4 mm channel, x ∈ [2,18] mm, z ∈ [2,4] mm (the ihs_test rig).
cryo::TriangleMesh smallBlock() {
  return cp::generateWaterblockMesh(0.02, 0.02, 0.006, 0.004, 0.002, 0.018, 0.002, 0.004);
}

cryo::PlateSimInput baseInput() {
  cryo::PlateSimInput in;
  in.mesh = smallBlock();
  in.voxelSize = 1e-3;
  in.material = cryo::PlateMaterial{"Copper", 390.0};
  in.hCoolant = 10000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  return in;
}

// 6×6 mm footprint at (7,7) mm, 3 mm tall (3 layers at dx = 1 mm): footprint columns i,j ∈ [7,12].
cryo::SourceBodySpec die6(std::string id, double x, double y, double power, double h = 0.003) {
  cryo::SourceBodySpec b;
  b.id = std::move(id);
  b.x = x;
  b.y = y;
  b.w = 0.006;
  b.d = 0.006;
  b.h = h;
  b.power = power;
  return b;
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) n++;
  return n;
}

// Mean of the SOLVED field over the augmented-grid cells i ∈ [i0,i1], j ∈ [j0,j1] at layer k.
double layerMean(const cryo::PlateSimResult& r, int64_t i0, int64_t i1, int64_t j0, int64_t j1,
                 int64_t k) {
  const int64_t nx = r.grid.nx, ny = r.grid.ny;
  double sum = 0;
  int64_t n = 0;
  for (int64_t j = j0; j <= j1; ++j)
    for (int64_t i = i0; i <= i1; ++i) {
      const double v = r.T[static_cast<std::size_t>(i + nx * (j + ny * k))];
      if (std::isfinite(v)) {
        sum += v;
        n++;
      }
    }
  return n > 0 ? sum / static_cast<double>(n) : std::nan("");
}

// ---- presence rule + placement -------------------------------------------------------------

void absentIsAbsent() {
  cryo::PlateSimInput in = baseInput();
  cryo::HeatSourceRect rect{0.007, 0.007, 0.006, 0.006, 50.0, std::string("die")};
  in.load.sources.push_back(rect);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "absent: rect-only solve ok");
  ct::check(!r.sourceBodies.has_value(), "absent: no sourceBodies block without bodies");
  ct::check(r.grid.nz == 6, "absent: grid not augmented (nz == 6)");
}

void singleBodyPlacement() {
  cryo::PlateSimInput in = baseInput();
  in.sourceBodies.push_back(die6("die", 0.007, 0.007, 50.0));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "single: solve ok");
  ct::check(r.grid.nz == 9, "single: grid augmented downward by 3 layers (nz == 9)");
  ct::check(r.sourceBodies.has_value() && r.sourceBodies->size() == 1, "single: one body readout");
  if (!r.sourceBodies.has_value() || r.sourceBodies->empty()) return;
  const cryo::SourceBodyResult& b = (*r.sourceBodies)[0];
  ct::check(b.id == "die", "single: id carried");
  ct::check(b.cellCount == 6 * 6 * 3, "single: 6×6×3 = 108 body voxels (strict-interior columns)");
  ct::check(b.appliedPower == 50.0, "single: applied power is the body power");
  ct::check(r.totalPower == 50.0, "single: totalPower == body power (no rects)");
  ct::check(countCode(r, "SOURCE_BODY_TOO_THIN") == 0, "single: 3 layers ⇒ no thin warning");
  ct::check(countCode(r, "POWER_DROPPED") == 0, "single: nothing dropped");
  ct::check(!b.interfaceR.has_value() && b.interfaceDrop == 0.0, "single: no interface ⇒ no drop");
  ct::check(b.junctionTemp == b.TpeakBody, "single: junction == body peak without an interface");
  ct::check(std::isfinite(b.TmeanBody) && std::isfinite(b.TmatingAvg), "single: finite means");
  ct::check(b.TpeakBody >= b.TmeanBody && b.TmeanBody >= b.TmatingAvg,
            "single: peak ≥ mean ≥ mating-plane mean (heat flows up into the plate)");
  // (ii) power conservation: the Robin outflow matches the applied body power.
  ct::check(r.energyBalance.relError < 0.01, "single: energy balance within 1 %");
  ct::check(countCode(r, "ENERGY_IMBALANCE") == 0, "single: no imbalance warning");
}

// (iii) the 1-D slab analytic on layer means (exact in the discrete system; see header).
void layerMeansAnalytic() {
  cryo::PlateSimInput in = baseInput();
  in.sourceBodies.push_back(die6("die", 0.007, 0.007, 50.0));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "analytic: solve ok");
  if (!r.ok) return;
  // Body occupies augmented layers k ∈ [0,3): bottom k = 0, top (mating) k = 2; columns [7,12].
  const double Tbottom = layerMean(r, 7, 12, 7, 12, 0);
  const double Ttop = layerMean(r, 7, 12, 7, 12, 2);
  const double P = 50.0, dx = 1e-3, k = 390.0, A = 36.0 * dx * dx;
  const double expected = P * dx * (3 - 1) / (2.0 * k * A);  // = P·dx/(k·A) = 3.5613 K
  const double got = Tbottom - Ttop;
  ct::check(std::isfinite(got), "analytic: finite layer means");
  ct::check(std::abs(got - expected) < 5e-3,
            "analytic: bottom−top layer-mean ΔT matches P·dx·(N−1)/(2kA) to 5 mK");
  // The readout's mating-plane mean IS the top-layer mean.
  ct::check(r.sourceBodies.has_value() &&
                std::abs((*r.sourceBodies)[0].TmatingAvg - Ttop) < 1e-3,
            "analytic: TmatingAvg equals the top-layer mean");
}

// (vi) two identical dies; interfaces differ ⇒ junction ranks by R″, body fields stay symmetric.
void twoDiesRankByInterface() {
  cryo::PlateSimInput in = baseInput();
  in.sourceBodies.push_back(die6("A", 0.002, 0.007, 25.0));  // columns i ∈ [2,7]
  in.sourceBodies.push_back(die6("B", 0.012, 0.007, 25.0));  // columns i ∈ [12,17] (mirror)
  in.interfaces.push_back(cryo::InterfaceSpec{"A", "plate", 20.0});
  in.interfaces.push_back(cryo::InterfaceSpec{"B", "plate", 60.0});
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "rank: solve ok");
  ct::check(r.sourceBodies.has_value() && r.sourceBodies->size() == 2, "rank: two readouts");
  if (!r.sourceBodies.has_value() || r.sourceBodies->size() != 2) return;
  const cryo::SourceBodyResult& a = (*r.sourceBodies)[0];
  const cryo::SourceBodyResult& b = (*r.sourceBodies)[1];
  ct::check(a.cellCount == 108 && b.cellCount == 108, "rank: both placed (108 cells each)");
  ct::check(r.totalPower == 50.0, "rank: total = 25 + 25 W");
  const double qFlux = 25.0 / (0.006 * 0.006);
  ct::check(a.interfaceR.has_value() && *a.interfaceR == 20.0, "rank: A carries R″ = 20");
  ct::check(b.interfaceR.has_value() && *b.interfaceR == 60.0, "rank: B carries R″ = 60");
  ct::check(std::abs(a.interfaceDrop - qFlux * 20.0 * 1e-6) < 1e-9, "rank: drop_A = q″·R″·1e-6");
  ct::check(std::abs(b.interfaceDrop - qFlux * 60.0 * 1e-6) < 1e-9, "rank: drop_B = q″·R″·1e-6");
  ct::check(std::abs(a.TpeakBody - b.TpeakBody) < 1e-2,
            "rank: mirror-symmetric dies solve to the same body peak (interface is decoration)");
  ct::check(b.junctionTemp > a.junctionTemp, "rank: the thicker TIM gap (B) is the hotter junction");
  ct::check(std::abs((b.junctionTemp - a.junctionTemp) - (b.interfaceDrop - a.interfaceDrop)) <
                1e-2,
            "rank: the junction gap is exactly the interface-drop gap");
}

// ---- refusals + warnings (once per offending body; refusals leave ok == false) ---------------

void refusalsAndWarnings() {
  {  // bodies + IHS slab ⇒ mode refusal
    cryo::PlateSimInput in = baseInput();
    in.ihsBlock = cryo::IhsBlockSpec{0.004, 0.004, 0.012, 0.012, 3.0};
    in.sourceBodies.push_back(die6("die", 0.007, 0.007, 50.0));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(!r.ok, "mode: bodies + IHS refuses");
    ct::check(countCode(r, "SOURCE_BODY_MODE_UNSUPPORTED") == 1, "mode: ×1 critical");
  }
  {  // a rect over the body footprint ⇒ refusal
    cryo::PlateSimInput in = baseInput();
    in.load.sources.push_back(cryo::HeatSourceRect{0.007, 0.007, 0.006, 0.006, 50.0, std::string("die")});
    in.sourceBodies.push_back(die6("body", 0.009, 0.009, 50.0));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(!r.ok, "rect-overlap: refuses");
    ct::check(countCode(r, "SOURCE_BODY_RECT_OVERLAP") == 1, "rect-overlap: ×1 critical");
  }
  {  // two overlapping bodies ⇒ the later one is not placed, power dropped, solve proceeds
    cryo::PlateSimInput in = baseInput();
    in.sourceBodies.push_back(die6("first", 0.007, 0.007, 50.0));
    in.sourceBodies.push_back(die6("second", 0.009, 0.009, 30.0));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "overlap: solve proceeds with the first body");
    ct::check(countCode(r, "SOURCE_BODY_OVERLAP") == 1, "overlap: ×1 warning");
    ct::check(countCode(r, "POWER_DROPPED") == 1, "overlap: dropped power reported");
    ct::check(r.sourceBodies.has_value() && r.sourceBodies->size() == 1 &&
                  (*r.sourceBodies)[0].id == "first",
              "overlap: only the first body has a readout");
    ct::check(r.totalPower == 50.0, "overlap: only the placed body's power applied");
  }
  {  // footprint beyond the plate ⇒ not placed, no block
    cryo::PlateSimInput in = baseInput();
    in.sourceBodies.push_back(die6("far", 0.05, 0.007, 50.0));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(countCode(r, "SOURCE_BODY_OUTSIDE_PLATE") == 1, "outside: ×1 warning");
    ct::check(!r.sourceBodies.has_value(), "outside: no readout block (nothing placed)");
    ct::check(r.grid.nz == 6, "outside: grid NOT augmented when nothing is placed");
  }
  {  // 1 mm body at dx = 1 mm ⇒ placed but thin
    cryo::PlateSimInput in = baseInput();
    in.sourceBodies.push_back(die6("thin", 0.007, 0.007, 50.0, 0.001));
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "thin: solve ok");
    ct::check(countCode(r, "SOURCE_BODY_TOO_THIN") == 1, "thin: ×1 warning");
    ct::check(r.sourceBodies.has_value() && (*r.sourceBodies)[0].cellCount == 36, "thin: 36 voxels");
  }
  {  // invalid body + unmatched interface
    cryo::PlateSimInput in = baseInput();
    cryo::SourceBodySpec bad = die6("bad", 0.007, 0.007, 50.0);
    bad.w = 0.0;
    in.sourceBodies.push_back(bad);
    in.sourceBodies.push_back(die6("good", 0.007, 0.007, 50.0));
    in.interfaces.push_back(cryo::InterfaceSpec{"nobody", "plate", 5.0});
    const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
    ct::check(r.ok, "invalid: solve proceeds with the good body");
    ct::check(countCode(r, "BAD_SOURCE_BODY") == 1, "invalid: ×1 skipped");
    ct::check(countCode(r, "SOURCE_BODY_INTERFACE_IGNORED") == 1, "invalid: unmatched interface ×1");
    ct::check(r.sourceBodies.has_value() && r.sourceBodies->size() == 1, "invalid: one readout");
  }
}

}  // namespace

int main() {
  absentIsAbsent();
  singleBodyPlacement();
  layerMeansAnalytic();
  twoDiesRankByInterface();
  refusalsAndWarnings();
  return ct::exitCode();
}
