// ============================================================================================
// secondary_loop.cpp — E15/M1 (D-E15-5/6/7/8/9/13): the secondary coolant loop closure driver.
// See cryo/coupled/plate_loop.hpp (runSecondaryLoop / runSecondaryLoopWith).
//
// Topology (D-E15-5): sink → pump → supply line → manifold → return line → sink. The manifold is
// the SHIPPED loop of plates (plate_loop.cpp's orchestration, reached through runPlateLoopWith on
// an inner spec whose `secondary` is reset — the wrapper owns nothing of the march, the split or
// the station bookkeeping, so every cancel / failure / warning shape is inherited verbatim).
//
// States (CoolantState throughout, the carried-state idiom):
//   chillerOut : the sink outlet = pump suction. T = the setpoint VERBATIM (D-E13-20(e) carried),
//                h = inlet.enthalpy (the prep resolved it at the setpoint off the table's low
//                knot — ONE resolution site), P = P_pump − pumpDP (filled after the evaluation).
//   supply     : after the pump + supply line = the manifold inlet handed to station 1.
//   mixedExit  : the shipped manifold outlet.
//   ret        : after the return line = the sink inlet.
// Pressure datum: the authored inlet.pressure is the pump DISCHARGE (D-E15-5; a fixed-flow pump
// authors no pressure of its own). The sink's ΔP is not modelled (0).
//
// Closure (D-E15-9): the unknown is the return state; the setpoint sink's supply state does not
// depend on it, so the fixed point is reached by construction after ONE manifold evaluation and
// closureIterations == 1 is a pin, not a tolerance exit. The damped Picard + secant machinery
// lands with the evaporatorUA sink (M2); nothing here iterates.
//
// Determinism: pure function of (spec, tables, evaluator); every reduction in array-index order;
// no rand/chrono/threads (coupled::determinism_guard globs this TU). The freeze guard and the
// laminar disclosure are the only emitters this TU owns; manifold LOOP_* rows come first, in the
// order the shipped lane produced them, then this TU's rows.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "cryo/coolant_table.hpp"  // liquidTableKnotHash (header-only, CoolProp-free)
#include "cryo/coupled/plate_loop.hpp"
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp
#include "cryo/plate/simulate.hpp"                          // simulatePlate
#include "secondary_lines.hpp"

namespace cryo::coupled {

namespace {

constexpr cryo::WarningSeverity kInfo = cryo::WarningSeverity::Info;
constexpr cryo::WarningSeverity kWarn = cryo::WarningSeverity::Warning;
constexpr cryo::WarningSeverity kCrit = cryo::WarningSeverity::Critical;

/// D-E15-3: the freeze-margin advisory band, K.
constexpr double kFreezeMarginK = 5.0;

cryo::SimWarning W(const char* code, cryo::WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}

std::string f(const char* fmt, double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), fmt, v);
  return std::string(buf);
}

bool finitePositive(double v) { return std::isfinite(v) && v > 0; }

std::string hashHex(std::uint64_t h) {
  char hex[32];
  std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(h));
  return std::string(hex);
}

