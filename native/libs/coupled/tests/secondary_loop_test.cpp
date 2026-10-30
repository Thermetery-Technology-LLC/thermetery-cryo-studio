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
#include <vector>

#include "cryo/coolant_table.hpp"   // buildCoolantTable, liquidTableKnotHash
#include "cryo/coupled/plate_loop.hpp"
#include "cryo/cycle/lineLoss.hpp"  // singlePhaseDP (the recomputation in (c))
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/sample.hpp"    // generateSamplePlate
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
    spec.secondary->pump->kind = cryo::PumpKind::Curve;
    checkRefusal("pump curve (M4)", spec, tablesOf(t), "LOOP_SPEC_INVALID");
  }
  {
    cryo::PlateLoopSpec spec = base();
    spec.secondary->pump->heatToFluid = true;
    checkRefusal("pump heat (M4)", spec, tablesOf(t), "LOOP_SPEC_INVALID");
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
  const double ledger = r.totalDuty + qGains;  // W_pump,fluid = 0 until M4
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

}  // namespace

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

  // (i)-(j): REAL CoolProp tables.
  const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  gateFreezeGuardMeg(*props);
  gateLaminarDisclosure(*props);
  return exitCode();
}
