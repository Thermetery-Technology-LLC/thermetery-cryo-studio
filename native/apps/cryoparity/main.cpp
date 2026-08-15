// ============================================================================================
// cryoparity/main.cpp — the parity-ledger CLI (C1 hardening; design D-N7 + C1-hardening row).
//
// Builds a fail-closed coverage ledger for EVERY native-vs-golden system case in one invocation.
// Cases supported by this aggregate runner execute here; specialized cases are recorded as
// delegated to their named ctest owner from validation/golden/native-ownership.json.
//
// What it executes, according to the validated ownership ledger (sorted, deterministic):
//   * run-cycle    → parse SystemSpec, solveSystem + makeCoolPropBackend, gate to Gate C1.
//   * run-plate-e0 → conduction backend (CPU by default; --backend gpu ⇒ makeConductionBackend
//                    with Gpu preference — degrades to CPU with a reason if no device), gate
//                    |ΔT|∞ ≤ 1e-3 K + Rjc ±0.05% (grid+solid consumed FROM the expected fixture,
//                    exactly like conduction_golden_test).
//   * delegated    → record the specialized nativeGate AND verify it resolves to a ctest actually
//                    registered in this build (the generated CTestTestfile.cmake tree). An
//                    unregistered owner FAILS the case (review contracts#4 / D-E7-17) — a delegated
//                    entry naming a non-existent gate must not ship parity-green and unverified.
//
// GATE LOGIC PROVENANCE: ownership/discovery is shared through cryo_test_support. Numeric gate
// orchestration remains a deliberate local duplicate of cycle_golden_test and
// conduction_golden_test; tolerances and gate classes must drift together with those suites.
//
// DETERMINISM: no wall-clock timestamps anywhere in the ledger body — the git sha keys it, and
// byte-identical reruns for the same sha+backend must hold. --check-determinism runs the whole
// battery twice and asserts the two serialized ledgers are byte-identical.
//
// EXIT CODES: 0 all executed cases pass and every case has an owner; 1 any fail;
//             2 usage/environment/ownership-ledger error.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/conduction.hpp"
#include "cryo/cycle/cycle.hpp"
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "faces.hpp"    // conduction private src: classifyVoids / collectBoundaryFaces / findLoadedCells
#include "golden.hpp"   // cryo_test_support: loaders + comparators + validationRoot
#include "json_adapters.hpp"  // cryo_core: SystemSpec parse, SystemResult serialize (ADL)

#ifndef CRYO_GIT_SHA
#define CRYO_GIT_SHA "unknown"
#endif
#ifndef CRYO_VALIDATION_DIR_DEFAULT
#define CRYO_VALIDATION_DIR_DEFAULT ""
#endif
// The CMake build root (CMAKE_BINARY_DIR) whose generated CTestTestfile.cmake tree is the ground
// truth for which ctests are registered in THIS build — the delegated-owner gate reads it.
#ifndef CRYO_CTEST_MANIFEST_DIR_DEFAULT
#define CRYO_CTEST_MANIFEST_DIR_DEFAULT ""
#endif

namespace {

namespace fs = std::filesystem;

using nlohmann::json;

// Root of the generated CTest manifest tree. $CRYO_CTEST_MANIFEST_DIR wins (ctest exports it),
// else the compile-time default baked to CMAKE_BINARY_DIR — the same dual mechanism validationRoot
// uses for the goldens.
std::string ctestManifestRoot() {
  if (const char* env = std::getenv("CRYO_CTEST_MANIFEST_DIR"); env != nullptr && env[0] != '\0') {
    return env;
  }
  return CRYO_CTEST_MANIFEST_DIR_DEFAULT;
}

// Collect every ctest NAME registered in this build by scanning the generated CTestTestfile.cmake
// tree for `add_test([=[NAME]=] ...)` — the ground-truth registry for the current build
// configuration (delegated-owner gate, review contracts#4 / D-E7-17). Returns a sorted set
// (deterministic — the ledger's --check-determinism byte-identity depends on it). An empty result
// (manifest dir unavailable, e.g. a relocated binary run outside ctest) signals "cannot verify" to
// the caller, which then preserves the prior label-only behavior rather than failing spuriously.
std::set<std::string> registeredCtestGates() {
  std::set<std::string> gates;
  const std::string root = ctestManifestRoot();
  std::error_code ec;
  if (root.empty() || !fs::exists(root, ec)) return gates;
  const std::string key = "add_test([=[";
  for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
       it != fs::recursive_directory_iterator(); it.increment(ec)) {
    if (ec) break;
    const fs::directory_entry& entry = *it;
    if (!entry.is_regular_file(ec)) continue;
    if (entry.path().filename() != "CTestTestfile.cmake") continue;
    std::ifstream in(entry.path(), std::ios::binary);
    std::string line;
    while (std::getline(in, line)) {
      const std::size_t a = line.find(key);
      if (a == std::string::npos) continue;
      const std::size_t s = a + key.size();
      const std::size_t e = line.find("]=]", s);
      if (e == std::string::npos) continue;
      gates.insert(line.substr(s, e - s));
    }
  }
  return gates;
}
// ordered_json: preserves insertion order so the ledger byte-layout is stable and readable.
using ojson = nlohmann::ordered_json;

