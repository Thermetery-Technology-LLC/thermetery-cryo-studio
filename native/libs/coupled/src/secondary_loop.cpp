// ============================================================================================
// secondary_loop.cpp — E15/M1+M2+M3 (D-E15-5/6/7/8/9/10/13): the secondary coolant loop closure driver.
// See cryo/coupled/plate_loop.hpp (runSecondaryLoop / runSecondaryLoopWith).
//
// Topology (D-E15-5): sink → pump → supply line → manifold → return line → sink. The manifold is
// the SHIPPED loop of plates (plate_loop.cpp's orchestration, reached through runPlateLoopWith on
// an inner spec whose `secondary` is reset — the wrapper owns nothing of the march, the split or
// the station bookkeeping, so every cancel / failure / warning shape is inherited verbatim).
//
// States (CoolantState throughout, the carried-state idiom):
//   chillerOut : the sink outlet = pump suction. Setpoint sink: T = the setpoint VERBATIM
//                (D-E13-20(e) carried), h = inlet.enthalpy (the prep resolved it at the setpoint
//                off the table's low knot — ONE resolution site). evaporatorUA sink (M2): h =
//                h_ret − Q_sink/ṁ, T from the table (T = Tsat verbatim when h lands on the anchor).
//                P = P_pump − pumpDP (filled after the evaluation).
//   supply     : after the pump + supply line = the manifold inlet handed to station 1.
//   mixedExit  : the shipped manifold outlet.
//   ret        : after the return line = the sink inlet.
// Pressure datum: the authored inlet.pressure is the pump DISCHARGE (D-E15-5; a fixed-flow pump
// authors no pressure of its own). The sink's ΔP is not modelled (0).
//
// Closure (D-E15-9): the unknown is the return state. Setpoint sink: the supply state does not
// depend on it, so the fixed point is reached by construction after ONE evaluation of
// evaluateLoopOnce and closureIterations == 1 is a pin, not a tolerance exit — that path is
// textually the M1 arithmetic in the M1 order (the committed setpoint fixture's byte gate).
// evaporatorUA sink (M2, D-E15-7(b)): Q_sink = hxHeatFlow(UA, C, T_ret − T_sat) with
// C = ṁ·c̄p, c̄p = (h_ret − h(T_sat))/(T_ret − T_sat) the secant mean over the sink's maximal span
// (the prep anchors the table floor at T_sat, so h(T_sat) IS inlet.enthalpy — the same ONE
// resolution site). The fixed point h_ret = F(h_ret) is found in ENTHALPY (the map is affine on a
// constant-cp fluid, so the secant is exact after two points): the first evaluation at the
// estimate h_sat + Q_authored/(ε ṁ), the second a damped Picard step (ω = 0.7), then a secant step
// whenever two iterates exist and it lands inside the table band, with ω halved on a growing
// residual (the SAFEGUARD_OMEGA pattern); cap 20 (fixed), exit when |T_ret' − T_ret| < 1 µK (the
// kickoff's 1 mK, tightened — see kClosureTolK) AND the sink duty moved by less than 0.1 % —
// permitted because nothing differentiates through this loop (ARCHITECTURE-v2 §8). A cap hit
// returns the BEST iterate (smallest residual) with
// LOOP_CLOSURE_NOT_CONVERGED{warn}, the outerNotConverged precedent; closureIterations counts the
// manifold evaluations RUN and plateSolves sums over them (the honest cost statement).
//
// Pump (E15/M4, D-E15-8): a fixed-flow pump runs ONE closure at its ṁ (closeLoopAt — the M1–M3
// body, byte-for-byte their arithmetic). A curve pump runs EXACTLY 40 closures, a bisection on
// ln ṁ over ΔP_pump(ṁ) − ΔP_sys(ṁ) in [seed/64, min(seed·64, runout)], the split warm-started
// from the previous probe; the reported result IS the 40th probe. `heatToFluid` (curve only)
// raises h after the pump by W_shaft/ṁ with W_shaft off the CURVE head (known before the pass).
// Pressure floor: a manifold inlet at or below 0 Pa refuses before the manifold; any other loop
// state there refuses post-solve (LOOP_PRESSURE_BELOW_FLOOR{crit}).
//
// Determinism: pure function of (spec, tables, evaluator); every reduction in array-index order;
// no rand/chrono/threads (coupled::determinism_guard globs this TU). The freeze guard, the
// laminar disclosure and the closure row are the only emitters this TU owns; manifold LOOP_* rows
// come first, in the order the shipped lane produced them, then this TU's rows.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "cryo/coolant_table.hpp"  // liquidTableKnotHash (header-only, CoolProp-free)
#include "cryo/coupled/plate_loop.hpp"  // + cycle_sink.hpp (E15/M3: CycleSinkEvaluator)
#include "cryo/cycle/hx.hpp"                                 // hxHeatFlow (the shipped ε-NTU)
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

/// D-E15-9: the closure constants — FIXED, never adaptive.
constexpr int kClosureCap = 20;            ///< manifold evaluations, hard cap
/// |T_ret' − T_ret| exit, K. The kickoff's D-E15-9 figure is 1 mK; it is TIGHTENED to 1 µK here
/// (recorded deviation, E15/M2): the damped Picard step alone leaves a ~0.7 mK residual on the
/// demo, which puts the reported sink law 3e-4 off the energy ledger (acceptance (i) asks for
/// 1e-9), while the secant step that follows lands at round-off (8.5e-14 K realized) for ONE
/// more manifold evaluation. Still a fixed, data-deterministic constant.
constexpr double kClosureTolK = 1e-6;
constexpr double kClosureDutyTolRel = 1e-3; ///< AND the sink duty moved by < 0.1 %
constexpr double kPicardOmega = 0.7;       ///< the damped Picard weight
constexpr double kOmegaHalving = 0.5;      ///< the safeguard: ω halves on a growing residual

/// E15/M4 (D-E15-8): the pump-curve operating point — FIXED, never adaptive.
constexpr int kPumpBisectionIterations = 40;  ///< probes, exactly (the ARCHITECTURE-v2 §8 rule)
/// The bracket on ln ṁ: [seed / K, min(seed · K, runout)] — ±1.8 decades about the seed; 40
/// halvings of ln(K²) = 8.3 leave the reported probe within 7.6e-12 of the root in ln ṁ.
constexpr double kPumpBracketFactor = 64.0;
/// A GUARD, not the acceptance tier: the 40th probe of a genuine crossing sits ~1e-11 rel off
/// (realized). Applied ONLY when the search saw a pressure-floor probe (the one spurious sign
/// source): a B > 1 split exits on its spreadTol, so a genuine crossing may sit a split step off.
constexpr double kPumpResidualTolRel = 1e-6;
/// The absolute-pressure floor, Pa (no vapour-pressure column on the table; see finishLoop).
constexpr double kPressureFloorPa = 0.0;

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

/// The sink-side anchor temperature: the setpoint, or the evaporator saturation temperature.
std::optional<double> sinkAnchorT(const cryo::SinkSpec& sink) {
  return sink.kind == cryo::SinkKind::EvaporatorUA ? sink.Tsat : sink.supplyT;
}

