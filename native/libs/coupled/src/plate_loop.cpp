// ============================================================================================
// plate_loop.cpp — see cryo/coupled/plate_loop.hpp. E13/P2 loops of plates (D-E13-8 amended,
// D-E13-12..16): validate → march every branch's series stations carrying the coolant state →
// secant-to-common-ΔP split across the parallel branches (plate_loop_split.hpp) → aggregate.
//
// coupled.cpp / coupled_internal.hpp are NOT touched by this file: runCoupledPlate's two-stage
// flooded search and the SEVEN plate-coupled goldens are byte-frozen, and this lane shares no
// state with them. What IS shared is the idiom — carryJetSpec's "coupled rewrites cycle-derived
// quantities into concrete plate inputs, then calls simulatePlate" rule (types.hpp:996). Here the
// rewritten quantities are the station's coolant inlet (ṁ, P, h, phase, Tcoolant); plate/ never
// learns that a loop exists.
//
// Property tables are the CALLER's (the simulatePlate table-argument contract); this TU makes no
// CoolProp call. Determinism: sequential, ascending branch/station order, fixed constants, cold
// evaluations (warmStart is always reset — the R2 controller-owns-warmStart rule), cancellation
// polled only BETWEEN solves, no rand/chrono/threads (coupled::determinism_guard globs src/).
//
// WARNINGS: station-level LOOP_* rows are accumulated per march and flushed ONCE, from the
// ACCEPTED (latest) evaluation of each branch, in ascending branch/station order — the split
// re-marches a branch per iteration and a per-march push would report the same station N times.
// Station warnings are never hoisted out of `plate.warnings`, and loop warnings are never pushed
// onto a plate.
// ============================================================================================
#include "cryo/coupled/plate_loop.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/channels/satTable.hpp"                // SatInterp / SatSample (CoolProp-free)
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp (CoolProp-free)
#include "cryo/plate/simulate.hpp"                          // simulatePlate (the station evaluator)
#include "plate_loop_split.hpp"                             // splitLoopBranches

namespace cryo::coupled {

namespace {

cryo::SimWarning W(const char* code, cryo::WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}

constexpr cryo::WarningSeverity kInfo = cryo::WarningSeverity::Info;
constexpr cryo::WarningSeverity kWarn = cryo::WarningSeverity::Warning;
constexpr cryo::WarningSeverity kCrit = cryo::WarningSeverity::Critical;

const char* const kStationFailed = "LOOP_STATION_FAILED";
const char* const kFluidOverridden = "LOOP_STATION_FLUID_OVERRIDDEN";

/// E0 duty-revision band: applied power that differs from the authored Σ by more than this
/// RELATIVE amount means the prep dropped or excluded a load (the honest-accounting disclosure).
constexpr double kDutyRevisedRelTol = 1e-9;
/// channels mixedExitEnthalpy vs the marched h_in + duty/ṁ, as a FRACTION of the station duty.
/// mixedExitEnthalpy is the ACCEPTED rung's lagged march exit, up to Q_TOL_REL = 1 % from
/// finalDuty.duty (couple.cpp:594-599 vs :612) — beyond that the two disagree meaningfully.
constexpr double kEnthalpyMismatchRelDuty = 0.01;
constexpr double kMaldistributionWarnRatio = 2.0;
constexpr double kMaldistributionInfoRatio = 1.5;

std::string f(const char* fmt, double v) {
  char buf[64];
  std::snprintf(buf, sizeof(buf), fmt, v);
  return std::string(buf);
}

bool finitePositive(double v) { return std::isfinite(v) && v > 0; }

/// One branch march's outcome. `warnings` are this march's OWN station-level rows; only the
/// accepted march's rows reach the result (see the header note).
struct MarchOut {
  double dP{0};
  double duty{0};
  std::vector<cryo::PlateLoopStationResult> stations;
  std::vector<cryo::SimWarning> warnings;
  bool failed{false};
  bool cancelled{false};
  std::string failMessage;
};

class LoopRun {
 public:
  LoopRun(const cryo::PlateLoopSpec& spec, const cryo::PlateLoopTables& tables,
          const PlateLoopStationEvaluator& evaluate, const PlateLoopProgressFn& onProgress,
          const PlateLoopCancelFn& shouldCancel)
      : spec_(spec),
        tables_(tables),
        evaluate_(evaluate),
        onProgress_(onProgress),
        shouldCancel_(shouldCancel) {}

