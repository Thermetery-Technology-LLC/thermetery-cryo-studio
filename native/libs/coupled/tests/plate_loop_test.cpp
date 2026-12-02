// ============================================================================================
// plate_loop_test.cpp (labels cpu;coupled;coolprop) — E13/P2 LANE gate for
// cryo::coupled::runPlateLoop / runPlateLoopWith (D-E13-8 amended, D-E13-12..16).
//
// Two families in one binary:
//   MOCK gates (a)-(e) drive runPlateLoopWith's injected evaluator (the stage1_cancel
//     synthetic-predicate precedent) and make NO CoolProp call at all: the split/march
//     bookkeeping — analytic ṁ split, the all-E0 manifold, cooperative cancellation, station
//     failure and every refusal — is pinned without paying for a plate solve. One of them reads
//     the native-owned module fixture modules/plateLoop/plateloop-two-asym-analytic.json.
//   REAL gates (f)-(l) run the production path on REAL CoolProp (makeCoolPropBackend +
//     buildSatTable) over the validation/designs/plate-e1-sample-r134a plate, which is why the
//     binary lives inside the CRYO_BUILD_COOLPROP guard. They carry the N = 1 identity proofs
//     (D-E13-20 (b)/(c)), the series/parallel bookkeeping, and the in-process determinism replay.
//
// REALIZED-VALUE PINS. CoolProp-seeded numbers are NOT fixtures (a JSON fixture would promise a
// byte-exactness the DGX libm cannot — D-E13-16): they were produced ONCE by this code, printed
// through the `[plate-loop]` diagnostic lines below, reviewed, and pinned INLINE as named
// constants at the 1e-6 rel tier with exact ints/bools and a bit-identical rerun.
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

#include <nlohmann/json.hpp>

#include "cryo/coolant_table.hpp"
#include "cryo/coupled/plate_loop.hpp"
#include "cryo/plate/channels/satTable.hpp"  // makeSatInterp / SatInterp / SatSample
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/sample.hpp"             // generateSamplePlate (the E1 reference plate)
#include "cryo/plate/simulate.hpp"           // simulatePlate (the plain-path anchor)
#include "cryo/props.hpp"                    // makeCoolPropBackend / buildSatTable
#include "golden.hpp"

namespace cc = cryo::coupled;
namespace cp = cryo::plate;
namespace ct = cryo::testing;

using ct::check;
using ct::exitCode;

namespace {

// --------------------------------------------------------------------------------------------
// Realized-value pins (see the banner). Each was printed by the [plate-loop] line beside it.
// --------------------------------------------------------------------------------------------

/// (h) Series E0 affine-shift ceiling. The E0 Robin problem is A·T = b with A independent of
/// Tcoolant and b linear in it, and the CG start x0 = ΣhA·Tf/ΣhA (assemble.cpp:476-484) shifts
/// with the reference, so two identical stations differ from an exact ΔTc shift only by
/// round-off. OBSERVED worst on this box: 5.6843418860808015e-12 K (Mean reference, Tmax;
/// the Inlet reference lands at 3.07e-12) — pinned at 2× that, and the test additionally fails
/// loudly if the observed value ever exceeds the 1e-6 K affine-CG ceiling.
constexpr double kSeriesScalarTolK = 1.14e-11;
constexpr double kSeriesScalarCeilingK = 1e-6;

/// (i) Series two-phase exit qualities (1 × 2 E1 R134a, ṁ 0.01 kg/s, 120 W per station).
constexpr double kSeriesX1 = 0.26063198525229875;
constexpr double kSeriesX2 = 0.3212691989027624;

/// (k) Parallel ASYMMETRIC real split (2 × 1 E1, 120 W / 192 W, ṁ_total 0.02 kg/s).
constexpr int kAsymSplitIterations = 4;
constexpr bool kAsymSplitConverged = true;   ///< at spreadTol 1e-2 — acceptance (ix)'s expectation
constexpr bool kAsymLedinegg = false;
constexpr double kAsymMdot0 = 0.010382886311156591;
constexpr double kAsymMdot1 = 0.0096171136888434094;
constexpr double kAsymDP0 = 107.68026859012916;
constexpr double kAsymDP1 = 108.36098914141216;
constexpr double kAsymDPCommon = 108.00652620298656;
constexpr double kAsymTotalDuty = 311.99738875907576;

constexpr double kRealRelTol = 1e-6;   ///< the CoolProp-seeded pin tier
constexpr double kMockRelTol = 1e-5;   ///< the analytic mock ṁ tier (acceptance (iii))
constexpr double kMassRelTol = 1e-12;
constexpr double kFieldAbsTolK = 1e-4;  ///< the f32 publish ulp at 300 K is ~3e-5 K

// --------------------------------------------------------------------------------------------
// Formatting / comparison helpers
// --------------------------------------------------------------------------------------------

std::string f17(double v) {
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

std::string joinF17(const std::vector<double>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); i++) {
    if (i != 0) s += ", ";
    s += f17(v[i]);
  }
  return s + "]";
}

void checkRel(const std::string& what, double expected, double actual, double relTol) {
  check(ct::approxEqual(actual, expected, relTol), what,
        "expected=" + f17(expected) + " got=" + f17(actual));
}

std::vector<double> widen(const std::vector<float>& v) {
  std::vector<double> out(v.size());
  for (std::size_t i = 0; i < v.size(); i++) out[i] = static_cast<double>(v[i]);
  return out;
}

std::vector<std::pair<std::string, std::string>> warningPairs(
    const std::vector<cryo::SimWarning>& ws) {
  std::vector<std::pair<std::string, std::string>> out;
  out.reserve(ws.size());
  for (const cryo::SimWarning& w : ws) out.emplace_back(w.code, cryo::toString(w.severity));
  return out;
}

/// Warning identity INCLUDING text and order (the identity gates compare a loop station's plate
/// warnings against the plain run's, which must be the same list byte-for-byte).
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

bool sameCoolantState(const cryo::CoolantState& a, const cryo::CoolantState& b) {
  if (a.pressure != b.pressure || a.enthalpy != b.enthalpy || a.temperature != b.temperature ||
      a.clamped != b.clamped || a.quality.has_value() != b.quality.has_value()) {
    return false;
  }
  return !a.quality.has_value() || *a.quality == *b.quality;
}

/// (l) Determinism: a second run with a FRESH backend and FRESH tables must reproduce every byte.
void checkLoopResultsIdentical(const std::string& what, const cryo::PlateLoopResult& a,
                               const cryo::PlateLoopResult& b) {
  bool same = a.ok == b.ok && a.error == b.error && a.cancelled == b.cancelled &&
              a.dPCommon == b.dPCommon && a.spread == b.spread &&
              a.splitIterations == b.splitIterations && a.splitConverged == b.splitConverged &&
              a.ledinegg == b.ledinegg && a.ratio == b.ratio && a.plateSolves == b.plateSolves &&
              a.totalDuty == b.totalDuty && a.engineVersion == b.engineVersion &&
              sameCoolantState(a.mixedExit, b.mixedExit) && sameWarningsVerbatim(a.warnings, b.warnings) &&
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
  check(same, what + ": rerun with a fresh backend is bit-identical", "");
}

// --------------------------------------------------------------------------------------------
// Input builders
// --------------------------------------------------------------------------------------------