/// Σ authored station power (rects + bodies, finite positives) + the SIGNED authored line gains
/// (a line that loses heat lowers the load the sink must reject; review finding 4), floored at
/// 0 — the load the sink must reject before a solve has said otherwise (the ambient-UA terms are
/// not known before the states exist; a load this estimate cannot see is caught by the closure's
/// in-band exit test, never declared converged).
double authoredLoad(const cryo::PlateLoopSpec& spec) {
  double q = 0;
  for (const cryo::PlateLoopBranchSpec& branch : spec.branches) {
    for (const cryo::PlateLoopStationSpec& station : branch.stations) {
      for (const cryo::HeatSourceRect& s : station.input.load.sources) {
        if (std::isfinite(s.power) && s.power > 0) q += s.power;
      }
      for (const cryo::SourceBodySpec& b : station.input.sourceBodies) {
        if (std::isfinite(b.power) && b.power > 0) q += b.power;
      }
    }
  }
  if (spec.secondary.has_value() && spec.secondary->lines.has_value()) {
    const cryo::SecondaryLinesSpec& ln = *spec.secondary->lines;
    const auto gain = [](const std::optional<cryo::SecondaryLineSpec>& l) {
      if (!l.has_value() || !l->line.heatGain.has_value()) return 0.0;
      const double g = *l->line.heatGain;
      return std::isfinite(g) ? g : 0.0;
    };
    q += gain(ln.supply);
    q += gain(ln.ret);
  }
  return std::max(0.0, q);
}

