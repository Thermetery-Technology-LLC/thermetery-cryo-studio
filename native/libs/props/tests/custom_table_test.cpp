// ============================================================================================
// custom_table_test (labels cpu;props) — E15/M0 acceptance (iii) + the (vi) custom refusals.
// CoolProp-FREE (the (d) expansion is closed-form; the march identity runs cryo_plate's
// single-phase closure on the sample plate with the built table, the singlephase_unit rig).
//   * constant fluid {ρ0 1000, μ0 1e-3, k0 0.6, cp0 4000}, every slope 0: h(T) = 4000 (T − T0) to
//     ≤ 1e-12 rel at every knot; the march's mixed exit T equals T_in + duty/(ṁ cp) to ≤ 1e-9 K.
//   * slopes cp' = 10, b = 0.03: h matches the closed form to ≤ 1e-12 rel; μ(T0 + 20) = μ0 e^{-0.6}
//     to ≤ 1e-12 rel at the nearest knot (a 1 K grid puts a knot exactly there).
//   * refusals: cp crossing zero inside the span, a missing value, μ0 ≤ 0 ⇒ COOLANT_TABLE_INVALID;
//     freezeT above the span floor ⇒ COOLANT_TABLE_CLIPPED with the floor raised.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>

#include "cryo/coolant_table.hpp"
#include "cryo/plate/channels/geodesic.hpp"                 // ChannelBins
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp
#include "cryo/plate/channels/singlePhase/march.hpp"        // marchSinglePhaseChannel
#include "cryo/plate/sample.hpp"    // generateSamplePlate
#include "cryo/plate/simulate.hpp"  // simulatePlate
#include "cryo/types.hpp"
#include "test_util.hpp"

using cryotest::check;
using cryotest::checkRel;

namespace {

bool hasCode(const std::vector<cryo::SimWarning>& ws, const char* code) {
  for (const auto& w : ws)
    if (w.code == code) return true;
  return false;
}

cryo::CoolantFluidSpec constantFluid() {
  cryo::CoolantFluidSpec s;
  s.kind = cryo::CoolantFluidKind::Custom;
  s.name = "custom";
  s.T0 = 300.0;
  s.rho0 = 1000.0;
  s.mu0 = 1e-3;
  s.k0 = 0.6;
  s.cp0 = 4000.0;
  s.label = "const-4000";
  return s;
}

// The singlephase_unit_test sample-plate rig (inlet 300 K, 2e5 Pa). inletEnthalpy = h(300) = 0
// for a T0 = 300 K custom fluid.
cryo::PlateSimInput buildSpInput(double power, double mdot, const std::string& fluidName) {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = 300.0;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = fluidName;
  spec.mdotTotal = mdot;
  spec.inletPressure = 200000;
  spec.inletEnthalpy = 0.0;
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
  input.channels = spec;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = power;
  r.label = "die";
  input.load.sources.push_back(r);
  return input;
}

void constantFluidTable() {
  const cryo::CoolantFluidSpec spec = constantFluid();
  const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
  check(b.table.has_value() && b.warnings.empty(), "const: builds without warning");
  check(b.domeless, "const: dome-less");
  if (!b.table) return;
  const cryo::LiquidPropTable& t = *b.table;
  check(static_cast<int>(t.T.size()) == cryo::kCoolantTableN, "const: 64 knots");
  check(t.T.front() == 300.0 && t.T.back() == 340.0, "const: span endpoints");
  check(t.fluid == "const-4000", "const: label is the table name");
  check(!t.freezeT.has_value(), "const: no freezeT when none authored");
  check(std::isinf(t.Tsat) && t.Tsat > 0, "const: no validity ceiling ⇒ Tsat = +inf");
  for (std::size_t i = 0; i < t.T.size(); ++i) {
    const double want = 4000.0 * (t.T[i] - 300.0);
    if (i == 0) check(t.h[i] == 0.0, "const: h(T0) == 0");
    else checkRel(t.h[i], want, 1e-12, "const: h = cp0 (T - T0) at knot " + std::to_string(i));
    check(t.rho[i] == 1000.0 && t.mu[i] == 1e-3 && t.k[i] == 0.6 && t.cp[i] == 4000.0,
          "const: constant columns at knot " + std::to_string(i));
  }
}

void slopedFluidTable() {
  cryo::CoolantFluidSpec spec = constantFluid();
  spec.cpSlope = 10.0;
  spec.muLogSlope = 0.03;
  // [300, 363] K: 63 intervals of exactly 1 K, so T0 + 20 = 320 K is knot 20.
  const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 363.0);
  check(b.table.has_value() && b.warnings.empty(), "sloped: builds without warning");
  if (!b.table) return;
  const cryo::LiquidPropTable& t = *b.table;
  for (std::size_t i = 1; i < t.T.size(); ++i) {
    const double dT = t.T[i] - 300.0;
    const double want = 4000.0 * dT + 0.5 * 10.0 * dT * dT;
    checkRel(t.h[i], want, 1e-12, "sloped: closed-form h at knot " + std::to_string(i));
    checkRel(t.cp[i], 4000.0 + 10.0 * dT, 1e-12, "sloped: cp linear at knot " + std::to_string(i));
    check(t.h[i] > t.h[i - 1], "sloped: h ascending");
  }
  std::size_t nearest = 0;
  for (std::size_t i = 0; i < t.T.size(); ++i)
    if (std::fabs(t.T[i] - 320.0) < std::fabs(t.T[nearest] - 320.0)) nearest = i;
  check(t.T[nearest] == 320.0, "sloped: a knot sits exactly at T0 + 20");
  checkRel(t.mu[nearest], 1e-3 * std::exp(-0.6), 1e-12, "sloped: mu(T0 + 20) = mu0 e^-0.6");
  check(std::isinf(t.Tsat), "sloped: positive slopes ⇒ no ceiling");
}