  cryo::PlateLoopResult execute();

 private:
  void validate();
  cryo::CoolantState resolveTx(double pressure, double enthalpy);
  MarchOut marchBranch(int branch, double mdot);

  const cryo::PlateLoopSpec& spec_;
  const cryo::PlateLoopTables& tables_;
  const PlateLoopStationEvaluator& evaluate_;
  const PlateLoopProgressFn& onProgress_;
  const PlateLoopCancelFn& shouldCancel_;

  cryo::PlateLoopResult r_{};
  cryo::CoolantState s0_{};
  bool anyClamp_{false};
  int totalStations_{0};   ///< Σ stations over every branch — the progress denominator.
  int stationsDone_{0};    ///< stations solved in the CURRENT split sweep.
  int splitIter_{0};       ///< 1-based split sweep counter (for the progress prefix).
  int splitCap_{detail::kLoopSplitMaxIterations};
};

// --------------------------------------------------------------------------------------------
// 0. Validation — no solves. Any critical row refuses the whole loop (plateSolves stays 0).
// --------------------------------------------------------------------------------------------
void LoopRun::validate() {
  if (spec_.branches.empty()) {
    r_.warnings.push_back(W("LOOP_SPEC_INVALID", kCrit, "loop has no branches"));
    return;
  }
  std::vector<std::string> seen;
  for (const cryo::PlateLoopBranchSpec& br : spec_.branches) {
    if (br.stations.empty()) {
      r_.warnings.push_back(
          W("LOOP_SPEC_INVALID", kCrit, "branch " + br.id + " has no stations"));
      continue;
    }
    for (const cryo::PlateLoopStationSpec& st : br.stations) {
      if (st.id.empty() || std::find(seen.begin(), seen.end(), st.id) != seen.end()) {
        r_.warnings.push_back(
            W("LOOP_SPEC_INVALID", kCrit, "duplicate/empty station id '" + st.id + "'"));
        continue;
      }
      seen.push_back(st.id);
    }
  }

  const cryo::PlateLoopInlet& in = spec_.inlet;
  if (!finitePositive(in.mdotTotal)) {
    r_.warnings.push_back(W("LOOP_SPEC_INVALID", kCrit,
                            "loop inlet mass flow must be finite and positive (got " +
                                f("%.6g", in.mdotTotal) + " kg/s)"));
  }
  if (!finitePositive(in.pressure)) {
    r_.warnings.push_back(W("LOOP_SPEC_INVALID", kCrit,
                            "loop inlet pressure must be finite and positive (got " +
                                f("%.6g", in.pressure) + " Pa)"));
  }
  if (!std::isfinite(in.enthalpy)) {
    r_.warnings.push_back(
        W("LOOP_SPEC_INVALID", kCrit, "loop inlet enthalpy must be finite (got " +
                                          f("%.6g", in.enthalpy) + " J/kg)"));
  }

  if (in.phase == cryo::LoopPhase::TwoPhase) {
    if (!tables_.sat.has_value() || tables_.sat->P.empty()) {
      r_.warnings.push_back(W("LOOP_TABLE_MISSING", kCrit,
                              "two-phase loop needs a saturation table for '" + in.fluid + "'"));
    }
  } else {
    if (!tables_.liquid.has_value() || tables_.liquid->T.empty()) {
      r_.warnings.push_back(W("LOOP_TABLE_MISSING", kCrit,
                              "single-phase loop needs a liquid property table for '" + in.fluid +
                                  "'"));
    }
  }

  for (const cryo::PlateLoopBranchSpec& br : spec_.branches) {
    for (const cryo::PlateLoopStationSpec& st : br.stations) {
      const cryo::PlateSimInput& si = st.input;
      const bool poolMode = si.wettedMode == cryo::WettedMode::FloodedPool ||
                            si.wettedMode == cryo::WettedMode::Bath;
      if (poolMode || si.flooded.has_value() || si.bath.has_value() || si.solveFor.has_value()) {
        r_.warnings.push_back(W("LOOP_STATION_UNSUPPORTED", kCrit,
                                st.id +
                                    ": loop stations must be uniform-h or channels plates "
                                    "(flooded pool / bath / solve-for are P2b)"));
        continue;
      }
      // E14/M0 LIFTED THE "source bodies with channels" ARM (was: LOOP_STATION_UNSUPPORTED,
      // "... (SOURCE_BODY_MODE_UNSUPPORTED) — P2c"). That refusal existed only because the
      // SINGLE-PLATE path refused the same combination at simulate_prep.hpp's
      // SOURCE_BODY_MODE_UNSUPPORTED arm; M0 lifted exactly that arm (D-E13-21 / D-E14-2), so
      // keeping the loop copy would mean a die on a channelled plate SOLVES standalone and is
      // REFUSED as a loop station — a divergence, not a safety rail. Nothing else was needed:
      // `qEst` above already sums body power, `plate_loop_config.cpp` already scales
      // `body.power` per station under `powerScale`, and the station duty is read from
      // `res.channels->duty` exactly as for a body-less channels station.
      //
      // Every OTHER station refusal is untouched and still above: flooded pool, bath and
      // solve-for. A station whose channels are single-phase or supercritical is likewise
      // unaffected — the loop overrides the station's phase from the inlet (see marchBranch),
      // which is the shipped behaviour and is not a refusal this arm ever guarded.
    }
  }
}

// --------------------------------------------------------------------------------------------
// 1. (P, h) → CoolantState. A FRESH interpolator per call so the STICKY clamp flags describe
//    THIS state only (a table copy is 13×128 doubles — the honest price of a per-state flag).
// --------------------------------------------------------------------------------------------
cryo::CoolantState LoopRun::resolveTx(double pressure, double enthalpy) {
  cryo::CoolantState s;
  s.pressure = pressure;
  s.enthalpy = enthalpy;
  if (spec_.inlet.phase == cryo::LoopPhase::TwoPhase) {
    cryo::plate::SatInterp interp(*tables_.sat);
    const cryo::plate::SatSample sm = interp.at(pressure);
    // UNCLAMPED quality — the march convention (x ≥ 1 superheated, x < 0 subcooled).
    const double x = (enthalpy - sm.hF) / sm.hfg;
    if (x >= 1) {
      s.temperature = sm.Tdew + (enthalpy - sm.hG) / sm.cpG;  // couple.cpp:600-603 mixed-exit rule
    } else if (x < 0) {
      s.temperature = sm.Tbubble - (sm.hF - enthalpy) / sm.cpF;
    } else {
      s.temperature = sm.Tdew;
    }
    s.quality = x;
    s.clamped = interp.clampedLow() || interp.clampedHigh();
  } else {
    cryo::plate::LiquidInterp interp(*tables_.liquid);
    s.temperature = interp.TfromH(enthalpy);
    s.clamped = interp.clampedLow() || interp.clampedHigh();
  }
  anyClamp_ = anyClamp_ || s.clamped;
  return s;
}

// --------------------------------------------------------------------------------------------
// 3. One branch march: series stations, upstream → downstream, carrying (P, h, T).
// --------------------------------------------------------------------------------------------
MarchOut LoopRun::marchBranch(int branch, double mdot) {
  MarchOut mo;
  const cryo::PlateLoopBranchSpec& br = spec_.branches[static_cast<std::size_t>(branch)];
  cryo::CoolantState state = s0_;

  for (const cryo::PlateLoopStationSpec& st : br.stations) {
    // Cooperative cancellation is polled BEFORE every solve — a running simulatePlate is atomic,
    // so a cancel can never change a completed station's bytes.
    if (shouldCancel_ && shouldCancel_()) {
      mo.cancelled = true;
      return mo;
    }

    cryo::PlateSimInput in = st.input;
    in.warmStart.reset();  // cold evaluations: the controller owns warmStart (R2)

    double qEst = 0;
    for (const cryo::HeatSourceRect& src : in.load.sources) {
      if (finitePositive(src.power)) qEst += src.power;
    }
    for (const cryo::SourceBodySpec& body : in.sourceBodies) {
      if (finitePositive(body.power)) qEst += body.power;
    }

    double tRef = 0;
    if (in.channels.has_value()) {
      cryo::ChannelFlowSpec& ch = *in.channels;
      const cryo::ChannelPhase want = spec_.inlet.phase == cryo::LoopPhase::SinglePhase
                                          ? cryo::ChannelPhase::SinglePhase
                                          : cryo::ChannelPhase::TwoPhase;
      if (ch.refrigerant != spec_.inlet.fluid ||
          ch.phase.value_or(cryo::ChannelPhase::TwoPhase) != want) {
        mo.warnings.push_back(W(kFluidOverridden, kInfo,
                                st.id + ": the station's own channel fluid/phase ('" +
                                    ch.refrigerant + "') is overridden by the loop inlet ('" +
                                    spec_.inlet.fluid + "')"));
      }
      ch.refrigerant = spec_.inlet.fluid;
      ch.mdotTotal = mdot;
      ch.inletPressure = state.pressure;
      ch.inletEnthalpy = state.enthalpy;
      ch.inletQuality.reset();  // already resolved into `enthalpy`; no plate/src consumer reads it
      if (spec_.inlet.phase == cryo::LoopPhase::TwoPhase) {
        ch.phase.reset();             // absent ⇒ the byte-identical E1 two-phase path
        ch.inletTemperature.reset();
      } else {
        ch.phase = cryo::ChannelPhase::SinglePhase;
        ch.inletTemperature = state.temperature;  // else the prep layer would clobber h
      }
      tRef = state.temperature;
    } else {
      // E0 uniform-h station: the single Robin reference temperature (D-E13-13).
      tRef = state.temperature;
      if (spec_.e0Reference == cryo::E0Reference::Mean) {
        const cryo::CoolantState est = resolveTx(state.pressure, state.enthalpy + qEst / mdot);
        tRef = 0.5 * (state.temperature + est.temperature);
      }
      in.Tcoolant = tRef;
    }

    ++stationsDone_;
    if (onProgress_) {
      char tail[48];
      std::snprintf(tail, sizeof(tail), " (%d/%d)", stationsDone_, totalStations_);
      std::string label = "station " + st.id + tail;
      if (splitIter_ > 1) {
        char head[48];
        std::snprintf(head, sizeof(head), "split %d/%d \xC2\xB7 ", splitIter_, splitCap_);
        label = std::string(head) + label;
      }
      const double pct = totalStations_ > 0
                             ? (100.0 * stationsDone_) / totalStations_
                             : 0.0;
      onProgress_(pct, label);
    }

    const cryo::PlateSimResult res = evaluate_(in, tables_);
    ++r_.plateSolves;

    if (!res.ok || (in.channels.has_value() && !res.channels.has_value())) {
      mo.failMessage = br.id + "/" + st.id + ": " +
                       (res.error.has_value() ? *res.error : std::string("channels result absent"));
      mo.warnings.push_back(W(kStationFailed, kCrit, mo.failMessage));
      cryo::PlateLoopStationResult sr;
      sr.id = st.id;
      sr.inlet = state;
      sr.Tref = tRef;
      sr.powerRequested = qEst;
      sr.plate = res;
      mo.stations.push_back(std::move(sr));
      mo.failed = true;
      return mo;
    }

    // Duty INTO THE COOLANT. energyBalance.Qout is NOT a coolant duty (it sums ambient Robin
    // faces, simulate_prep.hpp:184-188) — an E0 station books its applied power and discloses an
    // ambient BC instead. h_out is NEVER mixedExitEnthalpy (the lagged accepted-rung march exit).
    const double duty = res.channels.has_value() ? res.channels->duty : res.totalPower;
    const double dP = res.channels.has_value() ? res.channels->totalDP : 0.0;
    const cryo::CoolantState out = resolveTx(state.pressure - dP, state.enthalpy + duty / mdot);

    if (!in.channels.has_value() &&
        std::fabs(res.totalPower - qEst) > kDutyRevisedRelTol * std::max(qEst, 1.0)) {
      mo.warnings.push_back(W("LOOP_STATION_DUTY_REVISED", kInfo,
                              st.id + ": applied power " + f("%.4g", res.totalPower) +
                                  " W differs from the authored " + f("%.4g", qEst) +
                                  " W — the marched duty uses the applied value"));
    }
    if (!in.channels.has_value() && in.hAmbient.has_value() && in.Tambient.has_value() &&
        finitePositive(*in.hAmbient) && finitePositive(*in.Tambient)) {
      mo.warnings.push_back(W("LOOP_STATION_AMBIENT_BOOKED", kInfo,
                              st.id + ": this station has an ambient boundary; its ambient loss is "
                                      "booked to the coolant duty"));
    }
    if (in.channels.has_value() && res.channels.has_value() &&
        std::fabs(res.channels->mixedExitEnthalpy - out.enthalpy) * mdot >
            kEnthalpyMismatchRelDuty * std::max(std::fabs(duty), 1.0)) {
      mo.warnings.push_back(W("LOOP_STATION_ENTHALPY_MISMATCH", kInfo,
                              st.id + ": the channel march's mixed exit enthalpy and h_in + Q/m "
                                      "differ by more than 1 % of the station duty"));
    }
    if (spec_.inlet.phase == cryo::LoopPhase::TwoPhase && out.quality.has_value() &&
        *out.quality >= 1) {
      mo.warnings.push_back(W("LOOP_EXIT_SUPERHEATED", kInfo,
                              st.id + ": the coolant leaves superheated (x = " +
                                  f("%.4g", *out.quality) + ")"));
    }

    cryo::PlateLoopStationResult sr;
    sr.id = st.id;
    sr.inlet = state;
    sr.outlet = out;
    sr.Tref = tRef;
    sr.powerRequested = qEst;
    sr.duty = duty;
    sr.dP = dP;
    sr.plate = res;
    mo.stations.push_back(std::move(sr));

    mo.dP += dP;
    mo.duty += duty;
    state = out;
  }
  return mo;
}

cryo::PlateLoopResult LoopRun::execute() {
  validate();
  if (!r_.warnings.empty()) {
    r_.ok = false;
    r_.error = r_.warnings.front().message;
    r_.plateSolves = 0;
    return r_;
  }

  const int n = static_cast<int>(spec_.branches.size());
  for (const cryo::PlateLoopBranchSpec& br : spec_.branches) {
    totalStations_ += static_cast<int>(br.stations.size());
  }
  splitCap_ = spec_.split.maxIterations.value_or(detail::kLoopSplitMaxIterations);

  // 2. The header state. An AUTHORED inlet temperature is carried VERBATIM — never T(h(T))
  //    through a Fritsch-Carlson round trip (the N = 1 identity argument, D-E13-20).
  s0_ = resolveTx(spec_.inlet.pressure, spec_.inlet.enthalpy);
  if (spec_.inlet.temperature.has_value()) s0_.temperature = *spec_.inlet.temperature;

  // 4. One full branch evaluation per branch per split iteration.
  std::vector<MarchOut> latest(static_cast<std::size_t>(n));
  const detail::LoopBranchEvaluator evalBranch = [&](int i, double m) -> std::optional<double> {
    if (i == 0) {  // a new sweep over the branches
      ++splitIter_;
      stationsDone_ = 0;
    }
    MarchOut res = marchBranch(i, m);
    const bool bad = res.failed || res.cancelled;
    if (res.cancelled) r_.cancelled = true;
    latest[static_cast<std::size_t>(i)] = std::move(res);
    if (bad) return std::nullopt;
    return latest[static_cast<std::size_t>(i)].dP;
  };
  const detail::LoopSplitResult sp =
      detail::splitLoopBranches(spec_.inlet.mdotTotal, n, evalBranch, spec_.split);

  // 5. Publish.
  r_.branches.resize(static_cast<std::size_t>(n));
  for (std::size_t b = 0; b < static_cast<std::size_t>(n); b++) {
    cryo::PlateLoopBranchResult& out = r_.branches[b];
    out.id = spec_.branches[b].id;
    out.mdot = sp.mdot[b];
    out.dP = latest[b].dP;
    out.duty = latest[b].duty;
    out.stations = std::move(latest[b].stations);
  }
  r_.dPCommon = sp.dPCommon;
  r_.spread = sp.spread;
  r_.splitIterations = sp.iterations;
  r_.splitConverged = sp.converged;
  r_.ledinegg = sp.ledinegg;
  r_.ratio = sp.ratio;

  // Station-level rows from the ACCEPTED march of each branch, ascending. The fluid override is
  // a per-LOOP disclosure (D-E13-13) — emitted once however many stations carry a stale fluid.
  bool fluidEmitted = false;
  std::string failMessage;
  for (std::size_t b = 0; b < static_cast<std::size_t>(n); b++) {
    for (const cryo::SimWarning& w : latest[b].warnings) {
      if (w.code == kFluidOverridden) {
        if (fluidEmitted) continue;
        fluidEmitted = true;
      }
      r_.warnings.push_back(w);
    }
    if (latest[b].failed && failMessage.empty()) failMessage = latest[b].failMessage;
  }

  if (sp.aborted) {
    r_.ok = false;
    if (r_.cancelled) {
      r_.error = std::string("cancelled");
    } else {
      r_.error = failMessage.empty() ? std::string("loop evaluation aborted") : failMessage;
    }
    return r_;
  }

  double hMixNumerator = 0;
  for (std::size_t b = 0; b < static_cast<std::size_t>(n); b++) {
    r_.totalDuty += r_.branches[b].duty;
    const double hOut = r_.branches[b].stations.empty()
                            ? s0_.enthalpy
                            : r_.branches[b].stations.back().outlet.enthalpy;
    hMixNumerator += sp.mdot[b] * hOut;
  }
  r_.mixedExit =
      resolveTx(spec_.inlet.pressure - sp.dPCommon, hMixNumerator / spec_.inlet.mdotTotal);

  if (sp.noHydraulics && n >= 2) {
    r_.warnings.push_back(W("LOOP_SPLIT_NO_HYDRAULICS", kInfo,
                            "every branch reported zero pressure drop (a uniform-h manifold): the "
                            "equal split stands and no hydraulic balance was solved"));
  }
  if (!sp.converged) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "spread %.3e after %d iterations", sp.spread, sp.iterations);
    r_.warnings.push_back(W("LOOP_SPLIT_NOT_CONVERGED", kWarn,
                            std::string("the branch flow split did not converge: ") + buf));
  }
  if (sp.ledinegg) {
    r_.warnings.push_back(W("LOOP_LEDINEGG_RISK", kWarn,
                            "a branch showed a negative dP-mdot slope (Ledinegg multiplicity): the "
                            "reported split is ONE admissible solution"));
  }
  if (sp.ratio > kMaldistributionWarnRatio) {
    r_.warnings.push_back(W("LOOP_FLOW_MALDISTRIBUTION", kWarn,
                            "branch flow ratio max/min = " + f("%.3g", sp.ratio) +
                                " — the manifold is strongly maldistributed"));
  } else if (sp.ratio > kMaldistributionInfoRatio) {
    r_.warnings.push_back(W("LOOP_FLOW_MALDISTRIBUTION", kInfo,
                            "branch flow ratio max/min = " + f("%.3g", sp.ratio)));
  }
  if (anyClamp_) {
    r_.warnings.push_back(W("LOOP_TABLE_RANGE", kWarn,
                            "a property-table clamp fired while resolving a coolant state — the "
                            "loop left the table band"));
  }