// ---- Gate C1 tolerances (cycle) — IDENTICAL to cycle_golden_test.cpp ------------------------
constexpr double kRelScalar = 5e-4;    // ±0.05% — mdot/Q*/W/COP/Pe/Pc/P1/P2, state h/s/rho, charge
constexpr double kAbsTK = 0.02;        // ±0.02 K — state-point T
constexpr double kAbsX = 0.001;        // ±0.001 — state 4 quality
constexpr double kRelLineDrop = 1e-3;  // ±0.1% — lineDrops per role

// ---- Gate tolerances (conduction) — IDENTICAL to conduction_golden_test.cpp ----------------
constexpr double kDtMaxK = 1e-3;       // |ΔT|∞ ≤ 1e-3 K over solid cells
constexpr double kRjcRel = 5e-4;       // Rjc within ±0.05%

// ============================================================================================
// Worst-offender tracking, per gate class (mirrors WorstOffender in cycle_golden_test.cpp).
// Accumulated PER CASE so the ledger can record each case's worst offenders per gate class.
// ============================================================================================
struct WorstOffender {
  bool any{false};
  std::string field;
  double expected{0};
  double actual{0};
  double err{0};    // relErr for rel classes, absErr for abs classes
  double tol{0};
  bool isAbs{false};
};

class CaseGates {
 public:
  // A single case's accumulation state.
  std::map<std::string, WorstOffender> worst;  // gate-class -> worst offender
  bool failed{false};                          // any hard check failed
  std::vector<std::string> failNotes;          // human failure notes (structural mismatches etc.)

  void recordRel(const std::string& gateClass, const std::string& field, double expected,
                 double actual, double tol) {
    const double denom = std::fabs(expected);
    const double relErr = denom > 0
                              ? std::fabs(actual - expected) / denom
                              : (actual == expected ? 0.0 : std::numeric_limits<double>::infinity());
    updateWorst(gateClass, field, expected, actual, relErr, tol, /*isAbs=*/false);
    if (!(relErr <= tol)) {
      failed = true;
    }
  }

  void recordAbs(const std::string& gateClass, const std::string& field, double expected,
                 double actual, double tol) {
    const double absErr = std::fabs(actual - expected);
    updateWorst(gateClass, field, expected, actual, absErr, tol, /*isAbs=*/true);
    if (!(absErr <= tol)) {
      failed = true;
    }
  }

  // Structural / presence check (nullness, count, ordering). Not a numeric gate class.
  void structural(bool ok, const std::string& note) {
    if (!ok) {
      failed = true;
      failNotes.push_back(note);
    }
  }

 private:
  void updateWorst(const std::string& gateClass, const std::string& field, double expected,
                   double actual, double err, double tol, bool isAbs) {
    WorstOffender& w = worst[gateClass];
    if (!w.any || err > w.err) {
      w.any = true;
      w.field = field;
      w.expected = expected;
      w.actual = actual;
      w.err = err;
      w.tol = tol;
      w.isAbs = isAbs;
    }
  }
};

// Emit a gate-class -> worst-offender object into the ledger case entry.
ojson worstToJson(const CaseGates& g) {
  ojson out = ojson::object();
  // Deterministic key order: std::map is already sorted by gate-class name.
  for (const auto& [gateClass, w] : g.worst) {
    if (!w.any) continue;
    ojson e = ojson::object();
    e["field"] = w.field;
    e["expected"] = w.expected;
    e["actual"] = w.actual;
    e[w.isAbs ? "absErr" : "relErr"] = w.err;
    e["tol"] = w.tol;
    out[gateClass] = e;
  }
  return out;
}

// ============================================================================================
// Cycle gating — LOCAL DUPLICATION of cycle_golden_test.cpp's gateLoop / runCase gate body.
// ============================================================================================

std::vector<std::pair<std::string, std::string>> warnPairs(const json& warnings) {
  std::vector<std::pair<std::string, std::string>> out;
  for (const auto& w : warnings) {
    out.emplace_back(w.at("code").get<std::string>(), w.at("severity").get<std::string>());
  }
  return out;
}

const json* findState(const json& statePoints, const std::string& id) {
  for (const auto& p : statePoints) {
    if (p.at("id").get<std::string>() == id) return &p;
  }
  return nullptr;
}

