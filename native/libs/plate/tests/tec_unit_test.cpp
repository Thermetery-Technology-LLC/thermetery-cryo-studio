// ============================================================================================
// tec_unit_test — E7γ TEC native coverage (γ.2). Mirrors the web src/engine/plate/tec/engine.test.ts
// sharpest cases and pins native↔web PARITY on the TEC E0 direct solve + folded bath (the tec
// goldens land in γ.3; this catches transliteration drift early). COOLPROP-FREE: E0 is uniform-h
// and the folded bath uses naturalConvection's internal IPA table, so no CoolProp is linked.
//
// Datasheet fixture: TEC1-12706 at Th_ref = 300 K (Qmax 57, ΔTmax 66, Imax 6.4, Vmax 14.4).
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "bath.hpp"                        // runBath, BathArgs, BathOutcome (folded-cap emission)
#include "cryo/plate/channels/label.hpp"   // classifyVoidsSealed (bath interior cavity)
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/voxelize.hpp"
#include "faces.hpp"                        // GridView, collectBoundaryFaces, findLoadedCells, LoadRect
#include "golden.hpp"
#include "tec.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

// A constant-property SatTable (TESTFLUID) for the E1/E4 unsupported-mode cases — consumed directly
// by simulatePlate (no CoolProp at runtime), mirror of flooded_test.cpp / the web synthetic table.
cryo::SatTable syntheticTable() {
  const int n = 16;
  cryo::SatTable t;
  t.fluid = "TESTFLUID";
  t.Pcrit = 4e6;
  t.Tcrit = 374;
  t.molarMass = 0.102;
  t.P.resize(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i)
    t.P[static_cast<std::size_t>(i)] = std::exp(std::log(5e4) + ((std::log(5e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  t.Tbubble = c(250); t.Tdew = c(250); t.hF = c(200000); t.hG = c(400000); t.rhoF = c(1200);
  t.rhoG = c(10); t.muF = c(2e-4); t.muG = c(1e-5); t.kF = c(0.09); t.kG = c(0.012);
  t.cpF = c(1400); t.cpG = c(900); t.sigma = c(0.01);
  return t;
}

// Nitrogen-like constant-property SatTable (pr ≈ 0.03, M = 28 g/mol — inside the Cooper envelope),
// mirror of the web bath/engine.test.ts nitrogenTable, for the folded nucleatePool cap case.
cryo::SatTable nitrogenTable() {
  const int n = 8;
  cryo::SatTable t;
  t.fluid = "Nitrogen";
  t.Pcrit = 3.4e6;
  t.Tcrit = 126.2;
  t.molarMass = 0.028;
  t.P.resize(static_cast<std::size_t>(n));
  for (int i = 0; i < n; ++i)
    t.P[static_cast<std::size_t>(i)] = std::exp(std::log(5e4) + ((std::log(3e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  t.Tbubble = c(77.4); t.Tdew = c(77.4); t.hF = c(-122000); t.hG = c(77000); t.rhoF = c(807);
  t.rhoG = c(4.6); t.muF = c(1.6e-4); t.muG = c(5.5e-6); t.kF = c(0.145); t.kG = c(0.0073);
  t.cpF = c(2040); t.cpG = c(1120); t.sigma = c(0.0089);
  return t;
}

cryo::TecStageSpec tec1_12706(double current) {
  cryo::TecStageSpec s;
  s.qMax = 57;
  s.dtMax = 66;
  s.iMax = 6.4;
  s.vMax = 14.4;
  s.thRef = 300;
  s.current = current;
  return s;
}

bool hasCode(const std::vector<cryo::SimWarning>& ws, const std::string& code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

cryo::PlateSimInput e0Input(const cryo::TecStageSpec& tec, double power) {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.006});
  in.voxelSize = 0.002;
  in.material.k = 400;
  in.material.name = "Cu";
  in.hCoolant = 5000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect die;
  die.x = 0.005;
  die.y = 0.005;
  die.w = 0.01;
  die.d = 0.01;
  die.power = power;
  die.label = "die";
  die.tec = tec;
  in.load.sources = {die};
  return in;
}

cryo::PlateSimInput dryiceTecInput(double current) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "copper";
  in.hCoolant = 0;
  in.Tcoolant = 194.7;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NaturalConvection;
  b.fluid = "IPA";
  b.bathTemp = 194.7;
  b.poured.volumeM3 = 7e-6;
  cryo::PortBox seal;
  seal.min = {0.006, 0.006, 0.0225};
  seal.max = {0.034, 0.034, 0.05};
  b.seal = seal;
  in.bath = b;
  cryo::HeatSourceRect die;
  die.x = 0.014;
  die.y = 0.014;
  die.w = 0.012;
  die.d = 0.012;
  die.power = 4;
  die.label = "die";
  die.tec = tec1_12706(current);
  in.load.sources = {die};
  return in;
}

constexpr double REL = 1e-9;  // native↔web parity tolerance (fp-strict f64)
bool close(double a, double b) { return std::abs(a - b) <= REL * std::max(std::abs(b), 1.0); }

// parity #2 (γ-review): SOLVE-DERIVED values are gated at the golden (NATIVE_GATES) tolerance, not
// the fp-strict 1e-9 `close`. Native GCC libm ≠ web V8 libm through the conduction solve (E0) and
// especially through the transcendental folded-bath closure (pow/exp/log — rayleigh/Churchill-Chu/
// IPA props); the 1e-9 pin passed only by same-box libm coincidence and a benign toolchain drift
// well within the golden gate would spuriously red it. These mirror tec_golden_test.cpp: Tc/Th abs
// 1e-3, Qh/P_elec rel 5e-4 OR abs 1e-4, COP rel 5e-4. Closed-form algebra (the datasheet derivation
// and the cold-side solve at a GIVEN Th) stays byte-strict (`close`) — those ARE identical +−×÷.
bool closeAbs(double a, double b, double abs) { return std::abs(a - b) <= abs; }
bool closeRelAbs(double a, double b, double rel, double abs) {
  return std::abs(a - b) <= abs || std::abs(a - b) <= rel * std::max(std::abs(b), 1.0);
}

void testDerivation() {
  const cp::TecModule m = cp::deriveTecModule(tec1_12706(3));
  ct::check(close(m.alpha, 0.048), "derive: alpha = Vmax/Th");
  ct::check(close(m.R, 1.755), "derive: R");
  ct::check(close(m.K, 0.5445818181818183), "derive: K");
  ct::check(close(m.qMaxImplied, 56.2176), "derive: qMaxImplied");
  ct::check(!cp::tecDatasheetInconsistent(m), "derive: consistent with datasheet Qmax");
  // modules scale α,R,K linearly.
  cryo::TecStageSpec three = tec1_12706(3);
  three.modules = 3;
  const cp::TecModule m3 = cp::deriveTecModule(three);
  ct::check(close(m3.alpha, 3 * m.alpha) && close(m3.R, 3 * m.R) && close(m3.K, 3 * m.K),
            "derive: modules scale α,R,K");
}

void testColdSideAndRunaway() {
  const cp::TecModule m = cp::deriveTecModule(tec1_12706(3));
  const cp::TecColdSide c = cp::tecColdSide(m, 3, 20, 302);
  ct::check(c.Qc == 20 && c.Tc < 302, "cold-side: pumps Qdie, Tc below Th");
  ct::check(close(c.Qh - c.Qc, c.powerElec), "cold-side: Qh − Qc = P_elec");
  ct::check(c.COP.has_value() && close(*c.COP, c.Qc / c.powerElec), "cold-side: COP finite");
  const cp::TecColdSide off = cp::tecColdSide(m, 0, 20, 302);
  ct::check(!off.COP.has_value() && off.Tc > 302, "cold-side: I=0 ⇒ COP absent, no cooling");
  // runaway sign analysis (scalar).
  const cp::TecCoeff co = cp::tecCoefficients(m, 3, 20);
  const double Acrit = 1 / co.C;
  ct::check(!cp::directSolveBaseTemps({{Acrit * 0.5}}, {300}, {co.C}, {co.d}).runaway, "runaway: A·C<1 stable");
  ct::check(cp::directSolveBaseTemps({{Acrit * 1.001}}, {300}, {co.C}, {co.d}).runaway, "runaway: A·C>1 runaway");
  ct::check(cp::directSolveBaseTemps({{Acrit}}, {300}, {co.C}, {co.d}).runaway, "runaway: boundary is runaway");
}

void testE0Parity() {
  const cryo::PlateSimResult r = cp::simulatePlate(e0Input(tec1_12706(3), 20), std::nullopt);
  ct::check(r.ok && r.tecStages.has_value() && r.tecStages->size() == 1, "E0: tecStages present");
  const cryo::TecStageResult& s = (*r.tecStages)[0];
  // Native ≈ web (src/engine/plate/tec/engine.test.ts captured values) at the golden tolerance —
  // these are solve-derived (the conduction CG solve), not closed-form (parity #2).
  ct::check(closeAbs(s.Tc, 286.40081749788163, 1e-3), "E0 parity: Tc (golden abs tol)");
  ct::check(closeAbs(s.Th, 310.9044224185287, 1e-3), "E0 parity: Th (golden abs tol)");
  ct::check(closeRelAbs(s.Qh, 39.32351910857318, 5e-4, 1e-4), "E0 parity: Qh");
  ct::check(closeRelAbs(s.powerElec, 19.32351910857318, 5e-4, 1e-4), "E0 parity: P_elec");
  ct::check(s.COP.has_value() && closeRelAbs(*s.COP, 1.0350081622103031, 5e-4, 0.0), "E0 parity: COP");
  ct::check(r.provenance.has_value() && r.provenance->engineVersion == cryo::E7_TEC_ENGINE_VERSION,
            "E0: TEC provenance (engineVersion=E7_TEC)");
  ct::check(!hasCode(r.warnings, "TEC_THERMAL_RUNAWAY") && !hasCode(r.warnings, "TEC_NO_COOLING"),
            "E0: healthy point — no TEC honesty warnings");
}

void testFoldedBathParity() {
  const cryo::PlateSimResult r = cp::simulatePlate(dryiceTecInput(2), std::nullopt);
  ct::check(r.ok && r.tecStages.has_value(), "folded bath: converged + tecStages present");
  ct::check(!hasCode(r.warnings, "BATH_OUTER_NOT_CONVERGED") && !hasCode(r.warnings, "TEC_NOT_CONVERGED"),
            "folded bath: outer loop converged");
  const cryo::TecStageResult& s = (*r.tecStages)[0];
  ct::check(s.Tc < s.Th && s.Qc == 4, "folded bath: cooling, pumps die");
  // Solve-derived through the transcendental folded-bath closure — golden tolerance, NOT 1e-9
  // (parity #2): native GCC libm ≠ web V8 libm through pow/exp/log.
  ct::check(closeAbs(s.Tc, 216.35805583898747, 1e-3), "folded bath parity: Tc (golden abs tol)");
  ct::check(closeAbs(s.Th, 240.70769976359531, 1e-3), "folded bath parity: Th (golden abs tol)");
  ct::check(closeRelAbs(s.Qh, 13.357565816762353, 5e-4, 1e-4), "folded bath parity: Qh");
  ct::check(r.provenance.has_value() && r.provenance->engineVersion == cryo::E7_BATH_ENGINE_VERSION &&
                r.provenance->tecEngineVersion.has_value() &&
                *r.provenance->tecEngineVersion == cryo::E7_TEC_ENGINE_VERSION,
            "folded bath: bath engineVersion + TEC tecEngineVersion");
}

// F2 (γ-review): the n ≥ 2 direct-solve path — assembly, off-diagonal coupling, the failing-pivot
// runaway signal (all shipped untested before γ-review; the message reported a diagonal gain).
void testDirectSolveMatrix() {
  // 2-rect stable: A=[[2,1],[1,2]], b=[305,300], C=[0.1,0.1], d=[12,8] ⇒ M=[[0.8,−0.1],[−0.1,0.8]],
  // rhs=[337,328], det=0.63 ⇒ Th=[480,470] exactly (hand-checked, mirrors the web unit case).
  const cp::DirectSolveResult stable = cp::directSolveBaseTemps({{2, 1}, {1, 2}}, {305, 300}, {0.1, 0.1}, {12, 8});
  ct::check(!stable.runaway && close(stable.Th[0], 480) && close(stable.Th[1], 470),
            "2-rect: (I−A·diagC) assembly + back-sub ⇒ Th=[480,470]");
  // 2-rect OFF-DIAGONAL-driven runaway: diagonal gains 0.5 < 1 each, but the Schur pivot at rect 1
  // = 0.5 − 0.98 = −0.48 ≤ 0 ⇒ ρ ≥ 1. The message must report the pivot, not the diagonal gain.
  const cp::DirectSolveResult run = cp::directSolveBaseTemps({{0.5, 0.7}, {0.7, 0.5}}, {300, 300}, {1, 1}, {10, 10});
  ct::check(run.runaway && run.Th.empty(), "2-rect: off-diagonal runaway trips");
  ct::check(run.runawayIndex.has_value() && *run.runawayIndex == 1 && run.runawayPivot.has_value() &&
                close(*run.runawayPivot, -0.48),
            "2-rect: runaway reports the failing pivot + rect index");
  ct::check(std::isnan(run.feedbackGain), "2-rect: matrix feedbackGain is NaN (criterion is the pivot)");
}

// F1 (γ-review): the E0 A-extraction is a difference of two solves, exact under an ambient/heat-loss
// Robin face (Tambient ≠ Tcoolant) that pulls the zero-load field off Tcoolant.
void testF1Ambient() {
  cryo::PlateSimInput in = e0Input(tec1_12706(3), 20);
  in.hAmbient = 1500;
  in.Tambient = 250;
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok && r.tecStages.has_value(), "F1 ambient: solves with stages");
  const cryo::TecStageResult& s = (*r.tecStages)[0];
  ct::check(std::isfinite(s.Tc) && s.Tc < s.Th, "F1 ambient: cooling stage");
  // Single loaded rect ⇒ TbaseAvg is the base temp under it. Exact A ⇒ the direct Th matches the
  // field it produced (the pre-F1 Tcoolant-subtraction is off by the ambient offset × ΣQh).
  ct::check(std::abs(s.Th - r.TbaseAvg) < 1e-2, "F1 ambient: Th self-consistent with the field",
            "Th=" + std::to_string(s.Th) + " TbaseAvg=" + std::to_string(r.TbaseAvg));
  ct::check(std::abs((s.Qh - s.Qc) - s.powerElec) <= 1e-9 * std::max(1.0, std::abs(s.powerElec)),
            "F1 ambient: first law");
}

// F2 end-to-end: two symmetric TEC dies on one E0 plate (the multi-rect A off-diagonals through the
// real solver). Symmetry ⇒ equal Th/Tc — a per-rect bug would break it.
void testTwoRectE0() {
  cryo::PlateSimInput in;
  in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.04, 0.02, 0.006});
  in.voxelSize = 0.002;
  in.material.k = 400;
  in.material.name = "Cu";
  in.hCoolant = 4000;
  in.Tcoolant = 300;
  in.wettedMode = cryo::WettedMode::AllExceptBase;
  cryo::HeatSourceRect a;
  a.x = 0.008; a.y = 0.01; a.w = 0.008; a.d = 0.008; a.power = 12; a.label = "A"; a.tec = tec1_12706(2);
  cryo::HeatSourceRect b = a;
  b.x = 0.024; b.label = "B";
  in.load.sources = {a, b};
  const cryo::PlateSimResult r = cp::simulatePlate(in, std::nullopt);
  ct::check(r.ok && r.tecStages.has_value() && r.tecStages->size() == 2, "2-rect E0: two stages");
  const cryo::TecStageResult& sa = (*r.tecStages)[0];
  const cryo::TecStageResult& sb = (*r.tecStages)[1];
  ct::check(sa.Tc < sa.Th && sb.Tc < sb.Th, "2-rect E0: both cool");
  ct::check(std::abs(sa.Th - sb.Th) < 1e-4 && std::abs(sa.Tc - sb.Tc) < 1e-4,
            "2-rect E0: symmetric dies ⇒ equal Th/Tc");
  ct::check(std::abs((sa.Qh - sa.Qc) - sa.powerElec) <= 1e-9 * std::max(1.0, std::abs(sa.powerElec)),
            "2-rect E0: first law");
}

// BLOCKER 1 (γ-review): a usable `tec` rect on E1 / E4-flooded fires TEC_UNSUPPORTED_MODE (critical)
// and produces no tecStages (the deferred compositions applied as a plain die load).
void testUnsupportedModeE1E4() {
  cryo::PlateSimInput e1;
  e1.mesh = cp::generateSamplePlate();
  e1.voxelSize = 0.001;
  e1.material.k = 390;
  e1.material.name = "copper";
  e1.hCoolant = 5000;
  e1.Tcoolant = 250;
  e1.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect d;
  d.x = 0.01; d.y = 0.01; d.w = 0.02; d.d = 0.02; d.power = 60; d.label = "die"; d.tec = tec1_12706(3);
  e1.load.sources = {d};
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "TESTFLUID";
  ch.mdotTotal = 0.005;
  ch.inletPressure = 3e5;
  ch.inletEnthalpy = 220000;
  cryo::PortBox inb; inb.min = {0.0015, 0, 0}; inb.max = {0.004, 0.06, 0.008}; ch.inlet = inb;
  cryo::PortBox outb; outb.min = {0.056, 0, 0}; outb.max = {0.0585, 0.06, 0.008}; ch.outlet = outb;
  e1.channels = ch;
  const cryo::PlateSimResult r1 = cp::simulatePlate(e1, syntheticTable());
  ct::check(r1.ok && r1.channels.has_value(), "E1+tec: the E1 solve actually ran");
  ct::check(hasCode(r1.warnings, "TEC_UNSUPPORTED_MODE") && !r1.tecStages.has_value(),
            "E1+tec: TEC_UNSUPPORTED_MODE fires, no tecStages");

  cryo::PlateSimInput e4;
  e4.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  e4.voxelSize = 1e-3;
  e4.material.k = 390;
  e4.material.name = "copper";
  e4.hCoolant = 0;
  e4.Tcoolant = std::nan("");
  e4.wettedMode = cryo::WettedMode::FloodedPool;
  e4.floodLevel = 0.5;
  e4.floodVaporH = 40;
  cryo::FloodedPoolSpec fp; fp.refrigerant = "TESTFLUID"; fp.pressure = 2e5; e4.flooded = fp;
  cryo::HeatSourceRect d4;
  d4.x = 0.005; d4.y = 0.005; d4.w = 0.01; d4.d = 0.01; d4.power = 100; d4.label = "die"; d4.tec = tec1_12706(3);
  e4.load.sources = {d4};
  const cryo::PlateSimResult r4 = cp::simulatePlate(e4, syntheticTable());
  ct::check(hasCode(r4.warnings, "TEC_UNSUPPORTED_MODE") && !r4.tecStages.has_value(),
            "E4+tec: TEC_UNSUPPORTED_MODE fires, no tecStages");
}

// Constant cp gives us an independent outlet-enthalpy oracle for the water calorimeter.
cryo::LiquidPropTable waterTable() {
  cryo::LiquidPropTable lt;
  lt.fluid = "Water";
  lt.pressure = 2e5;
  lt.Tsat = 372.76;
  const int n = 8;
  for (int i = 0; i < n; ++i) {
    const double Ti = 290.0 + (360.0 - 290.0) * i / (n - 1);
    lt.T.push_back(Ti);
    lt.h.push_back(4180.0 * (Ti - 290.0));
    lt.rho.push_back(1000.0 - 0.5 * (Ti - 290.0));
    lt.mu.push_back(1e-3);
    lt.k.push_back(0.6);
    lt.cp.push_back(4180.0);
  }
  return lt;
}

cryo::PlateSimInput waterBlock(double inletTemperature = 300.0) {
  cryo::PlateSimInput sp;
  sp.mesh = cp::generateSamplePlate();
  sp.voxelSize = 0.001;
  sp.material.k = 390;
  sp.material.name = "copper";
  sp.hCoolant = 1e-3;  // effectively insulate any unfed voids; the measured sink is the fed water
  sp.Tcoolant = inletTemperature;
  sp.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect d;
  d.x = 0.01; d.y = 0.01; d.w = 0.02; d.d = 0.02; d.power = 20; d.label = "die"; d.tec = tec1_12706(3);
  d.contactResistance = 20.0;
  sp.load.sources = {d};
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "Water";
  ch.mdotTotal = 0.02;
  ch.inletPressure = 200000;
  ch.inletEnthalpy = 4180.0 * (inletTemperature - 290.0);
  ch.phase = cryo::ChannelPhase::SinglePhase;
  ch.inletTemperature = inletTemperature;
  cryo::PortBox inb; inb.min = {0.0015, 0, 0}; inb.max = {0.004, 0.06, 0.008}; ch.inlet = inb;
  cryo::PortBox outb; outb.min = {0.056, 0, 0}; outb.max = {0.0585, 0.06, 0.008}; ch.outlet = outb;
  sp.channels = ch;
  return sp;
}

// Replace each active footprint by its solved hot-side heat and independently rerun the
// ordinary waterblock. Agreement of the entire temperature field detects a wrong footprint
// even when the net heat and outlet are right.
cryo::PlateSimResult checkWaterReplacement(const cryo::PlateSimInput& input, const std::string& tag) {
  const auto table = waterTable();
  const auto active = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);
  ct::check(active.ok && active.channels && active.channels->converged &&
                active.channels->phase == cryo::ChannelPhase::SinglePhase &&
                active.channels->mixedExitTemperature && active.tecStages,
            tag + ": coupled TEC and water converged", active.error.value_or(""));
  if (!active.ok || !active.channels || !active.channels->mixedExitTemperature || !active.tecStages)
    return active;
  ct::check(active.provenance && active.provenance->tecEngineVersion &&
                !hasCode(active.warnings, "TEC_UNSUPPORTED_MODE"),
            tag + ": reports the active TEC model");

  auto equivalent = input;
  std::size_t index = 0;
  double hotPower = 0;
  const cc::GridView view{active.grid.nx, active.grid.ny, active.grid.nz, active.grid.dx, &active.solid};
  for (auto& source : equivalent.load.sources) {
    if (source.tec) {
      ct::check(index < active.tecStages->size(), tag + ": every TEC has a stage result");
      if (index >= active.tecStages->size()) return active;
      const auto& stage = active.tecStages->at(index++);
      const double pElec = stage.current *
          (stage.alpha * (stage.Th - stage.Tc) + stage.current * stage.R);
      ct::check(stage.label == source.label && stage.Qc == source.power &&
                    close(stage.powerElec, pElec) && close(stage.Qh, stage.Qc + pElec),
                tag + ": heat and electrical power of each module agree");
      const auto cells = cc::findLoadedCells(view, {source.x, source.y, source.w, source.d});
      double footprintSum = 0;
      for (const auto cell : cells) footprintSum += active.T.at(static_cast<std::size_t>(cell));
      ct::check(!cells.empty() && closeAbs(stage.Th, footprintSum / cells.size(), 0.002),
                tag + ": hot face matches its own copper footprint");
      if (source.contactResistance) {
        const double junction = stage.Tc + source.power / (source.w * source.d) *
                                               *source.contactResistance * 1e-6;
        bool matched = false;
        if (active.contactSources) {
          for (const auto& contact : *active.contactSources) {
            if (contact.label == source.label && close(contact.appliedPower, source.power) &&
                close(contact.junctionTempPeak, junction)) matched = true;
          }
        }
        ct::check(matched, tag + ": die contact uses cold-face temperature and payload watts");
      }
      source.tec.reset();
      source.power = stage.Qh;
    }
    hotPower += source.power;
  }
  ct::check(index == active.tecStages->size(), tag + ": exactly one result per attached TEC");
  ct::check(closeAbs(hotPower, active.totalPower, 0.01) &&
                closeAbs(hotPower, active.energyBalance.Qout, 0.10),
            tag + ": all heat applied to the plate is removed through its boundaries");
  const auto& water = *active.channels;
  const auto& inlet = *input.channels;
  const double enthalpyRiseW = inlet.mdotTotal * (water.mixedExitEnthalpy - inlet.inletEnthalpy);
  const double temperatureRiseW = inlet.mdotTotal * 4180 * (*water.mixedExitTemperature - *inlet.inletTemperature);
  ct::check(close(temperatureRiseW, enthalpyRiseW) &&
                closeRelAbs(water.duty, enthalpyRiseW, 0.01, 0.02),
            tag + ": fed-wall duty equals mixed water enthalpy gain",
            std::to_string(water.duty) + " vs " + std::to_string(enthalpyRiseW) + " W");
  if (input.hAmbient)
    ct::check(hotPower - water.duty > 0.5, tag + ": external losses stay out of water duty");
  else
    ct::check(closeRelAbs(water.duty, hotPower, 0.005, 0.05), tag + ": insulated block heats only the water");

  const auto passive = cp::simulatePlate(equivalent, std::nullopt, nullptr, {}, table);
  ct::check(passive.ok && !passive.tecStages && passive.channels && passive.channels->converged &&
                passive.solid == active.solid && !active.T.empty() && passive.T.size() == active.T.size(),
            tag + ": passive comparison solved on the identical mesh", passive.error.value_or(""));
  if (!passive.ok || !passive.channels || passive.solid != active.solid ||
      passive.T.size() != active.T.size()) return active;
  double maxDelta = 0;
  for (std::size_t i = 0; i < active.T.size(); ++i) {
    if (!active.solid[i]) continue;
    if (!std::isfinite(active.T[i]) || !std::isfinite(passive.T[i])) {
      ct::check(false, tag + ": both runs solve every solid cell");
      break;
    }
    maxDelta = std::max(maxDelta, std::abs(static_cast<double>(active.T[i]) - passive.T[i]));
  }
  ct::check(maxDelta < 0.05, tag + ": full copper field matches equivalent hot sources",
            std::to_string(maxDelta) + " K");
  // The passive solver stops at a 0.05 K wall-change tolerance and its mixed outlet uses the
  // accepted march. Compare that outlet at the same tolerance, and compare the polished
  // fed-wall watts separately so an enthalpy iteration lag cannot mask a misplaced source.
  if (input.hAmbient && passive.channels->mixedExitTemperature) {
    std::printf("[TEC water with ambient] active/passive outlet %.6f/%.6f K, fed-wall %.6f/%.6f W, "
                "passive enthalpy gain %.6f W\n", *water.mixedExitTemperature,
                *passive.channels->mixedExitTemperature, water.duty, passive.channels->duty,
                inlet.mdotTotal * (passive.channels->mixedExitEnthalpy - inlet.inletEnthalpy));
  }
  const double outletToleranceK = input.hAmbient ? 0.05 : 0.01;
  ct::check(passive.channels->mixedExitTemperature &&
                closeAbs(*water.mixedExitTemperature, *passive.channels->mixedExitTemperature, outletToleranceK) &&
                closeRelAbs(water.duty, passive.channels->duty, 0.01, 0.02),
            tag + ": water outlet and duty match equivalent hot sources",
            "outlets " + std::to_string(*water.mixedExitTemperature) + " / " +
                std::to_string(passive.channels->mixedExitTemperature.value_or(0)) + " K, duties " +
                std::to_string(water.duty) + " / " + std::to_string(passive.channels->duty) + " W");
  return active;
}

void testSinglePhaseTec() {
  const auto cool = checkWaterReplacement(waterBlock(300), "water at 300 K");
  const auto warm = checkWaterReplacement(waterBlock(310), "water at 310 K");
  if (cool.tecStages && warm.tecStages && !cool.tecStages->empty() && !warm.tecStages->empty()) {
    const auto& a = cool.tecStages->front();
    const auto& b = warm.tecStages->front();
    ct::check(b.Th - a.Th > 8 && b.Qh - a.Qh > 0.1,
              "water: warmer inlet changes module temperature and electrical draw");
  }

  auto mixed = waterBlock();
  auto second = mixed.load.sources.front();
  second.x = 0.035; second.y = 0.025; second.power = 12; second.label = "unpowered TEC";
  second.tec->current = 0;
  mixed.load.sources.push_back(second);
  auto ordinary = second;
  ordinary.tec.reset();
  ordinary.x = 0.008; ordinary.y = 0.04; ordinary.power = 5; ordinary.label = "heater";
  mixed.load.sources.push_back(ordinary);
  mixed.hAmbient = 120;
  mixed.Tambient = 295;
  const auto r = checkWaterReplacement(mixed, "two TECs plus a heater and external cooling");
  if (r.tecStages && r.tecStages->size() == 2) {
    const auto& off = r.tecStages->back();
    ct::check(off.powerElec == 0 && off.Qh == off.Qc && off.Tc > off.Th && !off.COP,
              "water: zero-current module passively conducts its cold load");
  }
}

void testInvalidSinglePhaseTec() {
  const auto refuses = [](const cryo::PlateSimInput& input, const std::optional<cryo::LiquidPropTable>& table,
                          const std::string& label) {
    const auto r = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);
    ct::check(!r.ok && !r.tecStages && r.error.has_value(), "water+TEC refuses " + label);
    ct::check(!r.solveForResult || (!r.solveForResult->converged && !r.solveForResult->allowablePower),
              "water+TEC withholds allowable power for " + label);
  };
  auto input = waterBlock();
  refuses(input, std::nullopt, "a missing liquid table");
  input.solveFor = cryo::SolveForSpec{"die", 318.15};
  refuses(input, std::nullopt, "a solve-for-power request without a water model");
  input = waterBlock();
  input.channels->outlet = input.channels->inlet;
  refuses(input, waterTable(), "invalid channel ports");
  input = waterBlock();
  input.channels->maxOuterIterations = 2;
  refuses(input, waterTable(), "a capped coupled iteration");
  input = waterBlock();
  input.load.sources.front().tec->iMax = 0;
  refuses(input, waterTable(), "an unusable module");
  input = waterBlock();
  auto nearBoiling = waterTable();
  nearBoiling.Tsat = 300.1;
  const auto boiling = cp::simulatePlate(input, std::nullopt, nullptr, {}, nearBoiling);
  ct::check(!boiling.ok && !boiling.tecStages && hasCode(boiling.warnings, "SP_BOILING_ONSET"),
            "water+TEC: withhold the combined result when the fed wall reaches boiling");

  // The authored run fits well inside the liquid range. A high-power bracket trial reaches
  // boiling before reaching this deliberately unattainable junction limit.
  input.solveFor = cryo::SolveForSpec{"die", 1000.0};
  nearBoiling.Tsat = 310;
  const auto search = cp::simulatePlate(input, std::nullopt, nullptr, {}, nearBoiling);
  ct::check(search.solveForResult && !search.solveForResult->converged &&
                !search.solveForResult->allowablePower && search.solveForResult->solves > 2,
            "water+TEC: a failed trial above the authored power cannot establish cooling capacity");
  input = waterBlock();
  input.channels->mdotTotal = 1e-4;
  auto narrow = waterTable();
  narrow.Tsat = 302;
  refuses(input, narrow, "low flow with boiling onset");
}

void testWaterTecLocalSaturation() {
  const auto input = waterBlock();
  const double pin = input.channels->inletPressure;
  auto table = waterTable();
  table.saturationByPressure = {{pin * 0.5, 370}, {pin, table.Tsat}};
  const auto subcooled = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);
  ct::check(subcooled.ok && subcooled.channels && subcooled.channels->converged &&
                subcooled.channels->totalDP > 1 && subcooled.tecStages,
            "water TEC: a pressure-resolved liquid operating point converges", subcooled.error.value_or(""));
  // Manufactured monotonic saturation curve: the inlet stays safely liquid but the channel's
  // downstream pressure drop lowers its local boiling point to the inlet temperature.
  table.saturationByPressure = {{pin * 0.5, 299.5}, {pin - 1, 300}, {pin, table.Tsat}};
  const auto flashes = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);
  ct::check(!flashes.ok && !flashes.tecStages && hasCode(flashes.warnings, "SP_BOILING_ONSET"),
            "water TEC: guard against the local saturation temperature at lower channel pressures");
  table.saturationByPressure = {{pin - 0.001, table.Tsat - 0.001}, {pin, table.Tsat}};
  const auto outside = cp::simulatePlate(input, std::nullopt, nullptr, {}, table);
  ct::check(!outside.ok && !outside.tecStages && hasCode(outside.warnings, "SP_PROPS_RANGE"),
            "water TEC: refuse a marched pressure outside the supplied saturation curve");
}

