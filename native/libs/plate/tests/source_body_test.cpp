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
//
// E14/M0 (D-E13-21, owner Q5 2026-09-26) — BODIES UNDER CHANNELS. The second half of this file
// runs the same vertical slice on the 60×60×8 mm 5-bore SAMPLE plate with `channels` present, on
// the single-phase (E7β) orchestrator so the rig stays CoolProp-free. Gates (PLAN-E14-kickoff
// §Lanes, M0 acceptance (ii)–(iv)); (i)/(v)/(vi) are byte/CLI/ledger evidence recorded outside
// this binary:
//   (ii)  the refusal arm is lifted and the COUPLED path (not an E0 fallback) places the body
//   (iii) body faces are adiabatic under InternalChannels — asserted on the FACE SETS, with the
//         baseLayers = 0 (pre-M0) call as the negative control so the gate proves something
//   (iv)  the per-face operator reached the coupled ConductionProblem: the body's own k shows up
//         in the layer-mean analytic, and the mating-plane conductance is
//         1/(1/(dx·harmonic(k_Si,k_Cu)) + R″·1e-6/dx²) — recovered from the SOLVED field
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/channels/label.hpp"  // classifyVoidsSealed (the coupled path's own classifier)
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"  // voxelize, augmentGridForBodies (M0 face-set gate)
#include "faces.hpp"                // cc::{GridView, BoundaryFaces, collectBoundaryFaces}
#include "golden.hpp"
#include "address_space_limit.hpp"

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

// %.12g formatting for the M0 realized-value failure details (std::to_string truncates at 6
// decimals, which hides exactly the digits these pins are about).
std::string g12(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.12g", v);
  return buf;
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
  ct::check(b.fidelity == "p0-geometry", "single: no material, no interface ⇒ p0-geometry tier");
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

// (vi) two identical dies; interfaces differ ⇒ junction ranks by R″. E13/P1: the interfaces are
// IN the matrix, so the body fields themselves now differ by the TIM drop.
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
  ct::check(r.energyBalance.relError < 0.01, "rank: energy balance within 1 % with in-matrix TIMs");
  ct::check(a.fidelity == "p1-in-matrix" && b.fidelity == "p1-in-matrix", "rank: p1-in-matrix tier");
  const double qFlux = 25.0 / (0.006 * 0.006);
  ct::check(a.interfaceR.has_value() && *a.interfaceR == 20.0, "rank: A carries R″ = 20");
  ct::check(b.interfaceR.has_value() && *b.interfaceR == 60.0, "rank: B carries R″ = 60");
  // The TIM-only drop recovered from the face fluxes equals q″·R″·1e-6 by conservation.
  ct::check(std::abs(a.interfaceDrop - qFlux * 20.0 * 1e-6) < 1e-4, "rank: drop_A = q″·R″·1e-6 (13.9 K)");
  ct::check(std::abs(b.interfaceDrop - qFlux * 60.0 * 1e-6) < 1e-4, "rank: drop_B = q″·R″·1e-6 (41.7 K)");
  ct::check(a.junctionTemp == a.TpeakBody && b.junctionTemp == b.TpeakBody,
            "rank: junction == body peak (the drop already lives in the field)");
  ct::check(b.junctionTemp > a.junctionTemp, "rank: the thicker TIM gap (B) is the hotter junction");
  // Mirror-symmetric plates: the body-peak gap is the TIM-drop gap (the plate under each die is
  // the same up to the small lateral coupling the extra drop induces).
  ct::check(std::abs((b.TpeakBody - a.TpeakBody) - (b.interfaceDrop - a.interfaceDrop)) < 0.05,
            "rank: the body-peak gap tracks the TIM-drop gap to 50 mK");
}

// E13/P1 (D-E13-7): a silicon die (k = 150) under the copper plate — the 1-D layer-mean
// analytic now uses the BODY's k for its internal faces: ΔT = P·dx·(N−1)/(2·k_Si·A) = 9.259 K.
void siDieMaterial() {
  cryo::PlateSimInput in = baseInput();
  cryo::SourceBodySpec si = die6("si", 0.007, 0.007, 50.0);
  si.material = cryo::PlateMaterial{"Silicon", 150.0};
  in.sourceBodies.push_back(si);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok, "si: solve ok");
  ct::check(r.sourceBodies.has_value() && (*r.sourceBodies)[0].fidelity == "p1-in-matrix",
            "si: a body material selects the p1-in-matrix tier");
  ct::check(countCode(r, "SOURCE_BODY_MATERIAL_INVALID") == 0, "si: material accepted");
  if (!r.ok) return;
  const double Tbottom = layerMean(r, 7, 12, 7, 12, 0);
  const double Ttop = layerMean(r, 7, 12, 7, 12, 2);
  const double P = 50.0, dx = 1e-3, k = 150.0, A = 36.0 * dx * dx;
  const double expected = P * dx * (3 - 1) / (2.0 * k * A);  // 9.259 K
  ct::check(std::abs((Tbottom - Ttop) - expected) < 5e-3,
            "si: layer-mean ΔT matches the analytic at k_Si = 150 to 5 mK",
            "got " + std::to_string(Tbottom - Ttop) + " expected " + std::to_string(expected));
  // Sanity: the same die at plate k (copper) runs cooler inside.
  cryo::PlateSimInput cu = baseInput();
  cu.sourceBodies.push_back(die6("cu", 0.007, 0.007, 50.0));
  const cryo::PlateSimResult rc = cp::simulatePlate(cu, std::nullopt);
  ct::check(rc.ok && (*r.sourceBodies)[0].TpeakBody > (*rc.sourceBodies)[0].TpeakBody + 5.0,
            "si: silicon die peaks ≥ 5 K hotter than the same die in copper");
}