cryo::HeatSourceRect rect(double x, double y, double w, double d, double power,
                          const char* label = nullptr) {
  cryo::HeatSourceRect r;
  r.x = x;
  r.y = y;
  r.w = w;
  r.d = d;
  r.power = power;
  if (label != nullptr) r.label = label;
  return r;
}

cryo::PortBox portBox(double x0, double y0, double z0, double x1, double y1, double z1) {
  cryo::PortBox b;
  b.min = {x0, y0, z0};
  b.max = {x1, y1, z1};
  return b;
}

/// The plate half of validation/designs/plate-e1-sample-r134a.design.json, hand-built: sample
/// plate, voxel 1e-3, copper 390, hCoolant 5000, Tcoolant 273.15 manual, internalChannels.
cryo::PlateSimInput samplePlateBase(double power, const char* label) {
  cryo::PlateSimInput in;
  in.mesh = cp::generateSamplePlate();
  in.voxelSize = 0.001;
  in.material.name = "copper";
  in.material.k = 390;
  in.hCoolant = 5000;
  in.Tcoolant = 273.15;
  in.wettedMode = cryo::WettedMode::InternalChannels;
  in.floodLevel = 0.5;
  in.load.sources = {rect(0.01, 0.01, 0.04, 0.04, power, label)};
  return in;
}

/// The same plate WITH the design's R134a channels block (the two PortBoxes + gungorWinterton).
/// inletEnthalpy stays 0 alongside inletQuality 0.2 — the prep/lane resolves it (the E1 rule).
cryo::PlateSimInput e1SampleInput(double power, const char* label = nullptr) {
  cryo::PlateSimInput in = samplePlateBase(power, label);
  cryo::ChannelFlowSpec ch;
  ch.refrigerant = "R134a";
  ch.mdotTotal = 0.01;
  ch.inletPressure = 300000;
  ch.inletEnthalpy = 0;
  ch.inletQuality = 0.2;
  ch.inlet = portBox(0.0015, 0, 0, 0.004, 0.06, 0.008);
  ch.outlet = portBox(0.056, 0, 0, 0.0585, 0.06, 0.008);
  ch.correlation = cryo::BoilingCorrelation::GungorWinterton;
  in.channels = ch;
  return in;
}

/// Synthetic constant-cp liquid table (D-E13-14's "a test may hand-build one"): h = 4000·(T−250)
/// over T = 250..350 K at 1 K knots, so ΔT = Q/(ṁ·4000) is EXACT at every knot and a series rise
/// can be gated analytically without CoolProp.
cryo::LiquidPropTable syntheticLiquidTable() {
  cryo::LiquidPropTable t;
  t.fluid = "synthetic";
  t.pressure = 2e5;
  t.Tsat = 1e4;  // never reached: the SP_BOILING_ONSET reference is out of the way
  for (int i = 0; i <= 100; i++) {
    const double T = 250.0 + i;
    t.T.push_back(T);
    t.h.push_back(4000.0 * (T - 250.0));
    t.rho.push_back(1000.0);
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4000.0);
  }
  return t;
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

/// A single-phase loop inlet over the synthetic table (T_in 300 K ⇒ h = 4000·50).
cryo::PlateLoopInlet syntheticInlet(double mdotTotal) {
  cryo::PlateLoopInlet in;
  in.fluid = "synthetic";
  in.phase = cryo::LoopPhase::SinglePhase;
  in.mdotTotal = mdotTotal;
  in.pressure = 2e5;
  in.enthalpy = 4000.0 * 50.0;
  in.temperature = 300.0;
  return in;
}

cryo::PlateLoopTables syntheticTables() {
  cryo::PlateLoopTables t;
  t.liquid = syntheticLiquidTable();
  return t;
}

// --------------------------------------------------------------------------------------------
// (a) Mock asymmetric analytic split — modules/plateLoop/plateloop-two-asym-analytic.json
// --------------------------------------------------------------------------------------------
void gateMockAsymAnalytic() {
  const nlohmann::json fixture = ct::loadModuleCase("plateLoop", "plateloop-two-asym-analytic");
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  const std::vector<double> a = ct::loadF64Array(in.at("coefficients"));
  const double exponent = in.at("exponent").get<double>();
  const double dutyW = in.at("dutyW").get<double>();
  const double mdotTotal = in.at("mdotTotal").get<double>();

  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(mdotTotal);
  spec.split.spreadTol = in.at("spreadTol").get<double>();
  if (in.contains("maxIterations")) spec.split.maxIterations = in.at("maxIterations").get<int>();
  spec.branches = {branchOf("b1", {stationOf("b1s1", e1SampleInput(100, "b1"))}),
                   branchOf("b2", {stationOf("b2s1", e1SampleInput(100, "b2"))})};

  // The evaluator keys off the station's rect label (the branch id) — a PlateSimInput carries no
  // station id, and the whole point of the seam is that the lane hands it nothing else.
  const cc::PlateLoopStationEvaluator evaluate =
      [&a, exponent, dutyW](const cryo::PlateSimInput& stationInput,
                            const cryo::PlateLoopTables&) {
        const std::size_t b = *stationInput.load.sources[0].label == "b1" ? 0u : 1u;
        const double m = stationInput.channels->mdotTotal;
        cryo::PlateChannelsResult chr;
        chr.duty = dutyW;
        chr.totalDP = a[b] * std::pow(m, exponent);
        chr.mixedExitEnthalpy = stationInput.channels->inletEnthalpy + dutyW / m;
        cryo::PlateSimResult r;
        r.ok = true;
        r.totalPower = dutyW;
        r.channels = chr;
        return r;
      };

  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, syntheticTables(), evaluate);
  std::vector<double> mdot;
  for (const cryo::PlateLoopBranchResult& b : r.branches) mdot.push_back(b.mdot);
  std::printf("[plate-loop] mock-asym mdot=%s dPCommon=%s splitIterations=%d converged=%d "
              "ledinegg=%d plateSolves=%d totalDuty=%s\n",
              joinF17(mdot).c_str(), f17(r.dPCommon).c_str(), r.splitIterations,
              r.splitConverged ? 1 : 0, r.ledinegg ? 1 : 0, r.plateSolves,
              f17(r.totalDuty).c_str());

  check(r.ok, "mock asym: analytic split", "error=" + r.error.value_or("<none>"));
  check(r.branches.size() == 2, "mock asym: two branches", "");
  const std::vector<double> mdotExp = ct::loadF64Array(e.at("mdot"));
  checkRel("mock asym: mdot[0]", mdotExp[0], mdot[0], kMockRelTol);
  checkRel("mock asym: mdot[1]", mdotExp[1], mdot[1], kMockRelTol);
  check(std::fabs(mdot[0] + mdot[1] - mdotTotal) <= kMassRelTol * mdotTotal,
        "mock asym: exact mass", "Sum=" + f17(mdot[0] + mdot[1]));
  checkRel("mock asym: dPCommon", e.at("dPCommon").get<double>(), r.dPCommon, kMockRelTol);
  check(r.splitIterations == e.at("splitIterations").get<int>(), "mock asym: splitIterations exact",
        "got=" + std::to_string(r.splitIterations));
  check(r.splitConverged == e.at("splitConverged").get<bool>(), "mock asym: splitConverged exact", "");
  check(r.ledinegg == e.at("ledinegg").get<bool>(), "mock asym: ledinegg exact", "");
  check(r.plateSolves == e.at("plateSolves").get<int>(), "mock asym: plateSolves exact",
        "got=" + std::to_string(r.plateSolves));
  check(r.plateSolves == 2 * r.splitIterations, "mock asym: plateSolves == 2 x splitIterations", "");
  checkRel("mock asym: totalDuty", e.at("totalDuty").get<double>(), r.totalDuty, kMockRelTol);

  const cryo::PlateLoopResult r2 = cc::runPlateLoopWith(spec, syntheticTables(), evaluate);
  checkLoopResultsIdentical("mock asym", r, r2);
}