// Integration ζ: the E7ζ supercritical channel mode is the FOURTH deferred composition — the sc
// SUCCESS path fires the same honesty signal as E1/sp/E4 (the fatal-sc fall-through to E0
// legitimately runs the full TEC solve, so only the success path defers). Mirror of the web
// engine.test.ts case; CoolProp-free via an inlined constant-props SupercriticalPropTable
// (T 300..360 at 8 MPa > R744 Pcrit, cp 4000 with a mild 4400 bump at the 4th knot, exact
// trapezoid h, smooth sCO2-ish rho/mu/k — mirror of the web scFixtureTable).
void testUnsupportedModeSupercritical() {
  cryo::SupercriticalPropTable t;
  t.fluid = "R744";
  t.pressure = 8e6;
  t.Pcrit = 7.3773e6;
  const int n = 8;
  for (int i = 0; i < n; ++i) {
    const double Ti = 300.0 + (360.0 - 300.0) * i / (n - 1);
    t.T.push_back(Ti);
    t.cp.push_back(i == 4 ? 4400.0 : 4000.0);  // mild peak at the 4th knot (T ≈ 334.29 K)
    t.rho.push_back(700.0 - (Ti - 300.0));
    t.mu.push_back(4e-5);
    t.k.push_back(0.08);
  }
  t.h.push_back(0.0);
  for (int i = 1; i < n; ++i)
    t.h.push_back(t.h[static_cast<std::size_t>(i - 1)] +
                  0.5 * (t.cp[static_cast<std::size_t>(i)] + t.cp[static_cast<std::size_t>(i - 1)]) *
                      (t.T[static_cast<std::size_t>(i)] - t.T[static_cast<std::size_t>(i - 1)]));
  t.Tpc = t.T[4];
  t.cpMax = 4400.0;
  t.ipc = t.h[4];

  cryo::PlateSimInput sc;
  sc.mesh = cp::generateSamplePlate();
  sc.voxelSize = 0.001;
  sc.material.k = 390;
  sc.material.name = "copper";
  sc.hCoolant = 5000;
  sc.Tcoolant = 305;
  sc.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect d;
  d.x = 0.01; d.y = 0.01; d.w = 0.02; d.d = 0.02; d.power = 60; d.label = "die"; d.tec = tec1_12706(3);
  sc.load.sources = {d};
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "R744";
  ch.mdotTotal = 0.02;
  ch.inletPressure = 8e6;
  ch.inletEnthalpy = 20000.0;  // the fixture's h(305 K) = 4000·(305 − 300)
  ch.phase = cryo::ChannelPhase::Supercritical;
  ch.inletTemperature = 305.0;
  cryo::PortBox inb; inb.min = {0.0015, 0, 0}; inb.max = {0.004, 0.06, 0.008}; ch.inlet = inb;
  cryo::PortBox outb; outb.min = {0.056, 0, 0}; outb.max = {0.0585, 0.06, 0.008}; ch.outlet = outb;
  sc.channels = ch;
  const cryo::PlateSimResult r = cp::simulatePlate(sc, std::nullopt, nullptr, {}, std::nullopt, t);
  ct::check(r.ok && r.channels.has_value() && r.channels->phase.has_value() &&
                *r.channels->phase == cryo::ChannelPhase::Supercritical,
            "sc+tec: the supercritical solve actually ran (not the E0 fall-through)");
  ct::check(hasCode(r.warnings, "SC_EXPERIMENTAL"),
            "sc+tec: SC_EXPERIMENTAL badge proves the sc branch ran");
  ct::check(hasCode(r.warnings, "TEC_UNSUPPORTED_MODE") && !r.tecStages.has_value(),
            "sc+tec: TEC_UNSUPPORTED_MODE fires, no tecStages");
}