// E13/P1 (D-E13-4): a TIM layer composes onto the contact term — R″_eff = 5 + 0.1/4·1e3 = 30.
void timLayerComposition() {
  cryo::PlateSimInput in = baseInput();
  in.sourceBodies.push_back(die6("die", 0.007, 0.007, 50.0));
  cryo::InterfaceSpec itf{"die", "plate", 5.0};
  itf.timThicknessMm = 0.1;
  itf.timK = 4.0;
  in.interfaces.push_back(itf);
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok && r.sourceBodies.has_value(), "tim: solve ok with a composed interface");
  if (!r.ok || !r.sourceBodies.has_value()) return;
  const cryo::SourceBodyResult& b = (*r.sourceBodies)[0];
  ct::check(b.interfaceR.has_value() && std::abs(*b.interfaceR - 30.0) < 1e-9,
            "tim: effective R″ = contact 5 + layer 25 = 30 K·mm²/W");
  const double qFlux = 50.0 / (0.006 * 0.006);
  ct::check(std::abs(b.interfaceDrop - qFlux * 30.0 * 1e-6) < 1e-4, "tim: drop = q″·30·1e-6 (41.7 K)");
  ct::check(countCode(r, "SOURCE_BODY_TIM_IGNORED") == 0, "tim: layer accepted");
  // Half-specified layer ⇒ ignored with a warning, contact term still applies.
  cryo::PlateSimInput half = baseInput();
  half.sourceBodies.push_back(die6("die", 0.007, 0.007, 50.0));
  cryo::InterfaceSpec h{"die", "plate", 5.0};
  h.timThicknessMm = 0.1;
  half.interfaces.push_back(h);
  const cryo::PlateSimResult rh = cp::simulatePlate(half, std::nullopt);
  ct::check(rh.ok && countCode(rh, "SOURCE_BODY_TIM_IGNORED") == 1, "tim: half-specified ⇒ ×1 warning");
  ct::check(rh.sourceBodies.has_value() && (*rh.sourceBodies)[0].interfaceR.value_or(-1) == 5.0,
            "tim: contact term alone applies when the layer is ignored");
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

// ============================================================================================
// E14/M0 — bodies under channels (D-E13-21). Rig: the 60×60×8 mm 5-bore sample plate at
// dx = 1 mm with the E7β single-phase orchestrator over a SYNTHETIC constant-cp liquid table
// (h = 4180·(T−290)), so the whole section is CoolProp-free like the rest of this binary.
// ============================================================================================

namespace cc = cryo::conduction;

// The singlephase_unit_test fixture table, verbatim in shape: T 290..360, cp 4180, linear h.
cryo::LiquidPropTable spFixtureTable() {
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 1e5;
  t.Tsat = 372.76;
  const int n = 8;
  const double Tlo = 290, Thi = 360;
  for (int i = 0; i < n; ++i) {
    const double Ti = Tlo + (Thi - Tlo) * i / (n - 1);
    t.T.push_back(Ti);
    t.h.push_back(4180.0 * (Ti - 290.0));
    t.rho.push_back(1000.0 - 0.5 * (Ti - 290.0));
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4180.0);
  }
  return t;
}

// 60×60×8 mm sample plate, internal channels, single-phase Water through the sample ports.
//
// hAmbient/Tambient are set ON PURPOSE and are load-bearing for this lane: `exteriorUnwetted`
// carries NO Robin at all when the ambient BC is absent, so the missing `baseLayers` of
// D-E13-21 breakage 1 — body side/bottom faces and the lifted plate bottom classifying as
// ambient candidates — would be completely INVISIBLE in the solved field. With the ambient BC
// on, a body face that leaks to room air moves the mating-plane balance and (iv) catches it.
cryo::PlateSimInput channelsInput() {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = 0.001;
  in.material = cryo::PlateMaterial{"copper", 390.0};
  in.hCoolant = 5000.0;
  in.Tcoolant = 300.0;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.hAmbient = 100.0;
  in.Tambient = 290.0;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "Water";
  spec.mdotTotal = 0.004;
  spec.inletPressure = 200000;
  spec.inletEnthalpy = 4180.0 * (300.0 - 290.0);
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = 300.0;
  cryo::PortBox inlet;
  inlet.min = {0.0015, 0.0, 0.0};
  inlet.max = {0.004, 0.06, 0.008};
  cryo::PortBox outlet;
  outlet.min = {0.056, 0.0, 0.0};
  outlet.max = {0.0585, 0.06, 0.008};
  spec.inlet = inlet;
  spec.outlet = outlet;
  in.channels = spec;
  return in;
}

