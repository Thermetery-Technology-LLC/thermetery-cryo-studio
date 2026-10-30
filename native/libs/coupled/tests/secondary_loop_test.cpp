// ============================================================================================
// secondary_loop_test.cpp (labels cpu;coupled;coolprop) — E15/M1 LANE gate for
// cryo::coupled::runSecondaryLoop / runSecondaryLoopWith (D-E15-1/5/6/7/8/9/13/17).
//
// Two families in one binary (the plate_loop_test.cpp precedent):
//   SYNTHETIC gates (a)-(h) run on a hand-built constant-cp liquid table (h = 4000·(T − 250),
//     ρ = 1000, μ = 1e-3) so every identity is analytic: the degenerate-block byte gate against
//     the shipped loop, the series exact rise with line gains, the line ΔP against the shipped
//     singlePhaseDP and a hand Colebrook Darcy–Weisbach, the inventory, the pressure ledger, the
//     cancel / failure / refusal shapes, the volumeFlow conversion, the rerun bit-identity.
//     (a) runs the REAL sample plate (E0, CPU conduction, no CoolProp); the rest inject an
//     evaluator through the runPlateLoopWith seam carried by the wrapper.
//   REAL-TABLE gates (i)-(j) build INCOMP::MEG-30% / INCOMP::MPG-40% / HEOS Water tables with
//     buildCoolantTable on REAL CoolProp (why the binary lives inside CRYO_BUILD_COOLPROP) and pin
//     the freeze guard and the laminar disclosure on the fluid's own properties — the manifold is
//     still the injected E0 evaluator (no plate solve).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/coolant_table.hpp"   // buildCoolantTable, liquidTableKnotHash
#include "cryo/coupled/plate_loop.hpp"
#include "cryo/cycle/hx.hpp"        // hxHeatFlow (the analytic cycle of (l))
#include "cryo/cycle/lineLoss.hpp"  // singlePhaseDP (the recomputation in (c))
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/sample.hpp"    // generateSamplePlate
#include "cryo/plate/simulate.hpp"  // simulatePlate (the INCOMP in-process rerun, (n))
#include "cryo/props.hpp"           // makeCoolPropBackend
#include "golden.hpp"
#include "secondary_lines.hpp"      // kLaminarRe, lineVolume

namespace cc = cryo::coupled;
namespace cp = cryo::plate;
namespace ct = cryo::testing;

using ct::check;
using ct::exitCode;

namespace {

constexpr double kSeriesTolK = 1e-9;     ///< acceptance (ii) — the E13 kSeriesScalarTolK tier
constexpr double kDpRelTol = 1e-12;      ///< acceptance (iii) — the shipped-function identity
constexpr double kHandDarcyRelTol = 0.02; ///< acceptance (iii) — the §1.5 hand-check tier

std::string f17(double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

int countCode(const std::vector<cryo::SimWarning>& ws, const char* code) {
  int n = 0;
  for (const cryo::SimWarning& w : ws) {
    if (w.code == code) ++n;
  }
  return n;
}

bool sameCoolantState(const cryo::CoolantState& a, const cryo::CoolantState& b) {
  if (a.pressure != b.pressure || a.enthalpy != b.enthalpy || a.temperature != b.temperature ||
      a.clamped != b.clamped || a.quality.has_value() != b.quality.has_value()) {
    return false;
  }
  return !a.quality.has_value() || *a.quality == *b.quality;
}

bool sameWarningsVerbatim(const std::vector<cryo::SimWarning>& a,
                          const std::vector<cryo::SimWarning>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); i++) {
    if (a[i].code != b[i].code || a[i].severity != b[i].severity || a[i].message != b[i].message) {
      return false;
    }
  }
  return true;
}

/// The branches / mixedExit / totalDuty SUBTREE identity (acceptance (i)): every station state,
/// duty, dP, the plate field (bitEqualF32) and warnings, the split bookkeeping, mixedExit and
/// totalDuty — exactly what the plain loop publishes, compared field by field.
bool sameLoopSubtree(const cryo::PlateLoopResult& a, const cryo::PlateLoopResult& b) {
  bool same = a.ok == b.ok && a.dPCommon == b.dPCommon && a.spread == b.spread &&
              a.splitIterations == b.splitIterations && a.splitConverged == b.splitConverged &&
              a.ledinegg == b.ledinegg && a.ratio == b.ratio && a.plateSolves == b.plateSolves &&
              a.totalDuty == b.totalDuty && sameCoolantState(a.mixedExit, b.mixedExit) &&
              a.branches.size() == b.branches.size();
  for (std::size_t i = 0; same && i < a.branches.size(); i++) {
    const cryo::PlateLoopBranchResult& x = a.branches[i];
    const cryo::PlateLoopBranchResult& y = b.branches[i];
    same = x.id == y.id && x.mdot == y.mdot && x.dP == y.dP && x.duty == y.duty &&
           x.stations.size() == y.stations.size();
    for (std::size_t j = 0; same && j < x.stations.size(); j++) {
      const cryo::PlateLoopStationResult& p = x.stations[j];
      const cryo::PlateLoopStationResult& q = y.stations[j];
      same = p.id == q.id && sameCoolantState(p.inlet, q.inlet) &&
             sameCoolantState(p.outlet, q.outlet) && p.Tref == q.Tref &&
             p.powerRequested == q.powerRequested && p.duty == q.duty && p.dP == q.dP &&
             p.plate.Tmax == q.plate.Tmax && p.plate.TbaseAvg == q.plate.TbaseAvg &&
             p.plate.Rjc == q.plate.Rjc && p.plate.iterations == q.plate.iterations &&
             ct::bitEqualF32(p.plate.T, q.plate.T) &&
             sameWarningsVerbatim(p.plate.warnings, q.plate.warnings);
    }
  }
  return same;
}

bool sameSecondary(const cryo::SecondaryLoopResult& a, const cryo::SecondaryLoopResult& b) {
  const auto pair = [](const cryo::SecondaryLinePair& x, const cryo::SecondaryLinePair& y) {
    return x.supply == y.supply && x.ret == y.ret;
  };
  return sameCoolantState(a.supply, b.supply) && sameCoolantState(a.ret, b.ret) &&
         sameCoolantState(a.chillerOut, b.chillerOut) && a.mdot == b.mdot &&
         a.sinkDuty == b.sinkDuty && pair(a.lineDrops, b.lineDrops) &&
         pair(a.lineHeatGain, b.lineHeatGain) && pair(a.lineMeanTemperature, b.lineMeanTemperature) &&
         pair(a.reynolds, b.reynolds) && a.laminar.supply == b.laminar.supply &&
         a.laminar.ret == b.laminar.ret && a.pumpDischargeP == b.pumpDischargeP &&
         a.pumpDP == b.pumpDP && a.pumpHydraulicW == b.pumpHydraulicW &&
         a.pumpShaftW == b.pumpShaftW && a.inventory.lineVolume == b.inventory.lineVolume &&
         a.inventory.plateVolume == b.inventory.plateVolume &&
         a.inventory.totalMass == b.inventory.totalMass && a.freezeT == b.freezeT &&
         a.freezeMarginK == b.freezeMarginK && a.closureIterations == b.closureIterations &&
         a.closureConverged == b.closureConverged && a.tableHash == b.tableHash;
}

// --------------------------------------------------------------------------------------------
// Input builders (the plate_loop_test.cpp idiom)
// --------------------------------------------------------------------------------------------

cryo::HeatSourceRect rect(double x, double y, double w, double d, double power) {
  cryo::HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = power;
  return r;
}

cryo::PortBox portBox(double x0, double y0, double z0, double x1, double y1, double z1) {
  cryo::PortBox b;
  b.min = {x0, y0, z0};
  b.max = {x1, y1, z1};
  return b;
}

cryo::PlateSimInput samplePlateBase(double power) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = 0.001;
  in.material.name = "copper";
  in.material.k = 390;
  in.hCoolant = 5000;
  in.Tcoolant = 273.15;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.floodLevel = 0.5;
  in.load.sources = {rect(0.01, 0.01, 0.04, 0.04, power)};
  return in;
}

/// A channels station (single-phase Water ports on the sample plate) for the channels-result mock.
cryo::PlateSimInput channelsStationInput(double power) {
  cryo::PlateSimInput in = samplePlateBase(power);
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "synthetic";
  ch.mdotTotal = 0.05;
  ch.inletPressure = 2e5;
  ch.inletEnthalpy = 0;
  ch.phase = cryo::ChannelPhase::SinglePhase;
  ch.inletTemperature = 300.0;
  ch.inlet = portBox(0.0015, 0, 0, 0.004, 0.06, 0.008);
  ch.outlet = portBox(0.056, 0, 0, 0.0585, 0.06, 0.008);
  in.channels = ch;
  return in;
}

/// h = 4000·(T − 250) over 250..350 K at 1 K knots, ρ 1000, μ 1e-3, k 0.6, cp 4000.
cryo::LiquidPropTable syntheticLiquidTable(std::optional<double> freezeT = std::nullopt,
                                           int tLo = 250) {
  cryo::LiquidPropTable t;
  t.fluid = "synthetic";
  t.pressure = 2e5;
  t.Tsat = 1e4;
  for (int i = tLo - 250; i <= 100; i++) {
    const double T = 250.0 + i;
    t.T.push_back(T);
    t.h.push_back(4000.0 * (T - 250.0));
    t.rho.push_back(1000.0);
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4000.0);
  }
  t.freezeT = freezeT;
  return t;
}

cryo::PlateLoopTables tablesOf(cryo::LiquidPropTable t) {
  cryo::PlateLoopTables tb;
  tb.liquid = std::move(t);
  return tb;
}

cryo::PlateLoopBranchSpec branchOf(const std::string& id,
                                   std::vector<cryo::PlateLoopStationSpec> stations) {
  cryo::PlateLoopBranchSpec b;
  b.id = id;
  b.stations = std::move(stations);
  return b;
}

cryo::PlateLoopStationSpec stationOf(const std::string& id, cryo::PlateSimInput in) {
  cryo::PlateLoopStationSpec s;
  s.id = id;
  s.input = std::move(in);
  return s;
}

/// A single-phase inlet over a table whose floor is `Tset` (h = h(Tset) off that table).
cryo::PlateLoopInlet inletAt(double mdotTotal, double Tset, const cryo::LiquidPropTable& t,
                             double pressure = 2e5) {
  cryo::PlateLoopInlet in;
  in.fluid = t.fluid;
  in.phase = cryo::LoopPhase::SinglePhase;
  in.mdotTotal = mdotTotal;
  in.pressure = pressure;
  // h(Tset) on the synthetic grid: exact at an integer knot; the real tables anchor at h.front().
  in.enthalpy = t.T.front() == Tset ? t.h.front() : 4000.0 * (Tset - 250.0);
  in.temperature = Tset;
  return in;
}

cryo::SecondaryLineSpec lineOf(double length, double diameter, std::optional<double> gainW = {}) {
  cryo::SecondaryLineSpec l;
  l.line.length = length;
  l.line.innerDiameter = diameter;
  l.line.bendCount = 0;
  l.line.heatGain = gainW;
  return l;
}

cryo::SecondaryLoopSpec setpointSecondary(double Tset, std::optional<double> mdot = {}) {
  cryo::SecondaryLoopSpec s;
  s.sink.kind = cryo::SinkKind::Setpoint;
  s.sink.supplyT = Tset;
  if (mdot.has_value()) {
    cryo::PumpSpec p;
    p.kind = cryo::PumpKind::FixedFlow;
    p.mdot = mdot;
    s.pump = p;
  }
  return s;
}

/// E0 mock evaluator: books the authored power as totalPower (no plate solve).
cc::PlateLoopStationEvaluator e0Mock(double power) {
  return [power](const cryo::PlateSimInput&, const cryo::PlateLoopTables&) {
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = power;
    return r;
  };
}

// --------------------------------------------------------------------------------------------
// (a) Degenerate block ⇒ the plain loop's subtree BYTES, closureIterations == 1 (acceptance (i))
//     — on the REAL sample plate (E0, CPU conduction), the production runPlateLoop door.
// --------------------------------------------------------------------------------------------
cryo::PlateLoopResult runDegenerate(bool withSecondary) {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  cryo::PlateLoopSpec spec;
  spec.inlet = inletAt(0.05, 300.0, t);
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200)),
                                   stationOf("b1s2", samplePlateBase(200))})};
  if (withSecondary) spec.secondary = setpointSecondary(300.0, 0.05);
  return cc::runPlateLoop(spec, tablesOf(t));
}

void gateDegenerateIdentity() {
  const cryo::PlateLoopResult plain = runDegenerate(false);
  const cryo::PlateLoopResult sec = runDegenerate(true);
  check(plain.ok && sec.ok, "degenerate: both runs ok",
        plain.error.value_or("") + " / " + sec.error.value_or(""));
  check(!plain.secondary.has_value(), "degenerate: the plain loop carries NO secondary block", "");
  check(sec.secondary.has_value(), "degenerate: the secondary block is present IFF opted in", "");
  check(sameLoopSubtree(plain, sec),
        "degenerate: branches / mixedExit / totalDuty subtree BYTE-IDENTICAL to the plain loop", "");
  check(sameWarningsVerbatim(plain.warnings, sec.warnings),
        "degenerate: the LOOP_* rows are the plain loop's (no secondary row fires)", "");
  if (!sec.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *sec.secondary;
  check(s.closureIterations == 1, "degenerate: closureIterations == 1",
        std::to_string(s.closureIterations));
  check(s.closureConverged, "degenerate: closureConverged", "");
  check(s.supply.temperature == 300.0 && s.supply.enthalpy == 4000.0 * 50.0 &&
            s.supply.pressure == 2e5,
        "degenerate: the supply state IS the authored inlet (no lines ⇒ identity)", "");
  check(s.chillerOut.temperature == 300.0 && s.chillerOut.enthalpy == 4000.0 * 50.0 &&
            s.chillerOut.pressure == 2e5 - s.pumpDP,
        "degenerate: chillerOut = the setpoint at the pump suction pressure", "");
  check(s.lineDrops.supply == 0.0 && s.lineDrops.ret == 0.0 && s.lineHeatGain.supply == 0.0 &&
            s.lineHeatGain.ret == 0.0 && s.reynolds.supply == 0.0 && s.reynolds.ret == 0.0 &&
            s.inventory.lineVolume == 0.0,
        "degenerate: absent lines report exactly 0", "");
  check(s.pumpDP == sec.dPCommon, "degenerate: pumpDP == dPCommon (no lines)",
        f17(s.pumpDP) + " vs " + f17(sec.dPCommon));
  check(sameCoolantState(s.ret, sec.mixedExit),
        "degenerate: the return state IS the manifold exit byte for byte (no return line)", "");
  check(s.chillerOut.pressure == s.ret.pressure,
        "degenerate: chillerOut.pressure == ret.pressure (sink dP is 0 exactly)", "");
  check(std::fabs(s.sinkDuty - sec.totalDuty) <= 1e-9 * sec.totalDuty,
        "degenerate: sinkDuty == totalDuty to 1e-9 rel (m (h_ret - h_set) vs the summed duty)",
        f17(s.sinkDuty) + " vs " + f17(sec.totalDuty));
  check(s.tableHash.size() == 16, "degenerate: tableHash is 16 hex chars", s.tableHash);
  char hex[32];
  std::snprintf(hex, sizeof(hex), "%016llx",
                static_cast<unsigned long long>(cryo::liquidTableKnotHash(syntheticLiquidTable())));
  check(s.tableHash == hex, "degenerate: tableHash == liquidTableKnotHash(table)", s.tableHash);
  check(!s.freezeT.has_value() && !s.freezeMarginK.has_value(),
        "degenerate: no freezeT on the table ⇒ no freeze fields", "");
  std::printf("[secondary-loop] degenerate totalDuty=%s dPCommon=%s Tmax=%s solves=%d\n",
              f17(sec.totalDuty).c_str(), f17(sec.dPCommon).c_str(),
              f17(sec.branches[0].stations[1].plate.Tmax).c_str(), sec.plateSolves);

  // (x) rerun bit-identity: a second run (fresh backend, fresh tables) reproduces every byte.
  const cryo::PlateLoopResult again = runDegenerate(true);
  check(sameLoopSubtree(sec, again) && again.secondary.has_value() &&
            sameSecondary(*sec.secondary, *again.secondary),
        "degenerate: rerun is bit-identical (subtree + secondary block)", "");

  // The runSecondaryLoop door and the runPlateLoop dispatch are the same function.
  {
    const cryo::LiquidPropTable t = syntheticLiquidTable();
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200)),
                                     stationOf("b1s2", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(300.0, 0.05);
    const cryo::PlateLoopResult direct = cc::runSecondaryLoop(spec, tablesOf(t));
    check(direct.secondary.has_value() && sameLoopSubtree(sec, direct) &&
              sameSecondary(*sec.secondary, *direct.secondary),
          "degenerate: runSecondaryLoop == runPlateLoop(secondary) bit for bit", "");
  }
}

