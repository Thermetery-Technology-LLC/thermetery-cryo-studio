// ============================================================================================
// cycle_cli.cpp — native app cycle runner, canonical bytes, and golden orchestration.
// ============================================================================================
#include "cycle_cli.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "export_stamp.hpp"
#include "export_tables.hpp"
#include "export_write.hpp"
#include "headless_app_source.hpp"
#include "json_adapters.hpp"
#include "solver_thread.hpp"
#include "submission_fingerprint.hpp"
#include "workshop_cli.hpp"

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/cycle/cycle.hpp"
#include "cryo/props.hpp"
#endif

#ifdef CRYO_HAVE_TEST_SUPPORT
#include "golden.hpp"
#endif

namespace cryostudio {
namespace {

// ---- E17 1C.3: --export-dir / --export-time ------------------------------------------------
// The headless twin of File > Export for a cycle run; every file comes from a 1C.2 builder.

#ifdef CRYO_HAVE_COOLPROP
/// The wall clock in UTC as YYYY-MM-DDTHH:MM:SSZ, used only when --export-time is absent (the
/// same code as window_app.cpp's exportCsv lambda). The _WIN32 branch is compile-checked only.
std::string utcNowText() {
  const std::time_t utcNow = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &utcNow);
#else
  gmtime_r(&utcNow, &utc);
#endif
  char utcText[24] = {0};
  std::strftime(utcText, sizeof(utcText), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return utcText;
}

/// Writes `content` unchanged to <dir>/<tableId>.csv (binary: the builders emit LF and the BOM).
bool writeExportFile(const std::string& dir, const char* tableId, const std::string& content) {
  const std::string path = dir + '/' + tableId + ".csv";
  // E17 1C.7: a temporary file and a rename, so a failed write keeps the earlier file.
  // The arguments are in the ANSI code page on Windows (parseWindowsCommandLine) and
  // writeExportFileAtomic reads UTF-8: nativeArgToUtf8 decodes with MultiByteToWideChar(CP_ACP)
  // and encodes UTF-8 there, and keeps the bytes on POSIX. `path` stays as given in the messages.
  std::string error;
  const std::optional<std::string> utf8Path = cryostudio::nativeArgToUtf8(path);
  if (!utf8Path) {
    std::fprintf(stderr, "run-cycle: export write failed for '%s': %s\n", path.c_str(),
                 "the path is not valid in the ANSI code page");
    return false;
  }
  if (!cryostudio::writeExportFileAtomic(*utf8Path, content, error)) {
    std::fprintf(stderr, "run-cycle: export write failed for '%s': %s\n", path.c_str(),
                 error.c_str());
    return false;
  }
  std::printf("run-cycle: wrote %s\n", path.c_str());
  return true;
}
#endif

// Plain nlohmann::json intentionally sorts object keys, matching cryoparity/cycle goldens.
#ifdef CRYO_HAVE_COOLPROP
nlohmann::json canonicalSystemJson(const cryo::SystemResult& result) {
  nlohmann::json json = result;
  return json;
}
#endif

#ifdef CRYO_HAVE_TEST_SUPPORT
// Gate C1 is intentionally app-local. Only the warning/load primitives come from test support;
// moving this orchestration there would cross its established ownership boundary.
bool gateCycleGolden(const nlohmann::json& gotResult, const nlohmann::json& expectedResult) {
  constexpr double kRelScalar = 5e-4;
  constexpr double kAbsTK = 0.02;
  constexpr double kAbsX = 0.001;
  constexpr double kRelLineDrop = 1e-3;
  bool ok = true;

  auto relFail = [&](const std::string& field, double exp, double got, double tol) {
    const double denom = std::fabs(exp);
    const double relErr = denom > 0 ? std::fabs(got - exp) / denom : (got == exp ? 0.0 : 1e300);
    if (!(relErr <= tol)) {
      std::fprintf(stderr, "  [scalar] %s exp=%.10g got=%.10g relErr=%.3e tol=%.3e\n",
                   field.c_str(), exp, got, relErr, tol);
      ok = false;
    }
  };
  auto absFail = [&](const std::string& field, double exp, double got, double tol) {
    const double absErr = std::fabs(got - exp);
    if (!(absErr <= tol)) {
      std::fprintf(stderr, "  [abs] %s exp=%.10g got=%.10g absErr=%.3e tol=%.3e\n",
                   field.c_str(), exp, got, absErr, tol);
      ok = false;
    }
  };
  auto structFail = [&](bool condition, const std::string& note) {
    if (!condition) {
      std::fprintf(stderr, "  [struct] %s\n", note.c_str());
      ok = false;
    }
  };

  structFail(gotResult.at("ok").get<bool>(), "native solve not ok");
  structFail(expectedResult.at("ok").get<bool>() == gotResult.at("ok").get<bool>(),
             "ok mismatch vs expected");

  relFail("netCapacity", expectedResult.at("netCapacity").get<double>(),
          gotResult.at("netCapacity").get<double>(), kRelScalar);
  relFail("systemCOP", expectedResult.at("systemCOP").get<double>(),
          gotResult.at("systemCOP").get<double>(), kRelScalar);
  if (expectedResult.contains("cascadeQ")) {
    structFail(gotResult.contains("cascadeQ"), "cascadeQ expected present, native absent");
    if (gotResult.contains("cascadeQ")) {
      relFail("cascadeQ", expectedResult.at("cascadeQ").get<double>(),
              gotResult.at("cascadeQ").get<double>(), kRelScalar);
    }
  }

  auto warnPairs = [](const nlohmann::json& warnings) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& warning : warnings) {
      out.emplace_back(warning.at("code").get<std::string>(),
                       warning.at("severity").get<std::string>());
    }
    return out;
  };
  const cryo::testing::WarningSetReport warningReport = cryo::testing::compareWarningSets(
      warnPairs(expectedResult.at("warnings")), warnPairs(gotResult.at("warnings")));
  structFail(warningReport.pass, "system warning multiset: " + warningReport.describe());