// --------------------------------------------------------------------------------------------
// (b) Mock all-E0 manifold: no hydraulics
// --------------------------------------------------------------------------------------------
void gateMockNoHydraulics() {
  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(0.02);
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200, "b1"))}),
                   branchOf("b2", {stationOf("b2s1", samplePlateBase(200, "b2"))})};

  const cc::PlateLoopStationEvaluator evaluate = [](const cryo::PlateSimInput&,
                                                    const cryo::PlateLoopTables&) {
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = 200;  // == the authored rect, so LOOP_STATION_DUTY_REVISED stays silent
    return r;
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, syntheticTables(), evaluate);

  check(r.ok, "mock all-E0 manifold: no hydraulics", "error=" + r.error.value_or("<none>"));
  check(r.splitIterations == 1, "mock E0: splitIterations 1",
        "got=" + std::to_string(r.splitIterations));
  check(r.spread == 0.0, "mock E0: spread exactly 0", "got=" + f17(r.spread));
  check(r.splitConverged, "mock E0: converged", "");
  check(!r.ledinegg, "mock E0: ledinegg false", "");
  check(r.ratio == 1.0, "mock E0: ratio exactly 1", "got=" + f17(r.ratio));
  check(r.branches[0].mdot == 0.01 && r.branches[1].mdot == 0.01, "mock E0: equal halves",
        f17(r.branches[0].mdot) + " / " + f17(r.branches[1].mdot));
  check(r.plateSolves == 2, "mock E0: plateSolves 2", "got=" + std::to_string(r.plateSolves));

  const ct::WarningSetReport rep = ct::compareWarningSets(
      {{"LOOP_SPLIT_NO_HYDRAULICS", "info"}}, warningPairs(r.warnings));
  check(rep.pass, "mock E0: exactly one LOOP_SPLIT_NO_HYDRAULICS", rep.describe());
}

// --------------------------------------------------------------------------------------------
// (c) Mock cooperative cancellation after 3 solves
// --------------------------------------------------------------------------------------------
void gateMockCancel() {
  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(0.05);
  std::vector<cryo::PlateLoopStationSpec> stations;
  for (int s = 1; s <= 4; s++) {
    stations.push_back(stationOf("b1s" + std::to_string(s), samplePlateBase(200, "b1")));
  }
  spec.branches = {branchOf("b1", std::move(stations))};

  const cc::PlateLoopStationEvaluator evaluate = [](const cryo::PlateSimInput&,
                                                    const cryo::PlateLoopTables&) {
    cryo::PlateSimResult r;
    r.ok = true;
    r.totalPower = 200;
    return r;
  };
  int polls = 0;
  const cc::PlateLoopCancelFn cancel = [&polls]() {
    ++polls;
    return polls >= 4;  // trips BEFORE the fourth solve
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, syntheticTables(), evaluate, {}, cancel);

  check(r.cancelled, "mock cancel after 3 solves", "");
  check(!r.ok, "mock cancel: ok false", "");
  check(r.error.value_or("") == "cancelled", "mock cancel: error 'cancelled'",
        "got=" + r.error.value_or("<none>"));
  check(r.plateSolves == 3, "mock cancel: plateSolves 3", "got=" + std::to_string(r.plateSolves));
  check(r.branches.size() == 1 && r.branches[0].stations.size() == 3,
        "mock cancel: three station results retained",
        "got=" + std::to_string(r.branches.empty() ? 0 : r.branches[0].stations.size()));
}

// --------------------------------------------------------------------------------------------
// (d) Mock station failure
// --------------------------------------------------------------------------------------------
void gateMockStationFailure() {
  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(0.05);
  std::vector<cryo::PlateLoopStationSpec> stations;
  for (int s = 1; s <= 3; s++) {
    const std::string id = "b1s" + std::to_string(s);
    stations.push_back(stationOf(id, samplePlateBase(200, id.c_str())));
  }
  spec.branches = {branchOf("b1", std::move(stations))};

  const cc::PlateLoopStationEvaluator evaluate = [](const cryo::PlateSimInput& stationInput,
                                                    const cryo::PlateLoopTables&) {
    cryo::PlateSimResult r;
    if (*stationInput.load.sources[0].label == "b1s2") {
      r.ok = false;
      r.error = "boom";
      return r;
    }
    r.ok = true;
    r.totalPower = 200;
    return r;
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, syntheticTables(), evaluate);

  check(!r.ok, "mock station failure", "");
  check(r.plateSolves == 2, "mock failure: plateSolves 2", "got=" + std::to_string(r.plateSolves));
  int failed = 0;
  std::string firstMessage;
  for (const cryo::SimWarning& w : r.warnings) {
    if (w.code == "LOOP_STATION_FAILED") {
      if (failed == 0) firstMessage = w.message;
      ++failed;
    }
  }
  check(failed == 1, "mock failure: exactly one LOOP_STATION_FAILED",
        "got=" + std::to_string(failed));
  check(firstMessage.rfind("b1/b1s2: boom", 0) == 0, "mock failure: message names the station",
        "got=" + firstMessage);
  check(r.error.value_or("").rfind("b1/b1s2: boom", 0) == 0, "mock failure: error names the station",
        "got=" + r.error.value_or("<none>"));
}

// --------------------------------------------------------------------------------------------
// (e) Refusals — validation only, never a solve
// --------------------------------------------------------------------------------------------
void checkRefusal(const std::string& what, const cryo::PlateLoopSpec& spec,
                  const cryo::PlateLoopTables& tables, const char* code) {
  int solves = 0;
  const cc::PlateLoopStationEvaluator evaluate = [&solves](const cryo::PlateSimInput&,
                                                           const cryo::PlateLoopTables&) {
    ++solves;
    cryo::PlateSimResult r;
    r.ok = true;
    return r;
  };
  const cryo::PlateLoopResult r = cc::runPlateLoopWith(spec, tables, evaluate);
  check(!r.ok, what + ": ok false", "");
  check(r.plateSolves == 0 && solves == 0, what + ": plateSolves 0",
        "plateSolves=" + std::to_string(r.plateSolves) + " calls=" + std::to_string(solves));
  const ct::WarningSetReport rep = ct::compareWarningSets(
      {{code, code == std::string("LOOP_SPEC_INVALID") ||
                      code == std::string("LOOP_TABLE_MISSING") ||
                      code == std::string("LOOP_STATION_UNSUPPORTED")
                  ? "critical"
                  : "warning"}},
      warningPairs(r.warnings));
  check(rep.pass, what + ": warning set", rep.describe());
  check(r.error.has_value(), what + ": error set", "");
}