  r_.ok = true;
  return r_;
}

}  // namespace

std::optional<cryo::PlateLoopResult> plateLoopDiscretizationRefusal(const cryo::PlateLoopSpec& spec) {
  for (const auto& branch : spec.branches) for (const auto& station : branch.stations) {
    if (auto refusal = cryo::plate::plateDiscretizationRefusal(station.input)) {
      cryo::PlateLoopResult result{};
      result.ok = false;
      result.error = refusal->error;
      result.warnings = std::move(refusal->warnings);
      return result;
    }
  }
  return std::nullopt;
}

cryo::PlateLoopResult runPlateLoopWith(const cryo::PlateLoopSpec& spec,
                                       const cryo::PlateLoopTables& tables,
                                       const PlateLoopStationEvaluator& evaluate,
                                       const PlateLoopProgressFn& onProgress,
                                       const PlateLoopCancelFn& shouldCancel) {
  if (auto refusal = plateLoopDiscretizationRefusal(spec)) return std::move(*refusal);
  // E15/M1 (D-E15-1): a secondary block routes to the closure driver (secondary_loop.cpp),
  // which calls back here on an inner spec with `secondary` reset. Absent ⇒ the shipped path.
  if (spec.secondary.has_value()) {
    return runSecondaryLoopWith(spec, tables, evaluate, onProgress, shouldCancel);
  }
  LoopRun run(spec, tables, evaluate, onProgress, shouldCancel);
  return run.execute();
}

cryo::PlateLoopResult runPlateLoop(const cryo::PlateLoopSpec& spec,
                                   const cryo::PlateLoopTables& tables,
                                   cryo::conduction::ConductionBackend* backend,
                                   const PlateLoopProgressFn& onProgress,
                                   const PlateLoopCancelFn& shouldCancel) {
  const PlateLoopStationEvaluator evaluate =
      [backend](const cryo::PlateSimInput& stationInput, const cryo::PlateLoopTables& t) {
        return cryo::plate::simulatePlate(stationInput, t.sat, backend, {}, t.liquid);
      };
  return runPlateLoopWith(spec, tables, evaluate, onProgress, shouldCancel);
}

}  // namespace cryo::coupled