void marchIdentity() {
  const cryo::CoolantFluidSpec spec = constantFluid();
  const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
  check(b.table.has_value(), "march: table builds");
  if (!b.table) return;
  const double mdot = 0.005;
  const cryo::PlateSimInput input = buildSpInput(200.0, mdot, b.table->fluid);
  const cryo::PlateSimResult r =
      cryo::plate::simulatePlate(input, std::nullopt, nullptr, {}, *b.table);
  check(r.ok, "march: solve ok");
  check(r.channels.has_value() && r.channels->phase == cryo::ChannelPhase::SinglePhase,
        "march: single-phase channels result");
  if (!r.channels || !r.channels->mixedExitTemperature) return;
  const double duty = r.channels->duty;
  const double hMix = r.channels->mixedExitEnthalpy;
  const double got = *r.channels->mixedExitTemperature;
  // The coolant-side identity: the mixed exit T is T(h_mix) through the table, and on the
  // constant-cp table T(h) = T_in + h/cp exactly — the march's Q is what h_mix carries.
  const double wantCoolant = 300.0 + hMix / 4000.0;
  check(std::fabs(got - wantCoolant) <= 1e-9, "march: T_exit = T_in + h_mix/cp to 1e-9 K");
  // The wall-side identity: `duty` is extracted from the FINAL conduction field while h_mix is
  // the accepted Picard iterate's march, so the two differ by the closure's convergence residual
  // (realized 4.5e-9 K on the first run, 2026-10-30 — the SP outer tolerance, not the table).
  // Recorded, accepted: gated at 1e-7 K, an order above the realized residual.
  // RE-PINNED by E18 2D.6 (2026-11-24, Linux aarch64; [F] ruling 30(d)): under the 2D duct and
  // entrance model (e7-sp-native-1.0.0) this rig's channel h is 1404.4 W/m2K (about 630 under
  // Nu = 4.36). The march heat is built from the damped duty of ladder solves stopped at a 1e-5
  // relative residual and `duty` from the final solve at 1e-6; each solve's flux imbalance is
  // relative to |b|, whose Robin terms h A Tf grow with h. REALIZED 1.235e-6 K (duty
  // 199.99998281902305 W against a march heat of 199.99995811746 W, 6 outer iterations); gated at
  // 1e-5 K, an order above it, and still 1e4 times inside the 0.1 K that the outer loop's own 1 %
  // duty criterion (Q_TOL_REL in singlePhase/couple.cpp) allows here (2 W / (mdot cp)). Was 1e-7 K.
  const double wantWall = 300.0 + duty / (mdot * 4000.0);
  check(std::fabs(got - wantWall) <= 1e-5, "march: T_exit = T_in + duty/(mdot cp) to 1e-5 K (Picard residual)");
  std::printf("  [custom_table] duty %.17g W  h_mix %.17g J/kg  T_exit %.17g K  |T - T(h_mix)| %.3e K  |T - T(duty)| %.3e K\n",
              duty, hMix, got, std::fabs(got - wantCoolant), std::fabs(got - wantWall));
  check(!hasCode(r.warnings, "SP_BOILING_ONSET") && !hasCode(r.warnings, "SP_HIGH_EXIT_DT"),
        "march: no Tsat-referenced warning on a ceiling-less table");
  // A second in-process run is bit-identical (the determinism rule).
  const cryo::PlateSimResult r2 =
      cryo::plate::simulatePlate(input, std::nullopt, nullptr, {}, *b.table);
  check(r2.channels.has_value() && r2.channels->duty == duty &&
            r2.channels->mixedExitTemperature == r.channels->mixedExitTemperature,
        "march: rerun bit-identical");
}