/// Validation (no solve). Every critical row refuses the whole loop; `mdot` is the resolved
/// pump mass flow when the spec is admissible.
std::vector<cryo::SimWarning> validateSecondary(const cryo::PlateLoopSpec& spec,
                                                const cryo::PlateLoopTables& tables,
                                                double& mdot) {
  std::vector<cryo::SimWarning> rows;
  const cryo::SecondaryLoopSpec& sec = *spec.secondary;
  const cryo::PlateLoopInlet& in = spec.inlet;

  if (in.phase != cryo::LoopPhase::SinglePhase) {
    rows.push_back(W("SECONDARY_LOOP_SINGLE_PHASE_ONLY", kCrit,
                     "a secondary coolant loop is single-phase only — pumped two-phase loops are a "
                     "recorded non-goal (D-E15-18)"));
    return rows;
  }
  if (!tables.liquid.has_value() || tables.liquid->T.empty() || tables.liquid->h.empty()) {
    rows.push_back(W("LOOP_TABLE_MISSING", kCrit,
                     "secondary loop needs a liquid property table for '" + in.fluid + "'"));
    return rows;
  }
  if (!finitePositive(in.pressure)) {
    rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                     "secondary loop pump discharge pressure must be finite and positive (got " +
                         f("%.6g", in.pressure) + " Pa)"));
  }
  if (!std::isfinite(in.enthalpy)) {
    rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                     "secondary loop sink enthalpy must be finite (got " + f("%.6g", in.enthalpy) +
                         " J/kg)"));
  }

  // Sink (D-E15-7): setpoint at M1.
  switch (sec.sink.kind) {
    case cryo::SinkKind::Setpoint:
      if (!sec.sink.supplyT.has_value() || !std::isfinite(*sec.sink.supplyT) ||
          !(*sec.sink.supplyT > 0)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the setpoint sink needs a finite positive supplyT (K)"));
      } else if (in.temperature.has_value() && *in.temperature != *sec.sink.supplyT) {
        // ONE authority for the sink-side state: the prep resolves inlet.enthalpy at the
        // setpoint and copies the setpoint into inlet.temperature; a caller handing a different
        // temperature would pair h(T_a) with T_b silently.
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "secondary loop inlet.temperature (" + f("%.6g", *in.temperature) +
                             " K) must equal the sink setpoint (" + f("%.6g", *sec.sink.supplyT) +
                             " K) — the prep resolves the inlet enthalpy at the setpoint"));
      }
      break;
    case cryo::SinkKind::EvaporatorUA:
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "the evaporatorUA sink lands in E15/M2 — this build runs the setpoint sink"));
      break;
    case cryo::SinkKind::FromCycle:
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "the fromCycle sink lands in E15/M3 — this build runs the setpoint sink"));
      break;
  }

  // Pump (D-E15-8): fixed flow at M1; the curve and pump heat are M4.
  mdot = in.mdotTotal;
  if (sec.pump.has_value()) {
    const cryo::PumpSpec& p = *sec.pump;
    if (p.kind == cryo::PumpKind::Curve) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "the pump curve lands in E15/M4 — this build runs a fixed-flow pump"));
    }
    if (p.heatToFluid.value_or(false)) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "pump heat to the fluid (heatToFluid) lands in E15/M4 with the pump curve"));
    }
    if (p.efficiency.has_value() && !(std::isfinite(*p.efficiency) && *p.efficiency > 0 &&
                                      *p.efficiency <= 1)) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "pump efficiency must lie in (0, 1] (got " + f("%.6g", *p.efficiency) + ")"));
    }
    if (p.mdot.has_value() && p.volumeFlow.has_value()) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "a fixed-flow pump takes mdot OR volumeFlow, not both"));
    }
    if (p.mdot.has_value()) {
      if (!finitePositive(*p.mdot)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "pump mdot must be finite and positive (got " + f("%.6g", *p.mdot) +
                             " kg/s)"));
      } else {
        mdot = *p.mdot;
      }
    } else if (p.volumeFlow.has_value()) {
      if (!finitePositive(*p.volumeFlow)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "pump volumeFlow must be finite and positive (got " +
                             f("%.6g", *p.volumeFlow) + " m³/s)"));
      } else if (tables.liquid.has_value() && !tables.liquid->rho.empty()) {
        // Converted ONCE at the sink setpoint density = the table's low knot (the prep anchors
        // the table floor at the setpoint; D-E15-8 "at the SUPPLY density, once, at prep").
        mdot = *p.volumeFlow * tables.liquid->rho.front();
      }
    }
  }
  if (!finitePositive(mdot)) {
    rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                     "secondary loop mass flow must be finite and positive (got " +
                         f("%.6g", mdot) + " kg/s)"));
  }

  // Lines (D-E15-6).
  if (sec.lines.has_value()) {
    const auto checkLine = [&rows](const std::optional<cryo::SecondaryLineSpec>& l,
                                   const char* name) {
      if (!l.has_value()) return;
      const cryo::LineSpec& ls = l->line;
      const bool geomOk = std::isfinite(ls.length) && ls.length >= 0 &&
                          std::isfinite(ls.innerDiameter) && ls.innerDiameter > 0 &&
                          std::isfinite(ls.bendCount) && ls.bendCount >= 0;
      if (!geomOk) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         std::string(name) +
                             " line needs a finite length ≥ 0, a positive innerDiameter and a "
                             "bendCount ≥ 0"));
      }
      if (l->uaAmbient.has_value() &&
          (!std::isfinite(*l->uaAmbient) || *l->uaAmbient < 0 || !l->tAmbient.has_value() ||
           !std::isfinite(*l->tAmbient))) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         std::string(name) + " line: uaAmbient must be finite ≥ 0 with a finite "
                                             "tAmbient"));
      }
      if (ls.heatGain.has_value() && !std::isfinite(*ls.heatGain)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         std::string(name) + " line: heatGain must be finite"));
      }
    };
    checkLine(sec.lines->supply, "supply");
    checkLine(sec.lines->ret, "return");
  }

  // Freeze pre-check (D-E15-3): a setpoint at or below the fluid's freezing point refuses before
  // any solve — the coolant would be frozen in the chiller.
  if (rows.empty() && tables.liquid->freezeT.has_value() && sec.sink.supplyT.has_value() &&
      *sec.sink.supplyT <= *tables.liquid->freezeT) {
    rows.push_back(W(cryo::COOLANT_BELOW_FREEZE, kCrit,
                     "Coolant " + tables.liquid->fluid + ": the chiller setpoint " +
                         f("%.6f", *sec.sink.supplyT) +
                         " K is at or below the fluid's freezing point " +
                         f("%.6f", *tables.liquid->freezeT) + " K — the loop would be frozen."));
  }
  return rows;
}