void gateLoop(CaseGates& g, const json& expLoop, const json& gotLoop) {
  const std::string lid = expLoop.at("loopId").get<std::string>();
  const std::string pfx = lid + ".";

  // ---- primary scalars (±0.05%) ----
  for (const char* f : {"massFlow", "Qevap", "Qcond", "Wcomp", "COP", "Pe", "Pc"}) {
    g.recordRel("scalar", pfx + f, expLoop.at(f).get<double>(), gotLoop.at(f).get<double>(),
                kRelScalar);
  }
  // Flange pressures P1/P2 present iff active lines or evapDP.
  for (const char* f : {"P1", "P2"}) {
    if (expLoop.contains(f)) {
      g.structural(gotLoop.contains(f), pfx + std::string(f) + " expected present, native absent");
      if (gotLoop.contains(f))
        g.recordRel("scalar", pfx + f, expLoop.at(f).get<double>(), gotLoop.at(f).get<double>(),
                    kRelScalar);
    } else {
      g.structural(!gotLoop.contains(f), pfx + std::string(f) + " expected absent, native present");
    }
  }

  // ---- state points: T ±0.02 K, h/s/rho ±0.05%, x(state 4) ±0.001 ----
  for (const auto& ep : expLoop.at("statePoints")) {
    const std::string id = ep.at("id").get<std::string>();
    const json* gpPtr = findState(gotLoop.at("statePoints"), id);
    g.structural(gpPtr != nullptr, pfx + "point " + id + " present");
    if (!gpPtr) continue;
    const json& gp = *gpPtr;
    g.recordAbs("stateT", pfx + "sp" + id + ".T", ep.at("T").get<double>(), gp.at("T").get<double>(),
                kAbsTK);
    for (const char* f : {"h", "s", "rho"}) {
      g.recordRel("stateHSRho", pfx + "sp" + id + "." + f, ep.at(f).get<double>(),
                  gp.at(f).get<double>(), kRelScalar);
    }
    const bool eNull = ep.at("quality").is_null();
    const bool gNull = gp.at("quality").is_null();
    if (id == "4") {
      g.structural(eNull == gNull, pfx + "sp4.x nullness mismatch");
      if (!eNull && !gNull) {
        g.recordAbs("stateX", pfx + "sp4.x", ep.at("quality").get<double>(),
                    gp.at("quality").get<double>(), kAbsX);
      }
    } else {
      g.structural(eNull == gNull, pfx + "sp" + id + ".x nullness mismatch");
    }
  }

  // ---- lineDrops (±0.1%) + profiles presence ----
  if (expLoop.contains("lineDrops")) {
    g.structural(gotLoop.contains("lineDrops"), lid + " lineDrops present");
    if (gotLoop.contains("lineDrops")) {
      const json& eld = expLoop.at("lineDrops");
      const json& gld = gotLoop.at("lineDrops");
      for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
        g.recordRel("lineDrops", pfx + "lineDrops." + role, eld.at(role).get<double>(),
                    gld.at(role).get<double>(), kRelLineDrop);
      }
      if (eld.contains("profiles")) {
        g.structural(gld.contains("profiles"), lid + " lineDrops.profiles present");
        if (gld.contains("profiles")) {
          const json& epr = eld.at("profiles");
          const json& gpr = gld.at("profiles");
          for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
            if (epr.contains(role)) {
              g.structural(gpr.contains(role), lid + " profiles." + role + " present");
              if (gpr.contains(role)) {
                g.structural(epr.at(role).size() == gpr.at(role).size(),
                             lid + " profiles." + role + " length mismatch");
              }
            }
          }
        }
      }
    }
  }

  // ---- charge (total + per-item mass, ±0.05%) ----
  if (expLoop.contains("charge")) {
    g.structural(gotLoop.contains("charge"), lid + " charge present");
    if (gotLoop.contains("charge")) {
      const json& ec = expLoop.at("charge");
      const json& gc = gotLoop.at("charge");
      g.recordRel("charge", pfx + "charge.total", ec.at("total").get<double>(),
                  gc.at("total").get<double>(), kRelScalar);
      const json& eItems = ec.at("items");
      const json& gItems = gc.at("items");
      g.structural(eItems.size() == gItems.size(), lid + " charge item count mismatch");
      const std::size_t nItems = std::min(eItems.size(), gItems.size());
      for (std::size_t i = 0; i < nItems; i++) {
        const std::string seg = eItems[i].at("segment").get<std::string>();
        g.structural(gItems[i].at("segment").get<std::string>() == seg,
                     lid + " charge item " + std::to_string(i) + " segment order mismatch");
        g.recordRel("charge", pfx + "charge." + seg + ".mass", eItems[i].at("mass").get<double>(),
                    gItems[i].at("mass").get<double>(), kRelScalar);
      }
    }
  }
}