// The march PRIMITIVE on the custom table (the kickoff's "march's exit temperature" identity, at
// the single-channel level where no closure residual intervenes): T_exit = T_in + ΣQ/(ṁ cp).
void marchPrimitive() {
  const cryo::CoolantFluidSpec spec = constantFluid();
  const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
  if (!b.table) return;
  cryo::plate::LiquidInterp interp(*b.table);
  cryo::plate::ChannelBins bins;
  const int nBins = 20;
  bins.nBins = nBins;
  bins.ds = 0.005;
  bins.L = nBins * 0.005;
  bins.A.assign(nBins, 2e-5);
  bins.Pw.assign(nBins, (4 * 2e-5) / 0.0018);
  bins.Dh.assign(nBins, 0.0018);
  bins.volume = nBins * 0.005 * 2e-5;
  bins.avgDh = 0.0018;
  bins.branched = false;
  cryo::plate::SinglePhaseMarchInput mi;
  mi.mdot = 0.01;
  mi.bins = &bins;
  mi.inletP = 200000;
  mi.inletH = interp.hAtT(300.0);
  mi.Q.assign(nBins, 10.0);
  mi.interp = &interp;
  mi.pFloor = 150000;
  const cryo::plate::SinglePhaseMarchResult r = cryo::plate::marchSinglePhaseChannel(mi);
  const double want = 300.0 + (nBins * 10.0) / (0.01 * 4000.0);
  check(std::fabs(r.exit.T - want) <= 1e-9, "primitive: exit T = T_in + ΣQ/(ṁ cp) to 1e-9 K");
  std::printf("  [custom_table] primitive exit %.17g K want %.17g K |diff| %.3e K\n", r.exit.T, want,
              std::fabs(r.exit.T - want));
}

void refusals() {
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.cpSlope = -200.0;  // cp hits 0 at T0 + 20 = 320 K, inside [300, 340]
    check(cryo::customCoolantCeiling(spec) == 320.0, "refuse: ceiling is the cp zero-crossing");
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(!b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_INVALID),
          "refuse: cp <= 0 inside the span ⇒ COOLANT_TABLE_INVALID, no table");
    // The same slope with the crossing ABOVE the span builds, and the ceiling is carried as Tsat.
    const cryo::CoolantTableBuild ok = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 310.0);
    check(ok.table.has_value() && ok.table->Tsat == 320.0,
          "refuse: crossing above the span ⇒ builds with Tsat = the crossing");
  }
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.rhoSlope = -100.0;  // rho hits 0 at 310 K
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(!b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_INVALID),
          "refuse: rho <= 0 ⇒ COOLANT_TABLE_INVALID");
  }
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.k0.reset();
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(!b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_INVALID),
          "refuse: missing k0 ⇒ COOLANT_TABLE_INVALID");
  }
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.mu0 = 0.0;
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(!b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_INVALID),
          "refuse: mu0 <= 0 ⇒ COOLANT_TABLE_INVALID");
  }
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.cp0 = std::numeric_limits<double>::quiet_NaN();
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(!b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_INVALID),
          "refuse: non-finite value ⇒ COOLANT_TABLE_INVALID");
  }
  {
    cryo::CoolantFluidSpec spec = constantFluid();
    spec.freezeT = 305.0;
    const cryo::CoolantTableBuild b = cryo::buildCustomCoolantTable(spec, 2e5, 300.0, 340.0);
    check(b.table.has_value() && hasCode(b.warnings, cryo::COOLANT_TABLE_CLIPPED),
          "clip: freezeT above the floor ⇒ COOLANT_TABLE_CLIPPED, table present");
    if (b.table) {
      check(b.table->T.front() == 305.0 && static_cast<int>(b.table->T.size()) == cryo::kCoolantTableN,
            "clip: floor raised to freezeT, still 64 knots");
      check(b.table->freezeT == 305.0, "clip: freezeT carried");
      check(b.table->h.front() == 4000.0 * 5.0, "clip: h stays anchored at T0 (h(305) = 5 cp0)");
    }
    const cryo::CoolantTableBuild none = cryo::buildCustomCoolantTable(spec, 2e5, 290.0, 305.0);
    check(!none.table.has_value() && hasCode(none.warnings, cryo::COOLANT_TABLE_INVALID),
          "clip: whole span at or below freezeT ⇒ COOLANT_TABLE_INVALID");
  }
  // The display name rules (coolantFluidName).
  {
    cryo::CoolantFluidSpec s;
    s.kind = cryo::CoolantFluidKind::Incomp;
    s.name = "MEG";
    s.massFraction = 0.3;
    check(cryo::coolantFluidName(s) == "INCOMP::MEG-30%", "name: INCOMP::MEG-30%");
    s.massFraction = 0.325;
    check(cryo::coolantFluidName(s) == "INCOMP::MEG-32.5%", "name: INCOMP::MEG-32.5%");
    s.massFraction.reset();
    s.name = "Water";
    check(cryo::coolantFluidName(s) == "INCOMP::Water", "name: INCOMP::Water");
    cryo::CoolantFluidSpec w;
    check(cryo::coolantFluidName(w) == "Water", "name: default spec is Water verbatim");
    cryo::CoolantFluidSpec c = constantFluid();
    c.label.reset();
    check(cryo::coolantFluidName(c) == "custom", "name: unlabeled custom ⇒ \"custom\"");
  }
}

}  // namespace

int main() {
  constantFluidTable();
  slopedFluidTable();
  marchIdentity();
  marchPrimitive();
  refusals();
  return cryotest::summary("props::custom_table");
}
