// ============================================================================================
// cycle_golden_test.cpp (labels cpu;coolprop;golden) — Gate C1 cycle parity battery.
//
// For EVERY cycle-* case in validation/golden/cases/ (the 4 committed system goldens, incl. the
// cascade and the segmented-suction one):
//   1. parse the SystemSpec from case.input with cryo_core's json_adapters;
//   2. solve with cryo::cycle::solveSystem + makeCoolPropBackend();
//   3. gate per Gate C1 against expected.result:
//        mdot/Qevap/Qcond/Wcomp/COP/Pe/Pc/P1/P2   ±0.05% (rel)
//        state-point T                            ±0.02 K (abs)
//        state-point h/s/rho                      ±0.05% (rel)
//        state 4 quality x                        ±0.001 (abs)
//        charge total + per-item mass             ±0.05% (rel)
//        lineDrops (per role)                     ±0.1%  (rel), + profiles presence for segmented
//        warning multiset (code,severity)         identical (cryo_test_support comparator)
//        iterations                               ±15%   REPORT-ONLY (never gates)
//   4. determinism: serialize the native result to JSON via the adapters, byte-identical across
//      two in-process solves (per-backend determinism).
//
// A gate failure captures the worst offender (field, case, both values, rel err) per gate class
// and marks the ctest failed — gates are never loosened here.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/cycle/cycle.hpp"
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"
#include "json_adapters.hpp"

using cryo::testing::check;
using cryo::testing::compareWarningSets;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::loadSystemCase;
using cryo::testing::loadSystemExpected;
using nlohmann::json;

namespace {

// The four committed cycle system goldens (Gate C1 critical path).
const std::vector<std::string> kCycleCases = {
    "cycle-single-r134a-txv-noline",
    "cycle-single-r134a-seg8-suction",
    "cycle-single-r290-captube-lines",
    "cycle-cascade-r404a-r23-lines",
};

// Gate C1 tolerances (from the prompt's Gate C1 spec; the case toleranceGates corroborate 5e-4).
constexpr double kRelScalar = 5e-4;    // ±0.05% — mdot/Q*/W/COP/Pe/Pc/P1/P2, state h/s/rho, charge
constexpr double kAbsTK = 0.02;        // ±0.02 K — state-point T
constexpr double kAbsX = 0.001;        // ±0.001 — state 4 quality
constexpr double kRelLineDrop = 1e-3;  // ±0.1% — lineDrops per role
constexpr double kIterFrac = 0.15;     // ±15% — iterations (REPORT-ONLY)

// ---- worst-offender tracking, per gate class ------------------------------------------------
struct WorstOffender {
  bool any{false};
  std::string field;
  std::string caseId;
  double expected{0};
  double actual{0};
  double relErr{0};  // for abs-gated classes, this holds the abs error
  double tol{0};
  bool isAbs{false};
};

std::map<std::string, WorstOffender> gWorst;  // gate-class name -> its worst offender

void recordRel(const std::string& gateClass, const std::string& caseId, const std::string& field,
               double expected, double actual, double tol) {
  const double denom = std::fabs(expected);
  const double relErr = denom > 0 ? std::fabs(actual - expected) / denom
                                  : (actual == expected ? 0 : std::numeric_limits<double>::infinity());
  WorstOffender& w = gWorst[gateClass];
  if (!w.any || relErr > w.relErr) {
    w.any = true;
    w.field = field;
    w.caseId = caseId;
    w.expected = expected;
    w.actual = actual;
    w.relErr = relErr;
    w.tol = tol;
    w.isAbs = false;
  }
  check(relErr <= tol, "[" + gateClass + "] " + caseId + " " + field,
        "expected=" + std::to_string(expected) + " actual=" + std::to_string(actual) +
            " relErr=" + std::to_string(relErr) + " tol=" + std::to_string(tol));
}

void recordAbs(const std::string& gateClass, const std::string& caseId, const std::string& field,
               double expected, double actual, double tol) {
  const double absErr = std::fabs(actual - expected);
  WorstOffender& w = gWorst[gateClass];
  if (!w.any || absErr > w.relErr) {
    w.any = true;
    w.field = field;
    w.caseId = caseId;
    w.expected = expected;
    w.actual = actual;
    w.relErr = absErr;
    w.tol = tol;
    w.isAbs = true;
  }
  check(absErr <= tol, "[" + gateClass + "] " + caseId + " " + field,
        "expected=" + std::to_string(expected) + " actual=" + std::to_string(actual) +
            " absErr=" + std::to_string(absErr) + " tol=" + std::to_string(tol));
}

// (code, severity) multiset from a warnings JSON array.
std::vector<std::pair<std::string, std::string>> warnPairs(const json& warnings) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& w : warnings) {
    out.emplace_back(w.at("code").get<std::string>(), w.at("severity").get<std::string>());
  }
  return out;
}