// Runs one cycle-* case. Fills `entry` (a ledger case object) and returns "pass"/"fail".
std::string runCycleCase(const std::string& caseId, ojson& entry) {
  CaseGates g;

  json caseDoc;
  json expected;
  try {
    caseDoc = cryo::testing::loadSystemCase(caseId);
    expected = cryo::testing::loadSystemExpected(caseId);
  } catch (const std::exception& e) {
    g.structural(false, std::string("cannot load golden: ") + e.what());
    entry["note"] = std::string("load failed: ") + e.what();
    entry["worst"] = worstToJson(g);
    return "fail";
  }

  cryo::SystemSpec spec;
  try {
    spec = caseDoc.at("input").get<cryo::SystemSpec>();
  } catch (const std::exception& e) {
    entry["note"] = std::string("SystemSpec parse failed: ") + e.what();
    return "fail";
  }

  // Solve twice in-process for the per-backend determinism byte-check (each gets its own backend
  // so the property cache is fresh — mirrors the TS worker-owns-props determinism contract).
  auto props1 = cryo::makeCoolPropBackend();
  const cryo::SystemResult r1 = cryo::cycle::solveSystem(spec, *props1);
  auto props2 = cryo::makeCoolPropBackend();
  const cryo::SystemResult r2 = cryo::cycle::solveSystem(spec, *props2);

  json j1 = r1;  // ADL to_json(SystemResult)
  json j2 = r2;
  g.structural(j1.dump() == j2.dump(), "result not byte-identical across two solves");

  const json& exp = expected.at("result");
  g.structural(r1.ok, r1.ok ? "" : ("solve not ok: " + r1.error.value_or("")));
  g.structural(exp.at("ok").get<bool>() == r1.ok, "ok mismatch vs expected");

  // ---- system-level scalars ----
  g.recordRel("scalar", "netCapacity", exp.at("netCapacity").get<double>(), r1.netCapacity,
              kRelScalar);
  g.recordRel("scalar", "systemCOP", exp.at("systemCOP").get<double>(), r1.systemCOP, kRelScalar);
  if (exp.contains("cascadeQ")) {
    g.structural(r1.cascadeQ.has_value(), "cascadeQ expected present, native absent");
    if (r1.cascadeQ.has_value())
      g.recordRel("scalar", "cascadeQ", exp.at("cascadeQ").get<double>(), *r1.cascadeQ, kRelScalar);
  }

  // ---- warning multiset (system-level, order-normalized) ----
  const auto expWarn = warnPairs(exp.at("warnings"));
  const auto gotWarn = warnPairs(j1.at("warnings"));
  const cryo::testing::WarningSetReport wrep = cryo::testing::compareWarningSets(expWarn, gotWarn);
  g.structural(wrep.pass, "system warning multiset: " + wrep.describe());

  // ---- per-loop ----
  const json& expLoops = exp.at("loops");
  g.structural(j1.at("loops").size() == expLoops.size(), "loop count mismatch");
  const std::size_t nLoops = std::min(expLoops.size(), j1.at("loops").size());
  for (std::size_t i = 0; i < nLoops; i++) {
    gateLoop(g, expLoops[i], j1.at("loops")[i]);
  }

  entry["worst"] = worstToJson(g);
  if (!g.failNotes.empty()) {
    entry["failNotes"] = g.failNotes;  // sorted by insertion; deterministic per fixed traversal
  }
  return g.failed ? "fail" : "pass";
}

// ============================================================================================
// Conduction gating — LOCAL DUPLICATION of conduction_golden_test.cpp's plate-e0 solve/gate.
// Grid + solid are consumed FROM THE EXPECTED FIXTURE (self-contained; no voxelization).
// ============================================================================================

using namespace cryo::conduction;