// --------------------------------------------------------------------------------------------
// (b) Series exact rise with line gains (acceptance (ii)); (e) the pressure ledger (v)
// --------------------------------------------------------------------------------------------
void gateSeriesRiseWithLines() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const double mdot = 0.05;
  const double Q = 200.0;
  const double qSup = 40.0;
  const double qRet = 80.0;
  cryo::PlateLoopSpec spec;
  spec.inlet = inletAt(mdot, 300.0, t, 3e5);
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
  cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, mdot);
  cryo::SecondaryLinesSpec lines;
  lines.supply = lineOf(6.0, 0.012, qSup);
  lines.ret = lineOf(6.0, 0.012, qRet);
  sec.lines = lines;
  spec.secondary = sec;

  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(Q));
  check(r.ok && r.secondary.has_value(), "series+lines: ok with a secondary block",
        r.error.value_or(""));
  if (!r.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *r.secondary;
  const double cp = 4000.0;
  const double dSup = qSup / (mdot * cp);        // 0.2 K
  const double dRet = (Q + qRet) / (mdot * cp);  // 1.4 K
  check(std::fabs((s.supply.temperature - 300.0) - dSup) <= kSeriesTolK,
        "series+lines: T_sup - T_set == q_sup/(m cp) to 1e-9 K",
        f17(s.supply.temperature - 300.0) + " vs " + f17(dSup));
  check(std::fabs((s.ret.temperature - s.supply.temperature) - dRet) <= kSeriesTolK,
        "series+lines: T_ret - T_sup == (Q + q_ret)/(m cp) to 1e-9 K",
        f17(s.ret.temperature - s.supply.temperature) + " vs " + f17(dRet));
  check(std::fabs(s.sinkDuty - (Q + qSup + qRet)) <= 1e-9 * (Q + qSup + qRet),
        "series+lines: sinkDuty == Q + q_sup + q_ret", f17(s.sinkDuty));
  check(s.lineHeatGain.supply == qSup && s.lineHeatGain.ret == qRet,
        "series+lines: the authored gains are reported", "");
  check(s.closureIterations == 1 && s.closureConverged, "series+lines: one iteration", "");
  // (v) the manifold pressure is the pump datum minus the supply drop — EXACT.
  check(s.pumpDischargeP == 3e5, "ledger: pumpDischargeP is the authored inlet pressure", "");
  check(r.branches[0].stations[0].inlet.pressure == s.pumpDischargeP - s.lineDrops.supply,
        "ledger: station-1 inlet.pressure == pump.P - lineDrops.supply (exact)",
        f17(r.branches[0].stations[0].inlet.pressure) + " vs " +
            f17(s.pumpDischargeP - s.lineDrops.supply));
  check(s.supply.pressure == r.branches[0].stations[0].inlet.pressure,
        "ledger: supply state pressure is station 1's inlet pressure", "");
  check(s.pumpDP == s.lineDrops.supply + r.dPCommon + s.lineDrops.ret,
        "ledger: pumpDP == dP_sup + dPCommon + dP_ret", "");
  check(s.ret.pressure == s.pumpDischargeP - s.lineDrops.supply - r.dPCommon - s.lineDrops.ret,
        "ledger: return pressure closes the loop", "");
  check(s.chillerOut.pressure == s.ret.pressure,
        "ledger: chillerOut pressure == the return outlet pressure (exact)", "");
  check(std::fabs((s.pumpDischargeP - s.chillerOut.pressure) - s.pumpDP) <= 1e-9 * s.pumpDP,
        "ledger: P - chillerOut.P == pumpDP to round-off", "");
  check(s.lineDrops.supply > 0 && s.lineDrops.ret > 0, "series+lines: the lines drop pressure", "");
  check(s.pumpHydraulicW > 0 && s.pumpShaftW == s.pumpHydraulicW,
        "series+lines: pump power reported; shaft == hydraulic at efficiency 1", "");
  std::printf("[secondary-loop] series+lines T_sup=%s T_ret=%s dP_sup=%s dP_ret=%s Re=%s\n",
              f17(s.supply.temperature).c_str(), f17(s.ret.temperature).c_str(),
              f17(s.lineDrops.supply).c_str(), f17(s.lineDrops.ret).c_str(),
              f17(s.reynolds.supply).c_str());
}

// --------------------------------------------------------------------------------------------
// (c) Line ΔP == the shipped singlePhaseDP (1e-12) and hand Darcy–Weisbach at Re = 1e5 (2 %)
// --------------------------------------------------------------------------------------------
/// Colebrook–White solved by 30 fixed-point iterations (the hand-check friction factor).
double colebrookF(double Re, double relRough) {
  double f = 0.02;
  for (int i = 0; i < 30; i++) {
    const double rhs = -2.0 * std::log10(relRough / 3.7 + 2.51 / (Re * std::sqrt(f)));
    f = 1.0 / (rhs * rhs);
  }
  return f;
}

void gateLineDpAgainstShippedAndHand() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const double D = 0.012;
  const double L = 6.0;
  const double mu = 1e-3;
  const double rho = 1000.0;
  const double Re = 1e5;
  const double mdot = Re * cc::detail::kLinePi * mu * D / 4.0;  // Re = 4ṁ/(π μ D) ⇒ ṁ
  cryo::PlateLoopSpec spec;
  spec.inlet = inletAt(mdot, 300.0, t, 1e6);  // 10 bar datum: the 6 m line drops ~3.2 bar
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
  cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, mdot);
  cryo::SecondaryLinesSpec lines;
  lines.supply = lineOf(L, D);
  sec.lines = lines;
  spec.secondary = sec;

  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200));
  check(r.ok && r.secondary.has_value(), "line dP: ok", r.error.value_or(""));
  if (!r.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *r.secondary;

  // The shipped function, recomputed in the test at the reported mean temperature.
  cryo::plate::LiquidInterp interp(t);
  const cryo::plate::LiquidState mean = interp.atT(s.lineMeanTemperature.supply);
  const double expected = cryo::cycle::singlePhaseDP(mdot, lines.supply->line, mean.rho, mean.mu);
  check(ct::approxEqual(s.lineDrops.supply, expected, kDpRelTol),
        "line dP: lineDrops.supply == singlePhaseDP(m, line, rho(Tbar), mu(Tbar)) to 1e-12 rel",
        f17(s.lineDrops.supply) + " vs " + f17(expected));
  check(ct::approxEqual(s.reynolds.supply, Re, 1e-9), "line dP: Re reported == 1e5",
        f17(s.reynolds.supply));
  check(!s.laminar.supply, "line dP: Re 1e5 is turbulent", "");
  check(countCode(r.warnings, "LINE_LAMINAR") == 0, "line dP: no LINE_LAMINAR at Re 1e5", "");

  // Hand Darcy–Weisbach: f from Colebrook at ε/D = 1.5e-6/D, ΔP = f (L/D) ρ v²/2.
  const double A = cc::detail::kLinePi * D * D / 4.0;
  const double v = mdot / (rho * A);
  const double fHand = colebrookF(Re, cryo::cycle::DRAWN_COPPER_ROUGHNESS / D);
  const double dpHand = fHand * (L / D) * 0.5 * rho * v * v;
  check(ct::approxEqual(s.lineDrops.supply, dpHand, kHandDarcyRelTol),
        "line dP: within 2 % of hand Darcy-Weisbach (Colebrook f) at Re 1e5",
        f17(s.lineDrops.supply) + " vs hand " + f17(dpHand));
  std::printf("[secondary-loop] line-dp Re=1e5 mdot=%s dP=%s hand=%s f_hand=%s\n",
              f17(mdot).c_str(), f17(s.lineDrops.supply).c_str(), f17(dpHand).c_str(),
              f17(fHand).c_str());
}

// --------------------------------------------------------------------------------------------
// (d) Inventory == (acceptance (iv)) on the constant-density fluid, with channel volumes from a
//     channels-result mock; plateVolume == Σ station channel volumes.
// --------------------------------------------------------------------------------------------
void gateInventory() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const double mdot = 0.05;
  cryo::PlateLoopSpec spec;
  spec.inlet = inletAt(mdot, 300.0, t);
  spec.branches = {branchOf("b1", {stationOf("b1s1", channelsStationInput(200)),
                                   stationOf("b1s2", channelsStationInput(200))})};
  cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, mdot);
  cryo::SecondaryLinesSpec lines;
  lines.supply = lineOf(6.0, 0.012, 40.0);
  lines.ret = lineOf(4.0, 0.010, 20.0);
  sec.lines = lines;
  spec.secondary = sec;

  const std::vector<double> volumes = {1.5e-5, 2.5e-5};  // per station, two channels each
  const cc::PlateLoopStationEvaluator evaluate = [&volumes](const cryo::PlateSimInput& in,
                                                            const cryo::PlateLoopTables&) {
    cryo::PlateChannelsResult chr;
    chr.duty = 200.0;
    chr.totalDP = 500.0;
    chr.mixedExitEnthalpy = in.channels->inletEnthalpy + 200.0 / in.channels->mdotTotal;
    for (double v : volumes) {
      cryo::ChannelResult c;
      c.volume = v;
      chr.channels.push_back(c);
    }
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = 200.0;
    r.channels = chr;
    return r;
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), evaluate);
  check(r.ok && r.secondary.has_value(), "inventory: ok", r.error.value_or(""));
  if (!r.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *r.secondary;
  const double vPlate = 2.0 * (volumes[0] + volumes[1]);
  double sumVol = 0;
  for (const cryo::PlateLoopBranchResult& b : r.branches) {
    for (const cryo::PlateLoopStationResult& st : b.stations) {
      for (const cryo::ChannelResult& c : st.plate.channels->channels) sumVol += c.volume;
    }
  }
  check(s.inventory.plateVolume == sumVol, "inventory: plateVolume == Σ station channel volumes",
        f17(s.inventory.plateVolume) + " vs " + f17(sumVol));
  check(ct::approxEqual(s.inventory.plateVolume, vPlate, 1e-15), "inventory: plateVolume value",
        f17(s.inventory.plateVolume));
  const double vSup = cc::detail::lineVolume(lines.supply->line);
  const double vRet = cc::detail::lineVolume(lines.ret->line);
  check(s.inventory.lineVolume == vSup + vRet, "inventory: lineVolume == V_sup + V_ret",
        f17(s.inventory.lineVolume));
  cryo::plate::LiquidInterp interp(t);
  const double rhoSup = interp.atT(s.lineMeanTemperature.supply).rho;
  const double rhoRet = interp.atT(s.lineMeanTemperature.ret).rho;
  const double rhoPlate = interp.atT(0.5 * (s.supply.temperature + r.mixedExit.temperature)).rho;
  const double expected = rhoSup * vSup + rhoRet * vRet + rhoPlate * s.inventory.plateVolume;
  check(s.inventory.totalMass == expected,
        "inventory: totalMass == rho_sup V_sup + rho_ret V_ret + rho_plate V_plate (==)",
        f17(s.inventory.totalMass) + " vs " + f17(expected));
  check(rhoSup == 1000.0 && rhoRet == 1000.0 && rhoPlate == 1000.0,
        "inventory: the constant-density table interpolates to exactly 1000", "");
  check(r.dPCommon == 1000.0, "inventory: dPCommon = 2 × 500 Pa (series stations)",
        f17(r.dPCommon));
  check(s.pumpDP == s.lineDrops.supply + 1000.0 + s.lineDrops.ret, "inventory: pumpDP ledger", "");
}

// --------------------------------------------------------------------------------------------
// (f) Cancel + failure shapes inherited through the wrapper (acceptance (viii))
// --------------------------------------------------------------------------------------------
void gateCancelAndFailureShapes() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, t);
    std::vector<cryo::PlateLoopStationSpec> stations;
    for (int i = 1; i <= 3; i++) {
      stations.push_back(stationOf("b1s" + std::to_string(i), samplePlateBase(200)));
    }
    spec.branches = {branchOf("b1", std::move(stations))};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, 0.05);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012, 40.0);
    sec.lines = lines;
    spec.secondary = sec;
    int polls = 0;
    const cc::PlateLoopCancelFn cancel = [&polls]() {
      ++polls;
      return polls >= 2;  // trips BEFORE station 2
    };
    const cryo::PlateLoopResult r =
        cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200), {}, cancel);
    check(r.cancelled && !r.ok && r.error.value_or("") == "cancelled",
          "cancel: cancelled / ok false / error 'cancelled'", r.error.value_or("<none>"));
    check(r.plateSolves == 1, "cancel: plateSolves 1 (one station before the trip)",
          std::to_string(r.plateSolves));
    check(r.branches.size() == 1 && r.branches[0].stations.size() == 1,
          "cancel: the partial station list is retained", "");
    check(r.secondary.has_value(), "cancel: the secondary block is present (opted in)", "");
    if (r.secondary.has_value()) {
      check(!r.secondary->closureConverged && r.secondary->closureIterations == 1,
            "cancel: closureConverged false, closureIterations 1", "");
      check(r.secondary->lineDrops.supply > 0 && r.secondary->lineHeatGain.supply == 40.0,
            "cancel: the supply line was evaluated before the manifold", "");
      check(r.secondary->lineDrops.ret == 0.0 && r.secondary->sinkDuty == 0.0,
            "cancel: nothing downstream of the manifold is booked", "");
    }
  }
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200)),
                                     stationOf("b1s2", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(300.0, 0.05);
    int calls = 0;
    const cc::PlateLoopStationEvaluator evaluate = [&calls](const cryo::PlateSimInput&,
                                                            const cryo::PlateLoopTables&) {
      ++calls;
      cryo::PlateSimResult r;
      r.ok = calls < 2;
      r.totalPower = 200;
      if (!r.ok) r.error = "boom";
      return r;
    };
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), evaluate);
    check(!r.ok && !r.cancelled && r.error.value_or("").rfind("b1/b1s2: boom", 0) == 0,
          "failure: error names the station", r.error.value_or("<none>"));
    check(r.plateSolves == 2, "failure: plateSolves 2", std::to_string(r.plateSolves));
    check(countCode(r.warnings, "LOOP_STATION_FAILED") == 1, "failure: one LOOP_STATION_FAILED", "");
    check(r.secondary.has_value() && !r.secondary->closureConverged,
          "failure: secondary present, closureConverged false", "");
  }
}

// --------------------------------------------------------------------------------------------
// (g) Refusals — validation only, never a solve, `secondary` ABSENT
// --------------------------------------------------------------------------------------------
void checkRefusal(const std::string& what, const cryo::PlateLoopSpec& spec,
                  const cryo::PlateLoopTables& tables, const char* code) {
  int solves = 0;
  const cc::PlateLoopStationEvaluator evaluate = [&solves](const cryo::PlateSimInput&,
                                                           const cryo::PlateLoopTables&) {
    ++solves;
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = 200;
    return r;
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tables, evaluate);
  check(!r.ok, what + ": ok false", "");
  check(r.plateSolves == 0 && solves == 0, what + ": plateSolves 0",
        std::to_string(r.plateSolves) + "/" + std::to_string(solves));
  check(countCode(r.warnings, code) >= 1, what + ": carries " + code,
        r.warnings.empty() ? "<no warnings>" : r.warnings.front().code);
  check(r.error.has_value(), what + ": error set", "");
  check(!r.secondary.has_value(), what + ": secondary ABSENT on a refusal", "");
}