// Find a state point by id in a statePoints JSON array; nullptr when absent.
const json* findState(const json& statePoints, const std::string& id) {
  for (const auto& p : statePoints) {
    if (p.at("id").get<std::string>() == id) return &p;
  }
  return nullptr;
}

// Gate one loop's scalars, state points, lineDrops and charge.
void gateLoop(const std::string& caseId, const json& expLoop, const json& gotLoop) {
  const std::string lid = expLoop.at("loopId").get<std::string>();
  const std::string pfx = lid + ".";

  // ---- primary scalars (±0.05%) ----
  for (const char* f : {"massFlow", "Qevap", "Qcond", "Wcomp", "COP", "Pe", "Pc"}) {
    recordRel("scalar", caseId, pfx + f, expLoop.at(f).get<double>(), gotLoop.at(f).get<double>(),
              kRelScalar);
  }
  // Flange pressures P1/P2 present iff active lines or evapDP.
  for (const char* f : {"P1", "P2"}) {
    if (expLoop.contains(f)) {
      check(gotLoop.contains(f), "[scalar] " + caseId + " " + pfx + f + " present",
            "expected present, native absent");
      if (gotLoop.contains(f))
        recordRel("scalar", caseId, pfx + f, expLoop.at(f).get<double>(),
                  gotLoop.at(f).get<double>(), kRelScalar);
    } else {
      check(!gotLoop.contains(f), "[scalar] " + caseId + " " + pfx + f + " absent",
            "expected absent, native present");
    }
  }

  // ---- state points: T ±0.02 K, h/s/rho ±0.05%, x(state 4) ±0.001 ----
  for (const auto& ep : expLoop.at("statePoints")) {
    const std::string id = ep.at("id").get<std::string>();
    const json* gpPtr = findState(gotLoop.at("statePoints"), id);
    check(gpPtr != nullptr, "[state] " + caseId + " " + pfx + "point " + id + " present");
    if (!gpPtr) continue;
    const json& gp = *gpPtr;
    recordAbs("stateT", caseId, pfx + "sp" + id + ".T", ep.at("T").get<double>(),
              gp.at("T").get<double>(), kAbsTK);
    for (const char* f : {"h", "s", "rho"}) {
      recordRel("stateHSRho", caseId, pfx + "sp" + id + "." + f, ep.at(f).get<double>(),
                gp.at(f).get<double>(), kRelScalar);
    }
    // Quality: null in both single-phase; state 4 is the two-phase point gated to ±0.001.
    const bool eNull = ep.at("quality").is_null();
    const bool gNull = gp.at("quality").is_null();
    if (id == "4") {
      check(eNull == gNull, "[stateX] " + caseId + " " + pfx + "sp4.x nullness matches",
            "expected null=" + std::to_string(eNull) + " native null=" + std::to_string(gNull));
      if (!eNull && !gNull) {
        recordAbs("stateX", caseId, pfx + "sp4.x", ep.at("quality").get<double>(),
                  gp.at("quality").get<double>(), kAbsX);
      }
    } else {
      // Other points: nullness parity (quality is not otherwise gated numerically by C1).
      check(eNull == gNull, "[stateX] " + caseId + " " + pfx + "sp" + id + ".x nullness matches",
            "expected null=" + std::to_string(eNull) + " native null=" + std::to_string(gNull));
    }
  }

  // ---- lineDrops (±0.1%) + profiles presence ----
  if (expLoop.contains("lineDrops")) {
    check(gotLoop.contains("lineDrops"), "[lineDrops] " + caseId + " " + lid + " lineDrops present");
    if (gotLoop.contains("lineDrops")) {
      const json& eld = expLoop.at("lineDrops");
      const json& gld = gotLoop.at("lineDrops");
      for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
        recordRel("lineDrops", caseId, pfx + "lineDrops." + role, eld.at(role).get<double>(),
                  gld.at(role).get<double>(), kRelLineDrop);
      }
      // Profiles presence (segmented case): each role present in expected must be present in native.
      if (eld.contains("profiles")) {
        check(gld.contains("profiles"),
              "[lineDrops] " + caseId + " " + lid + " lineDrops.profiles present");
        if (gld.contains("profiles")) {
          const json& ep = eld.at("profiles");
          const json& gpr = gld.at("profiles");
          for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
            if (ep.contains(role)) {
              check(gpr.contains(role),
                    "[lineDrops] " + caseId + " " + lid + " profiles." + role + " present");
              if (gpr.contains(role)) {
                check(ep.at(role).size() == gpr.at(role).size(),
                      "[lineDrops] " + caseId + " " + lid + " profiles." + role + " length",
                      "expected " + std::to_string(ep.at(role).size()) + " native " +
                          std::to_string(gpr.at(role).size()));
              }
            }
          }
        }
      }
    }
  }

  // ---- charge (total + per-item mass, ±0.05%) ----
  if (expLoop.contains("charge")) {
    check(gotLoop.contains("charge"), "[charge] " + caseId + " " + lid + " charge present");
    if (gotLoop.contains("charge")) {
      const json& ec = expLoop.at("charge");
      const json& gc = gotLoop.at("charge");
      recordRel("charge", caseId, pfx + "charge.total", ec.at("total").get<double>(),
                gc.at("total").get<double>(), kRelScalar);
      const json& eItems = ec.at("items");
      const json& gItems = gc.at("items");
      check(eItems.size() == gItems.size(), "[charge] " + caseId + " " + lid + " item count",
            "expected " + std::to_string(eItems.size()) + " native " +
                std::to_string(gItems.size()));
      // Items are one-per-segment/role in a deterministic push order — compare index-wise.
      const std::size_t nItems = std::min(eItems.size(), gItems.size());
      for (std::size_t i = 0; i < nItems; i++) {
        const std::string seg = eItems[i].at("segment").get<std::string>();
        check(gItems[i].at("segment").get<std::string>() == seg,
              "[charge] " + caseId + " " + lid + " item " + std::to_string(i) + " segment order",
              "expected " + seg + " native " + gItems[i].at("segment").get<std::string>());
        recordRel("charge", caseId, pfx + "charge." + seg + ".mass",
                  eItems[i].at("mass").get<double>(), gItems[i].at("mass").get<double>(),
                  kRelScalar);
      }
    }
  }
}