// A 20×20×2 mm die centred on the 60×60 plate: eps-EXCLUSIVE columns i,j ∈ [20,39] (20 each),
// 2 layers at dx = 1 mm ⇒ 800 voxels.
cryo::SourceBodySpec die20(double power) {
  cryo::SourceBodySpec b;
  b.id = "gpu";
  b.x = 0.020;
  b.y = 0.020;
  b.w = 0.020;
  b.d = 0.020;
  b.h = 0.002;
  b.power = power;
  return b;
}

// Rebuild the augmented grid the coupled orchestrator is handed, so the face-set gate below can
// assert on the SAME cell indices the solve used (same calls, same order as simulate_prep.hpp).
struct M0Rig {
  cp::VoxelizeOutcome vox;
  cp::BodyAugmentation aug;
  std::vector<uint8_t> cls;
};
M0Rig buildRig(const cryo::PlateSimInput& in) {
  M0Rig rig;
  rig.vox = cp::voxelize(in.mesh, in.voxelSize);
  std::vector<const cryo::SourceBodySpec*> bodies;
  for (const cryo::SourceBodySpec& b : in.sourceBodies) bodies.push_back(&b);
  rig.aug = cp::augmentGridForBodies(rig.vox.grid, bodies);
  rig.cls = cp::classifyVoidsSealed(rig.aug.grid, in.channels->inlet, in.channels->outlet);
  return rig;
}

// --- REALIZED PINS (measured on this branch, this box, 2026-09-26; see the M0 report) -------
// SUPERSEDED (E18 2D.7, [F] ruling 37(c)): the next paragraph is the 2026-09-26 record, kept as
// history. Its account of Qout is wrong: Qout is not the extracted duty that the outer Picard
// gates; it is summed over the final solve's own Robin faces, as the RE-PINNED paragraph below
// says. The pin in force is the RE-PINNED one.
// [2026-09-26] The channels energy balance is NOT the E0 1e-8 tier, and cannot be: Qout on a
// coupled run is the EXTRACTED duty, which the outer Picard gates at 1 % per channel and 0.05 K on
// the wall. PLAN-E14-kickoff M0 (ii) asks for < 1e-8; that number was written for the E0 path.
// REALIZED 1.17667870256e-07 on this rig; pinned at 5e-7 (4.3x the realized value, and five
// orders tighter than the 1 % the outer loop actually promises). Reported as a deviation.
// RE-PINNED by E18 2D.6 (2026-11-24, Linux aarch64; [F] ruling 30(d)): the 2D duct and entrance
// model (e7-sp-native-1.0.0) raises this rig's channel h from about 630 W/m2K (Nu = 4.36) to
// 1325.5 W/m2K. Qout is summed over the final solve's own Robin faces, so Qin - Qout is the flux
// imbalance the final CG leaves (FINAL_TOL 1e-6 relative residual, realized 9.14e-7), and that
// residual is relative to |b|, whose Robin terms h A Tf grow with h. REALIZED now 6.56427686039e-07
// (m0) and 4.70938024648e-07 (m4); pinned at 3e-6 (4.6x the larger, and still 3300x tighter than
// the 1e-2 ENERGY_IMBALANCE limit simulate_prep.hpp enforces). Was 5e-7.
constexpr double kChannelsEnergyRelErrorMax = 3e-6;
// (iii) negative control, REALIZED 160 and pinned EXACT: with baseLayers = 0 (the PRE-M0 call)
// the die's four flanks — 4 sides x 20 columns x 2 layers — classify exteriorUnwetted and take
// the ambient Robin. The die's own -z face at k == 0 is outside the grid and is excluded in both
// spellings; the lifted plate bottom sits AT k == addedLayers and is counted separately below.
constexpr int64_t kPreM0BodyAmbientFaces = 160;
// (iv) the mating-plane conductance identity recovered from the solved f64 field:
// interfaceDrop == q"·R"·1e-6 holds ONLY if the matrix face conductance is
// 1/(1/(dx·harmonic(150,390)) + R"·1e-6/dx^2). REALIZED |rel| 5.10e-08 (5.000000255 vs 5.0);
// pinned at 1e-6 rel — 20x the realized value, 1.6e5 x tighter than the 8.3 % error a SCALAR-k
// matrix produces and 1.6e6 x tighter than the 81 % a matrix without the interface produces.
constexpr double kMatingIdentityRelTol = 1e-6;
// (iv-a) the body's INTERNAL layer-mean drop, against the exact discrete analytic. REALIZED
// |err| 6.61e-07 K at k_Si (0.833332672119 vs 0.833333333333) and 6.38e-07 K at k_Cu
// (0.320513458252 vs 0.320512820513) — f32 result-field noise, not model error. Pinned at
// 1e-5 K, which is 15x the realized error and 51000x tighter than the 0.513 K that separates
// the k_Si and k_Cu predictions.
constexpr double kLayerMeanTolK = 1e-5;