void gateRefusals() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const auto base = [&t]() {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(300.0, 0.05);
    return spec;
  };
  {
    cryo::PlateLoopSpec spec = base();
    spec.inlet.phase = cryo::LoopPhase::TwoPhase;
    checkRefusal("two-phase inlet", spec, tablesOf(t), "SECONDARY_LOOP_SINGLE_PHASE_ONLY");
  }
  {
    cryo::PlateLoopSpec spec = base();
    checkRefusal("no liquid table", spec, cryo::PlateLoopTables{}, "LOOP_TABLE_MISSING");
  }
  {  // E15/M2: the evaporatorUA sink's own shape refusals (the capability refusal is in (k))
    cryo::PlateLoopSpec spec = base();
    spec.secondary->sink.kind = cryo::SinkKind::EvaporatorUA;
    spec.secondary->sink.UA = 1200;
    checkRefusal("evaporatorUA without Tsat", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->sink.Tsat = 300;
    spec.secondary->sink.UA.reset();
    checkRefusal("evaporatorUA without UA", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->sink.UA = -1.0;
    checkRefusal("evaporatorUA negative UA", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->sink.UA = 1200;
    spec.secondary->sink.Tsat = 301.0;  // inlet.temperature (300) disagrees with Tsat
    checkRefusal("evaporatorUA inlet.temperature != Tsat", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->sink.Tsat = 240.0;  // below the table floor
    spec.inlet.temperature = 240.0;
    checkRefusal("evaporatorUA Tsat outside the table", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->sink.kind = cryo::SinkKind::FromCycle;
    checkRefusal("fromCycle sink (M3)", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->sink.supplyT.reset();
    checkRefusal("setpoint without supplyT", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->pump->kind = cryo::PumpKind::Curve;  // E15/M4: the curve's own shape rules
    checkRefusal("pump curve without a0", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->pump->a0 = 1e5;
    spec.secondary->pump->a2 = 10.0;
    checkRefusal("pump curve rising (a2 > 0)", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    spec.secondary->pump->a2.reset();
    spec.secondary->pump->a1 = 1.0;
    checkRefusal("pump curve rising (a1 > 0)", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {  // E15/M4 (recorded deviation): pump heat needs the curve; the fixed-flow pump refuses it
    cryo::PlateLoopSpec spec = base();
    spec.secondary->pump->heatToFluid = true;
    checkRefusal("pump heat on a fixed-flow pump", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->pump->mdot = 0.0;
    checkRefusal("pump mdot 0", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.0);
    spec.secondary->lines = lines;
    checkRefusal("line without diameter", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    cryo::SecondaryLinesSpec lines;
    lines.ret = lineOf(6.0, 0.012);
    lines.ret->uaAmbient = 2.0;  // no tAmbient
    spec.secondary->lines = lines;
    checkRefusal("ambient UA without tAmbient", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {  // the freeze pre-check on a hand-built table: setpoint == freezeT refuses before any solve
    const cryo::LiquidPropTable tf = syntheticLiquidTable(300.0);
    cryo::PlateLoopSpec spec = base();
    checkRefusal("setpoint at freezeT (synthetic)", spec, tablesOf(tf), cryo::COOLANT_BELOW_FREEZE);
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.inlet.temperature = 301.0;  // disagrees with the 300 K setpoint
    checkRefusal("inlet.temperature != setpoint", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->pump->volumeFlow = 1e-4;  // both mdot and volumeFlow
    checkRefusal("mdot and volumeFlow both", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {  // an INNER validation refusal (duplicate station ids) leaves `secondary` absent too
    cryo::PlateLoopSpec spec = base();
    spec.branches = {branchOf("b1", {stationOf("dup", samplePlateBase(200)),
                                     stationOf("dup", samplePlateBase(200))})};
    checkRefusal("inner refusal: duplicate station id", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
}

// --------------------------------------------------------------------------------------------
// (g2) A line LOSING heat drives the state below the table floor: the freeze guard reads the
//      extrapolated temperature, the clamp is disclosed, and a two-branch manifold splits the
//      converted ṁ.
// --------------------------------------------------------------------------------------------
void gateBelowFloorAndTwoBranches() {
  {
    // The table FLOOR is the 300 K setpoint (the prep's anchor rule); freezeT sits 1 K under it.
    const cryo::LiquidPropTable tf = syntheticLiquidTable(299.0, 300);
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, tf);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, 0.05);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012, -400.0);  // loses 400 W: 2 K below the 300 K floor
    sec.lines = lines;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(tf), e0Mock(200));
    check(!r.ok && countCode(r.warnings, cryo::COOLANT_BELOW_FREEZE) == 1,
          "below floor: a supply line losing 400 W drives the coolant under freezeT ⇒ refused",
          r.error.value_or("<none>"));
    check(r.secondary.has_value() && r.secondary->supply.clamped,
          "below floor: the supply state reports the clamp", "");
    check(countCode(r.warnings, "LOOP_TABLE_RANGE") == 1,
          "below floor: exactly one LOOP_TABLE_RANGE for the line clamp", "");
    check(r.secondary.has_value() && r.secondary->freezeMarginK.has_value() &&
              std::fabs(*r.secondary->freezeMarginK - (-1.0)) <= 1e-9,
          "below floor: freezeMarginK is the extrapolated -1 K, not the clamped +1 K",
          r.secondary.has_value() ? f17(r.secondary->freezeMarginK.value_or(99)) : "<none>");
  }
  {
    const cryo::LiquidPropTable t = syntheticLiquidTable();
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.123, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", channelsStationInput(200))}),
                     branchOf("b2", {stationOf("b2s1", channelsStationInput(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0);
    cryo::PumpSpec p;
    p.kind = cryo::PumpKind::FixedFlow;
    p.volumeFlow = 1e-4;  // 0.1 kg/s
    sec.pump = p;
    spec.secondary = sec;
    const cc::PlateLoopStationEvaluator evaluate = [](const cryo::PlateSimInput& in,
                                                      const cryo::PlateLoopTables&) {
      const double m = in.channels->mdotTotal;
      cryo::PlateChannelsResult chr;
      chr.duty = 200.0;
      chr.totalDP = 1e5 * m * m;  // identical branches ⇒ an equal split
      chr.mixedExitEnthalpy = in.channels->inletEnthalpy + 200.0 / m;
      cryo::PlateSimResult r;
      r.ok = true;
      r.totalPower = 200.0;
      r.channels = chr;
      return r;
    };
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), evaluate);
    check(r.ok && r.branches.size() == 2, "two branches: ok", r.error.value_or(""));
    if (!r.ok || r.branches.size() != 2) return;
    check(std::fabs(r.branches[0].mdot + r.branches[1].mdot - 0.1) <= 1e-12,
          "two branches: the split conserves the CONVERTED pump flow (0.1 kg/s)",
          f17(r.branches[0].mdot + r.branches[1].mdot));
    check(r.secondary.has_value() && r.secondary->mdot == 1e-4 * 1000.0 &&
              std::fabs((r.secondary->ret.temperature - 300.0) - 400.0 / (0.1 * 4000.0)) <= kSeriesTolK,
          "two branches: the return rise is Σduty/(m cp) at the converted flow", "");
  }
}

// --------------------------------------------------------------------------------------------
// (h) volumeFlow converts ONCE off the table's low knot; the absent pump takes the inlet ṁ;
//     an ambient-UA line gains with the two-pass mean.
// --------------------------------------------------------------------------------------------
void gatePumpAndAmbient() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.123, 300.0, t);  // the placeholder the app carries
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0);
    cryo::PumpSpec p;
    p.kind = cryo::PumpKind::FixedFlow;
    p.volumeFlow = 1e-4;  // m³/s ⇒ 0.1 kg/s at ρ 1000
    p.efficiency = 0.5;
    sec.pump = p;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200));
    check(r.ok && r.secondary.has_value(), "volumeFlow: ok", r.error.value_or(""));
    if (!r.secondary.has_value()) return;
    check(r.secondary->mdot == 1e-4 * t.rho.front(),
          "volumeFlow: mdot == volumeFlow × rho(low knot) (exact)", f17(r.secondary->mdot));
    check(r.branches[0].mdot == r.secondary->mdot,
          "volumeFlow: the manifold ran at the converted ṁ", f17(r.branches[0].mdot));
    const double dT = 200.0 / (r.secondary->mdot * 4000.0);
    check(std::fabs((r.secondary->ret.temperature - 300.0) - dT) <= kSeriesTolK,
          "volumeFlow: the rise uses the converted ṁ", f17(r.secondary->ret.temperature));
    check(r.secondary->pumpShaftW == r.secondary->pumpHydraulicW / 0.5,
          "volumeFlow: shaft == hydraulic / efficiency", "");
  }
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(300.0);  // no pump block
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200));
    check(r.ok && r.secondary.has_value() && r.secondary->mdot == 0.05,
          "absent pump: ṁ is the authored inlet.mdotTotal", "");
  }
  {
    // Ambient UA: q = UA·(T_amb − Tbar) with Tbar from pass 1; constant cp makes the hand value
    // exact to the interpolation tier.
    const double mdot = 0.05;
    const double ua = 10.0;
    const double tAmb = 320.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, mdot);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012);
    lines.supply->uaAmbient = ua;
    lines.supply->tAmbient = tAmb;
    sec.lines = lines;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200));
    check(r.ok && r.secondary.has_value(), "ambient UA: ok", r.error.value_or(""));
    if (!r.secondary.has_value()) return;
    const double q1 = ua * (tAmb - 300.0);
    const double tOut1 = 300.0 + q1 / (mdot * 4000.0);
    const double tBar = 0.5 * (300.0 + tOut1);
    const double q = ua * (tAmb - tBar);
    check(std::fabs(r.secondary->lineMeanTemperature.supply - tBar) <= kSeriesTolK,
          "ambient UA: the reported mean is the pass-1 mean", f17(r.secondary->lineMeanTemperature.supply));
    check(std::fabs(r.secondary->lineHeatGain.supply - q) <= 1e-9 * q,
          "ambient UA: q_gain = UA (T_amb - Tbar)", f17(r.secondary->lineHeatGain.supply));
    check(std::fabs((r.secondary->supply.temperature - 300.0) - q / (mdot * 4000.0)) <= kSeriesTolK,
          "ambient UA: the supply rise is q/(m cp)", f17(r.secondary->supply.temperature));
  }
  {
    // The NTU-large bound: UA = 1000 W/K at m cp = 200 W/K against a 320 K ambient can never
    // move more than the equilibrium 4000 W; the mean-form overshoot is clipped, never reversed.
    const double mdot = 0.05;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, 300.0, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(300.0, mdot);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012);
    lines.supply->uaAmbient = 1000.0;
    lines.supply->tAmbient = 320.0;
    sec.lines = lines;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200));
    check(r.ok && r.secondary.has_value(), "ambient UA bound: ok", r.error.value_or(""));
    if (!r.secondary.has_value()) return;
    const double qEq = mdot * 4000.0 * 20.0;
    check(r.secondary->lineHeatGain.supply > 0 && r.secondary->lineHeatGain.supply <= qEq,
          "ambient UA bound: 0 < q <= m cp (T_amb - T_in), never sign-flipped",
          f17(r.secondary->lineHeatGain.supply));
    check(r.secondary->supply.temperature <= 320.0 + 1e-9,
          "ambient UA bound: the supply never overshoots the ambient",
          f17(r.secondary->supply.temperature));
  }
}

// --------------------------------------------------------------------------------------------
// (i) Freeze guard on the REAL MEG-30 % table (acceptance (vi))
// --------------------------------------------------------------------------------------------
cryo::CoolantFluidSpec incomp(const char* name, double fraction) {
  cryo::CoolantFluidSpec s;
  s.kind = cryo::CoolantFluidKind::Incomp;
  s.name = name;
  s.massFraction = fraction;
  return s;
}

void gateFreezeGuardMeg(cryo::PropsAPI& props) {
  const cryo::CoolantFluidSpec meg = incomp("MEG", 0.3);
  // Read the realized freeze point off a probe build (the M0-pinned 258.574 K).
  const cryo::CoolantTableBuild probe = cryo::buildCoolantTable(props, meg, 2e5, 263.15, 273.15);
  check(probe.table.has_value() && probe.table->freezeT.has_value(),
        "MEG freeze: probe table built with freezeT", "");
  if (!probe.table.has_value() || !probe.table->freezeT.has_value()) return;
  const double tFreeze = *probe.table->freezeT;
  std::printf("[secondary-loop] MEG-30%% freezeT=%s\n", f17(tFreeze).c_str());

  const auto runAt = [&](double tSet, cryo::PlateLoopResult& out) -> bool {
    const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, meg, 2e5, tSet, tSet + 10.0);
    if (!b.table.has_value()) return false;
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = cryo::coolantFluidName(meg);
    spec.inlet.phase = cryo::LoopPhase::SinglePhase;
    spec.inlet.mdotTotal = 0.05;
    spec.inlet.pressure = 2e5;
    spec.inlet.enthalpy = b.table->h.front();  // the prep's ONE resolution site
    spec.inlet.temperature = tSet;
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(tSet, 0.05);
    out = cc::runPlateLoopWith(spec, tablesOf(*b.table), e0Mock(200));
    return true;
  };

  cryo::PlateLoopResult margin;
  check(runAt(tFreeze + 3.0, margin), "MEG freeze: +3 K table built", "");
  check(margin.ok, "MEG freeze +3 K: ok", margin.error.value_or(""));
  check(countCode(margin.warnings, cryo::COOLANT_FREEZE_MARGIN) == 1,
        "MEG freeze +3 K: exactly one COOLANT_FREEZE_MARGIN", "");
  check(countCode(margin.warnings, cryo::COOLANT_BELOW_FREEZE) == 0,
        "MEG freeze +3 K: no COOLANT_BELOW_FREEZE", "");
  check(margin.secondary.has_value() && margin.secondary->freezeT == std::optional<double>(tFreeze) &&
            margin.secondary->freezeMarginK.has_value() &&
            std::fabs(*margin.secondary->freezeMarginK - 3.0) <= 1e-9,
        "MEG freeze +3 K: freezeT carried, freezeMarginK == 3.0",
        margin.secondary.has_value() ? f17(margin.secondary->freezeMarginK.value_or(-1)) : "<none>");

  cryo::PlateLoopResult frozen;
  check(runAt(tFreeze, frozen), "MEG freeze: at-freezeT table built", "");
  check(!frozen.ok, "MEG freeze at T_freeze: ok == false", "");
  check(countCode(frozen.warnings, cryo::COOLANT_BELOW_FREEZE) == 1,
        "MEG freeze at T_freeze: exactly one COOLANT_BELOW_FREEZE", "");
  check(frozen.plateSolves == 0, "MEG freeze at T_freeze: refused before any solve",
        std::to_string(frozen.plateSolves));

  cryo::PlateLoopResult clear;
  check(runAt(tFreeze + 8.0, clear), "MEG freeze: +8 K table built", "");
  check(clear.ok && countCode(clear.warnings, cryo::COOLANT_FREEZE_MARGIN) == 0,
        "MEG freeze +8 K: no margin row outside the 5 K band", "");
}