void gateRefusals() {
  const cryo::PlateLoopTables tables = syntheticTables();
  {  // E16: invalid method schema refuses before a custom station evaluator/property read.
    cryo::PlateLoopSpec spec;
    cryo::PlateSimInput input;
    cryo::DiscretizationSpec method;
    method.mode = cryo::DiscretizationMode::Adaptive;
    method.adaptive = cryo::AdaptiveDiscretizationPolicy{};
    method.version = 2;
    input.discretization = method;
    spec.branches = {branchOf("b1", {stationOf("b1s1", input)})};
    int evaluations = 0;
    const cc::PlateLoopStationEvaluator evaluate = [&](const cryo::PlateSimInput&, const cryo::PlateLoopTables&) {
      ++evaluations;
      cryo::PlateSimResult r; r.ok = true; return r;
    };
    for (const bool secondary : {false, true}) {
      if (secondary) spec.secondary = cryo::SecondaryLoopSpec{};
      const auto r = cc::runPlateLoopWith(spec, {}, evaluate);
      check(!r.ok && r.plateSolves == 0 && evaluations == 0 && r.warnings.size() == 1 &&
             r.warnings[0].code == "E16_DISCRETIZATION_INVALID",
            "E16: loop/secondary method refusal precedes table reads and custom evaluators");
      const auto direct = cc::runSecondaryLoopWith(spec, {}, evaluate);
      check(!direct.ok && evaluations == 0 && direct.warnings.size() == 1 &&
             direct.warnings[0].code == "E16_DISCRETIZATION_INVALID",
            "E16: direct secondary method refusal precedes table reads and custom evaluators");
    }
    spec.branches[0].stations[0].input.discretization->version = 1;
    spec.branches[0].stations[0].input.discretization->adaptive->maxCells = 9007199254740992LL;
    const auto invalid = cc::runPlateLoopWith(spec, {}, evaluate);
    check(!invalid.ok && evaluations == 0 && invalid.warnings.size() == 1 &&
          invalid.warnings[0].code == "E16_DISCRETIZATION_INVALID",
          "E16: loop invalid typed budget refuses before injected evaluator");
  }

  {  // FloodedPool station
    cryo::PlateLoopSpec spec;
    spec.inlet = syntheticInlet(0.02);
    cryo::PlateSimInput in;
    in.wettedMode = cryo::WettedMode::FloodedPool;
    spec.branches = {branchOf("b1", {stationOf("b1s1", in)})};
    checkRefusal("refusals: flooded pool station", spec, tables, "LOOP_STATION_UNSUPPORTED");
  }
  {  // solveFor present
    cryo::PlateLoopSpec spec;
    spec.inlet = syntheticInlet(0.02);
    cryo::PlateSimInput in;
    cryo::SolveForSpec sf;
    sf.label = "die";
    sf.maxJunctionTemp = 360;
    in.solveFor = sf;
    spec.branches = {branchOf("b1", {stationOf("b1s1", in)})};
    checkRefusal("refusals: solve-for station", spec, tables, "LOOP_STATION_UNSUPPORTED");
  }
  {  // bath present
    cryo::PlateLoopSpec spec;
    spec.inlet = syntheticInlet(0.02);
    cryo::PlateSimInput in;
    in.bath = cryo::BathSpec{};
    spec.branches = {branchOf("b1", {stationOf("b1s1", in)})};
    checkRefusal("refusals: bath station", spec, tables, "LOOP_STATION_UNSUPPORTED");
  }
  // NOTE: "source bodies under channels (P2c)" USED to be refused here. E14/M0 lifted the
  // single-plate SOURCE_BODY_MODE_UNSUPPORTED arm that refusal mirrored, so the loop copy became
  // a divergence (the same design solved standalone and was refused as a station). It is lifted
  // in plate_loop.cpp's validate() and replaced by gate (m) below, which PROVES the station now
  // solves. The refusals that remain are gated above and below, unchanged.
  {  // empty branches
    cryo::PlateLoopSpec spec;
    spec.inlet = syntheticInlet(0.02);
    checkRefusal("refusals: empty branches", spec, tables, "LOOP_SPEC_INVALID");
  }
  {  // two-phase loop, no saturation table
    cryo::PlateLoopSpec spec;
    spec.inlet.fluid = "R134a";
    spec.inlet.phase = cryo::LoopPhase::TwoPhase;
    spec.inlet.mdotTotal = 0.01;
    spec.inlet.pressure = 3e5;
    spec.inlet.enthalpy = 240000;
    cryo::PlateSimInput in;
    spec.branches = {branchOf("b1", {stationOf("b1s1", in)})};
    checkRefusal("refusals: two-phase without a sat table", spec, cryo::PlateLoopTables{},
                 "LOOP_TABLE_MISSING");
  }
}

// --------------------------------------------------------------------------------------------
// (f) 1×1 TwoPhase channels identity vs the plain path (D-E13-20 (b))
// --------------------------------------------------------------------------------------------
struct E1Prep {
  cryo::SatTable table;
  double inletEnthalpy{0};
};

/// prepareChannelsRun's band + quality resolution, VERBATIM (solver_thread.cpp:37-70).
E1Prep prepareE1(cryo::PropsAPI& props) {
  E1Prep out;
  std::vector<cryo::SimWarning> warnings;
  out.table = cryo::buildSatTable(props, "R134a", 0.4 * 300000, 1.6 * 300000, 128, warnings);
  if (out.table.P.empty()) return out;
  cp::SatInterp interp = cp::makeSatInterp(out.table);
  const cp::SatSample sample = interp.at(300000);
  const double x = std::min(1.0, std::max(0.0, 0.2));
  out.inletEnthalpy = sample.hF + x * sample.hfg;
  return out;
}

cryo::PlateLoopInlet r134aInlet(double mdotTotal, double enthalpy) {
  cryo::PlateLoopInlet in;
  in.fluid = "R134a";
  in.phase = cryo::LoopPhase::TwoPhase;
  in.mdotTotal = mdotTotal;
  in.pressure = 300000;
  in.enthalpy = enthalpy;
  return in;
}

cryo::PlateLoopResult runOneByOneTwoPhase(cryo::PropsAPI& props, cryo::SatTable* tableOut,
                                          double* hOut) {
  const E1Prep prep = prepareE1(props);
  if (tableOut != nullptr) *tableOut = prep.table;
  if (hOut != nullptr) *hOut = prep.inletEnthalpy;
  cryo::PlateLoopSpec spec;
  spec.inlet = r134aInlet(0.01, prep.inletEnthalpy);
  spec.branches = {branchOf("b1", {stationOf("b1s1", e1SampleInput(120))})};
  cryo::PlateLoopTables tables;
  tables.sat = prep.table;
  return cc::runPlateLoop(spec, tables);
}