std::string runPlateE0Case(const std::string& caseId, bool useGpu, ojson& entry,
                           std::string& backendKindOut, std::string& fallbackReasonOut) {
  CaseGates g;

  json caseJson;
  json expJson;
  try {
    caseJson = cryo::testing::loadSystemCase(caseId);
    expJson = cryo::testing::loadSystemExpected(caseId);
  } catch (const std::exception& e) {
    entry["note"] = std::string("load failed: ") + e.what();
    return "fail";
  }

  try {
    const json& input = caseJson.at("input");
    const json& result = expJson.at("result");

    const int64_t nx = result.at("grid").at("nx").get<int64_t>();
    const int64_t ny = result.at("grid").at("ny").get<int64_t>();
    const int64_t nz = result.at("grid").at("nz").get<int64_t>();
    const double dx = result.at("grid").at("dx").get<double>();
    const std::vector<uint8_t> solid = cryo::testing::loadU8Array(result.at("solid"));
    const std::vector<double> Texp = cryo::testing::loadF64Array(result.at("T"));

    const double k = input.at("material").at("k").get<double>();
    const double hCoolant = input.at("hCoolant").get<double>();
    const double Tcoolant = input.at("Tcoolant").get<double>();
    const std::string wettedModeStr = input.at("wettedMode").get<std::string>();
    const WettedMode wettedMode = wettedModeStr == "internalChannels"
                                      ? WettedMode::InternalChannels
                                      : WettedMode::AllExceptBase;

    GridView grid;
    grid.nx = nx;
    grid.ny = ny;
    grid.nz = nz;
    grid.dx = dx;
    grid.solid = &solid;

    const std::vector<uint8_t> cls = classifyVoids(grid);
    const BoundaryFaces faces = collectBoundaryFaces(grid, cls, wettedMode);
    g.structural(!faces.wetted.empty(), "no wetted faces found");

    ConductionProblem prob;
    prob.nx = nx;
    prob.ny = ny;
    prob.nz = nz;
    prob.dx = dx;
    prob.k = k;
    prob.solid = std::make_shared<const std::vector<std::uint8_t>>(solid);
    prob.tolerance = 1e-6;
    prob.maxIterations = 5000;

    for (int64_t cell : faces.wetted) prob.robin.push_back({cell, hCoolant, Tcoolant});

    double appliedPower = 0;
    std::vector<int64_t> loadedCells;
    for (const auto& rect : input.at("load").at("sources")) {
      LoadRect r;
      r.x = rect.at("x").get<double>();
      r.y = rect.at("y").get<double>();
      r.w = rect.at("w").get<double>();
      r.d = rect.at("d").get<double>();
      const double power = rect.at("power").get<double>();
      const std::vector<int64_t> cells = findLoadedCells(grid, r);
      if (cells.empty()) continue;
      const double perCell = power / static_cast<double>(cells.size());
      for (int64_t c : cells) {
        prob.neumann.push_back({c, perCell});
        loadedCells.push_back(c);
      }
      appliedPower += power;
    }
    g.structural(appliedPower > 0, "no load applied");

    // ---- solve via the requested backend ---------------------------------------------------
    // CPU by default; --backend gpu uses makeConductionBackend(Gpu) which degrades to the CPU
    // engine (with a reason) when no shaderFloat64 device is reachable — never throws/crashes.
    const BackendPreference pref = useGpu ? BackendPreference::Gpu : BackendPreference::Cpu;
    std::unique_ptr<ConductionBackend> backend = makeConductionBackend(pref);
    backendKindOut = backend->kind();
    fallbackReasonOut = backend->fallbackReason();
    // threadCount = 1 for the parity gate (determinism proven separately in the ctests).
    const ConductionSolution sol = backend->solve(prob, 1);
    g.structural(sol.ok, sol.ok ? "" : ("solve failed: " + sol.error));

    // ---- Gate B1: |ΔT|∞ ≤ 1e-3 K over solid cells (NaN==NaN void rule) ---------------------
    const cryo::testing::ArrayCompareReport rep =
        cryo::testing::compareF64Arrays(Texp, sol.T, 0.0, kDtMaxK);
    {
      // Record as an abs gate class "dTmax" using the worst offender the comparator found.
      // expected/actual of the worst element aren't returned by the comparator; store the abs
      // error as both err and (0-anchored) so the ledger names the number that matters.
      WorstOffender& w = g.worst["dTmax"];
      w.any = true;
      w.field = "T[" + std::to_string(rep.worstIndex) + "]";
      w.expected = 0;  // comparator surfaces the abs error, not the pair; abs err is the datum.
      w.actual = rep.worstAbsErr;
      w.err = rep.worstAbsErr;
      w.tol = kDtMaxK;
      w.isAbs = true;
      if (!rep.pass) g.failed = true;
    }

    // ---- Gate B2: Rjc within ±0.05% --------------------------------------------------------
    double baseSum = 0;
    int64_t baseN = 0;
    {
      std::vector<uint8_t> seen(static_cast<size_t>(nx * ny * nz), 0);
      for (int64_t c : loadedCells) {
        if (seen[static_cast<size_t>(c)]) continue;
        seen[static_cast<size_t>(c)] = 1;
        const double v = sol.T[static_cast<size_t>(c)];
        if (std::isfinite(v)) {
          baseSum += v;
          ++baseN;
        }
      }
    }
    const double TbaseAvg = baseN > 0 ? baseSum / static_cast<double>(baseN) : std::nan("");
    const double Rjc = appliedPower > 0 ? (TbaseAvg - Tcoolant) / appliedPower : std::nan("");
    const double RjcExp = result.at("Rjc").get<double>();
    g.recordRel("Rjc", "Rjc", RjcExp, Rjc, kRjcRel);

  } catch (const std::exception& ex) {
    entry["note"] = std::string("threw: ") + ex.what();
    return "fail";
  }

  entry["worst"] = worstToJson(g);
  if (!g.failNotes.empty()) entry["failNotes"] = g.failNotes;
  return g.failed ? "fail" : "pass";
}