// --------------------------------------------------------------------------------------------
// (j) Laminar disclosure: MPG-40 % at 253 K in 12 mm at 0.05 kg/s vs Water at 293 K (vii)
// --------------------------------------------------------------------------------------------
void gateLaminarDisclosure(cryo::PropsAPI& props) {
  const auto runLines = [&](const cryo::CoolantFluidSpec& fluid, double tSet,
                            cryo::PlateLoopResult& out) -> bool {
    const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, fluid, 2e5, tSet, tSet + 10.0);
    if (!b.table.has_value()) return false;
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = cryo::coolantFluidName(fluid);
    spec.inlet.phase = cryo::LoopPhase::SinglePhase;
    spec.inlet.mdotTotal = 0.05;
    spec.inlet.pressure = 2e5;
    spec.inlet.enthalpy = b.table->h.front();
    spec.inlet.temperature = tSet;
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200))})};
    cryo::SecondaryLoopSpec sec = setpointSecondary(tSet, 0.05);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012);
    lines.ret = lineOf(6.0, 0.012);
    sec.lines = lines;
    spec.secondary = sec;
    out = cc::runPlateLoopWith(spec, tablesOf(*b.table), e0Mock(200));
    return true;
  };
  cryo::PlateLoopResult mpg;
  check(runLines(incomp("MPG", 0.4), 253.0, mpg), "laminar: MPG-40% table built at 253 K", "");
  check(mpg.ok, "laminar MPG: ok", mpg.error.value_or(""));
  if (mpg.secondary.has_value()) {
    check(mpg.secondary->reynolds.supply > 0 && mpg.secondary->reynolds.supply < cc::detail::kLaminarRe,
          "laminar MPG: Re < 2300 on the supply line", f17(mpg.secondary->reynolds.supply));
    check(mpg.secondary->laminar.supply && mpg.secondary->laminar.ret,
          "laminar MPG: both lines flagged laminar", "");
    check(countCode(mpg.warnings, "LINE_LAMINAR") == 2, "laminar MPG: two LINE_LAMINAR rows",
          std::to_string(countCode(mpg.warnings, "LINE_LAMINAR")));
    std::printf("[secondary-loop] MPG-40%% 253 K Re_sup=%s dP_sup=%s freezeMargin=%s\n",
                f17(mpg.secondary->reynolds.supply).c_str(),
                f17(mpg.secondary->lineDrops.supply).c_str(),
                f17(mpg.secondary->freezeMarginK.value_or(-1)).c_str());
  } else {
    check(false, "laminar MPG: secondary block present", "");
  }

  cryo::CoolantFluidSpec water;
  water.kind = cryo::CoolantFluidKind::CoolProp;
  water.name = "Water";
  cryo::PlateLoopResult h2o;
  check(runLines(water, 293.15, h2o), "laminar: Water table built at 293 K", "");
  check(h2o.ok, "laminar Water: ok", h2o.error.value_or(""));
  if (h2o.secondary.has_value()) {
    check(h2o.secondary->reynolds.supply >= cc::detail::kLaminarRe,
          "laminar Water: Re >= 2300 (turbulent)", f17(h2o.secondary->reynolds.supply));
    check(!h2o.secondary->laminar.supply && !h2o.secondary->laminar.ret,
          "laminar Water: neither line flagged", "");
    check(countCode(h2o.warnings, "LINE_LAMINAR") == 0, "laminar Water: no LINE_LAMINAR", "");
    check(!h2o.secondary->freezeT.has_value(),
          "laminar Water: the HEOS table carries no freezeT (M0 recorded deviation)", "");
    std::printf("[secondary-loop] Water 293 K Re_sup=%s dP_sup=%s\n",
                f17(h2o.secondary->reynolds.supply).c_str(),
                f17(h2o.secondary->lineDrops.supply).c_str());
  } else {
    check(false, "laminar Water: secondary block present", "");
  }
}

// --------------------------------------------------------------------------------------------
// (k) E15/M2 — the evaporatorUA sink and the D-E15-9 fixed point (acceptance (i)–(iv), (vi))
//     on the synthetic constant-cp table: the sink law and the energy closure on the realized
//     values, the UA → ∞ / UA → 0 limits, monotonicity in UA and ṁ, the pinned iteration counts,
//     the cap hit on a load with no fixed point, and the rerun bit-identity on the real plate.
// --------------------------------------------------------------------------------------------
cryo::SecondaryLoopSpec uaSecondary(double UA, double Tsat, std::optional<double> mdot = {}) {
  cryo::SecondaryLoopSpec s;
  s.sink.kind = cryo::SinkKind::EvaporatorUA;
  s.sink.UA = UA;
  s.sink.Tsat = Tsat;
  if (mdot.has_value()) {
    cryo::PumpSpec p;
    p.kind = cryo::PumpKind::FixedFlow;
    p.mdot = mdot;
    s.pump = p;
  }
  return s;
}

/// The hand sink law on the REPORTED values: `(1 - e^{-UA/C}) C (T_ret - T_sat)` with the
/// reported capacity rate.
double sinkLaw(double UA, const cryo::SecondaryLoopResult& s, double Tsat) {
  const double C = s.sinkCapacityRate.value_or(0.0);
  return (1.0 - std::exp(-UA / C)) * C * (s.ret.temperature - Tsat);
}

void checkSinkLawAndClosure(const std::string& what, const cryo::PlateLoopResult& r, double UA,
                            double Tsat, double qGains) {
  check(r.ok && r.secondary.has_value(), what + ": ok with a secondary block", r.error.value_or(""));
  if (!r.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *r.secondary;
  check(s.sinkCapacityRate.has_value() && s.sinkEffectiveness.has_value() &&
            s.closureResidualK.has_value(),
        what + ": the UA fields are present", "");
  const double law = sinkLaw(UA, s, Tsat);
  check(std::fabs(s.sinkDuty - law) <= 1e-9 * s.sinkDuty,
        what + ": sinkDuty == (1 - e^{-UA/C}) C (T_ret - T_sat) to 1e-9 rel",
        f17(s.sinkDuty) + " vs " + f17(law));
  const double ledger = r.totalDuty + qGains;  // W_pump,fluid = 0 (fixed-flow pump: no pump heat)
  check(std::fabs(s.sinkDuty - ledger) <= 1e-6 * ledger,
        what + ": sinkDuty == totalDuty + Σ q_gain to 1e-6 rel", f17(s.sinkDuty) + " vs " + f17(ledger));
  check(s.closureConverged, what + ": closureConverged", "");
  check(*s.closureResidualK < 1e-6, what + ": the returned residual is under the 1 uK exit",
        f17(*s.closureResidualK));
  check(s.chillerOut.temperature >= Tsat - 1e-12 && s.chillerOut.temperature <= s.ret.temperature,
        what + ": Tsat <= T_chillerOut <= T_ret", f17(s.chillerOut.temperature));
  check(std::fabs(*s.sinkEffectiveness - (1.0 - std::exp(-UA / *s.sinkCapacityRate))) <= 1e-15,
        what + ": sinkEffectiveness == 1 - e^{-UA/C}", "");
}

void gateEvaporatorUA() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const double Tsat = 300.0;
  const double cp = 4000.0;

  // (i) the sink law + the energy closure with lines; the first iterate is exact when the
  //     stations book their authored power (closureIterations == 1 pinned).
  {
    const double mdot = 0.05, UA = 100.0, Q = 200.0, qSup = 40.0, qRet = 80.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    cryo::SecondaryLoopSpec sec = uaSecondary(UA, Tsat, mdot);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012, qSup);
    lines.ret = lineOf(6.0, 0.012, qRet);
    sec.lines = lines;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(Q));
    checkSinkLawAndClosure("ua (i) lines", r, UA, Tsat, qSup + qRet);
    if (!r.secondary.has_value()) return;
    const cryo::SecondaryLoopResult& s = *r.secondary;
    const double C = mdot * cp;
    const double eps = 1.0 - std::exp(-UA / C);
    check(std::fabs(*s.sinkCapacityRate - C) <= 1e-9 * C,
          "ua (i): C == m cp on the constant-cp table", f17(*s.sinkCapacityRate));
    check(std::fabs((s.ret.temperature - Tsat) - (Q + qSup + qRet) / (eps * C)) <= kSeriesTolK,
          "ua (i): T_ret - T_sat == Q_tot/(eps C) to 1e-9 K", f17(s.ret.temperature - Tsat));
    check(std::fabs((s.chillerOut.temperature - Tsat) - (1.0 - eps) * (s.ret.temperature - Tsat)) <=
              kSeriesTolK,
          "ua (i): T_chillerOut - T_sat == (1 - eps)(T_ret - T_sat)", f17(s.chillerOut.temperature));
    check(s.closureIterations == 1,
          "ua (i): the authored-load first iterate IS the fixed point (closureIterations == 1)",
          std::to_string(s.closureIterations));
    check(r.plateSolves == 1, "ua (i): plateSolves == 1", std::to_string(r.plateSolves));
    std::printf("[secondary-loop] ua(i) T_ret=%s T_sup=%s T_out=%s C=%s eps=%s it=%d res=%s\n",
                f17(s.ret.temperature).c_str(), f17(s.supply.temperature).c_str(),
                f17(s.chillerOut.temperature).c_str(), f17(*s.sinkCapacityRate).c_str(),
                f17(*s.sinkEffectiveness).c_str(), s.closureIterations,
                f17(*s.closureResidualK).c_str());
  }
  // (i') a station booking 1.5× its authored power: the estimate is off, the damped Picard step
  //      and ONE secant step close the affine map — closureIterations == 3 pinned, plateSolves
  //      sums over the evaluations.
  {
    const double mdot = 0.05, UA = 100.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200.0))})};
    spec.secondary = uaSecondary(UA, Tsat, mdot);
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(300.0));
    checkSinkLawAndClosure("ua (i') 1.5x", r, UA, Tsat, 0.0);
    if (!r.secondary.has_value()) return;
    check(r.secondary->closureIterations == 3,
          "ua (i'): guess + damped Picard + secant == 3 evaluations (pinned)",
          std::to_string(r.secondary->closureIterations));
    check(r.plateSolves == 3, "ua (i'): plateSolves sums over the evaluations",
          std::to_string(r.plateSolves));
    const double eps = 1.0 - std::exp(-UA / (mdot * cp));
    check(std::fabs((r.secondary->ret.temperature - Tsat) - 300.0 / (eps * mdot * cp)) <= kSeriesTolK,
          "ua (i'): the fixed point is the realized 300 W, not the authored 200 W",
          f17(r.secondary->ret.temperature - Tsat));
    std::printf("[secondary-loop] ua(i') it=%d res=%s\n", r.secondary->closureIterations,
                f17(*r.secondary->closureResidualK).c_str());
  }
  // (ii) limits — UA → ∞ (1e12) on the REAL sample plate reproduces the setpoint sink at
  //      T_set = T_sat: supply within 1e-6 K (realized: the manifold subtree bit for bit, since
  //      the chiller outlet lands ON the anchor); UA → 0 refuses with LOOP_SINK_INCAPABLE.
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(0.05, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200)),
                                     stationOf("b1s2", samplePlateBase(200))})};
    spec.secondary = setpointSecondary(Tsat, 0.05);
    const cryo::PlateLoopResult set = cc::runPlateLoop(spec, tablesOf(t));
    spec.secondary = uaSecondary(1e12, Tsat, 0.05);
    const cryo::PlateLoopResult inf = cc::runPlateLoop(spec, tablesOf(t));
    check(set.ok && inf.ok && set.secondary.has_value() && inf.secondary.has_value(),
          "ua (ii) UA=1e12: both runs ok", set.error.value_or("") + " / " + inf.error.value_or(""));
    if (set.secondary.has_value() && inf.secondary.has_value()) {
      check(std::fabs(inf.secondary->supply.temperature - set.secondary->supply.temperature) <= 1e-6,
            "ua (ii) UA=1e12: T_sup == the setpoint sink's within 1e-6 K",
            f17(inf.secondary->supply.temperature) + " vs " + f17(set.secondary->supply.temperature));
      check(std::fabs(inf.secondary->ret.temperature - set.secondary->ret.temperature) <= 1e-6,
            "ua (ii) UA=1e12: T_ret == the setpoint sink's within 1e-6 K", "");
      check(sameLoopSubtree(set, inf),
            "ua (ii) UA=1e12: the manifold subtree is the setpoint run's BIT FOR BIT", "");
      check(inf.secondary->closureIterations == 1 && inf.secondary->closureConverged,
            "ua (ii) UA=1e12: one evaluation", std::to_string(inf.secondary->closureIterations));
      check(inf.secondary->chillerOut.temperature == Tsat &&
                inf.secondary->chillerOut.enthalpy == spec.inlet.enthalpy,
            "ua (ii) UA=1e12: chillerOut sits ON the anchor (T_sat verbatim)", "");
      check(*inf.secondary->sinkEffectiveness == 1.0, "ua (ii) UA=1e12: effectiveness == 1", "");
      check(countCode(inf.warnings, "LOOP_TABLE_RANGE") == 0,
            "ua (ii) UA=1e12: no spurious clamp row", "");
      check(std::fabs(inf.secondary->sinkDuty - sinkLaw(1e12, *inf.secondary, Tsat)) <=
                1e-9 * inf.secondary->sinkDuty,
            "ua (ii) UA=1e12: the sink law holds on the real plate", "");
      std::printf("[secondary-loop] ua(ii) UA=1e12 T_ret=%s totalDuty=%s solves=%d\n",
                  f17(inf.secondary->ret.temperature).c_str(), f17(inf.totalDuty).c_str(),
                  inf.plateSolves);
      // (vi) rerun bit-identity on the real plate.
      const cryo::PlateLoopResult again = cc::runPlateLoop(spec, tablesOf(t));
      check(sameLoopSubtree(inf, again) && again.secondary.has_value() &&
                sameSecondary(*inf.secondary, *again.secondary) &&
                again.secondary->sinkCapacityRate == inf.secondary->sinkCapacityRate &&
                again.secondary->closureResidualK == inf.secondary->closureResidualK,
            "ua (vi): rerun bit-identical (subtree + secondary block + UA fields)", "");
    }
    cryo::PlateLoopSpec zero = spec;
    zero.secondary = uaSecondary(0.0, Tsat, 0.05);
    checkRefusal("ua (ii) UA=0", zero, tablesOf(t), "LOOP_SINK_INCAPABLE");
    zero.secondary = uaSecondary(1e-9, Tsat, 0.05);
    checkRefusal("ua (ii) UA=1e-9", zero, tablesOf(t), "LOOP_SINK_INCAPABLE");
    // The capability arm: 10 kW through 100 W/K at 0.05 kg/s needs T_ret − T_sat = 254 K, past
    // the 350 K table ceiling — refused before any solve, never iterated to the cap.
    zero.secondary = uaSecondary(100.0, Tsat, 0.05);
    zero.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(10000.0))})};
    checkRefusal("ua (ii) load past the table ceiling", zero, tablesOf(t), "LOOP_SINK_INCAPABLE");
  }
  // (iii) monotonicity on the realized values: 2× UA strictly lowers T_sup; 2× ṁ at fixed UA
  //       strictly lowers T_ret − T_sup.
  {
    const auto run = [&](double UA, double mdot) {
      cryo::PlateLoopSpec spec;
      spec.inlet = inletAt(mdot, Tsat, t);
      spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200.0))})};
      cryo::SecondaryLoopSpec sec = uaSecondary(UA, Tsat, mdot);
      cryo::SecondaryLinesSpec lines;
      lines.supply = lineOf(6.0, 0.012, 40.0);
      lines.ret = lineOf(6.0, 0.012, 80.0);
      sec.lines = lines;
      spec.secondary = sec;
      return cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(200.0));
    };
    const cryo::PlateLoopResult a = run(100.0, 0.05);
    const cryo::PlateLoopResult b = run(200.0, 0.05);
    const cryo::PlateLoopResult c = run(100.0, 0.10);
    check(a.ok && b.ok && c.ok && a.secondary.has_value() && b.secondary.has_value() &&
              c.secondary.has_value(),
          "ua (iii): the three runs ok", "");
    if (a.secondary.has_value() && b.secondary.has_value() && c.secondary.has_value()) {
      check(b.secondary->supply.temperature < a.secondary->supply.temperature,
            "ua (iii): 2x UA strictly lowers T_sup",
            f17(b.secondary->supply.temperature) + " vs " + f17(a.secondary->supply.temperature));
      const double spanA = a.secondary->ret.temperature - a.secondary->supply.temperature;
      const double spanC = c.secondary->ret.temperature - c.secondary->supply.temperature;
      check(spanC < spanA, "ua (iii): 2x mdot at fixed UA strictly lowers T_ret - T_sup",
            f17(spanC) + " vs " + f17(spanA));
      std::printf("[secondary-loop] ua(iii) T_sup UA100=%s UA200=%s; span m0.05=%s m0.10=%s\n",
                  f17(a.secondary->supply.temperature).c_str(),
                  f17(b.secondary->supply.temperature).c_str(), f17(spanA).c_str(),
                  f17(spanC).c_str());
    }
  }
  // (iv) the cap: a load with NO fixed point — the station books 1000 W while its inlet sits
  //      below 304 K and 200 W above it, and each branch's fixed point lies on the other side of
  //      the threshold (T_sup* = 307.7 K for 1000 W, 301.5 K for 200 W at UA 100, ṁ 0.05). The
  //      iterates can only cross back and forth: 20 evaluations run, the BEST iterate is
  //      returned with LOOP_CLOSURE_NOT_CONVERGED, ok stays true, the ledger still closes on the
  //      returned pass, and a rerun is bit-identical.
  {
    const double mdot = 0.05, UA = 100.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200.0))})};
    spec.secondary = uaSecondary(UA, Tsat, mdot);
    const cc::PlateLoopStationEvaluator bistable = [](const cryo::PlateSimInput& in,
                                                      const cryo::PlateLoopTables&) {
      cryo::PlateSimResult r;
      r.ok = true;
      r.totalPower = in.Tcoolant < 304.0 ? 1000.0 : 200.0;
      return r;
    };
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), bistable);
    check(r.ok && r.secondary.has_value(), "ua (iv) cap: ok (a warning, not a refusal)",
          r.error.value_or(""));
    if (r.secondary.has_value()) {
      const cryo::SecondaryLoopResult& s = *r.secondary;
      check(s.closureIterations == 20, "ua (iv) cap: closureIterations == 20 (the cap)",
            std::to_string(s.closureIterations));
      check(r.plateSolves == 20, "ua (iv) cap: plateSolves == 20", std::to_string(r.plateSolves));
      check(!s.closureConverged, "ua (iv) cap: closureConverged false", "");
      check(countCode(r.warnings, "LOOP_CLOSURE_NOT_CONVERGED") == 1,
            "ua (iv) cap: exactly one LOOP_CLOSURE_NOT_CONVERGED", "");
      check(s.closureResidualK.has_value() && *s.closureResidualK >= 1e-6 &&
                std::isfinite(*s.closureResidualK),
            "ua (iv) cap: the reported residual is the best iterate's, above the exit",
            f17(s.closureResidualK.value_or(-1)));
      check(std::fabs(s.sinkDuty - r.totalDuty) <= 1e-9 * r.totalDuty,
            "ua (iv) cap: the ledger closes on the returned pass (sinkDuty == totalDuty)",
            f17(s.sinkDuty) + " vs " + f17(r.totalDuty));
      const cryo::PlateLoopResult again = cc::runPlateLoopWith(spec, tablesOf(t), bistable);
      check(again.secondary.has_value() && sameSecondary(s, *again.secondary) &&
                again.secondary->closureResidualK == s.closureResidualK &&
                sameWarningsVerbatim(r.warnings, again.warnings),
            "ua (iv) cap: rerun bit-identical", "");
      std::printf("[secondary-loop] ua(iv) cap it=%d bestRes=%s T_ret=%s duty=%s\n",
                  s.closureIterations, f17(*s.closureResidualK).c_str(),
                  f17(s.ret.temperature).c_str(), f17(r.totalDuty).c_str());
    }
  }
  // Cancel mid-closure: the M1 shapes inherited through the iteration (secondary present,
  // closureConverged false, the UA fields of the interrupted iterate, nothing downstream).
  {
    const double mdot = 0.05, UA = 100.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200.0))})};
    spec.secondary = uaSecondary(UA, Tsat, mdot);
    int polls = 0;
    const cc::PlateLoopCancelFn cancelOnSecond = [&polls]() { return ++polls > 1; };
    const cryo::PlateLoopResult r =
        cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(300.0), {}, cancelOnSecond);
    check(!r.ok && r.cancelled && r.secondary.has_value() && !r.secondary->closureConverged,
          "ua cancel: cancelled mid-closure, secondary present, closureConverged false",
          r.error.value_or("<none>"));
    // The cancel is polled once before each station solve; evaluation 1 cannot converge on a
    // 1.5× load, so the cancel always trips on evaluation 2 (`==`, review finding 8).
    check(r.secondary.has_value() && r.secondary->closureIterations == 2 &&
              r.secondary->sinkCapacityRate.has_value() && !r.secondary->closureResidualK.has_value(),
          "ua cancel: interrupted on evaluation 2 with C carried and no residual",
          r.secondary.has_value() ? std::to_string(r.secondary->closureIterations) : "<none>");
  }
  // (iv′) a load the capability estimate cannot see pins the return at the table CEILING:
  //       authored 3000 W (the sink rejects 3935 W at the 350 K top, so the pre-check passes)
  //       but the station books 5000 W (needs T_ret = 363.5 K). TfromH clamps both temperatures
  //       to the top knot, so the TEMPERATURE residual reads 0 there — the closure must still
  //       refuse to call that converged (review finding 1): cap hit, LOOP_CLOSURE_NOT_CONVERGED,
  //       the clamp disclosed.
  {
    const double mdot = 0.05, UA = 100.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(3000.0))})};
    spec.secondary = uaSecondary(UA, Tsat, mdot);
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(5000.0));
    check(r.ok && r.secondary.has_value(), "ua (iv') ceiling: ok (a warning, not a refusal)",
          r.error.value_or(""));
    if (r.secondary.has_value()) {
      check(!r.secondary->closureConverged && r.secondary->closureIterations == 20,
            "ua (iv') ceiling: NOT converged at the cap (a pinned iterate is never a fixed point)",
            std::to_string(r.secondary->closureIterations));
      check(countCode(r.warnings, "LOOP_CLOSURE_NOT_CONVERGED") == 1 &&
                countCode(r.warnings, "LOOP_TABLE_RANGE") == 1,
            "ua (iv') ceiling: one LOOP_CLOSURE_NOT_CONVERGED and the clamp disclosed", "");
      check(r.secondary->ret.clamped, "ua (iv') ceiling: the return state reports the clamp", "");
      std::printf("[secondary-loop] ua(iv') ceiling it=%d bestRes=%s T_ret=%s h_ret=%s\n",
                  r.secondary->closureIterations, f17(*r.secondary->closureResidualK).c_str(),
                  f17(r.secondary->ret.temperature).c_str(), f17(r.secondary->ret.enthalpy).c_str());
    }
  }
  // Signed line gains in the capability estimate: 1000 W authored with a return line LOSING
  // 400 W is a 600 W load; a sink good for ~700 W at the ceiling must NOT refuse it.
  {
    const cryo::LiquidPropTable tf = syntheticLiquidTable(std::nullopt, 300);  // floor == Tsat
    const double mdot = 0.05;  // C = 200 W/K; UA 17.5 ⇒ eps 0.0837 ⇒ 837 W at the 350 K top
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, tf);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(1000.0))})};
    cryo::SecondaryLoopSpec sec = uaSecondary(17.5, Tsat, mdot);
    cryo::SecondaryLinesSpec lines;
    lines.ret = lineOf(6.0, 0.012, -400.0);
    sec.lines = lines;
    spec.secondary = sec;
    const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tablesOf(tf), e0Mock(1000.0));
    check(r.ok && r.secondary.has_value() && r.secondary->closureConverged,
          "ua signed gains: a 1000 W station with a 400 W losing return line runs on a 837 W sink",
          r.error.value_or(""));
    if (r.secondary.has_value()) {
      check(std::fabs(r.secondary->sinkDuty - 600.0) <= 1e-6 * 600.0,
            "ua signed gains: sinkDuty == 600 W", f17(r.secondary->sinkDuty));
    }
    cryo::PlateLoopSpec bad = spec;
    bad.inlet.enthalpy += 1.0;  // not h(Tsat) off the table any more
    checkRefusal("ua anchor: inlet.enthalpy != h(Tsat)", bad, tablesOf(tf), "LOOP_SPEC_INVALID");
  }
}