void gateOneByOneTwoPhaseIdentity(cryo::PropsAPI& props) {
  cryo::SatTable table;
  double h = 0;
  const cryo::PlateLoopResult r = runOneByOneTwoPhase(props, &table, &h);
  check(!table.P.empty(), "1x1 twophase: sat table built", "");

  cryo::PlateSimInput plainIn = e1SampleInput(120);
  plainIn.channels->inletEnthalpy = h;  // the prep's ONE resolution site, on a copy
  const cryo::PlateSimResult plain = cp::simulatePlate(plainIn, table);

  check(r.ok, "1x1 twophase channels identity", "error=" + r.error.value_or("<none>"));
  check(r.plateSolves == 1, "1x1 twophase: plateSolves 1", "got=" + std::to_string(r.plateSolves));
  check(r.splitIterations == 0, "1x1 twophase: splitIterations 0",
        "got=" + std::to_string(r.splitIterations));
  check(r.splitConverged, "1x1 twophase: splitConverged", "");
  check(r.spread == 0.0, "1x1 twophase: spread exactly 0", "got=" + f17(r.spread));
  check(r.ratio == 1.0, "1x1 twophase: ratio exactly 1", "got=" + f17(r.ratio));
  check(r.engineVersion == cryo::PLATE_LOOP_ENGINE_VERSION, "1x1 twophase: engineVersion stamped",
        r.engineVersion);
  if (r.branches.empty() || r.branches[0].stations.empty()) return;

  const cryo::PlateSimResult& got = r.branches[0].stations[0].plate;
  check(ct::bitEqualF32(plain.T, got.T), "1x1 twophase: T bitEqualF32", "");
  check(plain.Tmax == got.Tmax, "1x1 twophase: Tmax ==",
        f17(plain.Tmax) + " vs " + f17(got.Tmax));
  check(plain.iterations == got.iterations, "1x1 twophase: iterations ==", "");
  check(plain.channels.has_value() && got.channels.has_value(), "1x1 twophase: channels present", "");
  if (plain.channels.has_value() && got.channels.has_value()) {
    check(plain.channels->totalDP == got.channels->totalDP, "1x1 twophase: totalDP ==",
          f17(plain.channels->totalDP) + " vs " + f17(got.channels->totalDP));
    check(plain.channels->duty == got.channels->duty, "1x1 twophase: duty ==",
          f17(plain.channels->duty) + " vs " + f17(got.channels->duty));
    check(plain.channels->mixedExitEnthalpy == got.channels->mixedExitEnthalpy,
          "1x1 twophase: mixedExitEnthalpy ==", "");
  }
  check(sameWarningsVerbatim(plain.warnings, got.warnings),
        "1x1 twophase: station warnings identical (multiset + text)", "");
}

// --------------------------------------------------------------------------------------------
// (g) 1×1 SinglePhase E0 identity (D-E13-20 (c))
// --------------------------------------------------------------------------------------------
void gateOneByOneSinglePhaseIdentity() {
  cryo::PlateSimInput plainIn = samplePlateBase(200, nullptr);
  plainIn.Tcoolant = 300;
  const cryo::PlateSimResult plain = cp::simulatePlate(plainIn, std::nullopt);

  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(0.05);
  spec.e0Reference = cryo::E0Reference::Inlet;
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200, nullptr))})};
  const cryo::PlateLoopResult r = cc::runPlateLoop(spec, syntheticTables());

  check(r.ok, "1x1 singlephase E0 identity", "error=" + r.error.value_or("<none>"));
  if (r.branches.empty() || r.branches[0].stations.empty()) return;
  const cryo::PlateLoopStationResult& st = r.branches[0].stations[0];
  check(st.Tref == 300.0, "1x1 singlephase: Tref is the authored inlet T verbatim", f17(st.Tref));
  const cryo::PlateSimResult& got = st.plate;
  check(ct::bitEqualF32(plain.T, got.T), "1x1 singlephase: T bitEqualF32", "");
  check(plain.Tmax == got.Tmax, "1x1 singlephase: Tmax ==", "");
  check(plain.TbaseAvg == got.TbaseAvg, "1x1 singlephase: TbaseAvg ==", "");
  check(plain.Rjc == got.Rjc, "1x1 singlephase: Rjc ==", "");
  check(plain.iterations == got.iterations, "1x1 singlephase: iterations ==", "");
  check(sameWarningsVerbatim(plain.warnings, got.warnings),
        "1x1 singlephase: station warnings identical", "");
}

// A real-property water loop must pass the TEC's electrical heat on to the following station.
// Checking the downstream inlet directly detects a loop that still books only authored die watts.
void gateSeriesWaterTec(cryo::PropsAPI& props) {
  cryo::CoolantFluidSpec water;
  water.kind = cryo::CoolantFluidKind::CoolProp;
  water.name = "Water";
  cryo::PlateLoopTables tables;
  tables.liquid = cryo::buildCoolantTable(props, water, 2e5, 290, 340).table;
  check(tables.liquid.has_value(), "series water TEC: CoolProp water table available");
  if (!tables.liquid) return;

  cryo::PlateLoopSpec spec;
  spec.inlet.fluid = "Water";
  spec.inlet.phase = cryo::LoopPhase::SinglePhase;
  spec.inlet.pressure = 2e5;
  spec.inlet.temperature = 300;
  spec.inlet.mdotTotal = 0.02;
  cp::LiquidInterp interp(*tables.liquid);
  spec.inlet.enthalpy = interp.hAtT(300);
  // Reuse the detailed plate's two physical port boxes. The loop owns the station inlet state.
  auto plate = e1SampleInput(20, "TEC");
  plate.channels->phase = cryo::ChannelPhase::SinglePhase;
  plate.channels->refrigerant = "Water";
  plate.channels->inletQuality.reset();
  plate.Tcoolant = 300;
  plate.hCoolant = 1e-3;
  plate.load.sources.front().tec = cryo::TecStageSpec{57, 66, 6.4, 14.4, 300, 3, std::nullopt};
  spec.branches = {branchOf("water", {stationOf("cold plate", plate),
                                      stationOf("downstream", samplePlateBase(5, "heater"))})};
  const auto r = cc::runPlateLoop(spec, tables);
  check(r.ok && r.branches.size() == 1 && r.branches.front().stations.size() == 2,
        "series water TEC: both stations solved", r.error.value_or(""));
  if (!r.ok || r.branches.empty() || r.branches.front().stations.size() != 2) return;
  const auto& cold = r.branches.front().stations.front();
  const auto& next = r.branches.front().stations.back();
  check(cold.plate.channels && cold.plate.channels->converged && cold.plate.tecStages &&
            cold.plate.tecStages->size() == 1, "series water TEC: first station retained the coupled result");
  if (!cold.plate.tecStages || cold.plate.tecStages->empty()) return;
  const auto& stage = cold.plate.tecStages->front();
  const double waterGain = spec.inlet.mdotTotal * (next.inlet.enthalpy - spec.inlet.enthalpy);
  check(cold.powerRequested == 20 && stage.powerElec > 10 &&
            std::abs(waterGain - (20 + stage.powerElec)) < 0.15 &&
            std::abs(r.totalDuty - (waterGain + 5)) < 0.05,
        "series water TEC: electrical plus payload heat reaches the downstream station and loop total",
        "next inlet gained " + f17(waterGain) + " W, electrical input " + f17(stage.powerElec));
}

// --------------------------------------------------------------------------------------------
// (h) Series E0 exact rise (acceptance (vi))
// --------------------------------------------------------------------------------------------
cryo::PlateLoopResult runSeriesE0(cryo::E0Reference ref) {
  cryo::PlateLoopSpec spec;
  spec.inlet = syntheticInlet(0.05);
  spec.e0Reference = ref;
  spec.branches = {branchOf("b1", {stationOf("b1s1", samplePlateBase(200, nullptr)),
                                   stationOf("b1s2", samplePlateBase(200, nullptr))})};
  return cc::runPlateLoop(spec, syntheticTables());
}