// ============================================================================================
// Git sha resolution: prefer the CMake-injected -DCRYO_GIT_SHA; if that is "unknown", try a
// runtime read of ../.git (HEAD → possibly a packed ref / detached sha). Never fails: falls
// back to "unknown".
// ============================================================================================
std::string readGitShaFromDotGit(const std::filesystem::path& validationDir) {
  namespace fs = std::filesystem;
  // validation/ lives at repo root; repo .git is its sibling.
  const fs::path repoRoot = validationDir.parent_path();
  const fs::path gitPath = repoRoot / ".git";
  std::error_code ec;
  if (!fs::exists(gitPath, ec)) return "unknown";

  // Resolve a possible gitdir file (worktrees use ".git" as a file pointing elsewhere).
  fs::path gitDir = gitPath;
  if (fs::is_regular_file(gitPath, ec)) {
    std::ifstream f(gitPath);
    std::string line;
    if (std::getline(f, line)) {
      const std::string key = "gitdir:";
      auto pos = line.find(key);
      if (pos != std::string::npos) {
        std::string p = line.substr(pos + key.size());
        // trim
        while (!p.empty() && (p.front() == ' ' || p.front() == '\t')) p.erase(p.begin());
        while (!p.empty() && (p.back() == '\r' || p.back() == '\n' || p.back() == ' ')) p.pop_back();
        fs::path gp(p);
        gitDir = gp.is_absolute() ? gp : (repoRoot / gp);
      }
    }
  }

  std::ifstream head(gitDir / "HEAD");
  if (!head) return "unknown";
  std::string headLine;
  std::getline(head, headLine);
  while (!headLine.empty() && (headLine.back() == '\r' || headLine.back() == '\n')) headLine.pop_back();

  const std::string refPfx = "ref:";
  if (headLine.rfind(refPfx, 0) == 0) {
    std::string ref = headLine.substr(refPfx.size());
    while (!ref.empty() && (ref.front() == ' ' || ref.front() == '\t')) ref.erase(ref.begin());
    // Try loose ref first.
    // The common-dir for worktrees holds refs/packed-refs; try gitDir and its commondir.
    std::vector<fs::path> refBases = {gitDir};
    {
      std::ifstream cd(gitDir / "commondir");
      std::string cdl;
      if (cd && std::getline(cd, cdl)) {
        while (!cdl.empty() && (cdl.back() == '\r' || cdl.back() == '\n')) cdl.pop_back();
        fs::path cp(cdl);
        refBases.push_back(cp.is_absolute() ? cp : (gitDir / cp));
      }
    }
    for (const auto& base : refBases) {
      std::ifstream rf(base / ref);
      if (rf) {
        std::string sha;
        std::getline(rf, sha);
        while (!sha.empty() && (sha.back() == '\r' || sha.back() == '\n')) sha.pop_back();
        if (!sha.empty()) return sha;
      }
      // packed-refs
      std::ifstream pr(base / "packed-refs");
      if (pr) {
        std::string l;
        while (std::getline(pr, l)) {
          if (l.empty() || l[0] == '#' || l[0] == '^') continue;
          auto sp = l.find(' ');
          if (sp == std::string::npos) continue;
          if (l.substr(sp + 1) == ref ||
              (l.size() > sp + 1 && l.substr(sp + 1).find(ref) != std::string::npos &&
               l.substr(sp + 1).size() == ref.size())) {
            return l.substr(0, sp);
          }
        }
      }
    }
    return "unknown";
  }
  // Detached HEAD: the line IS the sha.
  return headLine.empty() ? "unknown" : headLine;
}

std::string resolveGitSha(const std::filesystem::path& validationDir) {
  std::string sha = CRYO_GIT_SHA;
  if (sha.empty() || sha == "unknown") {
    sha = readGitShaFromDotGit(validationDir);
  }
  return sha;
}