// (ii) the refusal arm is lifted; the COUPLED path places the body.
void channelsBodyPlacement() {
  cryo::PlateSimInput in = channelsInput();
  in.sourceBodies.push_back(die20(100.0));
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(r.ok, "m0: channels + body solves", r.error.value_or(""));
  ct::check(countCode(r, "SOURCE_BODY_MODE_UNSUPPORTED") == 0,
            "m0: the channels arm of SOURCE_BODY_MODE_UNSUPPORTED is lifted");
  ct::check(r.channels.has_value() && r.channels->phase.has_value() &&
                *r.channels->phase == cryo::ChannelPhase::SinglePhase,
            "m0: the COUPLED single-phase path ran (a channels result is present, not an E0 fallback)");
  ct::check(r.grid.nz == 10, "m0: grid augmented downward by 2 layers (8 + 2)");
  ct::check(r.sourceBodies.has_value() && r.sourceBodies->size() == 1,
            "m0: one body readout (finalizeResult got &prep.bodyTracks on the coupled path)");
  if (!r.sourceBodies.has_value() || r.sourceBodies->empty()) return;
  const cryo::SourceBodyResult& b = (*r.sourceBodies)[0];
  ct::check(b.id == "gpu", "m0: id carried");
  ct::check(b.cellCount == 800, "m0: 20x20x2 = 800 body voxels (eps-EXCLUSIVE fill at dx = 1 mm)");
  ct::check(b.appliedPower == 100.0, "m0: applied power is the body power");
  ct::check(r.totalPower == 100.0, "m0: totalPower == 100 W (no rects)");
  ct::check(countCode(r, "POWER_DROPPED") == 0, "m0: nothing dropped");
  ct::check(r.energyBalance.relError < kChannelsEnergyRelErrorMax,
            "m0: coupled energy balance within the realized channels tier",
            "relError=" + g12(r.energyBalance.relError));
  ct::check(std::isfinite(b.TpeakBody) && std::isfinite(b.TmatingAvg), "m0: finite body readouts");
  ct::check(b.TpeakBody >= b.TmeanBody && b.TmeanBody >= b.TmatingAvg,
            "m0: peak >= mean >= mating-plane mean (heat flows up into the channelled plate)");
}

// M4: adding an upper component expands nz into room air above ports authored flush with
// the plate top. That air is outside the plate, not a leaking channel or a fallback to E0.
void channelsUpperComponent() {
  cryo::PlateSimInput in = channelsInput();
  cryo::SourceBodySpec body = die20(100.0);
  body.component = 0;
  body.material = cryo::PlateMaterial{"Silicon", 150.0};
  in.sourceBodies.push_back(body);
  in.sourceBodyComponents.push_back(cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010}));
  in.interfaces.push_back({"gpu", "plate", 20.0});
  const auto r = cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(r.ok && r.channels && r.channels->phase == cryo::ChannelPhase::SinglePhase,
            "m4: upper component retains the coupled single-phase path", r.error.value_or(""));
  ct::check(countCode(r, "CHANNEL_PORT_LEAK") == 0,
            "m4: upper room-air augmentation does not become a port leak");
  ct::check(r.grid.nz == 10 && r.sourceBodies && r.sourceBodies->at(0).cellCount == 800,
            "m4: upper component contributes 800 cells above the original eight plate layers");
  ct::check(r.energyBalance.relError < kChannelsEnergyRelErrorMax,
            "m4: upper component coupled energy balance", g12(r.energyBalance.relError));
  ct::check(r.sourceBodies && std::abs(r.sourceBodies->at(0).interfaceDrop - 5.0) <= 5e-6,
            "m4: upper component negative-z TIM interfaces carry the full 100 W");
}