void runCase(const std::string& caseId) {
  json caseDoc;
  json expected;
  try {
    caseDoc = loadSystemCase(caseId);
    expected = loadSystemExpected(caseId);
  } catch (const std::exception& e) {
    fail("cannot load golden " + caseId, e.what());
    return;
  }

  // Parse the SystemSpec from case.input via the cryo_core adapters.
  cryo::SystemSpec spec;
  try {
    spec = caseDoc.at("input").get<cryo::SystemSpec>();
  } catch (const std::exception& e) {
    fail(caseId + ": SystemSpec parse failed", e.what());
    return;
  }

  // Solve twice in-process for the per-backend determinism byte-check (each gets its own backend
  // so the property cache is fresh, mirroring the TS worker-owns-props determinism contract).
  auto props1 = cryo::makeCoolPropBackend();
  const cryo::SystemResult r1 = cryo::cycle::solveSystem(spec, *props1);
  auto props2 = cryo::makeCoolPropBackend();
  const cryo::SystemResult r2 = cryo::cycle::solveSystem(spec, *props2);

  json j1 = r1;  // ADL to_json(SystemResult)
  json j2 = r2;
  const std::string s1 = j1.dump();
  const std::string s2 = j2.dump();
  check(s1 == s2, "[determinism] " + caseId + " result byte-identical across two solves");

  const json& exp = expected.at("result");
  check(r1.ok, "[solve] " + caseId + " ok", r1.error.value_or(""));
  check(exp.at("ok").get<bool>() == r1.ok, "[solve] " + caseId + " ok matches expected");

  // ---- system-level scalars ----
  recordRel("scalar", caseId, "netCapacity", exp.at("netCapacity").get<double>(), r1.netCapacity,
            kRelScalar);
  recordRel("scalar", caseId, "systemCOP", exp.at("systemCOP").get<double>(), r1.systemCOP,
            kRelScalar);
  if (exp.contains("cascadeQ")) {
    check(r1.cascadeQ.has_value(), "[scalar] " + caseId + " cascadeQ present");
    if (r1.cascadeQ.has_value())
      recordRel("scalar", caseId, "cascadeQ", exp.at("cascadeQ").get<double>(), *r1.cascadeQ,
                kRelScalar);
  }

  // ---- warning multiset (system-level, order-normalized) ----
  const auto expWarn = warnPairs(exp.at("warnings"));
  const auto gotWarn = warnPairs(j1.at("warnings"));
  const cryo::testing::WarningSetReport wrep = compareWarningSets(expWarn, gotWarn);
  check(wrep.pass, "[warnings] " + caseId + " system warning multiset identical", wrep.describe());

  // ---- per-loop ----
  const json& expLoops = exp.at("loops");
  check(j1.at("loops").size() == expLoops.size(), "[solve] " + caseId + " loop count",
        "expected " + std::to_string(expLoops.size()) + " native " +
            std::to_string(j1.at("loops").size()));
  const std::size_t nLoops = std::min(expLoops.size(), j1.at("loops").size());
  for (std::size_t i = 0; i < nLoops; i++) {
    gateLoop(caseId, expLoops[i], j1.at("loops")[i]);
  }

  // ---- iterations (REPORT-ONLY, ±15% informational) ----
  const int itExp = exp.at("iterations").get<int>();
  const int itGot = r1.iterations;
  const double itFrac =
      itExp > 0 ? std::fabs(itGot - itExp) / static_cast<double>(itExp) : (itGot == 0 ? 0 : 1);
  std::printf("[iterations] %s native=%d fixture=%d frac=%.3f (%s, REPORT-ONLY)\n", caseId.c_str(),
              itGot, itExp, itFrac, itFrac <= kIterFrac ? "within 15%" : "OUTSIDE 15%");
}

}  // namespace

int main() {
  for (const std::string& caseId : kCycleCases) {
    std::printf("==== %s ====\n", caseId.c_str());
    runCase(caseId);
  }

  // ---- per-gate-class worst-offender table ----
  std::printf("\n---- Gate C1 worst-offender table ----\n");
  for (const auto& [gateClass, w] : gWorst) {
    if (!w.any) continue;
    std::printf("[%-12s] worst: %-40s exp=%.10g got=%.10g %s=%.3e (tol %.3e) case=%s\n",
                gateClass.c_str(), w.field.c_str(), w.expected, w.actual,
                w.isAbs ? "absErr" : "relErr", w.relErr, w.tol, w.caseId.c_str());
  }

  return exitCode();
}