// ============================================================================================
// The whole battery — builds the full ledger for one backend, deterministically.
// ============================================================================================
ojson buildLedger(bool useGpu, const std::string& sha, std::string& backendKindOut) {
  ojson ledger;
  ledger["schema"] = "cryobench-parity-ledger-v1";
  ledger["sha"] = sha;
  // backend: the REQUESTED preference. The actual conduction engine + any fallback reason are
  // recorded per-case and rolled up into ledger["conductionBackend"] below.
  ledger["backend"] = useGpu ? "gpu" : "cpu";

  ojson cases = ojson::array();
  int nPass = 0, nFail = 0, nSkip = 0, nDelegated = 0;

  std::string conductionKind;      // "cpu"/"gpu" actually used (from the first plate-e0 solve)
  std::string conductionFallback;  // fallback reason if Gpu degraded

  // The loader proves fixture ids == ownership ids and every expected result exists. Any new
  // unowned case throws before a ledger can report success.
  const std::vector<cryo::testing::SystemCaseOwnership> ownership =
      cryo::testing::loadSystemCaseOwnership();
  // Ground-truth ctest registry for this build (delegated-owner gate, review contracts#4): a
  // delegated entry whose named nativeGate is not registered here must FAIL loudly, not silently
  // skip. Empty ⇒ manifest unavailable (bare run outside ctest) ⇒ the check no-ops (see below).
  const std::set<std::string> registeredGates = registeredCtestGates();
  for (const cryo::testing::SystemCaseOwnership& owned : ownership) {
    const std::string& caseId = owned.caseId;
    ojson entry = ojson::object();
    entry["caseId"] = caseId;
    entry["kind"] = owned.kind;
    entry["nativeGate"] = owned.nativeGate;

    std::string status;
    if (owned.ledgerMode == "run-cycle") {
      entry["coverage"] = "executed";
      status = runCycleCase(caseId, entry);
    } else if (owned.ledgerMode == "run-plate-e0") {
      entry["coverage"] = "executed";
      std::string kind, fallback;
      status = runPlateE0Case(caseId, useGpu, entry, kind, fallback);
      if (!kind.empty()) {
        conductionKind = kind;
        conductionFallback = fallback;
      }
    } else if (owned.ledgerMode == "delegated") {
      entry["coverage"] = "delegated";
      // Fail-closed: verify the named ctest owner actually exists in this build's registry. The
      // ownership loader already pins nativeGate to the known-gate allow-list, but that is a name
      // list — this checks the gate was really add_test()'d (catches a CMake if()-guard drop or a
      // registration removed without updating the ledger). registeredGates empty ⇒ cannot verify
      // (bare run) ⇒ keep the label-only skip so a manual invocation still works.
      if (!registeredGates.empty() && registeredGates.count(owned.nativeGate) == 0) {
        status = "fail";
        entry["reason"] = "delegated owner '" + owned.nativeGate +
                          "' is not a registered ctest in this build — native-ownership.json names "
                          "a gate that no add_test() defines";
      } else {
        status = "skip";
        entry["reason"] = "delegated to registered native gate " + owned.nativeGate;
        ++nDelegated;
      }
    } else {
      throw std::runtime_error("unsupported ledgerMode after ownership validation: " +
                               owned.ledgerMode);
    }

    entry["status"] = status;
    if (status == "pass") ++nPass;
    else if (status == "fail") ++nFail;
    else ++nSkip;

    cases.push_back(entry);
  }

  ledger["cases"] = cases;

  // Roll up the conduction backend provenance (only meaningful when a plate-e0 case ran).
  ojson cb = ojson::object();
  cb["requested"] = useGpu ? "gpu" : "cpu";
  cb["actual"] = conductionKind.empty() ? std::string("n/a") : conductionKind;
  cb["fallbackReason"] = conductionFallback;  // empty when honored
  ledger["conductionBackend"] = cb;
  backendKindOut = conductionKind;

  ojson summary = ojson::object();
  summary["total"] = static_cast<int>(ownership.size());
  summary["pass"] = nPass;
  summary["fail"] = nFail;
  summary["skip"] = nSkip;
  summary["delegated"] = nDelegated;
  ledger["summary"] = summary;

  return ledger;
}

// ---- CLI ------------------------------------------------------------------------------------
void printHelp() {
  std::printf(
      "cryoparity — native-vs-golden parity ledger CLI (Cryo Studio, Gate C1)\n"
      "\n"
      "Builds a deterministic coverage ledger over validation/golden/cases/. Aggregate cycle\n"
      "and E0 runners execute here; specialized cases name their registered ctest owner.\n"
      "The ownership manifest is fail-closed: a new unowned case is an error.\n"
      "\n"
      "Usage:\n"
      "  cryoparity [--backend cpu|gpu] [--out <path>] [--check-determinism] [--help]\n"
      "\n"
      "Options:\n"
      "  --backend cpu|gpu    Conduction engine preference (default cpu). gpu uses\n"
      "                       makeConductionBackend(Gpu); degrades to CPU with a recorded\n"
      "                       reason when no shaderFloat64 device is present. Cycle cases\n"
      "                       always run on the CoolProp CPU backend.\n"
      "  --out <path>         Ledger output path (default\n"
      "                       validation/reports/parity-<git-sha>.json).\n"
      "  --check-determinism  Build the ledger twice and assert the two are byte-identical.\n"
      "  --help               This message.\n"
      "\n"
      "Exit codes:\n"
      "  0  all executed cases pass and every delegated owner resolves to a registered ctest\n"
      "  1  at least one case failed, a delegated owner is not a registered ctest, or a\n"
      "     determinism mismatch\n"
      "  2  usage or environment error\n");
}

}  // namespace