void gateSeriesE0() {
  const double dTc = 200.0 / (0.05 * 4000.0);  // 1.0 K exactly
  double worstScalar = 0;

  for (int pass = 0; pass < 2; pass++) {
    const cryo::E0Reference ref = pass == 0 ? cryo::E0Reference::Inlet : cryo::E0Reference::Mean;
    const std::string tag = pass == 0 ? "series E0 (inlet)" : "series E0 (mean)";
    const cryo::PlateLoopResult r = runSeriesE0(ref);
    check(r.ok, tag + ": ok", "error=" + r.error.value_or("<none>"));
    if (!r.ok || r.branches.empty() || r.branches[0].stations.size() != 2) continue;

    const cryo::PlateLoopStationResult& s1 = r.branches[0].stations[0];
    const cryo::PlateLoopStationResult& s2 = r.branches[0].stations[1];

    check(std::fabs((s1.outlet.temperature - s1.inlet.temperature) - dTc) <= 1e-9,
          tag + ": station 1 coolant rise is 1.0 K",
          f17(s1.outlet.temperature - s1.inlet.temperature));
    check(sameCoolantState(s2.inlet, s1.outlet), tag + ": station 2 inlet == station 1 outlet", "");
    check(r.totalDuty == 400.0, tag + ": totalDuty == 400.0", f17(r.totalDuty));
    check(r.plateSolves == 2, tag + ": plateSolves 2", std::to_string(r.plateSolves));
    check(r.splitIterations == 0, tag + ": splitIterations 0", std::to_string(r.splitIterations));

    if (pass == 1) {
      check(std::fabs(s1.Tref - 300.5) <= 1e-9, tag + ": Tref1 == 300.5", f17(s1.Tref));
      check(std::fabs(s2.Tref - 301.5) <= 1e-9, tag + ": Tref2 == 301.5", f17(s2.Tref));
    } else {
      check(s1.Tref == 300.0 && s2.Tref == 301.0, tag + ": Tref 300 / 301",
            f17(s1.Tref) + " / " + f17(s2.Tref));
    }

    // Affine shift over the whole field: T2 == T1 + ΔTc to the f32 publish tier.
    std::vector<double> shifted = widen(s1.plate.T);
    for (std::size_t i = 0; i < shifted.size(); i++) shifted[i] += dTc;
    const std::vector<double> got = widen(s2.plate.T);
    if (shifted.size() != got.size()) {
      check(false, tag + ": field size", "");
    } else {
      const ct::ArrayCompareReport rep = ct::compareF64Arrays(shifted, got, 0.0, kFieldAbsTolK);
      check(rep.pass, tag + ": T2 == T1 + dTc over every voxel", rep.describe());
    }

    const double dTmax = std::fabs(s2.plate.Tmax - s1.plate.Tmax - dTc);
    const double dBase = std::fabs(s2.plate.TbaseAvg - s1.plate.TbaseAvg - dTc);
    worstScalar = std::max(worstScalar, std::max(dTmax, dBase));
    check(dTmax <= kSeriesScalarTolK, tag + ": |Tmax2 - Tmax1 - dTc| <= kSeriesScalarTolK",
          f17(dTmax));
    check(dBase <= kSeriesScalarTolK, tag + ": |TbaseAvg2 - TbaseAvg1 - dTc| <= kSeriesScalarTolK",
          f17(dBase));
    check(std::fabs(s2.plate.Rjc - s1.plate.Rjc) <= 1e-9 * s1.plate.Rjc,
          tag + ": Rjc invariant under the shift", f17(s2.plate.Rjc - s1.plate.Rjc));

    const cryo::PlateLoopResult again = runSeriesE0(ref);
    checkLoopResultsIdentical(tag, r, again);
  }

  std::printf("[plate-loop] series-E0 worst scalar shift residual = %s K (pin %s, ceiling %s)\n",
              f17(worstScalar).c_str(), f17(kSeriesScalarTolK).c_str(),
              f17(kSeriesScalarCeilingK).c_str());
  check(worstScalar <= kSeriesScalarCeilingK,
        "series E0: observed scalar residual is under the affine-CG ceiling", f17(worstScalar));
}

// --------------------------------------------------------------------------------------------
// (i) Series two-phase bookkeeping (acceptance (vii))
// --------------------------------------------------------------------------------------------
cryo::PlateLoopResult runSeriesTwoPhase(cryo::PropsAPI& props, cryo::SatTable* tableOut) {
  const E1Prep prep = prepareE1(props);
  if (tableOut != nullptr) *tableOut = prep.table;
  cryo::PlateLoopSpec spec;
  spec.inlet = r134aInlet(0.01, prep.inletEnthalpy);
  spec.branches = {branchOf("b1", {stationOf("b1s1", e1SampleInput(120)),
                                   stationOf("b1s2", e1SampleInput(120))})};
  cryo::PlateLoopTables tables;
  tables.sat = prep.table;
  return cc::runPlateLoop(spec, tables);
}

void gateSeriesTwoPhase(cryo::PropsAPI& props) {
  cryo::SatTable table;
  const cryo::PlateLoopResult r = runSeriesTwoPhase(props, &table);
  check(r.ok, "series twophase bookkeeping", "error=" + r.error.value_or("<none>"));
  if (!r.ok || r.branches.empty() || r.branches[0].stations.size() != 2) return;

  const double mdot = r.branches[0].mdot;
  double sumDuty = 0;
  for (std::size_t i = 0; i < 2; i++) {
    const cryo::PlateLoopStationResult& st = r.branches[0].stations[i];
    const std::string tag = "series twophase s" + std::to_string(i + 1);
    check(st.plate.channels.has_value(), tag + ": channels present", "");
    if (!st.plate.channels.has_value()) return;
    sumDuty += st.plate.channels->duty;
    check(st.outlet.pressure == st.inlet.pressure - st.plate.channels->totalDP,
          tag + ": P_out == P_in - totalDP", "");
    check(st.outlet.enthalpy == st.inlet.enthalpy + st.duty / mdot,
          tag + ": h_out == h_in + duty/mdot", "");
    cp::SatInterp interp = cp::makeSatInterp(table);
    const cp::SatSample sm = interp.at(st.outlet.pressure);
    const double x = (st.outlet.enthalpy - sm.hF) / sm.hfg;
    check(st.outlet.quality.has_value() && *st.outlet.quality == x,
          tag + ": x_out == (h - hF)/hfg on the same table", "");
  }
  check(sameCoolantState(r.branches[0].stations[1].inlet, r.branches[0].stations[0].outlet),
        "series twophase: station 2 inlet == station 1 outlet", "");
  check(r.totalDuty == sumDuty, "series twophase: totalDuty == sum of channel duties",
        f17(r.totalDuty) + " vs " + f17(sumDuty));

  const double x1 = r.branches[0].stations[0].outlet.quality.value_or(0);
  const double x2 = r.branches[0].stations[1].outlet.quality.value_or(0);
  std::printf("[plate-loop] series-twophase x_out = %s / %s  totalDuty = %s\n", f17(x1).c_str(),
              f17(x2).c_str(), f17(r.totalDuty).c_str());
  checkRel("series twophase: x_out station 1", kSeriesX1, x1, kRealRelTol);
  checkRel("series twophase: x_out station 2", kSeriesX2, x2, kRealRelTol);

  const std::unique_ptr<cryo::PropsAPI> props2 = cryo::makeCoolPropBackend();
  const cryo::PlateLoopResult again = runSeriesTwoPhase(*props2, nullptr);
  checkLoopResultsIdentical("series twophase", r, again);
}