double plateVolumeOf(const cryo::PlateLoopResult& m) {
  double v = 0;
  for (const cryo::PlateLoopBranchResult& b : m.branches) {
    for (const cryo::PlateLoopStationResult& st : b.stations) {
      if (!st.plate.channels.has_value()) continue;
      for (const cryo::ChannelResult& ch : st.plate.channels->channels) v += ch.volume;
    }
  }
  return v;
}

}  // namespace

cryo::PlateLoopResult runSecondaryLoopWith(const cryo::PlateLoopSpec& spec,
                                           const cryo::PlateLoopTables& tables,
                                           const PlateLoopStationEvaluator& evaluate,
                                           const PlateLoopProgressFn& onProgress,
                                           const PlateLoopCancelFn& shouldCancel) {
  cryo::PlateLoopResult r{};
  if (!spec.secondary.has_value()) {
    // Not a secondary spec: the shipped orchestration (the dispatch in plate_loop.cpp is the
    // production door; this arm only keeps the function total).
    return runPlateLoopWith(spec, tables, evaluate, onProgress, shouldCancel);
  }
  const cryo::SecondaryLoopSpec& sec = *spec.secondary;

  // 0. Validation — no solve; `secondary` stays ABSENT on a refusal (nothing was evaluated).
  double mdot = 0;
  std::vector<cryo::SimWarning> refusals = validateSecondary(spec, tables, mdot);
  if (!refusals.empty()) {
    r.warnings = std::move(refusals);
    r.ok = false;
    r.error = r.warnings.front().message;
    r.plateSolves = 0;
    return r;
  }
  const cryo::LiquidPropTable& table = *tables.liquid;
  const double tSet = *sec.sink.supplyT;
  const double pPump = spec.inlet.pressure;

  // 1. Sink outlet = pump suction: the setpoint VERBATIM, the prep-resolved enthalpy.
  cryo::SecondaryLoopResult s{};
  s.mdot = mdot;
  s.pumpDischargeP = pPump;
  s.chillerOut.pressure = pPump;  // the pump rise is booked once pumpDP is known (step 5)
  s.chillerOut.enthalpy = spec.inlet.enthalpy;
  s.chillerOut.temperature = tSet;

  // 2. Supply line: pump discharge → manifold inlet.
  const std::optional<cryo::SecondaryLineSpec> noLine;
  const detail::SecondaryLineEval sup = detail::evaluateSecondaryLine(
      sec.lines.has_value() ? sec.lines->supply : noLine, mdot, s.chillerOut, table);
  s.supply = sup.outlet;
  s.lineDrops.supply = sup.dP;
  s.lineHeatGain.supply = sup.heatGain;
  s.lineMeanTemperature.supply = sup.meanT;
  s.reynolds.supply = sup.reynolds;
  s.laminar.supply = sup.laminar;

  // 3. The manifold: the shipped loop on an inner spec — `secondary` reset, the derived inlet.
  cryo::PlateLoopSpec inner = spec;
  inner.secondary.reset();
  inner.inlet.phase = cryo::LoopPhase::SinglePhase;
  inner.inlet.mdotTotal = mdot;
  inner.inlet.pressure = s.supply.pressure;
  inner.inlet.enthalpy = s.supply.enthalpy;
  inner.inlet.temperature = s.supply.temperature;
  inner.inlet.quality.reset();
  cryo::PlateLoopResult m = runPlateLoopWith(inner, tables, evaluate, onProgress, shouldCancel);
  s.closureIterations = 1;

  // The result IS the manifold result (branches, split bookkeeping, mixedExit, totalDuty, the
  // LOOP_* rows, plateSolves, cancelled / error) with the secondary block post-assigned.
  r = std::move(m);
  s.tableHash = hashHex(cryo::liquidTableKnotHash(table));
  if (!r.ok && !r.cancelled && r.plateSolves == 0) {
    // The INNER validation refused (duplicate station id, empty branch, an unsupported station):
    // no solve ran, so the block stays ABSENT exactly as for the driver's own refusals.
    return r;
  }
  if (!r.ok) {
    // Cancelled or failed manifold: the supply side is what was computed; nothing downstream.
    s.closureConverged = false;
    r.secondary = std::move(s);
    return r;
  }

  // 4. Return line: manifold outlet → sink inlet.
  const detail::SecondaryLineEval ret = detail::evaluateSecondaryLine(
      sec.lines.has_value() ? sec.lines->ret : noLine, mdot, r.mixedExit, table);
  s.ret = ret.outlet;
  s.lineDrops.ret = ret.dP;
  s.lineHeatGain.ret = ret.heatGain;
  s.lineMeanTemperature.ret = ret.meanT;
  s.reynolds.ret = ret.reynolds;
  s.laminar.ret = ret.laminar;

  // 5. The pump closes the pressure ledger; the sink closes the energy ledger.
  s.pumpDP = s.lineDrops.supply + r.dPCommon + s.lineDrops.ret;
  // The sink's own ΔP is 0 EXACTLY, so the pump suction IS the return-line outlet pressure (the
  // left-associated chain the states carried) — never a re-summed value an ulp away from it.
  s.chillerOut.pressure = s.ret.pressure;
  s.sinkDuty = mdot * (s.ret.enthalpy - s.chillerOut.enthalpy);
  {
    cryo::plate::LiquidInterp interp(table);
    const double rhoPump = interp.atT(s.chillerOut.temperature).rho;
    s.pumpHydraulicW = rhoPump > 0 ? mdot * s.pumpDP / rhoPump : 0.0;
    const double eta = sec.pump.has_value() ? sec.pump->efficiency.value_or(1.0) : 1.0;
    s.pumpShaftW = s.pumpHydraulicW / eta;
  }

  // 6. Inventory (D-E15-6/13): line masses at each line's mean state, the plate's channel volume
  //    at the manifold mean state ((T_sup + T_mixedExit)/2).
  s.inventory.lineVolume = sup.volume + ret.volume;
  s.inventory.plateVolume = plateVolumeOf(r);
  {
    cryo::plate::LiquidInterp interp(table);
    const double tPlate = 0.5 * (s.supply.temperature + r.mixedExit.temperature);
    const double rhoPlate = interp.atT(tPlate).rho;
    s.inventory.totalMass = sup.mass + ret.mass + rhoPlate * s.inventory.plateVolume;
  }

  // 7. Disclosures: laminar lines, then the freeze guard over every loop state.
  if (s.laminar.supply) {
    r.warnings.push_back(W("LINE_LAMINAR", kInfo,
                           "supply line: Re = " + f("%.4g", s.reynolds.supply) +
                               " < 2300 — laminar flow; the Darcy friction factor follows the "
                               "Churchill laminar branch"));
  }
  if (s.laminar.ret) {
    r.warnings.push_back(W("LINE_LAMINAR", kInfo,
                           "return line: Re = " + f("%.4g", s.reynolds.ret) +
                               " < 2300 — laminar flow; the Darcy friction factor follows the "
                               "Churchill laminar branch"));
  }
  // Line-state clamps are disclosed like station clamps (the inner lane's own row is kept; a
  // second LOOP_TABLE_RANGE is never pushed).
  if (s.supply.clamped || s.ret.clamped) {
    bool present = false;
    for (const cryo::SimWarning& w : r.warnings) present = present || w.code == "LOOP_TABLE_RANGE";
    if (!present) {
      r.warnings.push_back(W("LOOP_TABLE_RANGE", kWarn,
                             "a property-table clamp fired while resolving a coolant line state "
                             "— the loop left the table band"));
    }
  }
  if (table.freezeT.has_value()) {
    // A state BELOW the table floor (a line losing heat to a colder ambient, a negative
    // authored gain) carries a T clamped at the floor; the freeze guard must see where the
    // enthalpy actually sits, so the floor is extrapolated linearly with the floor-knot cp.
    const auto floorT = [&table](const cryo::CoolantState& st) {
      if (st.enthalpy < table.h.front() && table.cp.front() > 0) {
        return table.T.front() + (st.enthalpy - table.h.front()) / table.cp.front();
      }
      return st.temperature;
    };
    double minT = std::min({floorT(s.chillerOut), floorT(s.supply), floorT(r.mixedExit),
                            floorT(s.ret)});
    for (const cryo::PlateLoopBranchResult& b : r.branches) {
      for (const cryo::PlateLoopStationResult& st : b.stations) {
        minT = std::min({minT, floorT(st.inlet), floorT(st.outlet)});
      }
    }
    s.freezeT = *table.freezeT;
    s.freezeMarginK = minT - *table.freezeT;
    if (*s.freezeMarginK <= 0) {
      r.warnings.push_back(W(cryo::COOLANT_BELOW_FREEZE, kCrit,
                             "Coolant " + table.fluid + ": the coldest loop state " +
                                 f("%.6f", minT) + " K is at or below the fluid's freezing point " +
                                 f("%.6f", *table.freezeT) + " K — the loop would be frozen."));
      r.ok = false;
      r.error = r.warnings.back().message;
    } else if (*s.freezeMarginK < kFreezeMarginK) {
      r.warnings.push_back(W(cryo::COOLANT_FREEZE_MARGIN, kWarn,
                             "Coolant " + table.fluid + ": the coldest loop state " +
                                 f("%.6f", minT) + " K sits only " + f("%.3f", *s.freezeMarginK) +
                                 " K above the fluid's freezing point " +
                                 f("%.6f", *table.freezeT) + " K (advisory band 5 K)"));
    }
  }

  // The fixed point IS reached (one evaluation); a post-solve freeze refusal keeps
  // closureConverged true and ok false — "converged, then refused on the freeze guard".
  s.closureConverged = true;
  r.secondary = std::move(s);
  return r;
}

cryo::PlateLoopResult runSecondaryLoop(const cryo::PlateLoopSpec& spec,
                                       const cryo::PlateLoopTables& tables,
                                       cryo::conduction::ConductionBackend* backend,
                                       const PlateLoopProgressFn& onProgress,
                                       const PlateLoopCancelFn& shouldCancel) {
  const PlateLoopStationEvaluator evaluate =
      [backend](const cryo::PlateSimInput& stationInput, const cryo::PlateLoopTables& t) {
        return cryo::plate::simulatePlate(stationInput, t.sat, backend, {}, t.liquid);
      };
  return runSecondaryLoopWith(spec, tables, evaluate, onProgress, shouldCancel);
}

}  // namespace cryo::coupled