// --------------------------------------------------------------------------------------------
// (l) E15/M3 — the fromCycle sink (D-E15-7(c)/10): the Builder's thermal Evaporator is the sink.
//     SYNTHETIC: an injected cycle evaluator (the runSecondaryLoopWith seam) — a fixed-T_e
//     analytic cycle whose law IS hxHeatFlow(UA, C, T_ret − T_e) must reproduce the evaporatorUA
//     sink's realized states (the "same evaluation" proof), a floating-T_e cycle converges with
//     the energy ledger closed, the refusal shapes (no evaluator / a failing cycle).
//     REAL R404A (CoolProp): the energy invariant across the seam (acceptance (i)), the
//     standalone-vs-coupled agreement (v), the rerun bit-identity (vi), and the production
//     door's SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR refusal on a DX cold loop (iv).
// --------------------------------------------------------------------------------------------
cryo::SecondaryLoopSpec fromCycleSecondary(std::optional<double> mdot = {}) {
  cryo::SecondaryLoopSpec s;
  s.sink.kind = cryo::SinkKind::FromCycle;
  if (mdot.has_value()) {
    cryo::PumpSpec p;
    p.kind = cryo::PumpKind::FixedFlow;
    p.mdot = mdot;
    s.pump = p;
  }
  return s;
}

/// An analytic "cycle": a fixed evaporating temperature Te and the shipped ε-NTU law with the
/// given UA — exactly the evaporatorUA sink's law, so the two sinks must agree bit for bit on the
/// realized states when the UA sink is anchored at the same Te.
cc::CycleSinkEvaluator fixedTeCycle(double UA, double Te) {
  return [UA, Te](double tRet, double C) {
    cc::CycleSinkEval e;
    e.ok = true;
    e.Te = Te;
    e.Qevap = cryo::cycle::hxHeatFlow(UA, C, tRet - Te);
    e.Qcond = e.Qevap * 1.3;
    e.Wcomp = e.Qevap * 0.3;
    e.COP = e.Qevap / e.Wcomp;
    e.massFlow = 1e-3;
    return e;
  };
}

/// An analytic cycle whose Te FLOATS with the medium (the real coupling shape): the compressor
/// capacity line Q_c(Te) = Q0 + k (Te − Te0) meets the ε-NTU transfer at the medium (T_ret, C).
cc::CycleSinkEvaluator floatingTeCycle(double UA, double Q0, double Te0, double k) {
  return [UA, Q0, Te0, k](double tRet, double C) {
    // ε C (T_ret − Te) = Q0 + k (Te − Te0)  ⇒  Te = (ε C T_ret − Q0 + k Te0) / (ε C + k)
    const double eps = 1.0 - std::exp(-UA / C);
    const double te = (eps * C * tRet - Q0 + k * Te0) / (eps * C + k);
    cc::CycleSinkEval e;
    e.ok = true;
    e.Te = te;
    e.Qevap = Q0 + k * (te - Te0);
    e.Wcomp = 0.4 * e.Qevap;
    e.Qcond = e.Qevap + 0.9 * e.Wcomp;  // heatLoss 0.1
    e.COP = e.Qevap / e.Wcomp;
    e.massFlow = 2e-3;
    return e;
  };
}