// M4: a component that DROPS (SOURCE_BODY_OVERLAP against an earlier box body) has already
// added its room-air rows above the plate, while only the box is placed. The original plate's
// upper bound must therefore reach the port seal and leak scan whenever bodies are placed, not
// only when a component is.
void channelsDroppedUpperComponent() {
  cryo::PlateSimInput in = channelsInput();
  // The detached sample's island widens the lattice to x = 75 mm; the 60..65 mm gap beside the
  // plate lets a component rise past the plate top without touching the plate.
  in.mesh = cp::generateSamplePlateDetached();
  in.sourceBodies.push_back(die20(100.0));
  cryo::SourceBodySpec riser = die20(10.0);
  riser.id = "riser";
  riser.component = 0;
  in.sourceBodies.push_back(riser);
  cryo::TriangleMesh mesh = cp::makeBoxMesh({0.025, 0.025, -0.002}, {0.030, 0.030, 0});  // in the box
  const cryo::TriangleMesh column = cp::makeBoxMesh({0.061, 0.010, -0.002}, {0.064, 0.015, 0.010});
  mesh.positions.insert(mesh.positions.end(), column.positions.begin(), column.positions.end());
  in.sourceBodyComponents.push_back(mesh);
  const auto r = cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(countCode(r, "SOURCE_BODY_OVERLAP") == 1 && r.grid.nz == 12 && r.sourceBodies &&
                r.sourceBodies->size() == 1 && r.sourceBodies->at(0).id == "gpu",
            "m4: the riser drops, the box places, and two room-air rows remain above the plate");
  ct::check(countCode(r, "CHANNEL_PORT_LEAK") == 0,
            "m4: room air left by a dropped component is not a port leak");
  ct::check(r.ok && r.channels && r.channels->phase == cryo::ChannelPhase::SinglePhase,
            "m4: the coupled single-phase path still runs", r.error.value_or(""));
}

// M4: ports authored to reach ABOVE the plate top (z <= 9.5 mm) beside an upper component. The
// seal stops at the original plate, so the region air above it stays room air: no unfed pocket,
// and exactly the wetted area of the same design without the component.
void channelsTallPortsUpperComponent() {
  cryo::PlateSimInput plain = channelsInput();
  std::get<cryo::PortBox>(plain.channels->inlet).max[2] = 0.0095;
  std::get<cryo::PortBox>(plain.channels->outlet).max[2] = 0.0095;
  cryo::PlateSimInput in = plain;
  cryo::SourceBodySpec body = die20(100.0);
  body.component = 0;
  body.material = cryo::PlateMaterial{"Silicon", 150.0};
  in.sourceBodies.push_back(body);
  in.sourceBodyComponents.push_back(cp::makeBoxMesh({0.020, 0.020, 0.008}, {0.040, 0.040, 0.010}));
  in.interfaces.push_back({"gpu", "plate", 20.0});
  const auto base = cp::simulatePlate(plain, std::nullopt, nullptr, {}, spFixtureTable());
  const auto r = cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(base.ok && r.ok && r.channels && r.grid.nz == 10, "m4: tall ports solve with and without the component",
            r.error.value_or(""));
  ct::check(countCode(r, "CHANNEL_UNFED") == 0 && countCode(r, "CHANNEL_PORT_LEAK") == 0,
            "m4: region air above the plate is never sealed into an unfed channel pocket");
  ct::check(r.wettedArea == base.wettedArea,
            "m4: the component leaves the channel-wetted area unchanged",
            g12(r.wettedArea) + " vs " + g12(base.wettedArea));
}

// (iii) body faces are adiabatic under InternalChannels — asserted on the FACE SETS.
void channelsBodyFacesAdiabatic() {
  cryo::PlateSimInput in = channelsInput();
  in.sourceBodies.push_back(die20(100.0));
  const M0Rig rig = buildRig(in);
  ct::check(rig.vox.ok, "m0-faces: sample plate voxelizes");
  ct::check(rig.aug.addedLayers == 2, "m0-faces: 2 added layers for a 2 mm die at dx = 1 mm");
  ct::check(rig.aug.placements.size() == 1 &&
                rig.aug.placements[0].status == cp::BodyPlacement::Placed &&
                rig.aug.placements[0].cells.size() == 800,
            "m0-faces: the die is placed with 800 cells");
  const cc::GridView gv{static_cast<int64_t>(rig.aug.grid.nx),
                        static_cast<int64_t>(rig.aug.grid.ny),
                        static_cast<int64_t>(rig.aug.grid.nz), rig.aug.grid.dx,
                        &rig.aug.grid.solid};
  // The M0 call (what couple.cpp / singlePhase / supercritical now make) ...
  const cc::BoundaryFaces on =
      cc::collectBoundaryFaces(gv, rig.cls, cc::WettedMode::InternalChannels, rig.aug.addedLayers);
  // ... and the PRE-M0 call, as the negative control.
  const cc::BoundaryFaces off =
      cc::collectBoundaryFaces(gv, rig.cls, cc::WettedMode::InternalChannels, 0);
  const int64_t nxny =
      static_cast<int64_t>(rig.aug.grid.nx) * static_cast<int64_t>(rig.aug.grid.ny);
  const auto belowMating = [&](const std::vector<int64_t>& cells) {
    int64_t n = 0;
    for (int64_t c : cells)
      if (c / nxny < rig.aug.addedLayers) n++;
    return n;
  };
  ct::check(belowMating(on.wetted) == 0,
            "m0-faces: ZERO wetted faces below the mating plane (no coolant on the die)");
  ct::check(belowMating(on.exteriorUnwetted) == 0,
            "m0-faces: ZERO ambient-candidate faces below the mating plane (the die is adiabatic)");
  ct::check(belowMating(off.exteriorUnwetted) == kPreM0BodyAmbientFaces,
            "m0-faces: negative control — the PRE-M0 baseLayers=0 call hands the die's 160 flank "
            "faces to the ambient Robin",
            "got " + std::to_string(belowMating(off.exteriorUnwetted)));
  // The lifted plate bottom sits AT k == addedLayers: its -z faces are excluded only by the
  // `dir == 4 && k == baseLayers` half of the rule, so the two spellings differ there too.
  ct::check(on.exteriorUnwetted.size() < off.exteriorUnwetted.size(),
            "m0-faces: the M0 call also keeps the lifted plate bottom off the ambient Robin");
  ct::check(on.wetted.size() == off.wetted.size(),
            "m0-faces: the CHANNEL wetted set is untouched by baseLayers (bores sit above the die)");
}