  const nlohmann::json& expectedLoops = expectedResult.at("loops");
  const nlohmann::json& gotLoops = gotResult.at("loops");
  structFail(gotLoops.size() == expectedLoops.size(),
             "loop count: expected " + std::to_string(expectedLoops.size()) + " native " +
                 std::to_string(gotLoops.size()));
  const std::size_t loopCount = std::min(expectedLoops.size(), gotLoops.size());
  auto findState = [](const nlohmann::json& points,
                      const std::string& id) -> const nlohmann::json* {
    for (const auto& point : points) {
      if (point.at("id").get<std::string>() == id) return &point;
    }
    return nullptr;
  };
  for (std::size_t i = 0; i < loopCount; ++i) {
    const nlohmann::json& expectedLoop = expectedLoops[i];
    const nlohmann::json& gotLoop = gotLoops[i];
    const std::string prefix = expectedLoop.at("loopId").get<std::string>() + ".";
    for (const char* field : {"massFlow", "Qevap", "Qcond", "Wcomp", "COP", "Pe", "Pc"}) {
      relFail(prefix + field, expectedLoop.at(field).get<double>(),
              gotLoop.at(field).get<double>(), kRelScalar);
    }
    for (const char* field : {"P1", "P2"}) {
      if (expectedLoop.contains(field)) {
        structFail(gotLoop.contains(field),
                   prefix + std::string(field) + " expected present, native absent");
        if (gotLoop.contains(field)) {
          relFail(prefix + field, expectedLoop.at(field).get<double>(),
                  gotLoop.at(field).get<double>(), kRelScalar);
        }
      } else {
        structFail(!gotLoop.contains(field),
                   prefix + std::string(field) + " expected absent, native present");
      }
    }
    for (const auto& expectedPoint : expectedLoop.at("statePoints")) {
      const std::string id = expectedPoint.at("id").get<std::string>();
      const nlohmann::json* gotPoint = findState(gotLoop.at("statePoints"), id);
      structFail(gotPoint != nullptr, prefix + "point " + id + " present");
      if (gotPoint == nullptr) continue;
      absFail(prefix + "sp" + id + ".T", expectedPoint.at("T").get<double>(),
              gotPoint->at("T").get<double>(), kAbsTK);
      for (const char* field : {"h", "s", "rho"}) {
        relFail(prefix + "sp" + id + "." + field, expectedPoint.at(field).get<double>(),
                gotPoint->at(field).get<double>(), kRelScalar);
      }
      const bool expectedNull = expectedPoint.at("quality").is_null();
      const bool gotNull = gotPoint->at("quality").is_null();
      structFail(expectedNull == gotNull, prefix + "sp" + id + ".x nullness mismatch");
      if (id == "4" && !expectedNull && !gotNull) {
        absFail(prefix + "sp4.x", expectedPoint.at("quality").get<double>(),
                gotPoint->at("quality").get<double>(), kAbsX);
      }
    }
    if (expectedLoop.contains("lineDrops")) {
      structFail(gotLoop.contains("lineDrops"), prefix + "lineDrops present");
      if (gotLoop.contains("lineDrops")) {
        for (const char* role : {"suction", "discharge", "liquid", "twoPhase"}) {
          relFail(prefix + "lineDrops." + role,
                  expectedLoop.at("lineDrops").at(role).get<double>(),
                  gotLoop.at("lineDrops").at(role).get<double>(), kRelLineDrop);
        }
      }
    }
    if (expectedLoop.contains("charge")) {
      structFail(gotLoop.contains("charge"), prefix + "charge present");
      if (gotLoop.contains("charge")) {
        relFail(prefix + "charge.total", expectedLoop.at("charge").at("total").get<double>(),
                gotLoop.at("charge").at("total").get<double>(), kRelScalar);
      }
    }
  }
  return ok;
}
#endif

}  // namespace