// --------------------------------------------------------------------------------------------
// (j) Parallel identical (acceptance (viii))
// --------------------------------------------------------------------------------------------
cryo::PlateLoopResult runParallel(cryo::PropsAPI& props, double power2) {
  const E1Prep prep = prepareE1(props);
  cryo::PlateLoopSpec spec;
  spec.inlet = r134aInlet(0.02, prep.inletEnthalpy);
  spec.branches = {branchOf("b1", {stationOf("b1s1", e1SampleInput(120))}),
                   branchOf("b2", {stationOf("b2s1", e1SampleInput(power2))})};
  cryo::PlateLoopTables tables;
  tables.sat = prep.table;
  return cc::runPlateLoop(spec, tables);
}

void gateParallelIdentical(cryo::PropsAPI& props) {
  const cryo::PlateLoopResult r = runParallel(props, 120);
  check(r.ok, "parallel identical", "error=" + r.error.value_or("<none>"));
  if (!r.ok || r.branches.size() != 2) return;

  check(r.branches[0].mdot == 0.01 && r.branches[1].mdot == 0.01, "parallel identical: equal halves",
        f17(r.branches[0].mdot) + " / " + f17(r.branches[1].mdot));
  check(r.branches[0].dP == r.branches[1].dP, "parallel identical: dP[0] == dP[1]",
        f17(r.branches[0].dP) + " / " + f17(r.branches[1].dP));
  check(r.dPCommon == r.branches[0].dP, "parallel identical: dPCommon == dP[0]",
        f17(r.dPCommon) + " vs " + f17(r.branches[0].dP));
  check(r.spread == 0.0, "parallel identical: spread exactly 0", f17(r.spread));
  check(r.splitIterations == 1, "parallel identical: splitIterations 1",
        std::to_string(r.splitIterations));
  check(r.splitConverged, "parallel identical: converged", "");
  check(!r.ledinegg, "parallel identical: ledinegg false", "");
  check(r.ratio == 1.0, "parallel identical: ratio exactly 1", f17(r.ratio));
  check(r.plateSolves == 2, "parallel identical: plateSolves 2", std::to_string(r.plateSolves));
  check(ct::bitEqualF32(r.branches[0].stations[0].plate.T, r.branches[1].stations[0].plate.T),
        "parallel identical: station fields bitEqualF32 across branches", "");

  const std::unique_ptr<cryo::PropsAPI> props2 = cryo::makeCoolPropBackend();
  const cryo::PlateLoopResult again = runParallel(*props2, 120);
  checkLoopResultsIdentical("parallel identical", r, again);
}

// --------------------------------------------------------------------------------------------
// (k) Parallel ASYMMETRIC real (acceptance (ix)) — realized on the first run, then pinned
// --------------------------------------------------------------------------------------------
void gateParallelAsymReal(cryo::PropsAPI& props) {
  const cryo::PlateLoopResult r = runParallel(props, 192);
  check(r.ok, "parallel asym real", "error=" + r.error.value_or("<none>"));
  if (!r.ok || r.branches.size() != 2) return;

  std::vector<double> mdot{r.branches[0].mdot, r.branches[1].mdot};
  std::vector<double> dP{r.branches[0].dP, r.branches[1].dP};
  std::printf("[plate-loop] parallel-asym mdot=%s dP=%s dPCommon=%s spread=%s ratio=%s "
              "splitIterations=%d converged=%d ledinegg=%d plateSolves=%d totalDuty=%s\n",
              joinF17(mdot).c_str(), joinF17(dP).c_str(), f17(r.dPCommon).c_str(),
              f17(r.spread).c_str(), f17(r.ratio).c_str(), r.splitIterations,
              r.splitConverged ? 1 : 0, r.ledinegg ? 1 : 0, r.plateSolves,
              f17(r.totalDuty).c_str());

  check(std::fabs(mdot[0] + mdot[1] - 0.02) <= kMassRelTol * 0.02, "parallel asym: exact mass",
        f17(mdot[0] + mdot[1]));
  check(mdot[1] < mdot[0], "parallel asym: the hotter branch carries less flow",
        f17(mdot[1]) + " < " + f17(mdot[0]));
  check(r.splitIterations == kAsymSplitIterations, "parallel asym: splitIterations pinned",
        std::to_string(r.splitIterations));
  check(r.splitConverged == kAsymSplitConverged, "parallel asym: splitConverged pinned", "");
  check(r.ledinegg == kAsymLedinegg, "parallel asym: ledinegg pinned", "");
  check(r.plateSolves == 2 * r.splitIterations, "parallel asym: plateSolves == 2 x splitIterations",
        std::to_string(r.plateSolves));
  if (r.splitConverged) {
    const double mean = 0.5 * (dP[0] + dP[1]);
    const double band = 1e-2 * std::max(mean, 1.0);
    check(std::fabs(dP[0] - r.dPCommon) <= band && std::fabs(dP[1] - r.dPCommon) <= band,
          "parallel asym: every branch dP is inside the spread band", "");
  }
  checkRel("parallel asym: mdot[0]", kAsymMdot0, mdot[0], kRealRelTol);
  checkRel("parallel asym: mdot[1]", kAsymMdot1, mdot[1], kRealRelTol);
  checkRel("parallel asym: dP[0]", kAsymDP0, dP[0], kRealRelTol);
  checkRel("parallel asym: dP[1]", kAsymDP1, dP[1], kRealRelTol);
  checkRel("parallel asym: dPCommon", kAsymDPCommon, r.dPCommon, kRealRelTol);
  checkRel("parallel asym: totalDuty", kAsymTotalDuty, r.totalDuty, kRealRelTol);

  const std::unique_ptr<cryo::PropsAPI> props2 = cryo::makeCoolPropBackend();
  const cryo::PlateLoopResult again = runParallel(*props2, 192);
  checkLoopResultsIdentical("parallel asym", r, again);
}

// --------------------------------------------------------------------------------------------
// (m) E14/M0 CONSISTENCY — a SOURCE BODY on a CHANNELLED station is a legal loop station
// --------------------------------------------------------------------------------------------
// The inconsistency this closes: E14/M0 lifted the single-plate SOURCE_BODY_MODE_UNSUPPORTED arm
// (D-E13-21 / D-E14-2), so a die on a channelled cold plate SOLVES standalone — but
// plate_loop.cpp still refused the identical input as a loop station with LOOP_STATION_UNSUPPORTED
// ("... — P2c"), a copy of a rail that no longer exists. The refusal is lifted; this is the gate
// that makes the lift a fact rather than a deletion.
//
// The rig is the file's own E1 R134a station with its 40 x 40 mm rect REPLACED by a 20 x 20 x 2 mm
// die at 100 W (a rect and a body may not overlap — SOURCE_BODY_RECT_OVERLAP, simulate_prep.hpp —
// so this is a body-only station, which is also the honest shape of the product story: a tray of
// dies on a channelled plate). Pins are `==` where the quantity is an integer or an identity, and
// the station is additionally proved BIT-IDENTICAL to the standalone plate run of the same input,
// which is exactly the equivalence the refusal was breaking.