// (iv) the per-face operator reached the coupled ConductionProblem — cellK AND interfaces.
void channelsBodyPerFaceOperator() {
  cryo::PlateSimInput in = channelsInput();
  cryo::SourceBodySpec si = die20(100.0);
  si.material = cryo::PlateMaterial{"Silicon", 150.0};
  in.sourceBodies.push_back(si);
  in.interfaces.push_back(cryo::InterfaceSpec{"gpu", "plate", 20.0});
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(r.ok && r.sourceBodies.has_value() && r.sourceBodies->size() == 1,
            "m0-perface: channels + silicon die + TIM solves", r.error.value_or(""));
  if (!r.ok || !r.sourceBodies.has_value() || r.sourceBodies->empty()) return;
  const cryo::SourceBodyResult& b = (*r.sourceBodies)[0];
  ct::check(b.fidelity == "p1-in-matrix",
            "m0-perface: the p1-in-matrix tier (material + interface) under channels");
  ct::check(b.interfaceR.has_value() && *b.interfaceR == 20.0, "m0-perface: R\" = 20 carried");
  ct::check(countCode(r, "SOURCE_BODY_MATERIAL_INVALID") == 0, "m0-perface: silicon accepted");

  // (iv-a) cellK IS in the matrix: the body's INTERNAL layer-mean drop uses k_Si, not k_Cu.
  // Exact in the discrete FV system with adiabatic flanks (which (iii) just proved): summing the
  // 3-D equation over the bottom body layer leaves P/2 crossing the single internal face layer,
  // so mean(T[k=0]) - mean(T[k=1]) = P·dx·(N-1)/(2·k·A) = 0.83333 K at k_Si = 150 and
  // 0.32051 K at k_Cu = 390. The 5 mK band is the shipped source_body_test tier.
  const double Tbottom = layerMean(r, 20, 39, 20, 39, 0);
  const double Ttop = layerMean(r, 20, 39, 20, 39, 1);
  const double P = 100.0, dx = 1e-3, A = 400.0 * dx * dx;
  const double expectedSi = P * dx * (2 - 1) / (2.0 * 150.0 * A);  // 0.833333 K
  const double expectedCu = P * dx * (2 - 1) / (2.0 * 390.0 * A);  // 0.320513 K
  ct::check(std::abs((Tbottom - Ttop) - expectedSi) < kLayerMeanTolK,
            "m0-perface: the body layer-mean drop matches the analytic at k_Si = 150 to 1e-5 K",
            "got " + g12(Tbottom - Ttop) + " expected " + g12(expectedSi));
  ct::check(std::abs(expectedSi - expectedCu) > 0.4,
            "m0-perface: the k_Si and k_Cu predictions are 0.51 K apart, so the pin above is a "
            "real discriminator (a dropped cellK would read 0.32 K)");

  // (iv-b) the MATING-FACE conductance is dx·harmonic(k_Si, k_Cu) in series with R″. All body
  // power leaves through the mating plane (the flanks are adiabatic), so
  //   Sum_f G_f·(T_below - T_above)·Rf / N  ==  q"·R"·1e-6
  // exactly. finalizeResult computes the left side from the SOLVED f64 field with
  // G_f = 1/(1/(dx·harmonic(ka,kb)) + Rf); the right side is hand-computed here. The identity
  // therefore pins BOTH that the harmonic conductance is the one in the matrix and that the
  // interface resistance is in the matrix (see the report for the 8.3 % / 81 % counterfactuals).
  const double qFlux = P / (0.020 * 0.020);
  const double expectedDrop = qFlux * 20.0 * 1e-6;  // 5.0 K
  ct::check(std::abs(b.interfaceDrop - expectedDrop) <= kMatingIdentityRelTol * expectedDrop,
            "m0-perface: mating-plane identity — interfaceDrop == q\"·R\"·1e-6 (5.0 K)",
            "got " + g12(b.interfaceDrop) + " expected " + g12(expectedDrop));

  // Cross-check the same run WITHOUT the per-face inputs: a plain copper die with no interface
  // stays on the SCALAR operator and must land the copper analytic instead.
  cryo::PlateSimInput plain = channelsInput();
  plain.sourceBodies.push_back(die20(100.0));
  const cryo::PlateSimResult rp =
      cp::simulatePlate(plain, std::nullopt, nullptr, {}, spFixtureTable());
  ct::check(rp.ok && rp.sourceBodies.has_value(), "m0-perface: the scalar-operator run solves");
  if (!rp.ok || !rp.sourceBodies.has_value()) return;
  ct::check((*rp.sourceBodies)[0].fidelity == "p0-geometry",
            "m0-perface: no material and no interface ⇒ the p0-geometry (scalar) tier");
  const double dCu = layerMean(rp, 20, 39, 20, 39, 0) - layerMean(rp, 20, 39, 20, 39, 1);
  ct::check(std::abs(dCu - expectedCu) < kLayerMeanTolK,
            "m0-perface: the scalar run lands the k_Cu analytic to 1e-5 K",
            "got " + g12(dCu) + " expected " + g12(expectedCu));
}