// contracts MINOR 3 (γ-review): TEC_NOT_CONVERGED fires when the folded bath outer loop CAPS. Driven
// through runBath with a tiny fold ω (a deterministic slow case) so the qRes gate stays open past the
// cap — the native mirror of the web bath/engine.test.ts cap case, proving the emission is not dead.
void testFoldedCapEmitsNotConverged() {
  cryo::PlateSimInput in;
  in.mesh = cp::generateBathPot();
  in.voxelSize = 0.002;
  in.material.k = 390;
  in.material.name = "Cu";
  in.hCoolant = 0;
  in.Tcoolant = 77.4;
  in.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec b;
  b.family = cryo::BathFamily::NucleatePool;
  b.fluid = "Nitrogen";
  b.pressure = 101325;
  b.poured.volumeM3 = 1;
  cryo::PortBox seal; seal.min = {0.006, 0.006, 0.0225}; seal.max = {0.034, 0.034, 0.05}; b.seal = seal;
  in.bath = b;
  cryo::HeatSourceRect die;
  die.x = 0.014; die.y = 0.014; die.w = 0.012; die.d = 0.012; die.power = 4; die.label = "die"; die.tec = tec1_12706(6);
  in.load.sources = {die};
  // Geometry pipeline (mirror simulate.cpp's bath branch).
  const cp::VoxelizeOutcome vox = cp::voxelize(in.mesh, in.voxelSize);
  ct::check(vox.ok, "folded cap: voxelize");
  const cp::VoxelGrid& grid = vox.grid;
  cc::GridView gv{grid.nx, grid.ny, grid.nz, grid.dx, &grid.solid};
  const std::vector<uint8_t> cls = cp::classifyVoidsSealed(grid, in.bath->seal, in.bath->seal);
  const cc::BoundaryFaces faces = cc::collectBoundaryFaces(gv, cls, cc::WettedMode::InternalChannels);
  std::vector<cc::NeumannSource> neumann, nonTec;
  std::vector<cp::TecTrack> tracks;
  double appliedPower = 0;
  for (const cryo::HeatSourceRect& rect : in.load.sources) {
    const std::vector<int64_t> cells = cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
    const double per = rect.power / static_cast<double>(cells.size());
    for (int64_t cll : cells) neumann.push_back({cll, per});
    appliedPower += rect.power;
    if (rect.tec.has_value()) tracks.push_back({&rect, cells, rect.power, cp::moduleFor(rect)});
    else
      for (int64_t cll : cells) nonTec.push_back({cll, per});
  }
  cp::TecFold fold(tracks, nonTec, 0.02);  // tiny ω ⇒ deterministic cap
  cp::BathArgs bargs;
  bargs.input = in;
  bargs.grid = grid;
  bargs.cls = cls;
  bargs.faces = faces;
  bargs.table = nitrogenTable();
  bargs.neumann = neumann;
  bargs.appliedPower = appliedPower;
  bargs.tecFold = &fold;
  const cp::BathOutcome out = cp::runBath(bargs);
  ct::check(out.ok, "folded cap: bath solves");
  ct::check(hasCode(out.warnings, "BATH_OUTER_NOT_CONVERGED") && hasCode(out.warnings, "TEC_NOT_CONVERGED"),
            "folded cap: TEC_NOT_CONVERGED emitted beside BATH_OUTER_NOT_CONVERGED");
}