/// The 20 x 20 x 2 mm die centred on the 60 x 60 sample plate: eps-EXCLUSIVE columns i,j ∈ [20,39]
/// at dx = 1 mm, 2 layers ⇒ 800 voxels (the pin plate::source_body already carries for M0).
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

/// The E1 R134a channelled station carrying ONE body and NO rects.
cryo::PlateSimInput e1BodyStationInput(double bodyPower) {
  cryo::PlateSimInput in = e1SampleInput(0);
  in.load.sources.clear();
  in.sourceBodies = {die20(bodyPower)};
  return in;
}

void gateBodyOnChannelledStation(cryo::PropsAPI& props) {
  const E1Prep prep = prepareE1(props);
  check(!prep.table.P.empty(), "body-station: sat table built", "");
  if (prep.table.P.empty()) return;

  cryo::PlateLoopSpec spec;
  spec.inlet = r134aInlet(0.01, prep.inletEnthalpy);
  spec.branches = {branchOf("b1", {stationOf("b1s1", e1BodyStationInput(100))})};
  cryo::PlateLoopTables tables;
  tables.sat = prep.table;
  const cryo::PlateLoopResult r = cc::runPlateLoop(spec, tables);

  check(r.ok, "body-station: a body on a channelled plate is a legal loop station",
        "error=" + r.error.value_or("<none>"));
  const ct::WarningSetReport rep = ct::compareWarningSets({}, warningPairs(r.warnings));
  check(rep.pass, "body-station: NO loop-level warning at all (the P2c refusal is gone)",
        rep.describe());
  check(r.plateSolves == 1, "body-station: plateSolves == 1",
        "got=" + std::to_string(r.plateSolves));
  if (!r.ok || r.branches.empty() || r.branches[0].stations.empty()) return;

  const cryo::PlateLoopStationResult& st = r.branches[0].stations[0];
  const cryo::PlateSimResult& got = st.plate;

  // The station really ran the COUPLED channels path, not an E0 fallback.
  check(got.channels.has_value(), "body-station: the station carries a channels result", "");
  if (!got.channels.has_value()) return;
  check(st.duty == got.channels->duty, "body-station: station duty == the plate's channel duty",
        f17(st.duty) + " vs " + f17(got.channels->duty));
  check(st.dP == got.channels->totalDP, "body-station: station dP == the plate's channel dP",
        f17(st.dP) + " vs " + f17(got.channels->totalDP));
  check(st.powerRequested == 100.0, "body-station: qEst counts the BODY power (== 100 W)",
        f17(st.powerRequested));

  // The per-body readout survives the loop path (M0 wired &prep.bodyTracks into the three coupled
  // finalizeResult sites; a loop station reaches them through the same simulatePlate call).
  check(got.sourceBodies.has_value() && got.sourceBodies->size() == 1,
        "body-station: the per-body readout is present", "");
  if (!got.sourceBodies.has_value() || got.sourceBodies->empty()) return;
  const cryo::SourceBodyResult& b = (*got.sourceBodies)[0];
  check(b.id == "gpu", "body-station: body id carried", b.id);
  check(b.cellCount == 800, "body-station: 20x20x2 == 800 body voxels",
        std::to_string(b.cellCount));
  check(b.appliedPower == 100.0, "body-station: the body's power was applied", f17(b.appliedPower));
  check(got.grid.nz == 10, "body-station: the grid was augmented downward by 2 layers (8 + 2)",
        std::to_string(got.grid.nz));
  check(got.totalPower == 100.0, "body-station: totalPower == 100 W (body only, no rects)",
        f17(got.totalPower));
  for (const cryo::SimWarning& w : got.warnings) {
    check(w.code != "SOURCE_BODY_MODE_UNSUPPORTED",
          "body-station: the single-plate refusal is lifted too", w.message);
  }
  std::printf("[plate-loop] body-station duty=%s dP=%s Tmax=%s cellCount=%lld TpeakBody=%s "
              "TmatingAvg=%s\n",
              f17(st.duty).c_str(), f17(st.dP).c_str(), f17(got.Tmax).c_str(),
              static_cast<long long>(b.cellCount), f17(b.TpeakBody).c_str(),
              f17(b.TmatingAvg).c_str());

  // THE EQUIVALENCE THE REFUSAL WAS BREAKING: the same input solved standalone must be the same
  // bytes as the station. This is the D-E13-20 (b) N = 1 identity argument, re-run with a body.
  cryo::PlateSimInput plainIn = e1BodyStationInput(100);
  plainIn.channels->inletEnthalpy = prep.inletEnthalpy;  // the prep's ONE resolution site
  const cryo::PlateSimResult plain = cp::simulatePlate(plainIn, prep.table);
  check(plain.ok, "body-station: the standalone run of the same input solves",
        plain.error.value_or(""));
  check(ct::bitEqualF32(plain.T, got.T), "body-station: station T bitEqualF32 the standalone run",
        "");
  check(plain.Tmax == got.Tmax && plain.Rjc == got.Rjc,
        "body-station: Tmax / Rjc == the standalone run",
        f17(plain.Tmax) + " vs " + f17(got.Tmax));
  check(plain.channels.has_value() && plain.channels->duty == got.channels->duty,
        "body-station: channel duty == the standalone run", "");
  check(plain.sourceBodies.has_value() && plain.sourceBodies->size() == 1 &&
            (*plain.sourceBodies)[0].cellCount == b.cellCount &&
            (*plain.sourceBodies)[0].TpeakBody == b.TpeakBody,
        "body-station: the body readout == the standalone run", "");
  check(sameWarningsVerbatim(plain.warnings, got.warnings),
        "body-station: station warnings identical (multiset + text + order)", "");
}

}  // namespace

int main() {
  // (a)-(e): no CoolProp call at all.
  gateMockAsymAnalytic();
  gateMockNoHydraulics();
  gateMockCancel();
  gateMockStationFailure();
  gateRefusals();

  // (g)-(h): the synthetic-table gates need no props either.
  gateOneByOneSinglePhaseIdentity();
  gateSeriesE0();

  // (f), (i)-(l): REAL CoolProp.
  const std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  gateSeriesWaterTec(*props);
  gateOneByOneTwoPhaseIdentity(*props);
  gateSeriesTwoPhase(*props);
  gateParallelIdentical(*props);
  gateParallelAsymReal(*props);
  gateBodyOnChannelledStation(*props);  // (m) E14/M0 consistency

  {  // (l) the 1×1 identity case, re-run on a fresh backend
    const std::unique_ptr<cryo::PropsAPI> props2 = cryo::makeCoolPropBackend();
    const cryo::PlateLoopResult a = runOneByOneTwoPhase(*props, nullptr, nullptr);
    const cryo::PlateLoopResult b = runOneByOneTwoPhase(*props2, nullptr, nullptr);
    checkLoopResultsIdentical("1x1 twophase", a, b);
  }
  return exitCode();
}