void gateFromCycleSynthetic() {
  // The fromCycle driver asks that the anchor BE the table floor (the prep's rule), so the
  // synthetic grid starts at the anchor here.
  const cryo::LiquidPropTable t = syntheticLiquidTable(std::nullopt, 300);
  const double Tsat = 300.0;  // the table floor == the anchor on this grid
  const double mdot = 0.05, UA = 100.0, Q = 200.0;
  // (l-a) a fixed-Te cycle reproduces the UA sink's realized states (same law, same anchor).
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    spec.secondary = uaSecondary(UA, Tsat, mdot);
    const cryo::PlateLoopResult ua = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(Q));
    spec.secondary = fromCycleSecondary(mdot);
    const cryo::PlateLoopResult fc = cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(Q), {}, {},
                                                              fixedTeCycle(UA, Tsat));
    check(ua.ok && fc.ok && ua.secondary.has_value() && fc.secondary.has_value(),
          "fromCycle (l-a): both runs ok", ua.error.value_or("") + " / " + fc.error.value_or(""));
    if (!(ua.secondary.has_value() && fc.secondary.has_value())) return;
    const cryo::SecondaryLoopResult& a = *ua.secondary;
    const cryo::SecondaryLoopResult& b = *fc.secondary;
    // The two closures start from DIFFERENT first iterates (the UA sink knows its ε before the
    // first evaluation; the fromCycle sink does not and starts at ε = 1), so they reach the same
    // fixed point along different paths — equal to the closure's round-off, not bit for bit:
    // the UA sink lands in ONE evaluation (the authored-load guess is exact on constant cp),
    // the fromCycle sink needs the damped Picard + secant pair (3, pinned).
    check(std::fabs(a.supply.temperature - b.supply.temperature) <= kSeriesTolK &&
              std::fabs(a.ret.temperature - b.ret.temperature) <= kSeriesTolK &&
              std::fabs(a.chillerOut.enthalpy - b.chillerOut.enthalpy) <= 1e-9 * 4000.0,
          "fromCycle (l-a): supply / return / chiller-out states equal the UA sink's to 1e-9 K",
          f17(a.supply.temperature) + " vs " + f17(b.supply.temperature));
    check(a.closureIterations == 1 && b.closureIterations == 3 && b.closureConverged,
          "fromCycle (l-a): UA lands in 1 evaluation, fromCycle in 3 (pinned)",
          std::to_string(a.closureIterations) + " vs " + std::to_string(b.closureIterations));
    check(b.sinkCapacityRate.has_value() &&
              std::fabs(*b.sinkCapacityRate - *a.sinkCapacityRate) <= 1e-9 * *a.sinkCapacityRate,
          "fromCycle (l-a): C equals the UA sink's to 1e-9 rel", "");
    check(std::fabs(b.sinkDuty - a.sinkDuty) <= 1e-9 * a.sinkDuty,
          "fromCycle (l-a): sinkDuty equals the UA sink's to 1e-9 rel", "");
    check(b.cycle.has_value() && b.cycle->Te == Tsat &&
              std::fabs(b.cycle->Qevap - b.sinkDuty) <= 1e-9 * b.sinkDuty &&
              b.cycle->cycleSolves == b.closureIterations,
          "fromCycle (l-a): the cycle block carries Te, Qevap == sinkDuty, one cycle solve per "
          "evaluation",
          "");
    check(!a.cycle.has_value(), "fromCycle (l-a): the UA sink carries NO cycle block", "");
    check(std::fabs(*b.sinkEffectiveness - (1.0 - std::exp(-UA / *b.sinkCapacityRate))) <= 1e-12,
          "fromCycle (l-a): the realized effectiveness is 1 - e^{-UA/C} on a glide-free cycle",
          f17(*b.sinkEffectiveness));
  }
  // (l-b) a floating-Te cycle: the closure converges, the ledger closes on the realized values
  //       (Q_evap == sinkDuty == totalDuty + gains; Q_cond == Q_evap + W_comp (1 − 0.1)), the
  //       count is a realized pin, the rerun is bit-identical.
  {
    const double qSup = 30.0;
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    cryo::SecondaryLoopSpec sec = fromCycleSecondary(mdot);
    cryo::SecondaryLinesSpec lines;
    lines.supply = lineOf(6.0, 0.012, qSup);
    sec.lines = lines;
    spec.secondary = sec;
    // Q_c(Te) = 150 + 15 (Te − 300): at the 230 W load the cycle sits at Te = 305.33 K, above the
    // floor; the fixed point has T_ret − Te = Q/(ε C).
    const cc::CycleSinkEvaluator cyc = floatingTeCycle(UA, 150.0, 300.0, 15.0);
    const cryo::PlateLoopResult r =
        cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(Q), {}, {}, cyc);
    check(r.ok && r.secondary.has_value() && r.secondary->closureConverged,
          "fromCycle (l-b): floating-Te cycle converges", r.error.value_or(""));
    if (!r.secondary.has_value()) return;
    const cryo::SecondaryLoopResult& s = *r.secondary;
    check(s.cycle.has_value(), "fromCycle (l-b): cycle block present", "");
    if (!s.cycle.has_value()) return;
    const double load = Q + qSup;
    check(std::fabs(s.cycle->Qevap - s.sinkDuty) <= 1e-9 * load,
          "fromCycle (l-b): Q_evap,cycle == sinkDuty to 1e-9 rel",
          f17(s.cycle->Qevap) + " vs " + f17(s.sinkDuty));
    check(std::fabs(s.sinkDuty - load) <= 1e-9 * load, "fromCycle (l-b): sinkDuty == totalDuty + q_gain",
          f17(s.sinkDuty));
    check(std::fabs(s.cycle->Qcond - (s.cycle->Qevap + s.cycle->Wcomp * 0.9)) <=
              1e-9 * s.cycle->Qcond,
          "fromCycle (l-b): Q_cond == Q_evap + W_comp (1 - heatLoss) on the readout", "");
    const double teExpect = 300.0 + (load - 150.0) / 15.0;
    check(std::fabs(s.cycle->Te - teExpect) <= 1e-7,
          "fromCycle (l-b): the coupled Te is the capacity line's root at the load", f17(s.cycle->Te));
    const double eps = 1.0 - std::exp(-UA / *s.sinkCapacityRate);
    check(std::fabs((s.ret.temperature - s.cycle->Te) - load / (eps * *s.sinkCapacityRate)) <= 1e-7,
          "fromCycle (l-b): T_ret - Te == Q/(eps C) on the realized values",
          f17(s.ret.temperature - s.cycle->Te));
    check(s.chillerOut.temperature >= s.cycle->Te && s.chillerOut.temperature <= s.ret.temperature,
          "fromCycle (l-b): Te <= T_chillerOut <= T_ret", "");
    check(*s.closureResidualK < 1e-6, "fromCycle (l-b): residual under the 1 uK exit",
          f17(*s.closureResidualK));
    check(s.closureIterations == 3,
          "fromCycle (l-b): guess + damped Picard + secant == 3 evaluations on the affine map (pinned)",
          std::to_string(s.closureIterations));
    std::printf("[secondary-loop] fromCycle(l-b) Te=%s T_ret=%s T_sup=%s C=%s it=%d res=%s\n",
                f17(s.cycle->Te).c_str(), f17(s.ret.temperature).c_str(),
                f17(s.supply.temperature).c_str(), f17(*s.sinkCapacityRate).c_str(),
                s.closureIterations, f17(*s.closureResidualK).c_str());
    const cryo::PlateLoopResult again =
        cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(Q), {}, {}, cyc);
    check(again.secondary.has_value() && sameSecondary(s, *again.secondary) &&
              again.secondary->cycle.has_value() && again.secondary->cycle->Te == s.cycle->Te &&
              again.secondary->cycle->Qevap == s.cycle->Qevap,
          "fromCycle (l-b): rerun bit-identical", "");
  }
  // (l-c) refusal shapes: no evaluator ⇒ LOOP_SPEC_INVALID (secondary absent); a cycle that
  //       fails on its FIRST evaluation ⇒ LOOP_SINK_INCAPABLE, secondary absent, plateSolves 0;
  //       a cycle that fails LATER ⇒ the best iterate reported, ok false, LOOP_SINK_INCAPABLE
  //       first, the stations retained.
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    spec.secondary = fromCycleSecondary(mdot);
    checkRefusal("fromCycle (l-c): no cycle evaluator", spec, tablesOf(t), "LOOP_SPEC_INVALID");
    const cryo::PlateLoopResult direct = cc::runPlateLoopWith(spec, tablesOf(t), e0Mock(Q));
    check(!direct.ok && !direct.secondary.has_value() &&
              countCode(direct.warnings, "LOOP_SPEC_INVALID") == 1,
          "fromCycle (l-c): the evaluator-less production seam refuses the same way", "");

    int calls = 0;
    const cc::CycleSinkEvaluator failing = [&calls](double, double) {
      ++calls;
      cc::CycleSinkEval e;
      e.ok = false;
      e.error = "boom";
      return e;
    };
    const cryo::PlateLoopResult first =
        cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(Q), {}, {}, failing);
    check(!first.ok && !first.secondary.has_value() && first.plateSolves == 0 && calls == 1 &&
              countCode(first.warnings, "LOOP_SINK_INCAPABLE") == 1 &&
              first.error.value_or("").find("boom") != std::string::npos,
          "fromCycle (l-c): a first-evaluation cycle failure is a refusal (secondary absent, no solve)",
          first.error.value_or(""));

    int n = 0;
    const cc::CycleSinkEvaluator laterFail = [&n, UA, Tsat](double tRet, double C) {
      ++n;
      if (n >= 2) {
        cc::CycleSinkEval e;
        e.ok = false;
        e.error = "later boom";
        return e;
      }
      return fixedTeCycle(UA, Tsat)(tRet, C);
    };
    // A 1.5× booking station so the first iterate is NOT the fixed point (a second evaluation runs).
    const cryo::PlateLoopResult later =
        cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(300.0), {}, {}, laterFail);
    check(!later.ok && later.secondary.has_value() && later.plateSolves == 1 &&
              later.secondary->closureIterations == 1 && !later.secondary->closureConverged &&
              later.branches.size() == 1 && later.secondary->cycle.has_value(),
          "fromCycle (l-c): a later cycle failure reports the best iterate with ok false",
          later.error.value_or(""));
    check(!later.warnings.empty() && later.warnings.front().code == "LOOP_SINK_INCAPABLE" &&
              countCode(later.warnings, "LOOP_CLOSURE_NOT_CONVERGED") == 1,
          "fromCycle (l-c): LOOP_SINK_INCAPABLE first, the closure row kept", "");
  }
  // (l-d) a chiller outlet that undercuts the table floor is NEVER a fixed point: a cycle whose
  //       Te sits 3 K below the floor drives the clamp; cap hit, LOOP_CLOSURE_NOT_CONVERGED,
  //       LOOP_TABLE_RANGE disclosed (the anchor-estimate miss shape).
  {
    cryo::PlateLoopSpec spec;
    spec.inlet = inletAt(mdot, Tsat, t);
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    spec.secondary = fromCycleSecondary(mdot);
    const cryo::PlateLoopResult r = cc::runSecondaryLoopWith(spec, tablesOf(t), e0Mock(Q), {}, {},
                                                             fixedTeCycle(1e6, Tsat - 3.0));
    check(r.ok && r.secondary.has_value() && !r.secondary->closureConverged &&
              r.secondary->closureIterations == 20,
          "fromCycle (l-d): a below-floor chiller outlet hits the cap, never converged",
          r.secondary.has_value() ? std::to_string(r.secondary->closureIterations) : "<none>");
    check(countCode(r.warnings, "LOOP_CLOSURE_NOT_CONVERGED") == 1 &&
              countCode(r.warnings, "LOOP_TABLE_RANGE") == 1 && r.secondary.has_value() &&
              r.secondary->chillerOut.clamped,
          "fromCycle (l-d): the clamp is disclosed once", "");
  }
}

/// The demo chiller (the committed fixture's Builder graph): a 3 cm³/rev R404A compressor at
/// 2900 rpm, an air condenser at 25 °C, a thermal Evaporator (UA 150 W/K) and a 7 K TXV.
cryo::SystemSpec demoChiller(double evapUA = 150.0) {
  cryo::SystemSpec spec;
  spec.kind = cryo::SystemKind::Single;
  cryo::LoopSpec loop;
  loop.id = "chiller-comp";
  loop.refrigerant = "R404A";
  loop.compressor.displacement = 3.0e-6;
  loop.compressor.speed = 2900.0 / 60.0;
  loop.compressor.etaVolumetric = 0.85;
  loop.compressor.etaVolSlope = 0.02;
  loop.compressor.etaIsentropic = 0.65;
  loop.compressor.heatLossFraction = 0.1;
  cryo::CondenserParams cond;
  cond.UA = 120.0;
  cond.mediumInletT = 298.15;
  cond.mediumFlowCapacity = 500.0;
  cond.subcooling = 3.0;
  loop.condenser = cond;
  cryo::EvaporatorThermal ev;
  ev.UA = evapUA;
  ev.mediumInletT = 285.15;
  ev.mediumFlowCapacity = 300.0;
  loop.evaporator = cryo::EvaporatorSpec{ev};
  loop.expansion = cryo::ExpansionTxv{7.0};
  spec.loops.push_back(loop);
  spec.ambient = cryo::AmbientConditions{298.15, 0.45};
  return spec;
}

void gateFromCycleReal(cryo::PropsAPI& props) {
  const cryo::SystemSpec chiller = demoChiller();
  cryo::CoolantFluidSpec ipa;
  ipa.kind = cryo::CoolantFluidKind::Library;
  ipa.name = "IPA";
  const double mdot = 0.27641361500517464;  // the fixture's 20 L/min at the anchor density
  const double Q = 200.0;

  // withThermalEvaporator keeps the UA and overrides the medium; a DX spec is returned unchanged.
  {
    const cryo::SystemSpec over = cc::withThermalEvaporator(chiller, 253.0, 618.0);
    const auto& ev = std::get<cryo::EvaporatorThermal>(*over.loops[0].evaporator);
    check(ev.UA == 150.0 && ev.mediumInletT == 253.0 && ev.mediumFlowCapacity == 618.0,
          "withThermalEvaporator: UA kept, medium overridden", "");
    check(cc::cycleHasThermalEvaporator(chiller), "cycleHasThermalEvaporator: thermal => true", "");
    cryo::SystemSpec dx = chiller;
    cryo::EvaporatorImposedLoad imp;
    imp.Q = 200.0;
    dx.loops[0].evaporator = cryo::EvaporatorSpec{imp};
    check(!cc::cycleHasThermalEvaporator(dx), "cycleHasThermalEvaporator: imposed load => false", "");
    const cryo::SystemSpec same = cc::withThermalEvaporator(dx, 1.0, 2.0);
    check(std::holds_alternative<cryo::EvaporatorImposedLoad>(*same.loops[0].evaporator),
          "withThermalEvaporator: a DX spec is returned unchanged", "");
  }

  // The prep rule, replicated: the imposed-load Te at the load minus 5 K is the table floor.
  const std::optional<double> teEst = cc::evaporatingTemperatureAtLoad(chiller, Q, props);
  check(teEst.has_value(), "fromCycle real: the imposed-load estimate solves", "");
  if (!teEst.has_value()) return;
  const double floor = *teEst - 5.0;
  const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, ipa, 2e5, floor, floor + 10.0);
  check(b.table.has_value() && b.table->T.front() == floor,
        "fromCycle real: IPA table anchored at the floor", "");
  if (!b.table.has_value()) return;
  std::printf("[secondary-loop] fromCycle real: Te_est=%s floor=%s\n", f17(*teEst).c_str(),
              f17(floor).c_str());

  const auto specAt = [&](double tFloor, const cryo::LiquidPropTable& table,
                          cryo::SecondaryLoopSpec sec) {
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = cryo::coolantFluidName(ipa);
    spec.inlet.phase = cryo::LoopPhase::SinglePhase;
    spec.inlet.mdotTotal = mdot;
    spec.inlet.pressure = 2e5;
    spec.inlet.enthalpy = table.h.front();
    spec.inlet.temperature = tFloor;
    spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(Q))})};
    spec.secondary = std::move(sec);
    return spec;
  };
  const cryo::PlateLoopSpec spec = specAt(floor, *b.table, fromCycleSecondary(mdot));
  const cc::CycleSinkEvaluator cyc = cc::makeCycleSinkEvaluator(chiller, props);
  const cryo::PlateLoopResult r =
      cc::runSecondaryLoopWith(spec, tablesOf(*b.table), e0Mock(Q), {}, {}, cyc);
  check(r.ok && r.secondary.has_value() && r.secondary->closureConverged,
        "fromCycle real: the R404A chiller closes the IPA loop", r.error.value_or(""));
  if (!r.secondary.has_value() || !r.secondary->cycle.has_value()) {
    check(false, "fromCycle real: secondary + cycle blocks present", "");
    return;
  }
  const cryo::SecondaryLoopResult& s = *r.secondary;
  const cryo::SecondaryCycleSink& c = *s.cycle;
  // (i) the ARCHITECTURE-v2 §1.2 energy invariant across the seam, on the realized values.
  check(std::fabs(c.Qevap - s.sinkDuty) <= 2e-3 * s.sinkDuty,
        "fromCycle real (i): |Q_evap,cycle - sinkDuty| <= 0.2 %",
        f17(c.Qevap) + " vs " + f17(s.sinkDuty));
  const double ledger = c.Qevap + c.Wcomp * (1.0 - chiller.loops[0].compressor.heatLossFraction);
  check(std::fabs(c.Qcond - ledger) <= 2e-3 * c.Qcond,
        "fromCycle real (i): Q_cond == Q_evap + W_comp (1 - heatLoss) within 0.2 % (no lines)",
        f17(c.Qcond) + " vs " + f17(ledger));
  check(c.Te > floor && s.chillerOut.temperature >= c.Te && !s.chillerOut.clamped,
        "fromCycle real: Te above the floor, chiller outlet above Te, no clamp", f17(c.Te));
  std::printf(
      "[secondary-loop] fromCycle real: Te=%s COP=%s Qevap=%s Qcond=%s Wcomp=%s T_sup=%s T_ret=%s "
      "C=%s eps=%s it=%d res=%s\n",
      f17(c.Te).c_str(), f17(c.COP).c_str(), f17(c.Qevap).c_str(), f17(c.Qcond).c_str(),
      f17(c.Wcomp).c_str(), f17(s.supply.temperature).c_str(), f17(s.ret.temperature).c_str(),
      f17(*s.sinkCapacityRate).c_str(), f17(*s.sinkEffectiveness).c_str(), s.closureIterations,
      f17(*s.closureResidualK).c_str());

  // (vi) rerun bit-identity through a FRESH evaluator (fresh memos).
  {
    const cryo::PlateLoopResult again = cc::runSecondaryLoopWith(
        spec, tablesOf(*b.table), e0Mock(Q), {}, {}, cc::makeCycleSinkEvaluator(chiller, props));
    check(again.secondary.has_value() && sameSecondary(s, *again.secondary) &&
              again.secondary->cycle.has_value() && again.secondary->cycle->Te == c.Te &&
              again.secondary->cycle->Qevap == c.Qevap && again.secondary->cycle->COP == c.COP,
          "fromCycle real (vi): rerun bit-identical through fresh memos", "");
  }

  // (v) standalone vs coupled: the Builder evaporator's UA and the solved evaporator saturation
  //     temperature typed into an evaporatorUA sink. R404A has temperature glide, and the cycle's
  //     ε-NTU residual is written against the MID-glide saturation temperature (loopModel.cpp
  //     TsatE = (Tdew + Tbubble)/2), so that is the Tsat the UA sink must be given; the dew Te the
  //     readout carries sits glide/2 above it. The two runs anchor their tables at DIFFERENT
  //     floors (the UA sink at Tsat, the coupled run 5 K under the estimate), so the comparison
  //     also measures the coolant table's resolution: on the 8-knot IPA library table the span
  //     endpoints change the segment secants and the agreement is ~1.7 mK (recorded, bounded at
  //     3 mK here); on a 64-knot CoolProp-sampled fluid (Ethanol) it is well inside the 1e-3 K
  //     acceptance tier — that is the asserted (v).
  const auto compareSinks = [&](const cryo::CoolantFluidSpec& fluid, double flow, double tolK,
                                const char* what) {
    const cryo::SystemSpec machine = demoChiller();
    const std::optional<double> te0 = cc::evaporatingTemperatureAtLoad(machine, Q, props);
    if (!te0.has_value()) {
      check(false, std::string(what) + ": estimate solves", "");
      return;
    }
    const double fl = *te0 - 5.0;
    const cryo::CoolantTableBuild bf = cryo::buildCoolantTable(props, fluid, 2e5, fl, fl + 10.0);
    if (!bf.table.has_value()) {
      check(false, std::string(what) + ": coupled table built", "");
      return;
    }
    cryo::PlateLoopSpec cs = specAt(fl, *bf.table, fromCycleSecondary(flow));
    cs.inlet.fluid = cryo::coolantFluidName(fluid);
    cs.inlet.mdotTotal = flow;
    const cryo::PlateLoopResult coupled = cc::runSecondaryLoopWith(
        cs, tablesOf(*bf.table), e0Mock(Q), {}, {}, cc::makeCycleSinkEvaluator(machine, props));
    if (!(coupled.ok && coupled.secondary.has_value() && coupled.secondary->cycle.has_value())) {
      check(false, std::string(what) + ": coupled run ok", coupled.error.value_or(""));
      return;
    }
    const cryo::SecondaryLoopResult& cp = *coupled.secondary;
    const double pe = props.props("P", "T", cp.cycle->Te, "Q", 1.0, "R404A");
    const double tsatMid = 0.5 * (props.TdewAtP("R404A", pe) + props.TbubbleAtP("R404A", pe));
    const cryo::CoolantTableBuild bu =
        cryo::buildCoolantTable(props, fluid, 2e5, tsatMid, tsatMid + 10.0);
    if (!bu.table.has_value()) {
      check(false, std::string(what) + ": UA table built at the mid-glide Tsat", "");
      return;
    }
    cryo::PlateLoopSpec uaSpec = specAt(tsatMid, *bu.table, uaSecondary(150.0, tsatMid, flow));
    uaSpec.inlet.fluid = cryo::coolantFluidName(fluid);
    uaSpec.inlet.mdotTotal = flow;
    const cryo::PlateLoopResult ua = cc::runPlateLoopWith(uaSpec, tablesOf(*bu.table), e0Mock(Q));
    check(ua.ok && ua.secondary.has_value(), std::string(what) + ": the UA twin runs",
          ua.error.value_or(""));
    if (!ua.secondary.has_value()) return;
    check(std::fabs(ua.secondary->supply.temperature - cp.supply.temperature) <= tolK,
          std::string(what) + ": standalone and coupled T_sup agree",
          f17(ua.secondary->supply.temperature) + " vs " + f17(cp.supply.temperature));
    check(std::fabs(ua.secondary->ret.temperature - cp.ret.temperature) <= tolK,
          std::string(what) + ": ...and T_ret",
          f17(ua.secondary->ret.temperature) + " vs " + f17(cp.ret.temperature));
    std::printf("[secondary-loop] %s: Tsat_mid=%s UA T_sup=%s coupled T_sup=%s dT_sup=%s dT_ret=%s\n",
                what, f17(tsatMid).c_str(), f17(ua.secondary->supply.temperature).c_str(),
                f17(cp.supply.temperature).c_str(),
                f17(ua.secondary->supply.temperature - cp.supply.temperature).c_str(),
                f17(ua.secondary->ret.temperature - cp.ret.temperature).c_str());
    // The discriminating check for the table-resolution reading: the COUPLED sink on the UA
    // twin's own table (same floor, Tsat_mid — above the coupled T_e, so no clamp). With the
    // floor shared, what remains is the coupling itself.
    cryo::PlateLoopSpec cs2 = specAt(tsatMid, *bu.table, fromCycleSecondary(flow));
    cs2.inlet.fluid = cryo::coolantFluidName(fluid);
    cs2.inlet.mdotTotal = flow;
    const cryo::PlateLoopResult coupled2 = cc::runSecondaryLoopWith(
        cs2, tablesOf(*bu.table), e0Mock(Q), {}, {}, cc::makeCycleSinkEvaluator(machine, props));
    check(coupled2.ok && coupled2.secondary.has_value() && coupled2.secondary->closureConverged,
          std::string(what) + ": coupled run on the UA twin's table converges", coupled2.error.value_or(""));
    if (coupled2.secondary.has_value()) {
      check(std::fabs(ua.secondary->supply.temperature - coupled2.secondary->supply.temperature) <= 1e-3 &&
                std::fabs(ua.secondary->ret.temperature - coupled2.secondary->ret.temperature) <= 1e-3,
            std::string(what) + ": same-floor standalone vs coupled T_sup / T_ret agree within 1e-3 K",
            f17(ua.secondary->supply.temperature) + " vs " + f17(coupled2.secondary->supply.temperature));
      std::printf("[secondary-loop] %s (same floor): dT_sup=%s dT_ret=%s Te=%s\n", what,
                  f17(ua.secondary->supply.temperature - coupled2.secondary->supply.temperature).c_str(),
                  f17(ua.secondary->ret.temperature - coupled2.secondary->ret.temperature).c_str(),
                  coupled2.secondary->cycle.has_value() ? f17(coupled2.secondary->cycle->Te).c_str() : "-");
    }
  };
  {
    cryo::CoolantFluidSpec ethanol;
    ethanol.kind = cryo::CoolantFluidKind::CoolProp;
    ethanol.name = "Ethanol";
    compareSinks(ethanol, 0.25, 1e-3, "fromCycle real (v) Ethanol");
    compareSinks(ipa, mdot, 3e-3, "fromCycle real (v) IPA library table");
  }

  // (iv) the production door refuses a DX cold loop before any solve.
  {
    cryo::SystemSpec dx = chiller;
    cryo::EvaporatorImposedLoad imp;
    imp.Q = 200.0;
    dx.loops[0].evaporator = cryo::EvaporatorSpec{imp};
    const cryo::PlateLoopResult ref = cc::runSecondaryLoop(spec, tablesOf(*b.table), dx, props);
    check(!ref.ok && !ref.secondary.has_value() && ref.plateSolves == 0 &&
              countCode(ref.warnings, "SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR") == 1,
          "fromCycle real (iv): a DX cold loop => SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR, no solve",
          ref.error.value_or(""));
  }
}

}  // namespace