// contracts NOTE 6 (γ-review): positively assert TEC_OVERCURRENT + TEC_DATASHEET_INCONSISTENT emit
// through simulatePlate (mirror of the web engine.test.ts coverage block).
void testWarningEmission() {
  const cryo::PlateSimResult over = cp::simulatePlate(e0Input(tec1_12706(8), 20), std::nullopt);
  ct::check(hasCode(over.warnings, "TEC_OVERCURRENT"), "emit: TEC_OVERCURRENT (I=8 > iMax 6.4)");
  cryo::TecStageSpec mistyped = tec1_12706(3);
  mistyped.qMax = 30;  // vs ~56 W implied (> 15%); spec still usable ⇒ solve runs + info fires
  const cryo::PlateSimResult bad = cp::simulatePlate(e0Input(mistyped, 20), std::nullopt);
  ct::check(bad.tecStages.has_value() && hasCode(bad.warnings, "TEC_DATASHEET_INCONSISTENT"),
            "emit: TEC_DATASHEET_INCONSISTENT (mistyped qMax, usable spec)");
}

// Byte-pinned message factories added/changed at γ-review (F4 message fix + the two new codes).
void testWarningFactories() {
  const cryo::SimWarning nocool = cp::tecNoCooling("die", -1.5);
  ct::check(nocool.code == "TEC_NO_COOLING" &&
                nocool.message ==
                    "TEC \"die\": no net cooling — the hot-to-cold lift -1.50 K ≤ 0, so the die sits "
                    "at or above the plate base at this current.",
            "F4: tecNoCooling reports the lift, byte-pinned", nocool.message);
  const cryo::SimWarning nc = cp::tecNotConverged("die");
  ct::check(nc.code == "TEC_NOT_CONVERGED" && nc.severity == cryo::WarningSeverity::Warning &&
                nc.message ==
                    "TEC \"die\": the base-mode outer loop did not converge with the TEC load folded "
                    "in — the result is the best iterate.",
            "tecNotConverged byte-pinned message + warning severity", nc.message);
  const cryo::SimWarning um = cp::tecUnsupportedMode("die", "flooded pool (E4)");
  ct::check(um.code == "TEC_UNSUPPORTED_MODE" && um.severity == cryo::WarningSeverity::Critical &&
                um.message ==
                    "TEC \"die\": thermoelectric staging is not supported on the flooded pool (E4) "
                    "cooling mode — the stage was ignored and the rect applied as a plain die load, "
                    "so the reported die temperature is NOT TEC-aware (no active cooling, no "
                    "electrical load).",
            "tecUnsupportedMode byte-pinned message + critical severity", um.message);
  // The n ≥ 2 runaway message reports the pivot + index (not a diagonal gain masquerading as A·C).
  const cryo::SimWarning mr = cp::tecThermalRunawayMatrix("die", -0.48, 1);
  ct::check(mr.code == "TEC_THERMAL_RUNAWAY" &&
                mr.message.find("Gaussian pivot -0.480 ≤ 0 at rect 1") != std::string::npos,
            "tecThermalRunawayMatrix reports the pivot + index", mr.message);
}

}  // namespace

int main() {
  testDerivation();
  testColdSideAndRunaway();
  testE0Parity();
  testFoldedBathParity();
  testDirectSolveMatrix();
  testF1Ambient();
  testTwoRectE0();
  testUnsupportedModeE1E4();
  testSinglePhaseTec();
  testInvalidSinglePhaseTec();
  testWaterTecLocalSaturation();
  testUnsupportedModeSupercritical();
  testFoldedCapEmitsNotConverged();
  testWarningEmission();
  testWarningFactories();
  return ct::exitCode();
}