int runCycleCommand(const Options& opts) {
  if (!opts.exportDir.empty()) {
    if (!cryostudio::exportDirectoryExists(opts.exportDir)) {
      std::fprintf(stderr, "run-cycle: --export-dir '%s' is not an existing directory\n",
                   opts.exportDir.c_str());
      return 1;
    }
  }
  cryo::app::AppState app;
  std::string loadError;
  if (!loadHeadlessAppSource(app, opts.loadDemo, opts.openPath, loadError)) {
    std::fprintf(stderr, "run-cycle: %s\n", loadError.c_str());
    return 1;
  }
  if (opts.ws.autoRoute) {
    const int rc = workshop::autoRouteAll(app);
    if (rc != 0) return rc;
  }
  if (!opts.ws.checkRouteSpec.empty()) {
    const int rc = workshop::checkRouteSpec(app, opts.ws.checkRouteSpec);
    if (rc != 0) return rc;
  }
  app.engineReady({});
  std::optional<cryo::app::CycleRunRequest> cycleRun = app.beginRunCycle();
  // E17 1C.3: the input hash is the request's, taken right after admission.
  const std::string cycleFingerprint =
      (cycleRun && !opts.exportDir.empty()) ? submissionFingerprint(*cycleRun) : std::string();
  std::optional<cryo::SystemSpec> spec =
      cycleRun ? std::optional<cryo::SystemSpec>(cycleRun->spec) : std::nullopt;
  if (!spec.has_value()) {
    std::fprintf(stderr, "run-cycle: compile failed (%zu error(s)):\n", app.compileErrors.size());
    for (const std::string& error : app.compileErrors) {
      std::fprintf(stderr, "  - %s\n", error.c_str());
    }
    return 1;
  }

  if (!opts.checkSpec.empty()) {
    nlohmann::json caseDocument;
    try {
      std::ifstream caseFile(opts.checkSpec, std::ios::binary);
      if (!caseFile) {
        std::fprintf(stderr, "run-cycle: cannot open --check-spec '%s'\n",
                     opts.checkSpec.c_str());
        return 1;
      }
      caseFile >> caseDocument;
    } catch (const std::exception& error) {
      std::fprintf(stderr, "run-cycle: --check-spec parse error: %s\n", error.what());
      return 1;
    }
    const nlohmann::json compiled = *spec;
    const nlohmann::json embedded = caseDocument.at("input");
    const bool matches = compiled == embedded;
    std::printf("run-cycle: compile-parity (%s) = %s\n", opts.checkSpec.c_str(),
                matches ? "PASS" : "FAIL");
    if (!matches) {
      std::fprintf(stderr, "run-cycle: compiled spec != case.input:\n%s\n",
                   nlohmann::json::diff(embedded, compiled).dump(2).c_str());
      return 1;
    }
  }

#ifndef CRYO_HAVE_COOLPROP
  std::fprintf(stderr,
               "run-cycle: this shell was built without CoolProp — the cycle solve is "
               "unavailable. Rebuild with CRYO_BUILD_COOLPROP=ON.\n");
  return 1;
#else
  std::vector<std::string> domesWanted;
  for (const cryo::LoopSpec& loop : spec->loops) domesWanted.push_back(loop.refrigerant);

  std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  const cryo::SystemResult sync = cryo::cycle::solveSystem(*spec, *props);

  SolverThread solver;
  solver.submitCycle(*spec, domesWanted, cycleRun->token);
  std::optional<SolverThread::CycleDone> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takeCycleResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  if (!done || !done->result) {
    std::fprintf(stderr, "run-cycle: async produced no result\n");
    return 1;
  }
  const cryo::SystemResult& async = *done->result;

  const std::string syncJson = canonicalSystemJson(sync).dump();
  const std::string asyncJson = canonicalSystemJson(async).dump();
  const bool bytesMatch = syncJson == asyncJson;
  std::printf(
      "run-cycle: sync.ok=%d async.ok=%d netCapacity=%.6g systemCOP=%.6g iters=%d domes=%zu; "
      "async==sync=%d\n",
      sync.ok ? 1 : 0, async.ok ? 1 : 0, async.netCapacity, async.systemCOP, async.iterations,
      done->domes.size(), bytesMatch ? 1 : 0);
  if (!async.ok && async.error) {
    std::fprintf(stderr, "run-cycle: solve error: %s\n", async.error->c_str());
  }
  if (!bytesMatch) {
    std::fprintf(stderr, "run-cycle: FAIL — async result is NOT byte-identical to sync\n");
    return 1;
  }
  if (!async.ok) {
    std::fprintf(stderr, "run-cycle: FAIL — solve not ok\n");
    return 1;
  }

  if (!opts.dumpResultsJson.empty()) {
    std::ofstream output(opts.dumpResultsJson, std::ios::binary);
    if (!output) {
      std::fprintf(stderr, "run-cycle: cannot open --dump-results-json path '%s'\n",
                   opts.dumpResultsJson.c_str());
      return 1;
    }
    output << asyncJson << '\n';
    if (!output) {
      std::fprintf(stderr, "run-cycle: write failed\n");
      return 1;
    }
    std::printf("run-cycle: wrote %s\n", opts.dumpResultsJson.c_str());
  }

  // E17 1C.3: export the ok async result after the gates and the dump, before --check-golden.
  // The CLI never calls finishRunCycle, so app.cycleResult stays null: the result is current
  // exactly as the GUI's "cycleResult ok and !cycleStale" reads right after a run.
  if (!opts.exportDir.empty()) {
    ExportStamp stamp = buildIdentityStamp();
    stamp.exportedUtc = opts.exportTime.empty() ? utcNowText() : opts.exportTime;
    stamp.engineVersion = engineStamp(async);
    stamp.inputHash = cycleFingerprint;
    stamp.inputsCurrent = async.ok && !app.cycleStale;
    stamp.mesh = kStampMeshNone;
    if (!writeExportFile(opts.exportDir, kTableCycleStatePoints,
                         cycleStatePointsCsv(async, stamp)) ||
        !writeExportFile(opts.exportDir, kTableCycleSummary, cycleSummaryCsv(async, stamp))) {
      return 1;
    }
  }

  if (!opts.checkGolden.empty()) {
#ifdef CRYO_HAVE_TEST_SUPPORT
    nlohmann::json expectedDocument;
    try {
      // E17 1A.7: loadJsonFile takes a std::filesystem::path; the narrow argument is decoded
      // once and given as UTF-8 (mingw reads path(narrow) in the C locale, not the ANSI page).
      const std::optional<std::string> goldenUtf8 = cryostudio::nativeArgToUtf8(opts.checkGolden);
      if (!goldenUtf8.has_value()) throw std::runtime_error("cannot open " + opts.checkGolden);
      expectedDocument = cryo::testing::loadJsonFile(
          std::filesystem::path(std::u8string(goldenUtf8->begin(), goldenUtf8->end())));
    } catch (const std::exception& error) {
      std::fprintf(stderr, "run-cycle: cannot load --check-golden fixture: %s\n", error.what());
      return 1;
    }
    const nlohmann::json gotJson = canonicalSystemJson(async);
    const bool gated = gateCycleGolden(gotJson, expectedDocument.at("result"));
    std::printf("run-cycle: golden gate (%s) = %s\n", opts.checkGolden.c_str(),
                gated ? "PASS" : "FAIL");
    if (!gated) return 1;
#else
    std::fprintf(stderr,
                 "run-cycle: --check-golden requires a CRYO_BUILD_TESTS build (cryo_test_support "
                 "not linked)\n");
    return 1;
#endif
  }
  return 0;
#endif
}

}  // namespace cryostudio