// --------------------------------------------------------------------------------------------
// (m) E15/M4 — the pump curve, the operating point, pump heat, the absolute-pressure floor.
//     The synthetic table has constant ρ and μ, so the system curve (2 × 6 m of 12 mm line; the
//     E0 mock books no manifold ΔP) is a pure function of ṁ and the heat-on / heat-off runs
//     share their operating point bit for bit.
// --------------------------------------------------------------------------------------------
cryo::PlateLoopSpec curveLoopSpec(const cryo::LiquidPropTable& t, cryo::PumpSpec pump,
                                  double pressure = 2e5, int branches = 1) {
  cryo::PlateLoopSpec spec;
  spec.inlet = inletAt(0.05, 300.0, t, pressure);
  for (int b = 0; b < branches; b++) {
    const std::string id = "b" + std::to_string(b + 1);
    spec.branches.push_back(branchOf(id, {stationOf(id + "s1", samplePlateBase(200))}));
  }
  cryo::SecondaryLoopSpec sec = setpointSecondary(300.0);
  cryo::SecondaryLinesSpec lines;
  lines.supply = lineOf(6.0, 0.012);
  lines.ret = lineOf(6.0, 0.012);
  sec.lines = lines;
  sec.pump = pump;
  spec.secondary = sec;
  return spec;
}

cryo::PumpSpec fixedPump(double mdot) {
  cryo::PumpSpec p;
  p.kind = cryo::PumpKind::FixedFlow;
  p.mdot = mdot;
  return p;
}

cryo::PumpSpec curvePump(double a0, double a1, double a2, double seed) {
  cryo::PumpSpec p;
  p.kind = cryo::PumpKind::Curve;
  p.a0 = a0;
  if (a1 != 0.0) p.a1 = a1;
  if (a2 != 0.0) p.a2 = a2;
  p.mdot = seed;
  return p;
}

/// An E0 mock that also counts its calls (the realized cost pin).
cc::PlateLoopStationEvaluator countingE0(double power, int& calls) {
  return [power, &calls](const cryo::PlateSimInput&, const cryo::PlateLoopTables&) {
    ++calls;
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = power;
    return r;
  };
}