int main(int argc, char** argv) {
  bool useGpu = false;
  bool checkDeterminism = false;
  std::string outPath;

  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a == "--help" || a == "-h") {
      printHelp();
      return 0;
    } else if (a == "--backend") {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "cryoparity: --backend needs an argument (cpu|gpu)\n");
        return 2;
      }
      const std::string v = argv[++i];
      if (v == "gpu") useGpu = true;
      else if (v == "cpu") useGpu = false;
      else {
        std::fprintf(stderr, "cryoparity: --backend must be cpu or gpu (got '%s')\n", v.c_str());
        return 2;
      }
    } else if (a == "--out") {
      if (i + 1 >= argc) {
        std::fprintf(stderr, "cryoparity: --out needs a path argument\n");
        return 2;
      }
      outPath = argv[++i];
    } else if (a == "--check-determinism") {
      checkDeterminism = true;
    } else {
      std::fprintf(stderr, "cryoparity: unknown argument '%s' (try --help)\n", a.c_str());
      return 2;
    }
  }

  // Resolve the validation root up-front (loud failure on a missing ledger — env error = 2).
  std::filesystem::path validationDir;
  try {
    validationDir = cryo::testing::validationRoot();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "cryoparity: %s\n", e.what());
    return 2;
  }

  const std::string sha = resolveGitSha(validationDir);

  // Default output path: validation/reports/parity-<sha>.json.
  if (outPath.empty()) {
    std::filesystem::path reports = validationDir / "reports";
    std::error_code ec;
    std::filesystem::create_directories(reports, ec);
    outPath = (reports / ("parity-" + sha + ".json")).string();
  }

  std::string backendKind;
  ojson ledger;
  try {
    ledger = buildLedger(useGpu, sha, backendKind);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "cryoparity: battery threw: %s\n", e.what());
    return 2;
  }

  // Determinism check: rebuild and byte-compare the serialized ledgers.
  if (checkDeterminism) {
    std::string k2;
    ojson ledger2;
    try {
      ledger2 = buildLedger(useGpu, sha, k2);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "cryoparity: determinism rebuild threw: %s\n", e.what());
      return 2;
    }
    const std::string s1 = ledger.dump(2);
    const std::string s2 = ledger2.dump(2);
    if (s1 != s2) {
      std::fprintf(stderr,
                   "cryoparity: DETERMINISM FAILURE — the two ledgers are NOT byte-identical\n");
      return 1;
    }
    std::printf("[cryoparity] determinism: OK (two ledgers byte-identical for sha=%s backend=%s)\n",
                sha.c_str(), (useGpu ? "gpu" : "cpu"));
  }

  // Serialize (2-space indent, deterministic key order via ordered_json). nlohmann emits doubles
  // as shortest-round-trip — the same convention the goldens use. No timestamps in the body.
  const std::string serialized = ledger.dump(2);
  {
    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
      std::fprintf(stderr, "cryoparity: cannot open output '%s' for writing\n", outPath.c_str());
      return 2;
    }
    out << serialized << '\n';
  }

  const int nPass = ledger["summary"]["pass"].get<int>();
  const int nFail = ledger["summary"]["fail"].get<int>();
  const int nSkip = ledger["summary"]["skip"].get<int>();
  const int nDelegated = ledger["summary"]["delegated"].get<int>();
  const int nTotal = ledger["summary"]["total"].get<int>();

  std::printf(
      "[cryoparity] sha=%s backend=%s conduction=%s%s\n"
      "[cryoparity] ledger: %s\n"
      "[cryoparity] summary: total=%d pass=%d fail=%d skip=%d delegated=%d\n",
      sha.c_str(), (useGpu ? "gpu" : "cpu"),
      backendKind.empty() ? "n/a" : backendKind.c_str(),
      ledger["conductionBackend"]["fallbackReason"].get<std::string>().empty()
          ? ""
          : (" (fallback: " + ledger["conductionBackend"]["fallbackReason"].get<std::string>() + ")")
                .c_str(),
      outPath.c_str(), nTotal, nPass, nFail, nSkip, nDelegated);

  return nFail > 0 ? 1 : 0;
}