// The refusals E14/M0 deliberately KEEPS: bodies still refuse alongside an IHS slab, TEC,
// solve-for, a flooded pool or a bath — including when channels are also present.
void channelsRefusalsThatStay() {
  {
    cryo::PlateSimInput in = channelsInput();
    in.ihsBlock = cryo::IhsBlockSpec{0.020, 0.020, 0.020, 0.020, 3.0};
    in.sourceBodies.push_back(die20(100.0));
    const cryo::PlateSimResult r =
        cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
    ct::check(!r.ok, "m0-refusals: channels + bodies + an IHS slab still refuses");
    ct::check(countCode(r, "SOURCE_BODY_MODE_UNSUPPORTED") == 1, "m0-refusals: IHS arm x1");
  }
  {
    cryo::PlateSimInput in = channelsInput();
    cryo::HeatSourceRect tecRect{0.002, 0.002, 0.005, 0.005, 10.0, std::string("tec")};
    tecRect.tec = cryo::TecStageSpec{};
    in.load.sources.push_back(tecRect);
    in.sourceBodies.push_back(die20(100.0));
    const cryo::PlateSimResult r =
        cp::simulatePlate(in, std::nullopt, nullptr, {}, spFixtureTable());
    ct::check(!r.ok, "m0-refusals: channels + bodies + a TEC stage still refuses");
    ct::check(countCode(r, "SOURCE_BODY_MODE_UNSUPPORTED") == 1, "m0-refusals: TEC arm x1");
  }
}


void augmentationAllocationBounds() {
  cp::VoxelGrid grid; grid.nx=grid.ny=4; grid.nz=1; grid.dx=0.001;
  grid.solid.assign(16,1);
  cryo::SourceBodySpec body; body.id="bare"; body.w=body.d=0.004; body.h=0.002; body.power=10;
  const std::vector<const cryo::SourceBodySpec*> bodies{&body};
  const auto at=cp::augmentGridForBodies(grid,bodies,{},48,48);
  ct::check(!at.capExceeded&&at.grid.solid.size()==48&&at.addedLayers==2&&
            at.placements[0].status==cp::BodyPlacement::Placed,
            "bare body: exact total/solid cap accepts unchanged placement");
  const auto below=cp::augmentGridForBodies(grid,bodies,{},47,48);
  ct::check(below.capExceeded&&below.grid.solid.empty(),
            "bare body: one cell past total cap refuses before allocation");
  ct::check(cp::augmentGridForBodies(grid,bodies,{},48,47).capExceeded,
            "bare body: one cell past solid cap refuses without requiring regions");
  body.h=std::numeric_limits<double>::max();
  ct::check(cp::augmentGridForBodies(grid,bodies).capExceeded,
            "bare body: finite unrepresentable layer count refuses before integer conversion");
  auto in=baseInput(); in.sourceBodies={body};
  const auto huge=cp::simulatePlate(in,std::nullopt);
  ct::check(!huge.ok&&countCode(huge,"GRID_CAP_EXCEEDED_AFTER_AUGMENT")==1,
            "bare body: real solve reports an allocation refusal for huge authored height");
  body.h=0.002; body.x=std::numeric_limits<double>::max();
  ct::check(cp::augmentGridForBodies(grid,bodies).capExceeded,
            "bare body: finite unrepresentable footprint refuses before integer conversion");
}