void gatePumpCurve() {
  const cryo::LiquidPropTable t = syntheticLiquidTable();
  const double mFix = 0.1;
  int fixedCalls = 0;
  const cryo::PlateLoopResult fixed =
      cc::runPlateLoopWith(curveLoopSpec(t, fixedPump(mFix)), tablesOf(t), countingE0(200, fixedCalls));
  check(fixed.ok && fixed.secondary.has_value(), "curve: the fixed-flow reference runs",
        fixed.error.value_or(""));
  if (!fixed.secondary.has_value()) return;
  const double dpFix = fixed.secondary->pumpDP;
  check(!fixed.secondary->pumpCurveDP.has_value() && !fixed.secondary->pumpOutlet.has_value() &&
            !fixed.secondary->pumpHeatW.has_value(),
        "curve: a fixed-flow run carries NO M4 field (absent ⇒ byte-identical)", "");

  // (i) + (v): a real curve through the system curve near ṁ = 0.1.
  const double a0 = 1.5 * dpFix;
  const double a2 = -(a0 - dpFix) / (mFix * mFix);
  int curveCalls = 0;
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(
      curveLoopSpec(t, curvePump(a0, 0.0, a2, 0.08)), tablesOf(t), countingE0(200, curveCalls));
  check(r.ok && r.secondary.has_value(), "curve (i): ok", r.error.value_or(""));
  if (!r.secondary.has_value()) return;
  const cryo::SecondaryLoopResult& s = *r.secondary;
  check(s.pumpCurveIterations == std::optional<int>(40), "curve (i): exactly 40 bisection probes",
        std::to_string(s.pumpCurveIterations.value_or(-1)));
  const double curveAtM = a0 + 0.0 * s.mdot + a2 * s.mdot * s.mdot;
  check(s.pumpCurveDP.has_value() && *s.pumpCurveDP == curveAtM,
        "curve (i): pumpCurveDP is the curve at the reported ṁ", f17(s.pumpCurveDP.value_or(0)));
  check(s.pumpCurveResidual.has_value() && *s.pumpCurveResidual == *s.pumpCurveDP - s.pumpDP,
        "curve (i): pumpCurveResidual == pumpCurveDP - pumpDP (realized)", "");
  check(std::fabs(*s.pumpCurveDP - s.pumpDP) <= 1e-9 * *s.pumpCurveDP,
        "curve (i): |ΔP_pump - ΔP_sys| <= 1e-9 ΔP_pump after exactly 40",
        f17(*s.pumpCurveDP - s.pumpDP) + " Pa of " + f17(*s.pumpCurveDP));
  check(r.plateSolves == 40 * fixed.plateSolves && curveCalls == 40 * fixedCalls,
        "curve (v): plateSolves == 40 × the fixed-flow count (realized)",
        std::to_string(r.plateSolves) + " vs 40 × " + std::to_string(fixed.plateSolves));
  check(s.closureIterations == 1 && s.closureConverged,
        "curve: the reported probe's setpoint closure is one evaluation", "");
  check(!s.pumpOutlet.has_value() && !s.pumpHeatW.has_value(),
        "curve: no pump-heat fields without heatToFluid", "");
  std::printf("[secondary-loop] curve mdot=%s pumpDP=%s curveDP=%s residual=%s solves=%d\n",
              f17(s.mdot).c_str(), f17(s.pumpDP).c_str(), f17(*s.pumpCurveDP).c_str(),
              f17(*s.pumpCurveResidual).c_str(), r.plateSolves);

  // (vi) rerun bit-identity.
  {
    const cryo::PlateLoopResult again =
        cc::runPlateLoopWith(curveLoopSpec(t, curvePump(a0, 0.0, a2, 0.08)), tablesOf(t), e0Mock(200));
    check(again.secondary.has_value() && sameLoopSubtree(r, again) &&
              sameSecondary(s, *again.secondary) && again.secondary->pumpCurveDP == s.pumpCurveDP &&
              again.secondary->pumpCurveResidual == s.pumpCurveResidual,
          "curve (vi): rerun bit-identical", "");
  }

  // (ii) degeneracy: a flat curve at the fixed run's ΔP reproduces the fixed flow.
  {
    const cryo::PlateLoopResult flat =
        cc::runPlateLoopWith(curveLoopSpec(t, curvePump(dpFix, 0.0, 0.0, mFix)), tablesOf(t),
                             e0Mock(200));
    check(flat.ok && flat.secondary.has_value(), "curve (ii): flat curve ok", flat.error.value_or(""));
    if (flat.secondary.has_value()) {
      const double mStar = flat.secondary->mdot;
      std::printf("[secondary-loop] flat curve mdot*=%s (fixed %s)\n", f17(mStar).c_str(),
                  f17(mFix).c_str());
      check(std::fabs(mStar - mFix) <= 1e-9 * mFix, "curve (ii): ṁ* within 1e-9 rel of the fixed flow",
            f17(mStar));
      // Bit-equal ṁ: author the realized ṁ* as a fixed flow; every station block must match.
      cryo::PlateLoopResult ref = cc::runPlateLoopWith(curveLoopSpec(t, fixedPump(mStar)),
                                                       tablesOf(t), e0Mock(200));
      check(ref.secondary.has_value() && ref.secondary->mdot == mStar,
            "curve (ii): the fixed-flow rerun at ṁ* runs at ṁ* bit for bit", "");
      ref.plateSolves = flat.plateSolves;  // the cost differs by design (40 ×)
      check(ref.secondary.has_value() && sameLoopSubtree(ref, flat) &&
                sameSecondary(*ref.secondary, *flat.secondary) &&
                sameWarningsVerbatim(ref.warnings, flat.warnings),
            "curve (ii): every station block and the secondary block BYTE-IDENTICAL at bit-equal ṁ",
            "");
    }
  }

  // (iii) pump heat: h after the pump rises by EXACTLY W_shaft/ṁ, the sink duty by W_shaft.
  {
    cryo::PumpSpec hp = curvePump(a0, 0.0, a2, 0.08);
    hp.heatToFluid = true;
    hp.efficiency = 0.5;
    cryo::PumpSpec cp0 = curvePump(a0, 0.0, a2, 0.08);
    cp0.efficiency = 0.5;
    const cryo::PlateLoopResult off = cc::runPlateLoopWith(curveLoopSpec(t, cp0), tablesOf(t), e0Mock(200));
    const cryo::PlateLoopResult on = cc::runPlateLoopWith(curveLoopSpec(t, hp), tablesOf(t), e0Mock(200));
    check(on.ok && on.secondary.has_value() && off.secondary.has_value(), "curve (iii): pump-heat run ok",
          on.error.value_or(""));
    if (on.secondary.has_value() && off.secondary.has_value()) {
      const cryo::SecondaryLoopResult& h = *on.secondary;
      check(h.pumpOutlet.has_value() && h.pumpHeatW.has_value(),
            "curve (iii): pumpOutlet + pumpHeatW present IFF heatToFluid", "");
      if (h.pumpOutlet.has_value() && h.pumpHeatW.has_value()) {
        check(*h.pumpHeatW == (h.mdot * *h.pumpCurveDP / 1000.0) / 0.5,
              "curve (iii): pumpHeatW == ṁ ΔP_pump(ṁ) / (ρ η) off the curve head (==)", f17(*h.pumpHeatW));
        check(h.pumpOutlet->enthalpy == h.chillerOut.enthalpy + *h.pumpHeatW / h.mdot,
              "curve (iii): h after the pump == h_chillerOut + W_shaft / ṁ (==)", "");
        check(h.pumpOutlet->pressure == h.pumpDischargeP,
              "curve (iii): the pump outlet sits at the discharge datum", "");
        check(std::fabs(h.pumpOutlet->temperature - (300.0 + *h.pumpHeatW / (h.mdot * 4000.0))) <= 1e-9,
              "curve (iii): T after the pump = T_set + W/(ṁ cp) on the constant-cp fluid",
              f17(h.pumpOutlet->temperature));
        check(std::fabs(*h.pumpHeatW - h.pumpShaftW) <= 1e-9 * h.pumpShaftW,
              "curve (iii): the curve-head shaft power == the system-sum shaft power to 1e-9", "");
        check(h.mdot == off.secondary->mdot,
              "curve (iii): constant ρ, μ ⇒ the heat-on operating point is the heat-off one bit for bit", "");
        const double dDuty = h.sinkDuty - off.secondary->sinkDuty;
        check(std::fabs(dDuty - *h.pumpHeatW) <= 1e-9 * h.sinkDuty,
              "curve (iii): the sink duty rises by the pump heat (closure tolerance)",
              f17(dDuty) + " vs " + f17(*h.pumpHeatW));
        std::printf("[secondary-loop] pump heat W=%s dDuty=%s Tpump=%s\n", f17(*h.pumpHeatW).c_str(),
                    f17(dDuty).c_str(), f17(h.pumpOutlet->temperature).c_str());
      }
    }
  }

  // (iv) no intersection: a 1 Pa shutoff head under the system curve at every probed flow.
  {
    const cryo::PlateLoopResult r4 = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(1.0, 0.0, 0.0, mFix)), tablesOf(t), e0Mock(200));
    check(!r4.ok && !r4.warnings.empty() && r4.warnings.front().code == "PUMP_CURVE_NO_INTERSECTION",
          "curve (iv): a system curve above shutoff head refuses with PUMP_CURVE_NO_INTERSECTION first",
          r4.warnings.empty() ? "<none>" : r4.warnings.front().code);
    check(r4.error.has_value() && *r4.error == r4.warnings.front().message && r4.plateSolves == 40 &&
              r4.secondary.has_value() && r4.secondary->pumpCurveIterations == std::optional<int>(40),
          "curve (iv): the refusal keeps the last probe (secondary present, 40 solves)", "");
    // The other side: a flat curve above the system everywhere up to the bracket top (a 1 GPa
    // discharge datum keeps every probe above the pressure floor).
    const cryo::PlateLoopResult r5 = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(1e12, 0.0, 0.0, mFix), 1e9), tablesOf(t), e0Mock(200));
    check(!r5.ok && !r5.warnings.empty() && r5.warnings.front().code == "PUMP_CURVE_NO_INTERSECTION",
          "curve (iv'): a pump above the system at the bracket top refuses too",
          r5.warnings.empty() ? "<none>" : r5.warnings.front().code);
    // At the 200 kPa datum the same pump drives every high probe's manifold inlet below the
    // floor: those probes read as "too much flow" and the search ends on the floor refusal.
    const cryo::PlateLoopResult r6 = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(1e12, 0.0, 0.0, mFix)), tablesOf(t), e0Mock(200));
    // Whichever side of the floor boundary probe 40 lands on, it is NEVER an operating point:
    // below it the floor row leads (no residual), above it PUMP_CURVE_NO_INTERSECTION leads
    // (the residual guard — review finding 1).
    const bool floorLed = !r6.warnings.empty() && r6.warnings.front().code == "LOOP_PRESSURE_BELOW_FLOOR" &&
                          r6.secondary.has_value() && !r6.secondary->pumpCurveResidual.has_value();
    const bool guardLed = !r6.warnings.empty() &&
                          r6.warnings.front().code == "PUMP_CURVE_NO_INTERSECTION" &&
                          r6.warnings.front().message.find("pressure floor") != std::string::npos;
    check(!r6.ok && (floorLed || guardLed) && r6.secondary.has_value() &&
              r6.secondary->pumpCurveIterations == std::optional<int>(40),
          "curve (iv''): an infeasible head refuses at the floor boundary, never an operating point",
          r6.warnings.empty() ? "<none>" : r6.warnings.front().code);
    // The floor-boundary residual guard pinned directly (swarm review (3)/(6)): no return line and
    // no manifold ΔP, at a 210 kPa datum whose deterministic 40th probe lands just UNDER the
    // floor boundary — it passes every post-solve check (all states positive), so only the
    // residual guard stands between it and a false ok. (At the 200 kPa datum above, probe 40
    // lands on the floored side and the floor row leads instead.)
    cryo::PlateLoopSpec noRet = curveLoopSpec(t, curvePump(1e12, 0.0, 0.0, mFix), 2.1e5);
    noRet.secondary->lines->ret.reset();
    const cryo::PlateLoopResult r7 = cc::runPlateLoopWith(noRet, tablesOf(t), e0Mock(200));
    check(!r7.ok && !r7.warnings.empty() &&
              r7.warnings.front().code == "PUMP_CURVE_NO_INTERSECTION" &&
              r7.warnings.front().message.find("pressure floor") != std::string::npos &&
              r7.error.has_value() && *r7.error == r7.warnings.front().message &&
              countCode(r7.warnings, "LOOP_PRESSURE_BELOW_FLOOR") == 0 && r7.secondary.has_value() &&
              r7.secondary->pumpCurveResidual.has_value() &&
              *r7.secondary->pumpCurveResidual > 1e-6 * *r7.secondary->pumpCurveDP &&
              r7.secondary->pumpCurveIterations == std::optional<int>(40) &&
              r7.secondary->supply.pressure > 0,
          "curve (iv'''): the residual guard refuses a probe just under the floor boundary",
          r7.warnings.empty() ? "<ok, no warning>"
                              : r7.warnings.front().code + " " + r7.warnings.front().message);
  }

  // A LINEAR curve (a2 = 0, runout a0/−a1) with a near-zero quadratic term: the stable runout
  // form keeps the bracket finite (review finding 4) and the curves meet.
  for (const double a2lin : {0.0, -1e-20}) {
    const double a1 = -(a0 - dpFix) / mFix;
    const cryo::PlateLoopResult rl = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(a0, a1, a2lin, 0.08)), tablesOf(t), e0Mock(200));
    check(rl.ok && rl.secondary.has_value() && rl.secondary->pumpCurveResidual.has_value() &&
              std::fabs(*rl.secondary->pumpCurveResidual) <= 1e-9 * *rl.secondary->pumpCurveDP &&
              std::isfinite(rl.secondary->mdot),
          "curve: a linear pump curve (a2 = " + f17(a2lin) + ") meets the system", rl.error.value_or(""));
  }

  // The evaporatorUA sink under a curve pump: every probe is a full closure; the curves meet.
  {
    cryo::PlateLoopSpec ua = curveLoopSpec(t, curvePump(a0, 0.0, a2, 0.08));
    ua.secondary->sink.kind = cryo::SinkKind::EvaporatorUA;
    ua.secondary->sink.supplyT.reset();
    ua.secondary->sink.UA = 400.0;
    ua.secondary->sink.Tsat = 300.0;
    const cryo::PlateLoopResult ru = cc::runPlateLoopWith(ua, tablesOf(t), e0Mock(200));
    check(ru.ok && ru.secondary.has_value() && ru.secondary->closureConverged &&
              ru.secondary->pumpCurveIterations == std::optional<int>(40) &&
              std::fabs(*ru.secondary->pumpCurveResidual) <= 1e-9 * *ru.secondary->pumpCurveDP &&
              ru.plateSolves >= 40,
          "curve: an evaporatorUA sink under the curve pump converges at the operating point",
          ru.error.value_or(""));
  }

  // A probe that FAILS ends the search with its own shape and the curve fields of that probe.
  {
    int calls = 0;
    const cc::PlateLoopStationEvaluator failing = [&calls](const cryo::PlateSimInput&,
                                                          const cryo::PlateLoopTables&) {
      ++calls;
      cryo::PlateSimResult res;
      res.ok = calls < 3;
      res.totalPower = 200;
      if (!res.ok) res.error = "boom";
      return res;
    };
    const cryo::PlateLoopResult rf = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(a0, 0.0, a2, 0.08)), tablesOf(t), failing);
    check(!rf.ok && rf.plateSolves == 3 && rf.secondary.has_value() &&
              rf.secondary->pumpCurveIterations == std::optional<int>(3) &&
              rf.secondary->pumpCurveDP.has_value() && !rf.secondary->pumpCurveResidual.has_value(),
          "curve: a failed probe ends the search (3 probes, curve fields kept, no residual)",
          std::to_string(rf.plateSolves));
  }

  // Two branches: the warm-started split still meets the curve.
  {
    const cryo::PlateLoopResult r2 = cc::runPlateLoopWith(
        curveLoopSpec(t, curvePump(a0, 0.0, a2, 0.08), 2e5, 2), tablesOf(t), e0Mock(200));
    check(r2.ok && r2.secondary.has_value() && r2.secondary->pumpCurveDP.has_value() &&
              std::fabs(*r2.secondary->pumpCurveResidual) <= 1e-9 * *r2.secondary->pumpCurveDP,
          "curve: two branches (warm-started split) meet the curve", r2.error.value_or(""));
  }

  // The absolute-pressure floor (the M4 guard): drops above the discharge datum refuse.
  {
    const cryo::PlateLoopResult ref =
        cc::runPlateLoopWith(curveLoopSpec(t, fixedPump(0.3)), tablesOf(t), e0Mock(200));
    check(ref.ok && ref.secondary.has_value(), "pressure floor: the 0.3 kg/s reference runs", "");
    if (!ref.secondary.has_value()) return;
    const double dSup = ref.secondary->lineDrops.supply;
    const double dRet = ref.secondary->lineDrops.ret;
    // Post-solve: the manifold inlet stays positive, the return goes negative.
    const cryo::PlateLoopResult p = cc::runPlateLoopWith(
        curveLoopSpec(t, fixedPump(0.3), dSup + 0.5 * dRet), tablesOf(t), e0Mock(200));
    check(!p.ok && countCode(p.warnings, "LOOP_PRESSURE_BELOW_FLOOR") == 1 && p.secondary.has_value() &&
              p.secondary->ret.pressure < 0 && p.secondary->supply.pressure > 0 &&
              p.secondary->closureConverged && p.plateSolves == 1,
          "pressure floor: a negative return pressure refuses post-solve (converged, then refused)",
          p.secondary.has_value() ? f17(p.secondary->ret.pressure) : "<no secondary>");
    check(p.error.has_value() && *p.error == p.warnings.back().message,
          "pressure floor: error names the floor row", p.error.value_or(""));
    // Pre-manifold: the supply line alone crosses the floor — refused before any solve, the
    // supply side kept (the shipped lane's own inlet refusal never surfaces).
    const cryo::PlateLoopResult q = cc::runPlateLoopWith(
        curveLoopSpec(t, fixedPump(0.3), 0.5 * dSup), tablesOf(t), e0Mock(200));
    check(!q.ok && q.plateSolves == 0 && !q.warnings.empty() &&
              q.warnings.front().code == "LOOP_PRESSURE_BELOW_FLOOR" &&
              countCode(q.warnings, "LOOP_SPEC_INVALID") == 0 && q.secondary.has_value() &&
              q.secondary->supply.pressure < 0 && !q.secondary->closureConverged,
          "pressure floor: a manifold inlet below the floor refuses before the manifold",
          q.warnings.empty() ? "<none>" : q.warnings.front().code);
    check(countCode(fixed.warnings, "LOOP_PRESSURE_BELOW_FLOOR") == 0,
          "pressure floor: a positive-pressure loop carries no floor row", "");
    // Swarm review (1): a station whose channel march clamped its pressure (every loop state
    // still positive) refuses too — on a FIXED-flow pump.
    const cc::PlateLoopStationEvaluator floored = [](const cryo::PlateSimInput&,
                                                     const cryo::PlateLoopTables&) {
      cryo::PlateSimResult res;
      res.ok = true;
      res.totalPower = 200;
      res.warnings.push_back({"CHANNEL_MARCH_PRESSURE_FLOOR", cryo::WarningSeverity::Critical,
                              "Channel 0: the pressure march hit its numerical floor"});
      return res;
    };
    const cryo::PlateLoopResult mf =
        cc::runPlateLoopWith(curveLoopSpec(t, fixedPump(0.1)), tablesOf(t), floored);
    check(!mf.ok && countCode(mf.warnings, "LOOP_PRESSURE_BELOW_FLOOR") == 1 &&
              mf.secondary.has_value() && mf.secondary->ret.pressure > 0 &&
              mf.error.value_or("").find("channel pressure march hit its numerical floor") !=
                  std::string::npos,
          "pressure floor: a march-floored station refuses on a fixed-flow pump (states positive)",
          mf.error.value_or("<no error>"));
  }
}

// --------------------------------------------------------------------------------------------
// (n) E15 swarm review (12) — the kickoff's M0 acceptance (ix): a second IN-PROCESS INCOMP
//     single-phase run is bit-identical. INCOMP::MEG-30% built by buildCoolantTable on REAL
//     CoolProp, the sample plate's single-phase channels solved twice, the table REBUILT between
//     the runs (any state cached across builds or solves would perturb the second field).
// --------------------------------------------------------------------------------------------
void gateIncompInProcessRerun(cryo::PropsAPI& props) {
  const cryo::CoolantFluidSpec meg = incomp("MEG", 0.3);
  const auto solveOnce = [&](cryo::PlateSimResult& out) -> bool {
    const cryo::CoolantTableBuild b = cryo::buildCoolantTable(props, meg, 2e5, 293.15, 313.15);
    if (!b.table.has_value()) return false;
    cryo::PlateSimInput in = channelsStationInput(200);
    in.channels->refrigerant = cryo::coolantFluidName(meg);
    in.channels->inletTemperature = 293.15;
    in.channels->inletEnthalpy = b.table->h.front();
    in.channels->inletPressure = 2e5;
    out = cp::simulatePlate(in, std::nullopt, nullptr, {}, b.table);
    return true;
  };
  cryo::PlateSimResult a;
  cryo::PlateSimResult b;
  check(solveOnce(a) && solveOnce(b), "INCOMP rerun: both MEG-30% tables built", "");
  check(a.ok && b.ok && a.channels.has_value() && b.channels.has_value(),
        "INCOMP rerun: both single-phase channel solves ok", a.error.value_or(""));
  if (!a.channels.has_value() || !b.channels.has_value()) return;
  check(ct::bitEqualF32(a.T, b.T) && a.Tmax == b.Tmax && a.iterations == b.iterations,
        "INCOMP rerun: the temperature field is bitEqualF32 in-process", f17(a.Tmax));
  check(a.channels->duty == b.channels->duty &&
            a.channels->mixedExitTemperature == b.channels->mixedExitTemperature &&
            sameWarningsVerbatim(a.warnings, b.warnings),
        "INCOMP rerun: duty, mixedExitTemperature and the warnings are identical", "");
  std::printf("[secondary-loop] INCOMP rerun Tmax=%s duty=%s\n", f17(a.Tmax).c_str(),
              f17(a.channels->duty).c_str());
}

int main() {
  // (a)-(h): the synthetic table; (a) solves the real sample plate on the CPU engine.
  gateDegenerateIdentity();
  gateSeriesRiseWithLines();
  gateLineDpAgainstShippedAndHand();
  gateInventory();
  gateCancelAndFailureShapes();
  gateRefusals();
  gateBelowFloorAndTwoBranches();
  gatePumpAndAmbient();
  // (k): E15/M2 — the evaporatorUA sink and the closure (the real plate for the UA → ∞ limit).
  gateEvaporatorUA();
  // (l): E15/M3 — the fromCycle sink on an injected analytic cycle.
  gateFromCycleSynthetic();
  // (m): E15/M4 — the pump curve, pump heat, the pressure floor.
  gatePumpCurve();

  // (i)-(j): REAL CoolProp tables; (l) real: the R404A demo chiller.
  const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  gateFreezeGuardMeg(*props);
  gateLaminarDisclosure(*props);
  gateFromCycleReal(*props);
  // (n): swarm review (12) — the INCOMP in-process rerun.
  gateIncompInProcessRerun(*props);
  return exitCode();
}