/// Validation (no solve). Every critical row refuses the whole loop; `mdot` is the resolved
/// pump mass flow when the spec is admissible. `hasCycleSink` (E15/M3): whether the door that
/// reached us carries a cycle evaluator — a fromCycle sink without one is refused here.
std::vector<cryo::SimWarning> validateSecondary(const cryo::PlateLoopSpec& spec,
                                                const cryo::PlateLoopTables& tables,
                                                double& mdot, bool hasCycleSink) {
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

  // Sink (D-E15-7): setpoint (M1) and evaporatorUA (M2).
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
      // The anchor is Tsat (the chiller outlet can never sit below it); UA ≥ 0 is a shape rule,
      // UA → 0 is a CAPABILITY refusal below (LOOP_SINK_INCAPABLE), never a runaway.
      if (!sec.sink.UA.has_value() || !std::isfinite(*sec.sink.UA) || *sec.sink.UA < 0) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the evaporatorUA sink needs a finite non-negative UA (W/K)"));
      }
      if (!sec.sink.Tsat.has_value() || !std::isfinite(*sec.sink.Tsat) ||
          !(*sec.sink.Tsat > 0)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the evaporatorUA sink needs a finite positive Tsat (K)"));
      } else if (in.temperature.has_value() && *in.temperature != *sec.sink.Tsat) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "secondary loop inlet.temperature (" + f("%.6g", *in.temperature) +
                             " K) must equal the evaporator saturation temperature Tsat (" +
                             f("%.6g", *sec.sink.Tsat) +
                             " K) — the prep resolves the inlet enthalpy at Tsat"));
      } else if (*sec.sink.Tsat < tables.liquid->T.front() ||
                 *sec.sink.Tsat > tables.liquid->T.back()) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the evaporator saturation temperature Tsat (" +
                             f("%.6g", *sec.sink.Tsat) + " K) lies outside the table span [" +
                             f("%.6g", tables.liquid->T.front()) + ", " +
                             f("%.6g", tables.liquid->T.back()) + "] K"));
      } else if (std::isfinite(in.enthalpy)) {
        // The anchor enthalpy IS h(Tsat) off this table (the prep's one resolution site): the
        // secant-mean C, the capability estimate and the outlet form all read it as such, so a
        // hand-built table that disagrees is refused rather than trusted (review finding 5).
        cryo::plate::LiquidInterp interp(*tables.liquid);
        const double hAnchor = interp.hAtT(*sec.sink.Tsat);
        if (std::fabs(hAnchor - in.enthalpy) > 1e-9 * std::max(1.0, std::fabs(hAnchor))) {
          rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                           "secondary loop inlet.enthalpy (" + f("%.9g", in.enthalpy) +
                               " J/kg) must be the table's h(Tsat) (" + f("%.9g", hAnchor) +
                               " J/kg) — the prep resolves the anchor enthalpy at Tsat"));
        }
      }
      break;
    case cryo::SinkKind::FromCycle:
      // E15/M3 (D-E15-7(c)): the Builder's thermal Evaporator is the sink; the cycle is re-solved
      // per iterate through the caller's evaluator. The table floor is the prep's anchor (an
      // estimate of the coupled evaporating temperature minus a margin — solver_thread.cpp);
      // the driver only asks that the anchor state be the table's own floor.
      if (!hasCycleSink) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the fromCycle sink needs a compiled cycle — this run door carries no "
                         "cycle evaluator (use runSecondaryLoop(spec, tables, cycleSpec, props))"));
      } else if (!in.temperature.has_value() || !std::isfinite(*in.temperature)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the fromCycle sink needs a finite anchor temperature (the prep's table "
                         "floor) in inlet.temperature"));
      } else if (*in.temperature != tables.liquid->T.front()) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "secondary loop inlet.temperature (" + f("%.6g", *in.temperature) +
                             " K) must be the table floor (" +
                             f("%.6g", tables.liquid->T.front()) +
                             " K) — the prep anchors the fromCycle table there"));
      } else if (std::isfinite(in.enthalpy) &&
                 std::fabs(tables.liquid->h.front() - in.enthalpy) >
                     1e-9 * std::max(1.0, std::fabs(tables.liquid->h.front()))) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "secondary loop inlet.enthalpy (" + f("%.9g", in.enthalpy) +
                             " J/kg) must be the table's floor enthalpy (" +
                             f("%.9g", tables.liquid->h.front()) + " J/kg)"));
      }
      break;
  }

  // Pump (D-E15-8): fixed flow (M1); the curve + pump heat (M4). A curve pump's mdot /
  // volumeFlow resolves exactly as the fixed flow does — it is the bisection's bracket SEED.
  mdot = in.mdotTotal;
  if (sec.pump.has_value()) {
    const cryo::PumpSpec& p = *sec.pump;
    if (p.kind == cryo::PumpKind::Curve) {
      const auto coef = [&p](const std::optional<double> cryo::PumpSpec::*m) {
        return (p.*m).value_or(0.0);
      };
      if (!p.a0.has_value() || !std::isfinite(*p.a0) || !(*p.a0 > 0)) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the pump curve needs a finite positive shutoff head a0 (Pa)"));
      }
      if (!std::isfinite(coef(&cryo::PumpSpec::a1)) || coef(&cryo::PumpSpec::a1) > 0 ||
          !std::isfinite(coef(&cryo::PumpSpec::a2)) || coef(&cryo::PumpSpec::a2) > 0) {
        rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                         "the pump curve needs finite a1 <= 0 and a2 <= 0 (a non-increasing "
                         "head curve; absent = 0)"));
      }
    } else if (p.heatToFluid.value_or(false)) {
      // Recorded deviation (E15/M4): the fixed-flow pump's head IS the system's ΔP, known only
      // after the pass; adding its heat would make the setpoint closure iterate.
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "pump heat to the fluid (heatToFluid) needs the pump curve — a fixed-flow "
                       "pump's head is known only after the pass"));
    }
    if (p.efficiency.has_value() && !(std::isfinite(*p.efficiency) && *p.efficiency > 0 &&
                                      *p.efficiency <= 1)) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "pump efficiency must lie in (0, 1] (got " + f("%.6g", *p.efficiency) + ")"));
    }
    if (p.mdot.has_value() && p.volumeFlow.has_value()) {
      rows.push_back(W("LOOP_SPEC_INVALID", kCrit,
                       "a pump takes mdot OR volumeFlow, not both"));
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
        // Converted ONCE at the table's low-knot density (D-E15-8 "once, at prep"): the prep's
        // anchor — the setpoint (setpoint sink), Tsat (evaporatorUA) or the estimated T_e − 5 K
        // floor (fromCycle, ~0.18 % denser than the converged suction on the MCA demo; recorded,
        // swarm review (7)). The exact pump-inlet density is a closure OUTPUT.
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

  // Freeze pre-check (D-E15-3): an anchor (setpoint / Tsat) at or below the fluid's freezing
  // point refuses before any solve — the coolant would be frozen in the chiller.
  const std::optional<double> anchor =
      sec.sink.kind == cryo::SinkKind::FromCycle ? in.temperature : sinkAnchorT(sec.sink);
  if (rows.empty() && tables.liquid->freezeT.has_value() && anchor.has_value() &&
      *anchor <= *tables.liquid->freezeT) {
    const char* what = sec.sink.kind == cryo::SinkKind::EvaporatorUA
                           ? ": the evaporator saturation temperature "
                       : sec.sink.kind == cryo::SinkKind::FromCycle
                           ? ": the evaporator anchor temperature "
                           : ": the chiller setpoint ";
    rows.push_back(W(cryo::COOLANT_BELOW_FREEZE, kCrit,
                     "Coolant " + tables.liquid->fluid + what + f("%.6f", *anchor) +
                         " K is at or below the fluid's freezing point " +
                         f("%.6f", *tables.liquid->freezeT) + " K — the loop would be frozen."));
  }

  // Capability pre-check (E15/M2, D-E15-7(b)): with the return at the table ceiling the sink
  // must still reject the authored load, and UA must give a positive effectiveness at all —
  // otherwise the fixed point sits outside the fluid's modelled band (UA → 0 ⇒ T_ret → ∞) and
  // the closure would only chase it to the cap. Refused HERE: no solve, `secondary` absent.
  if (rows.empty() && sec.sink.kind == cryo::SinkKind::EvaporatorUA) {
    const cryo::LiquidPropTable& t = *tables.liquid;
    const double tSat = *sec.sink.Tsat;
    const double ua = *sec.sink.UA;
    cryo::plate::LiquidInterp interp(t);
    const double cpSat = interp.atT(tSat).cp;
    const double cSat = mdot * cpSat;
    const double eps = cSat > 0 ? 1.0 - std::exp(-ua / cSat) : 0.0;
    const double qEst = authoredLoad(spec);
    const double spanTop = t.T.back() - tSat;
    const double cTop = spanTop > 0 ? mdot * (t.h.back() - in.enthalpy) / spanTop : cSat;
    const double qCap = cryo::cycle::hxHeatFlow(ua, cTop, spanTop);
    if (!(eps > 0) || qCap < qEst) {
      rows.push_back(W("LOOP_SINK_INCAPABLE", kCrit,
                       "evaporator-UA sink cannot hold the loop: with UA = " + f("%.6g", ua) +
                           " W/K (effectiveness " + f("%.4g", eps) + " at C = " +
                           f("%.6g", cSat) + " W/K) the sink rejects at most " +
                           f("%.6g", qCap) + " W with the return at the table ceiling " +
                           f("%.6g", t.T.back()) + " K, below the authored load " +
                           f("%.6g", qEst) + " W — raise UA or the flow, or lower the load"));
    }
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

/// ONE pass of the loop from a given sink outlet: pump discharge → supply line → the manifold
/// (the shipped loop on an inner spec — `secondary` reset, the derived inlet) → return line.
/// `ret` is evaluated IFF the manifold completed (`manifold.ok`).
struct LoopPass {
  detail::SecondaryLineEval sup;
  cryo::PlateLoopResult manifold;
  detail::SecondaryLineEval ret;
  bool supplyBelowFloor{false};  ///< E15/M4: the manifold inlet at / below the pressure floor
};

LoopPass evaluateLoopOnce(const cryo::PlateLoopSpec& spec, const cryo::PlateLoopTables& tables,
                          const PlateLoopStationEvaluator& evaluate,
                          const PlateLoopProgressFn& onProgress,
                          const PlateLoopCancelFn& shouldCancel, double mdot,
                          const cryo::CoolantState& pumpOut,
                          const std::optional<std::vector<double>>& splitWarm) {
  const cryo::SecondaryLoopSpec& sec = *spec.secondary;
  const cryo::LiquidPropTable& table = *tables.liquid;
  const std::optional<cryo::SecondaryLineSpec> noLine;
  LoopPass pass;

  // Supply line: pump discharge → manifold inlet.
  pass.sup = detail::evaluateSecondaryLine(sec.lines.has_value() ? sec.lines->supply : noLine,
                                           mdot, pumpOut, table);
  // E15/M4: the absolute-pressure floor at the manifold inlet — refused HERE, before the
  // manifold (the shipped lane would refuse a non-positive inlet with its own LOOP_SPEC_INVALID
  // and no secondary block); nothing downstream is evaluated.
  if (!(pass.sup.outlet.pressure > kPressureFloorPa)) {
    pass.supplyBelowFloor = true;
    pass.manifold.ok = false;
    pass.manifold.warnings.push_back(
        W("LOOP_PRESSURE_BELOW_FLOOR", kCrit,
          "secondary loop: the supply line drops " + f("%.6g", pass.sup.dP) + " Pa of the " +
              f("%.6g", pumpOut.pressure) + " Pa pump discharge — the manifold inlet sits at " +
              f("%.6g", pass.sup.outlet.pressure) +
              " Pa, at or below the 0 Pa floor; raise the discharge pressure or widen the lines"));
    pass.manifold.error = pass.manifold.warnings.back().message;
    return pass;
  }

  // The manifold: the shipped loop on an inner spec — `secondary` reset, the derived inlet.
  cryo::PlateLoopSpec inner = spec;
  inner.secondary.reset();
  inner.inlet.phase = cryo::LoopPhase::SinglePhase;
  inner.inlet.mdotTotal = mdot;
  inner.inlet.pressure = pass.sup.outlet.pressure;
  inner.inlet.enthalpy = pass.sup.outlet.enthalpy;
  inner.inlet.temperature = pass.sup.outlet.temperature;
  inner.inlet.quality.reset();
  // E15/M4: a curve-pump probe warm-starts the split from the previous probe's branch flows
  // (the shipped initialMdot; the split rescales them to this probe's total).
  if (splitWarm.has_value()) inner.split.initialMdot = splitWarm;
  pass.manifold = runPlateLoopWith(inner, tables, evaluate, onProgress, shouldCancel);
  if (!pass.manifold.ok) return pass;

  // Return line: manifold outlet → sink inlet.
  pass.ret = detail::evaluateSecondaryLine(sec.lines.has_value() ? sec.lines->ret : noLine, mdot,
                                           pass.manifold.mixedExit, table);
  return pass;
}

void bookSupplySide(cryo::SecondaryLoopResult& s, const detail::SecondaryLineEval& sup) {
  s.supply = sup.outlet;
  s.lineDrops.supply = sup.dP;
  s.lineHeatGain.supply = sup.heatGain;
  s.lineMeanTemperature.supply = sup.meanT;
  s.reynolds.supply = sup.reynolds;
  s.laminar.supply = sup.laminar;
}

/// The first station (ascending branch / station order) whose plate result carries the
/// channel march's CHANNEL_MARCH_PRESSURE_FLOOR row — its ΔP is clamped, not realized.
const cryo::PlateLoopStationResult* marchFlooredStation(const cryo::PlateLoopResult& m) {
  for (const cryo::PlateLoopBranchResult& b : m.branches) {
    for (const cryo::PlateLoopStationResult& st : b.stations) {
      for (const cryo::SimWarning& w : st.plate.warnings) {
        if (w.code == "CHANNEL_MARCH_PRESSURE_FLOOR") return &st;
      }
    }
  }
  return nullptr;
}

/// Steps 4–7 of the M1 driver on a COMPLETED pass: the return side, the pump and sink ledgers,
/// the inventory, the disclosures (laminar, clamp, freeze). Textually the M1 arithmetic.
void finishLoop(const cryo::SecondaryLoopSpec& sec, const cryo::LiquidPropTable& table,
                double mdot, const LoopPass& pass, cryo::PlateLoopResult& r,
                cryo::SecondaryLoopResult& s) {
  const detail::SecondaryLineEval& sup = pass.sup;
  const detail::SecondaryLineEval& ret = pass.ret;

  // 4. Return line: manifold outlet → sink inlet.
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
  // second LOOP_TABLE_RANGE is never pushed). The chiller outlet (M2: a table read) counts too.
  if (s.supply.clamped || s.ret.clamped || s.chillerOut.clamped) {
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

  // 8. E15/M4: the absolute-pressure floor over every loop state. The pressure datum is the
  //    pump discharge, so a loop whose drops exceed it reaches a negative absolute pressure the
  //    incompressible table cannot see (the 12 mm / 30 L/min retarget trial: −27 to −61 kPa with
  //    ok=1). The floor is 0 Pa: the LiquidPropTable carries no vapour-pressure curve (`Tsat` is
  //    one point at the table pressure). A post-solve REFUSAL — the freeze-guard shape.
  double minP = s.chillerOut.pressure;
  const char* minAt = "the pump suction";
  const auto lower = [&minP, &minAt](double p, const char* at) {
    if (p < minP || !std::isfinite(p)) {
      minP = p;
      minAt = at;
    }
  };
  lower(s.supply.pressure, "the manifold inlet");
  lower(r.mixedExit.pressure, "the manifold outlet");
  lower(s.ret.pressure, "the return-line outlet");
  for (const cryo::PlateLoopBranchResult& b : r.branches) {
    for (const cryo::PlateLoopStationResult& st : b.stations) {
      lower(st.inlet.pressure, "a station inlet");
      lower(st.outlet.pressure, "a station outlet");
    }
  }
  if (!(minP > kPressureFloorPa)) {
    r.warnings.push_back(W("LOOP_PRESSURE_BELOW_FLOOR", kCrit,
                           "secondary loop: the absolute pressure at " + std::string(minAt) +
                               " is " + f("%.6g", minP) + " Pa, at or below the 0 Pa floor — the "
                               "loop drops (" + f("%.6g", s.pumpDP) + " Pa) exceed the pump "
                               "discharge pressure " + f("%.6g", s.pumpDischargeP) +
                               " Pa; raise the discharge pressure or widen the lines"));
    if (r.ok) {
      r.ok = false;
      r.error = r.warnings.back().message;
    }
  } else if (const cryo::PlateLoopStationResult* fl = marchFlooredStation(r)) {
    // Swarm review (1): a station's channel march clamps its pressure at half the station
    // inlet (CHANNEL_MARCH_PRESSURE_FLOOR on the station) and then reports a capped ΔP with
    // every pressure positive — the loop ledger is blind past that point, so a deficit the
    // states cannot show refuses here too.
    r.warnings.push_back(W("LOOP_PRESSURE_BELOW_FLOOR", kCrit,
                           "secondary loop: station " + fl->id + "'s channel pressure march hit "
                           "its numerical floor (half its " + f("%.6g", fl->inlet.pressure) +
                           " Pa inlet) — its pressure drop is clamped, so the loop pressure "
                           "ledger is not physical; raise the discharge pressure or widen the "
                           "lines"));
    if (r.ok) {
      r.ok = false;
      r.error = r.warnings.back().message;
    }
  }
}

/// One iterate of the evaporatorUA / fromCycle closure: the sink evaluated at the return
/// enthalpy `hRet`, then the pass it produced. Kept whole so the BEST iterate can be returned on
/// a cap hit.
struct UaIterate {
  double hRet{0};        ///< the iterate (the unknown)
  double tRet{0};        ///< T(hRet) off the table
  double C{0};           ///< ṁ c̄p over [Tsat, tRet] (UA) / [T_e, tRet] (fromCycle)
  double eps{0};         ///< 1 − e^{−UA/C} (UA) / Q_evap / (C (T_ret − T_e)) (fromCycle, realized)
  cryo::CoolantState chillerOut;
  cryo::CoolantState pumpOut;  ///< E15/M4: the pump discharge (== chillerOut without pump heat)
  double pumpHeatW{0};
  LoopPass pass;
  double residualK{0};   ///< |T_ret' − T_ret|
  double dutyEnergy{0};  ///< ṁ (h_ret' − h_chillerOut) — the ledger value the pass closed
  std::optional<CycleSinkEval> cycle;  ///< E15/M3: the cycle readout of THIS iterate (fromCycle)
};

/// E15/M4 (D-E15-8): what the pump hands ONE closure at a given flow.
struct PumpProbe {
  std::optional<double> curveDP;  ///< ΔP_pump(ṁ) off the curve (curve pump only)
  bool heatToFluid{false};
  double efficiency{1};
  std::optional<std::vector<double>> splitWarm;  ///< the previous probe's branch flows
};

/// The pump discharge state: the suction state VERBATIM without pump heat (the M1–M3 bytes);
/// with `heatToFluid`, h raised by the shaft power off the CURVE head — known before the pass,
/// so the setpoint closure stays one evaluation — at the suction pressure placeholder (the
/// discharge datum). `heatW` is that shaft power (0 without heat).
cryo::CoolantState pumpDischarge(const cryo::CoolantState& suction, double mdot,
                                 const PumpProbe& pump, const cryo::LiquidPropTable& table,
                                 double& heatW) {
  heatW = 0;
  if (!pump.heatToFluid || !pump.curveDP.has_value()) return suction;
  cryo::plate::LiquidInterp interp(table);
  const double rho = interp.atT(suction.temperature).rho;
  const double hydraulic = rho > 0 ? mdot * *pump.curveDP / rho : 0.0;
  heatW = hydraulic / pump.efficiency;
  return detail::lineStateFromH(suction.pressure, suction.enthalpy + heatW / mdot, table);
}

/// One closure run at a fixed flow. `completed` ⇔ the returned iterate's pass reached the
/// ledgers (finishLoop ran; a post-solve freeze / pressure refusal still counts — its pumpDP is
/// realized); a cancelled / failed manifold or a cycle that did not solve is NOT completed.
struct ClosureRun {
  cryo::PlateLoopResult r;
  bool completed{false};
  bool supplyBelowFloor{false};  ///< not completed: the manifold inlet sat at / below the floor
};

/// The D-E15-9 closure at ṁ (the M1–M3 driver body; textually their arithmetic in their order,
/// with the pump discharge state between the sink outlet and the supply line).
ClosureRun closeLoopAt(const cryo::PlateLoopSpec& spec, const cryo::PlateLoopTables& tables,
                       const PlateLoopStationEvaluator& evaluate,
                       const PlateLoopProgressFn& onProgress, const PlateLoopCancelFn& shouldCancel,
                       const CycleSinkEvaluator& cycleSink, double mdot, const PumpProbe& pump) {
  cryo::PlateLoopResult r{};
  const cryo::SecondaryLoopSpec& sec = *spec.secondary;
  const cryo::LiquidPropTable& table = *tables.liquid;
  const double pPump = spec.inlet.pressure;

  cryo::SecondaryLoopResult s{};
  s.mdot = mdot;
  s.pumpDischargeP = pPump;
  s.tableHash = hashHex(cryo::liquidTableKnotHash(table));

  // The partial / refused shapes shared by both sinks: an INNER validation refusal (duplicate
  // station id, empty branch, an unsupported station) ran no solve, so the block stays ABSENT
  // exactly as for the driver's own refusals; a cancelled or failed manifold keeps the supply
  // side that was computed and nothing downstream.
  const auto returnIncomplete = [&](LoopPass&& pass, int evaluations, int solves) {
    // E15/M4: a manifold inlet below the pressure floor ran no solve but KEEPS the supply side
    // (the user must see the pressure that refused).
    const bool belowFloor = pass.supplyBelowFloor;
    r = std::move(pass.manifold);
    r.plateSolves = solves;
    if (!r.ok && !r.cancelled && r.plateSolves == 0 && !belowFloor) {
      return ClosureRun{std::move(r), false, false};
    }
    s.closureIterations = evaluations;
    s.closureConverged = false;
    bookSupplySide(s, pass.sup);
    r.secondary = std::move(s);
    return ClosureRun{std::move(r), false, belowFloor};
  };

  if (sec.sink.kind == cryo::SinkKind::Setpoint) {
    // ---- Setpoint sink (M1): ONE evaluation IS the fixed point. ------------------------------
    // 1. Sink outlet = pump suction: the setpoint VERBATIM, the prep-resolved enthalpy.
    s.chillerOut.pressure = pPump;  // the pump rise is booked once pumpDP is known (step 5)
    s.chillerOut.enthalpy = spec.inlet.enthalpy;
    s.chillerOut.temperature = *sec.sink.supplyT;
    double heatW = 0;
    const cryo::CoolantState pumpOut = pumpDischarge(s.chillerOut, mdot, pump, table, heatW);

    // 2–4. Supply line, the manifold, the return line.
    LoopPass pass = evaluateLoopOnce(spec, tables, evaluate, onProgress, shouldCancel, mdot,
                                     pumpOut, pump.splitWarm);
    if (!pass.manifold.ok) return returnIncomplete(std::move(pass), 1, pass.manifold.plateSolves);
    s.closureIterations = 1;
    bookSupplySide(s, pass.sup);
    r = std::move(pass.manifold);
    // 5–7. The result IS the manifold result (branches, split bookkeeping, mixedExit, totalDuty,
    // the LOOP_* rows, plateSolves) with the secondary block post-assigned.
    finishLoop(sec, table, mdot, pass, r, s);
    // The fixed point IS reached (one evaluation); a post-solve freeze refusal keeps
    // closureConverged true and ok false — "converged, then refused on the freeze guard".
    s.closureConverged = true;
    if (pump.heatToFluid) {
      s.pumpOutlet = pumpOut;
      s.pumpHeatW = heatW;
    }
    r.secondary = std::move(s);
    return ClosureRun{std::move(r), true};
  }

  // ---- evaporatorUA sink (M2, D-E15-7(b)/9) and fromCycle sink (M3, D-E15-7(c)/10): the fixed
  //      point on the return enthalpy. The UA path below is textually the M2 arithmetic in the M2
  //      order (the committed UA fixture's byte gate); the fromCycle arm replaces ONLY the sink
  //      law inside the iterate — the cycle re-solved at (T_ret, C) books Q_evap, and the chiller
  //      outlet is h_ret − Q_evap/ṁ (D-E15-10).
  const bool fromCycle = sec.sink.kind == cryo::SinkKind::FromCycle;
  const double ua = fromCycle ? 0.0 : *sec.sink.UA;
  // The span floor: Tsat (UA) or the prep's table floor (fromCycle — the anchor estimate).
  const double tSat = fromCycle ? table.T.front() : *sec.sink.Tsat;
  const double hSat = spec.inlet.enthalpy;  // h(anchor): the prep's ONE resolution site
  const double hLo = table.h.front();
  const double hHi = table.h.back();
  double cpSat = 0;
  {
    cryo::plate::LiquidInterp interp(table);
    cpSat = interp.atT(tSat).cp;
  }
  // The first iterate: the authored load through the sink law with cp read at the anchor —
  // exact on a constant-cp fluid whose stations book their authored power (one evaluation).
  // fromCycle: the load at the anchor cp with ε = 1 (the cycle's effectiveness is not known
  // before its first solve; the closure moves the iterate from there).
  double hK = hSat;
  {
    const double cEst = mdot * cpSat;
    const double epsEst = fromCycle ? 1.0 : 1.0 - std::exp(-ua / cEst);  // > 0: validated above
    hK = std::min(hHi, std::max(hLo, hSat + authoredLoad(spec) / (epsEst * mdot)));
  }

  UaIterate best;
  UaIterate last;
  bool haveBest = false;
  bool converged = false;
  int evaluations = 0;
  int solves = 0;
  int cycleSolves = 0;
  double tEvapPrev = tSat;  ///< fromCycle: the previous iterate's T_e (the span floor)
  std::optional<cryo::SimWarning> cycleRefusal;
  double omega = kPicardOmega;
  double prevH = 0, prevRH = 0, prevResidualK = 0, prevDuty = 0;
  while (evaluations < kClosureCap) {
    UaIterate it;
    it.hRet = hK;
    {
      cryo::plate::LiquidInterp interp(table);
      it.tRet = interp.TfromH(hK);
    }
    double hOut = hSat;
    if (!fromCycle) {
      const double dT = it.tRet - tSat;
      it.C = dT != 0.0 ? mdot * (hK - hSat) / dT : mdot * cpSat;
      it.eps = 1.0 - std::exp(-ua / it.C);
      // The chiller outlet: h_ret − Q/ṁ with Q = hxHeatFlow(UA, C, dT) = (1 − e^{−UA/C}) C dT and
      // C dT = ṁ (h_ret − h_sat) by construction, i.e. EXACTLY h_sat + e^{−UA/C} (h_ret − h_sat) — the
      // form evaluated here (review finding 3): it never undercuts the anchor by round-off in either
      // direction, and at ε → 1 it IS h_sat, so the chiller outlet carries Tsat verbatim and the
      // UA → ∞ limit is the setpoint sink at T_set = Tsat bit for bit. The ledger
      // sinkDuty = ṁ (h_ret' − h_out) and the law agree to the closure residual.
      hOut = hSat + std::exp(-ua / it.C) * (hK - hSat);
    } else {
      // E15/M3: C = ṁ c̄p over [T_e, T_ret] with the PREVIOUS iterate's T_e as the span floor
      // (the anchor on the first evaluation; the table floor when T_e sits below it — the
      // same secant-mean form as the UA sink, so at convergence the two sinks read the same C
      // for the same (T_e, T_ret), acceptance (v)). Then the cycle at (T_ret, C): the cold
      // loop's realized Q_evap IS the sink duty; the chiller outlet is h_ret − Q_evap/ṁ.
      const double tE = std::max(tEvapPrev, tSat);
      double hE = hSat;
      double cpE = cpSat;
      {
        cryo::plate::LiquidInterp interp(table);
        hE = tE == tSat ? hSat : interp.hAtT(tE);
        cpE = interp.atT(tE).cp;
      }
      const double dT = it.tRet - tE;
      it.C = dT > 0.0 && hK > hE ? mdot * (hK - hE) / dT : mdot * cpE;
      CycleSinkEval cyc = cycleSink(it.tRet, it.C);
      ++cycleSolves;
      if (!cyc.ok) {
        cycleRefusal = W("LOOP_SINK_INCAPABLE", kCrit,
                         "from-cycle sink: the cycle did not solve with the evaporator medium at "
                         "T_ret = " + f("%.6g", it.tRet) + " K, C = " + f("%.6g", it.C) +
                             " W/K (" + cyc.error + ") — the Builder machine cannot hold this "
                             "loop; change the compressor, the load or the flow");
        break;
      }
      const double dTe = it.tRet - cyc.Te;
      it.eps = dTe > 0.0 && it.C > 0.0 ? cyc.Qevap / (it.C * dTe) : 0.0;
      hOut = hK - cyc.Qevap / mdot;
      tEvapPrev = cyc.Te;
      it.cycle = cyc;
    }
    if (hOut == hSat) {
      it.chillerOut.pressure = pPump;
      it.chillerOut.enthalpy = hSat;
      it.chillerOut.temperature = tSat;
    } else {
      it.chillerOut = detail::lineStateFromH(pPump, hOut, table);
    }
    it.pumpOut = pumpDischarge(it.chillerOut, mdot, pump, table, it.pumpHeatW);

    ++evaluations;
    it.pass = evaluateLoopOnce(spec, tables, evaluate, onProgress, shouldCancel, mdot, it.pumpOut,
                               pump.splitWarm);
    solves += it.pass.manifold.plateSolves;
    if (!it.pass.manifold.ok) {
      s.sinkCapacityRate = it.C;
      s.sinkEffectiveness = it.eps;
      s.chillerOut = it.chillerOut;
      return returnIncomplete(std::move(it.pass), evaluations, solves);
    }
    const double hNew = it.pass.ret.outlet.enthalpy;
    const double rH = hNew - hK;
    // The residual is the LARGER of the temperature residual and the enthalpy residual at the
    // anchor's cp: inside the band the two agree to the cp variation; at a clamped knot the
    // temperature residual reads 0 while the enthalpy still moves (review finding 1).
    it.residualK = std::max(std::fabs(it.pass.ret.outlet.temperature - it.tRet),
                            std::fabs(rH) / cpSat);
    it.dutyEnergy = mdot * (hNew - hOut);

    const bool dutySettled =
        evaluations == 1 ||
        std::fabs(it.dutyEnergy - prevDuty) <= kClosureDutyTolRel * std::fabs(it.dutyEnergy);
    // Convergence is judged on BOTH residuals and never on a clamped return state (review
    // finding 1): TfromH clamps to the end knots, so an iterate pinned at the table ceiling or
    // floor reads a zero temperature residual while its enthalpy still moves — that is a stuck
    // closure (a load the capability estimate could not see), reported through the cap, not a
    // fixed point. fromCycle (M3): a chiller outlet BELOW the table floor (the anchor estimate
    // missed the coupled T_e) is the same stuck shape — never a fixed point.
    const bool inBand = !it.pass.ret.outlet.clamped && hNew >= hLo && hNew <= hHi &&
                        !it.chillerOut.clamped;
    const bool improved = !haveBest || it.residualK < best.residualK;
    if (inBand && it.residualK < kClosureTolK && dutySettled) {
      converged = true;
      last = std::move(it);
      break;
    }

    // The next iterate: damped Picard on the first step; afterwards a secant step on the
    // residual whenever it is defined and lands inside the table band, with the safeguard —
    // ω halves and the step falls back to damped Picard — on a growing residual.
    double hNext;
    if (evaluations >= 2 && it.residualK > prevResidualK) {
      omega *= kOmegaHalving;
      hNext = hK + omega * rH;
    } else if (evaluations >= 2 && rH != prevRH) {
      hNext = hK - rH * (hK - prevH) / (rH - prevRH);
      if (!std::isfinite(hNext) || hNext < hLo || hNext > hHi) hNext = hK + omega * rH;
    } else {
      hNext = hK + omega * rH;
    }
    hNext = std::min(hHi, std::max(hLo, hNext));
    prevH = hK;
    prevRH = rH;
    prevResidualK = it.residualK;
    prevDuty = it.dutyEnergy;
    hK = hNext;
    if (improved) {  // moved, not copied: every scalar the next step needs was read above
      best = std::move(it);
      haveBest = true;
    }
  }

  if (cycleRefusal.has_value() && !haveBest) {
    // The FIRST cycle evaluation failed: nothing was marched — the refusal shape (`secondary`
    // absent, plateSolves 0), the validation-refusal precedent.
    r.warnings.push_back(std::move(*cycleRefusal));
    r.ok = false;
    r.error = r.warnings.front().message;
    r.plateSolves = solves;
    return ClosureRun{std::move(r), false};
  }

  UaIterate& chosen = converged ? last : best;
  r = std::move(chosen.pass.manifold);
  r.plateSolves = solves;
  s.closureIterations = evaluations;
  s.chillerOut = chosen.chillerOut;
  bookSupplySide(s, chosen.pass.sup);
  if (!converged) {
    // The UA text is the M2 string verbatim; the fromCycle text names its own likely cause
    // (a chiller outlet pinned at the table floor = the prep's anchor estimate missed the
    // coupled T_e — review finding 7).
    const std::string tail =
        fromCycle ? (chosen.chillerOut.clamped
                         ? std::string(" K) — the best iterate is reported; the chiller outlet is pinned "
                                       "at the table floor, so the prep's evaporating-temperature "
                                       "estimate missed the coupled T_e (rerun after the Builder "
                                       "cycle is re-solved with the applied medium)")
                         : std::string(" K) — the best iterate is reported; the Builder machine may be "
                                       "unable to hold this load inside the fluid's table band"))
                  : std::string(" K) — the best iterate is reported; the evaporator-UA sink may be "
                                "unable to hold this load inside the fluid's table band");
    r.warnings.push_back(W("LOOP_CLOSURE_NOT_CONVERGED", kWarn,
                           "secondary loop closure: the return-state fixed point missed the " +
                               f("%.3g", kClosureTolK) + " K exit after " +
                               std::to_string(evaluations) + " manifold evaluations (best |T_ret' - T_ret| = " +
                               f("%.6g", chosen.residualK) + tail));
  }
  finishLoop(sec, table, mdot, chosen.pass, r, s);
  s.closureConverged = converged;
  s.sinkCapacityRate = chosen.C;
  s.sinkEffectiveness = chosen.eps;
  s.closureResidualK = chosen.residualK;
  if (fromCycle && chosen.cycle.has_value()) {
    cryo::SecondaryCycleSink c;
    c.Te = chosen.cycle->Te;
    c.Qevap = chosen.cycle->Qevap;
    c.Qcond = chosen.cycle->Qcond;
    c.Wcomp = chosen.cycle->Wcomp;
    c.COP = chosen.cycle->COP;
    c.massFlow = chosen.cycle->massFlow;
    c.cycleSolves = cycleSolves;
    s.cycle = c;
  }
  if (pump.heatToFluid) {
    s.pumpOutlet = chosen.pumpOut;
    s.pumpHeatW = chosen.pumpHeatW;
  }
  const bool completed = !cycleRefusal.has_value();
  if (cycleRefusal.has_value()) {
    // A LATER cycle evaluation failed: the best iterate is reported (its stations, its cycle
    // readout) and the run refuses — the closure cannot continue past a machine that does not
    // solve. The refusal row goes FIRST (the mailbox / CLI name warnings.front()).
    r.warnings.insert(r.warnings.begin(), std::move(*cycleRefusal));
    r.ok = false;
    r.error = r.warnings.front().message;
  }
  r.secondary = std::move(s);
  return ClosureRun{std::move(r), completed};
}

}  // namespace

cryo::PlateLoopResult runSecondaryLoopWith(const cryo::PlateLoopSpec& spec,
                                           const cryo::PlateLoopTables& tables,
                                           const PlateLoopStationEvaluator& evaluate,
                                           const PlateLoopProgressFn& onProgress,
                                           const PlateLoopCancelFn& shouldCancel,
                                           const CycleSinkEvaluator& cycleSink) {
  if (auto refusal = plateLoopDiscretizationRefusal(spec)) return std::move(*refusal);
  if (!spec.secondary.has_value()) {
    // Not a secondary spec: the shipped orchestration (the dispatch in plate_loop.cpp is the
    // production door; this arm only keeps the function total).
    return runPlateLoopWith(spec, tables, evaluate, onProgress, shouldCancel);
  }
  const cryo::SecondaryLoopSpec& sec = *spec.secondary;

  // 0. Validation — no solve; `secondary` stays ABSENT on a refusal (nothing was evaluated).
  double mdot = 0;
  std::vector<cryo::SimWarning> refusals =
      validateSecondary(spec, tables, mdot, static_cast<bool>(cycleSink));
  if (!refusals.empty()) {
    cryo::PlateLoopResult r{};
    r.warnings = std::move(refusals);
    r.ok = false;
    r.error = r.warnings.front().message;
    r.plateSolves = 0;
    return r;
  }

  PumpProbe pump;
  pump.efficiency = sec.pump.has_value() ? sec.pump->efficiency.value_or(1.0) : 1.0;
  if (!sec.pump.has_value() || sec.pump->kind != cryo::PumpKind::Curve) {
    // Fixed flow (M1–M3): ONE closure at the resolved ṁ, no pump heat — the shipped bytes.
    return closeLoopAt(spec, tables, evaluate, onProgress, shouldCancel, cycleSink, mdot, pump).r;
  }

  // ---- E15/M4 (D-E15-8): the curve pump's operating point. ----------------------------------
  // f(ṁ) = ΔP_pump(ṁ) − ΔP_sys(ṁ), ΔP_sys = the probe's realized pumpDP (supply line + manifold
  // + return line). Bisection on ln ṁ, EXACTLY kPumpBisectionIterations probes (no early exit:
  // the cost is a pin, 40 × one closure), each a full closure at the probe flow, the split
  // warm-started from the previous probe. ΔP_pump is non-increasing (validated) and ΔP_sys
  // rises with ṁ, so f > 0 ⇒ the root lies above. The reported run IS the last probe (its ṁ as
  // evaluated): within half the final bracket of the root in ln ṁ.
  const cryo::PumpSpec& ps = *sec.pump;
  const double a0 = *ps.a0;
  const double a1 = ps.a1.value_or(0.0);
  const double a2 = ps.a2.value_or(0.0);
  const auto head = [a0, a1, a2](double m) { return a0 + a1 * m + a2 * m * m; };
  pump.heatToFluid = ps.heatToFluid.value_or(false);

  // The bracket: ±kPumpBracketFactor about the seed, the top capped at the curve's runout
  // (ΔP_pump = 0) when the curve has one.
  const double seed = mdot;
  std::optional<double> runout;
  if (a2 < 0 || a1 < 0) {
    // The positive root of a0 + a1 m + a2 m² in the cancellation-free form ((a1 + √D)/(−2 a2)
    // loses every digit on a near-linear curve; review finding 4); a2 = 0 gives a0/(−a1).
    runout = 2.0 * a0 / (-a1 + std::sqrt(a1 * a1 - 4.0 * a2 * a0));
  }
  double hi = seed * kPumpBracketFactor;
  const bool hiIsRunout = runout.has_value() && *runout < hi;
  if (hiIsRunout) hi = *runout;
  double lo = seed / kPumpBracketFactor;
  if (!(lo < hi)) lo = hi / (kPumpBracketFactor * kPumpBracketFactor);
  double lnLo = std::log(lo);
  double lnHi = std::log(hi);

  ClosureRun last;
  int solves = 0;
  bool sawAbove = false;  ///< a probe with f > 0 (the pump out-heads the system)
  bool sawBelow = false;  ///< a probe with f <= 0
  bool sawFloor = false;  ///< a probe refused before the manifold (read as f <= 0)
  double lastCurveDP = 0;
  std::optional<double> lastF;  ///< absent when the probe refused before the manifold
  for (int k = 0; k < kPumpBisectionIterations; k++) {
    const double lnMid = 0.5 * (lnLo + lnHi);
    const double m = std::exp(lnMid);
    pump.curveDP = head(m);
    ClosureRun run =
        closeLoopAt(spec, tables, evaluate, onProgress, shouldCancel, cycleSink, m, pump);
    solves += run.r.plateSolves;
    lastCurveDP = *pump.curveDP;
    if (run.supplyBelowFloor ||
        (run.completed && marchFlooredStation(run.r) != nullptr)) {
      // The supply line alone drops the manifold inlet below the pressure floor, or a station's
      // channel march clamped its pressure (its ΔP is capped, not realized — swarm review (1)):
      // the probe is read as "too much flow" (f <= 0). Either the operating point lies lower,
      // or every flow at or above it is floored too and the reported probe carries that
      // refusal (finishLoop / evaluateLoopOnce booked the LOOP_PRESSURE_BELOW_FLOOR row).
      lastF.reset();
      sawFloor = true;
      lnHi = lnMid;
      sawBelow = true;
      last = std::move(run);
      continue;
    }
    if (!run.completed || !run.r.secondary.has_value()) {
      // A cancelled / failed probe ends the search: its own shape, the cost so far, and the
      // curve fields of THAT probe (the probes run, no residual — review finding 2).
      run.r.plateSolves = solves;
      if (run.r.secondary.has_value()) {
        run.r.secondary->pumpCurveDP = lastCurveDP;
        run.r.secondary->pumpCurveIterations = k + 1;
      }
      return std::move(run.r);
    }
    lastF = lastCurveDP - run.r.secondary->pumpDP;
    if (*lastF > 0) {
      lnLo = lnMid;
      sawAbove = true;
    } else {
      lnHi = lnMid;
      sawBelow = true;
    }
    if (spec.branches.size() > 1 && !spec.split.initialMdot.has_value()) {
      std::vector<double> warm;
      for (const cryo::PlateLoopBranchResult& b : run.r.branches) warm.push_back(b.mdot);
      pump.splitWarm = std::move(warm);
    }
    last = std::move(run);
  }

  cryo::PlateLoopResult r = std::move(last.r);
  r.plateSolves = solves;
  cryo::SecondaryLoopResult& s = *r.secondary;
  s.pumpCurveDP = lastCurveDP;
  s.pumpCurveResidual = lastF;
  s.pumpCurveIterations = kPumpBisectionIterations;
  if (!lastF.has_value()) {
    // The reported probe refused before the manifold: the pressure floor IS the cause and its
    // row already leads (review finding 3 — no curve statement over an unevaluated system ΔP).
  } else if (!sawAbove || (!sawBelow && !hiIsRunout)) {
    // No crossing inside the bracket: the system curve sits above the shutoff side at every
    // probe down to the bracket floor, or the pump out-heads the system up to the bracket top.
    const std::string msg =
        !sawAbove
            ? "pump curve: the system curve lies above the pump curve at every probed flow down "
              "to " + f("%.6g", s.mdot) + " kg/s (system " + f("%.6g", s.pumpDP) +
                  " Pa against the curve's " + f("%.6g", lastCurveDP) + " Pa, shutoff head a0 = " +
                  f("%.6g", a0) + " Pa) — no operating point in [" + f("%.6g", lo) + ", " +
                  f("%.6g", hi) + "] kg/s; raise the pump head or lower the loop resistance"
            : "pump curve: the pump curve lies above the system curve at every probed flow up "
              "to " + f("%.6g", s.mdot) + " kg/s (curve " + f("%.6g", lastCurveDP) +
                  " Pa against the system's " + f("%.6g", s.pumpDP) + " Pa) — no operating point "
                  "in [" + f("%.6g", lo) + ", " + f("%.6g", hi) +
                  "] kg/s; re-seed the pump flow (mdot / volumeFlow) nearer the operating point";
    r.warnings.insert(r.warnings.begin(),
                      W("PUMP_CURVE_NO_INTERSECTION", kCrit, msg));
    r.ok = false;
    r.error = r.warnings.front().message;
  } else if (sawFloor && !(std::fabs(*lastF) <= kPumpResidualTolRel * std::fabs(lastCurveDP))) {
    // Both signs were seen, yet the 40th probe is not on a crossing (review finding 1): the sign
    // change was a pressure-floor boundary (the probes above it never reached the manifold),
    // not the curves meeting — never reported as an operating point.
    r.warnings.insert(
        r.warnings.begin(),
        W("PUMP_CURVE_NO_INTERSECTION", kCrit,
          "pump curve: the search ended at " + f("%.6g", s.mdot) + " kg/s with the pump curve " +
              f("%.6g", *lastF) + " Pa off the system curve (curve " + f("%.6g", lastCurveDP) +
              " Pa, system " + f("%.6g", s.pumpDP) +
              " Pa) — the flows above it drop the manifold inlet below the pressure floor, so the "
              "curves do not meet inside the admissible band; raise the discharge pressure or "
              "widen the lines"));
    r.ok = false;
    r.error = r.warnings.front().message;
  }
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

cryo::PlateLoopResult runSecondaryLoop(const cryo::PlateLoopSpec& spec,
                                       const cryo::PlateLoopTables& tables,
                                       const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props,
                                       cryo::conduction::ConductionBackend* backend,
                                       const PlateLoopProgressFn& onProgress,
                                       const PlateLoopCancelFn& shouldCancel) {
  if (auto refusal = plateLoopDiscretizationRefusal(spec)) return std::move(*refusal);
  // E15/M3 (D-E15-10): the exactly-one-absorber rule — a cold loop that compiles to a DX cold
  // plate (imposedLoad) cannot be the loop's sink. Refused HERE, before any table read or solve
  // (`secondary` absent, plateSolves 0).
  if (spec.secondary.has_value() && spec.secondary->sink.kind == cryo::SinkKind::FromCycle &&
      !cycleHasThermalEvaporator(cycleSpec)) {
    cryo::PlateLoopResult r{};
    r.warnings.push_back(W("SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR", kCrit,
                           "from-cycle sink: the cold loop's heat absorber must be a thermal "
                           "Evaporator part — a DX cold plate (imposed load) cannot be the "
                           "secondary loop's sink"));
    r.ok = false;
    r.error = r.warnings.front().message;
    r.plateSolves = 0;
    return r;
  }
  const PlateLoopStationEvaluator evaluate =
      [backend](const cryo::PlateSimInput& stationInput, const cryo::PlateLoopTables& t) {
        return cryo::plate::simulatePlate(stationInput, t.sat, backend, {}, t.liquid);
      };
  const CycleSinkEvaluator cycleSink = makeCycleSinkEvaluator(cycleSpec, props);
  return runSecondaryLoopWith(spec, tables, evaluate, onProgress, shouldCancel, cycleSink);
}

}  // namespace cryo::coupled