// E19 no-cap: the memory admission's total refuses before allocation in the box path, the
// component path and a mix of both (which recurses into the box path); nullopt and an admitted
// total leave the result byte-identical.
bool sameAugmentation(const cp::BodyAugmentation& a, const cp::BodyAugmentation& b) {
  if (a.grid.solid != b.grid.solid || a.grid.nx != b.grid.nx || a.grid.ny != b.grid.ny ||
      a.grid.nz != b.grid.nz || a.grid.origin != b.grid.origin || a.addedLayers != b.addedLayers ||
      a.capExceeded != b.capExceeded || a.memoryRefusedTotal != b.memoryRefusedTotal ||
      a.placements.size() != b.placements.size())
    return false;
  for (std::size_t i = 0; i < a.placements.size(); ++i)
    if (a.placements[i].status != b.placements[i].status || a.placements[i].cells != b.placements[i].cells ||
        a.placements[i].matingCells != b.placements[i].matingCells ||
        a.placements[i].matingNeighbours != b.placements[i].matingNeighbours)
      return false;
  return true;
}

void augmentationMemoryAdmission() {
  cp::VoxelGrid grid; grid.nx=grid.ny=4; grid.nz=1; grid.dx=0.001;
  grid.solid.assign(16,1);
  cryo::SourceBodySpec box; box.id="bare"; box.w=box.d=0.004; box.h=0.002; box.power=10;
  cryo::SourceBodySpec part; part.id="part"; part.component=0; part.power=10;
  const std::vector<std::optional<cryo::TriangleMesh>> meshes={
      cp::makeBoxMesh({0,0,-0.003},{0.004,0.004,0})};
  struct Case { const char* name; std::vector<const cryo::SourceBodySpec*> bodies; };
  const Case cases[]={{"box",{&box}},{"component",{&part}},{"component and box",{&part,&box}}};
  for(const Case& c:cases){
    const std::string n=c.name;
    const auto free=cp::augmentGridForBodies(grid,c.bodies,meshes);
    const auto total=static_cast<int64_t>(free.grid.solid.size());
    ct::check(!free.memoryRefusedTotal&&!free.capExceeded&&total>16,
              n+" admission: no total given, the augmentation runs");
    const auto at=cp::augmentGridForBodies(grid,c.bodies,meshes,std::nullopt,std::nullopt,total);
    ct::check(sameAugmentation(at,free),
              n+" admission: a total equal to the augmented grid is byte-identical to none");
    const auto over=cp::augmentGridForBodies(grid,c.bodies,meshes,std::nullopt,std::nullopt,total-1);
    ct::check(over.memoryRefusedTotal==std::optional<int64_t>(total)&&!over.capExceeded&&
                  over.grid.nx==0&&over.grid.solid.empty()&&over.placements.size()==c.bodies.size(),
              n+" admission: one cell over refuses with the augmented total and an empty grid");
    const auto capFirst=cp::augmentGridForBodies(grid,c.bodies,meshes,total-1,std::nullopt,10);
    ct::check(capFirst.capExceeded&&!capFirst.memoryRefusedTotal,
              n+" admission: an explicit cap refuses first");
  }
  // A 2,147,418,112-cell augmentation (32768 x 32767 x 2) refused under an address-space limit of
  // 1 GiB above the current size: an allocation before the admission would throw.
  cp::VoxelGrid big; big.nx=32768; big.ny=32767; big.nz=1; big.dx=0.001;
  cryo::SourceBodySpec thinBox=box; thinBox.h=0.001;
  const std::vector<std::optional<cryo::TriangleMesh>> thinMeshes={
      cp::makeBoxMesh({0,0,-0.001},{0.004,0.004,0})};
  for(const Case& c:{Case{"box",{&thinBox}},Case{"component",{&part}}}){
    std::optional<int64_t> refused;
    bool threw=false;
    if(ct::runUnderAddressSpaceLimit(1ull<<30,[&]{
         refused=cp::augmentGridForBodies(big,c.bodies,thinMeshes,cp::MAX_STRUCTURAL_CELLS,std::nullopt,1)
                     .memoryRefusedTotal;
       },&threw)){
      ct::check(!threw,std::string(c.name)+" admission: refusal comes before the mask is allocated");
      ct::check(refused==std::optional<int64_t>(2'147'418'112),
                std::string(c.name)+" admission: the large total is named");
    }
  }
}

}  // namespace

int main() {
  augmentationAllocationBounds();
  augmentationMemoryAdmission();
  absentIsAbsent();
  singleBodyPlacement();
  layerMeansAnalytic();
  twoDiesRankByInterface();
  siDieMaterial();
  timLayerComposition();
  refusalsAndWarnings();
  // E14/M0 — bodies under channels.
  channelsBodyPlacement();
  channelsUpperComponent();
  channelsDroppedUpperComponent();
  channelsTallPortsUpperComponent();
  channelsBodyFacesAdiabatic();
  channelsBodyPerFaceOperator();
  channelsRefusalsThatStay();
  return ct::exitCode();
}
