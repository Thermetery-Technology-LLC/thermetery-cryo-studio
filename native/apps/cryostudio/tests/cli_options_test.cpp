// ============================================================================================
// cli_options_test.cpp — direct contract tests for every native shell flag family.
// ============================================================================================
#include <cstdio>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include "cli_options.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

cryostudio::Options parse(std::initializer_list<std::string> args
#ifdef _WIN32
                          , std::initializer_list<const wchar_t*> wideArgs = {}
#endif
) {
  std::vector<std::string> storage(args);
  std::vector<char*> argv;
  argv.reserve(storage.size());
  for (std::string& arg : storage) argv.push_back(arg.data());
#ifdef _WIN32
  if (wideArgs.size()) {
    return cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data(),
                                 static_cast<int>(wideArgs.size()), wideArgs.begin());
  }
#endif
  return cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data());
}

}  // namespace

int main() {
  {
    const cryostudio::Options o = parse({"cryostudio"});
    check(!o.frameLimited && o.frames == 0, "default frame mode");
    check(o.stateDir.empty(), "default state directory has no override");
    check(o.camAz == 35.0 && o.camEl == 33.0, "default camera");
    check(o.plateBackend.empty() && o.view3d == 0, "default plate options");
    check(o.cpuThreads == 0 && o.parseError.empty(), "CPU solver width defaults to auto");
    check(o.ws.wsCamera == "default" && !o.ws.anyHeadless(), "default workshop options");
  }

  {
    const cryostudio::Options o = parse(
        {"cryostudio", "--frames", "12", "--dump-field", "slice.bmp", "--dump-3d",
         "surface.bmp", "--open", "design.json", "--mesh", "plate.stl", "--solve-async",
         "--credits", "--cam", "42.5", "-12.25", "--save-roundtrip", "in.json",
         "out.json", "--load-demo", "demo", "--run-cycle", "--dump-results-json",
         "result.json", "--check-golden", "expected.json", "--check-spec", "case.json",
         "--demo-run", "window-demo", "--dump-graph-layout", "layout.json",
         "--check-layout", "layout-golden.json", "--select", "compressor-1"});
    check(o.frameLimited && o.frames == 12, "frames parsed");
    check(o.dumpFieldPath == "slice.bmp" && o.dump3dPath == "surface.bmp", "image paths parsed");
    check(o.openPath == "design.json" && o.meshPath == "plate.stl", "design inputs parsed");
    check(o.solveAsync && o.printCredits, "legacy headless switches parsed");
    check(o.camAz == 42.5 && o.camEl == -12.25, "camera parsed");
    check(o.saveRtIn == "in.json" && o.saveRtOut == "out.json", "round-trip paths parsed");
    check(o.loadDemo == "demo" && o.runCycle, "cycle source parsed");
    check(o.dumpResultsJson == "result.json" && o.checkGolden == "expected.json" &&
              o.checkSpec == "case.json",
          "cycle gate paths parsed");
    check(o.demoRun == "window-demo" && o.selectNode == "compressor-1", "window staging parsed");
    check(o.dumpGraphLayout == "layout.json" && o.checkLayout == "layout-golden.json",
          "builder layout paths parsed");
  }

  {
    const cryostudio::Options o = parse(
        {"cryostudio", "--plate-use-sample", "--run-plate", "--dump-plate-json", "plate.json",
         "--check-input-vs-lower", "--plate-async", "--plate-backend", "gpu",
         "--plate-demo", "plate-design.json", "--view3d", "0", "--import-stl", "cad.stl",
         "--check-plate-mesh", "66x66x79,0.1", "--accept-legacy-bindings", "--save-plate-project", "embedded.json"});
    check(o.plateUseSample && o.runPlateHeadless && o.plateAsync, "plate switches parsed");
    check(o.checkInputVsLower && o.dumpPlateJson == "plate.json", "plate gates parsed");
    check(o.plateBackend == "gpu" && o.plateDemo == "plate-design.json", "plate mode parsed");
    check(o.view3d == -1, "view3d zero normalizes to full-solid sentinel");
    check(o.importStl == "cad.stl" && o.checkPlateMesh == "66x66x79,0.1",
          "mesh import gates parsed");
    check(o.acceptLegacyBindings && o.savePlateProject == "embedded.json", "explicit legacy migration and embedded save parsed");
  }

  {
    const cryostudio::Options o = parse(
        {"cryostudio", "--dump-workshop", "scene.json", "--check-workshop", "scene-golden.json",
         "--ws-image", "scene.bmp", "--ws-camera", "top", "--auto-route", "--ws-e2e-dump",
         "edited.json", "--ws-demo", "--check-route-spec", "route-case.json", "--ws-smoke"});
    check(o.ws.dumpWorkshop == "scene.json" && o.ws.checkWorkshop == "scene-golden.json",
          "workshop JSON gates parsed");
    check(o.ws.wsImage == "scene.bmp" && o.ws.wsCamera == "top", "workshop render flags parsed");
    check(o.ws.autoRoute && o.ws.wsDemo && o.wsSmoke, "workshop switches parsed");
    check(o.ws.wsE2eDump == "edited.json" && o.ws.checkRouteSpec == "route-case.json",
          "workshop mutation gates parsed");
    check(o.ws.anyHeadless(), "workshop headless predicate");
  }

  {
    // E13/P2 (D-E13-17): the loop-of-plates flags. Defaults are off/empty so every existing
    // invocation is byte-unchanged; both parse independently of the plain plate flags.
    const cryostudio::Options none = parse({"cryostudio"});
    check(!none.runPlateLoop && none.dumpPlateLoopJson.empty(),
          "loop flags default off");
    const cryostudio::Options o = parse({"cryostudio", "--open", "d.json", "--plate-use-sample",
                                         "--run-plate-loop", "--dump-plate-loop-json",
                                         "loop.json"});
    check(o.runPlateLoop && o.dumpPlateLoopJson == "loop.json",
          "--run-plate-loop / --dump-plate-loop-json parsed");
    check(!o.runPlateHeadless && o.dumpPlateJson.empty(),
          "the loop flags do not set the plain plate flags");
    const cryostudio::Options missingOperand = parse({"cryostudio", "--dump-plate-loop-json"});
    check(missingOperand.dumpPlateLoopJson.empty(),
          "--dump-plate-loop-json without an operand is ignored");
  }

  {
    // E15/M0: --check-coolant-table takes TWO operands; a missing one leaves both empty.
    const cryostudio::Options o =
        parse({"cryostudio", "--check-coolant-table", "fluid.json", "table.json"});
    check(o.checkCoolantTableIn == "fluid.json" && o.checkCoolantTableOut == "table.json",
          "--check-coolant-table <in> <out> parsed");
    check(!o.runPlateHeadless && o.dumpPlateJson.empty() && !o.checkSlhxValidation,
          "--check-coolant-table sets no other family's flag");
    const cryostudio::Options one = parse({"cryostudio", "--check-coolant-table", "fluid.json"});
    check(one.checkCoolantTableIn.empty() && one.checkCoolantTableOut.empty(),
          "--check-coolant-table with one operand is ignored");
  }

  {
    for (const char* value : {"0", "1", "32", "64", "256"}) {
      const cryostudio::Options o = parse({"cryostudio", "--cpu-threads", value});
      check(o.parseError.empty() && o.cpuThreads == std::stoi(value),
            "CPU solver width accepts the inclusive 0..256 range");
    }
    for (const char* value : {"-1", "-0", "257", "1.5", "32junk", "", "+4", " 4",
                                    "999999999999999999999", "--run-plate"}) {
      const cryostudio::Options o = parse({"cryostudio", "--cpu-threads", value});
      check(!o.parseError.empty(), "CPU solver width rejects malformed or out-of-range input");
    }
    check(!parse({"cryostudio", "--cpu-threads"}).parseError.empty(),
          "CPU solver width requires an operand");
    const cryostudio::Options repeated =
        parse({"cryostudio", "--cpu-threads", "64", "--cpu-threads", "8", "--run-plate"});
    check(repeated.cpuThreads == 8 && repeated.runPlateHeadless && repeated.parseError.empty(),
          "last CPU solver width wins and parsing continues");
  }

  {
    const cryostudio::Options negative = parse({"cryostudio", "--frames", "-4"});
    check(negative.frameLimited && negative.frames == 0, "negative frames clamp to zero");
    const cryostudio::Options layers = parse({"cryostudio", "--view3d", "7"});
    check(layers.view3d == 7, "positive view3d layer count preserved");
    const cryostudio::Options ignored =
        parse({"cryostudio", "--unknown", "value", "--open"});
    check(ignored.openPath.empty(), "unknown and missing-operand flags remain ignored");
  }

  {
    // E17 1A.2: hidden --simulate-close-at N, which requires --frames (either order).
    const cryostudio::Options none = parse({"cryostudio", "--frames", "8"});
    check(!none.simulateCloseAt.has_value() && none.parseError.empty(),
          "simulate-close-at is absent by default");
    const cryostudio::Options after =
        parse({"cryostudio", "--frames", "8", "--simulate-close-at", "2"});
    check(after.parseError.empty() && after.simulateCloseAt == std::optional<int>{2} &&
              after.frameLimited && after.frames == 8,
          "--frames then --simulate-close-at parses");
    const cryostudio::Options before =
        parse({"cryostudio", "--simulate-close-at", "0", "--open", "d.json", "--frames", "8"});
    check(before.parseError.empty() && before.simulateCloseAt == std::optional<int>{0} &&
              before.openPath == "d.json",
          "--simulate-close-at before --frames parses, and parsing continues");
    const cryostudio::Options noFrames = parse({"cryostudio", "--simulate-close-at", "2"});
    check(!noFrames.parseError.empty() &&
              noFrames.parseError.find("requires --frames") != std::string::npos,
          "--simulate-close-at without --frames is rejected");
    check(!parse({"cryostudio", "--frames", "8", "--simulate-close-at"}).parseError.empty(),
          "--simulate-close-at requires an operand");
    for (const char* value : {"-1", "+2", "2.5", "2x", "", " 2", "999999999999999999999",
                              "--frames"}) {
      const cryostudio::Options o =
          parse({"cryostudio", "--frames", "8", "--simulate-close-at", value});
      check(!o.parseError.empty(), "--simulate-close-at rejects a malformed frame count");
    }
  }

  {
    const auto override = parse({"cryostudio", "--frames", "2", "--state-dir", "state folder"});
    check(override.parseError.empty() && override.stateDir == "state folder" &&
              override.frameLimited && override.frames == 2,
          "state-dir preserves a quoted path and works with frame-limited mode");
    check(!parse({"cryostudio", "--state-dir"}).parseError.empty() &&
              !parse({"cryostudio", "--state-dir", ""}).parseError.empty() &&
              !parse({"cryostudio", "--state-dir", "--frames", "2"}).parseError.empty(),
          "state-dir requires a nonempty path argument");
  }
#ifdef _WIN32
  {
    const auto wide = parse({"cryostudio", "--state-dir", "? folder", "--open", "design.json"},
                            {L"cryostudio", L"--state-dir", L"\u00c9 folder", L"--open", L"ignored"});
    check(wide.parseError.empty() && wide.stateDir == "\xc3\x89 folder" &&
              wide.openPath == "design.json",
          "only the state-dir operand uses the aligned UTF-16 argument");
    const auto bestFit = parse({"cryostudio", "--state-dir", "--recent"},
                               {L"cryostudio", L"--state-dir", L"\uff0d\uff0drecent"});
    check(bestFit.parseError.empty() && bestFit.stateDir == "\xef\xbc\x8d\xef\xbc\x8drecent",
          "state-dir validates the original wide operand even when narrowing resembles an option");
    const auto nextFlag = parse({"cryostudio", "--state-dir", "relative"},
                                {L"cryostudio", L"--state-dir", L"--frames"});
    check(!nextFlag.parseError.empty(), "state-dir rejects an actual wide option as its operand");
    const auto mismatch = parse({"cryostudio", "--state-dir", "folder"},
                                {L"cryostudio", L"--open", L"other"});
    check(!mismatch.parseError.empty(), "state-dir rejects a mismatched wide flag");
    const auto shortWide = parse({"cryostudio", "--state-dir", "folder"}, {L"cryostudio"});
    check(!shortWide.parseError.empty(), "state-dir rejects a mismatched wide argument count");
    const wchar_t unpairedSurrogate[] = {static_cast<wchar_t>(0xd800), L'\0'};
    const auto invalid = parse({"cryostudio", "--state-dir", "folder"},
                               {L"cryostudio", L"--state-dir", unpairedSurrogate});
    check(!invalid.parseError.empty(), "state-dir rejects invalid UTF-16");
  }
  {
    const auto options = cryostudio::parseWindowsCommandLine(
        L"cryostudio --state-dir \"\uff0d\uff0dbegin \uff02end\uff3c\" --frames 2 --cpu-threads 4 "
        L"--open \"legacy file.design.json\"");
    check(options.parseError.empty() &&
              options.stateDir == "\xef\xbc\x8d\xef\xbc\x8d" "begin \xef\xbc\x82" "end\xef\xbc\xbc" &&
              options.frameLimited && options.frames == 2 && options.cpuThreads == 4 &&
              options.openPath == "legacy file.design.json",
          "Windows tokenizes before conversion so Unicode punctuation cannot change argument boundaries");
  }
#endif

  {
    // E17 1C.3: --export-dir and --export-time, strict, and tied to a run flag.
    auto has = [](const cryostudio::Options& o, const char* what) {
      return o.parseError.find(what) != std::string::npos;
    };
    const char* const kTime = "2026-01-01T00:00:00Z";
    const cryostudio::Options none = parse({"cryostudio", "--run-plate"});
    check(none.parseError.empty() && none.exportDir.empty() && none.exportTime.empty(),
          "export flags are absent by default");
    for (const char* run : {"--run-plate", "--run-plate-loop", "--run-cycle"}) {
      const cryostudio::Options o =
          parse({"cryostudio", run, "--export-dir", "out", "--export-time", kTime});
      check(o.parseError.empty() && o.exportDir == "out" && o.exportTime == kTime,
            "--export-dir and --export-time parse beside each run flag");
    }
    const cryostudio::Options dirOnly = parse({"cryostudio", "--run-cycle", "--export-dir", "d"});
    check(dirOnly.parseError.empty() && dirOnly.exportDir == "d" && dirOnly.exportTime.empty(),
          "--export-dir alone is accepted with a run flag (wall-clock time)");
    const cryostudio::Options order =
        parse({"cryostudio", "--export-dir", "d", "--export-time", kTime, "--run-cycle"});
    check(order.parseError.empty() && order.exportDir == "d" && order.runCycle,
          "export flags before the run flag parse (flag order does not matter)");

    const cryostudio::Options noRun = parse({"cryostudio", "--export-dir", "d"});
    check(has(noRun, "--run-plate"), "--export-dir without a run flag is rejected");
    const cryostudio::Options noRunTime =
        parse({"cryostudio", "--export-dir", "d", "--export-time", kTime});
    check(has(noRunTime, "--run-plate"), "--export-time without a run flag is rejected");
    const cryostudio::Options noDir = parse({"cryostudio", "--run-plate", "--export-time", kTime});
    check(has(noDir, "--export-time requires --export-dir"),
          "--export-time without --export-dir is rejected");

    const cryostudio::Options noDirOperand = parse({"cryostudio", "--run-plate", "--export-dir"});
    check(has(noDirOperand, "--export-dir: expected"), "--export-dir requires an operand");
    const cryostudio::Options flagAsDir =
        parse({"cryostudio", "--run-plate", "--export-dir", "--export-time", kTime});
    check(has(flagAsDir, "--export-dir: expected"),
          "--export-dir rejects an operand that starts with --");
    const cryostudio::Options flagAsTime =
        parse({"cryostudio", "--run-plate", "--export-dir", "d", "--export-time", "--run-cycle"});
    check(has(flagAsTime, "--export-time: expected"),
          "--export-time rejects an operand that starts with --");
    const cryostudio::Options emptyDir = parse({"cryostudio", "--run-plate", "--export-dir", ""});
    check(has(emptyDir, "--export-dir: expected"), "--export-dir rejects an empty operand");
    const cryostudio::Options noTimeOperand =
        parse({"cryostudio", "--run-plate", "--export-dir", "d", "--export-time"});
    check(has(noTimeOperand, "--export-time: expected"), "--export-time requires an operand");
    const cryostudio::Options emptyTime =
        parse({"cryostudio", "--run-plate", "--export-dir", "d", "--export-time", ""});
    check(has(emptyTime, "--export-time: expected"), "--export-time rejects an empty operand");

    for (const char* bad :
         {"2026-01-01", "2026-01-01T00:00:00", "2026-01-01 00:00:00Z", "2026-01-01T00:00:00z",
          "2026-01-01T00:00:00+00:00", "2026-1-1T00:00:00Z", "2026-13-01T00:00:00Z",
          "2026-00-01T00:00:00Z", "2026-01-00T00:00:00Z", "2026-01-32T00:00:00Z",
          "2026-01-01T24:00:00Z", "2026-01-01T00:60:00Z", "2026-01-01T00:00:60Z",
          "2026/01/01T00:00:00Z", "2026-01-01T00:00:00Zx", " 2026-01-01T00:00:00Z",
          "+026-01-01T00:00:00Z", "2026-01-01T0a:00:00Z", "not-a-time"}) {
      const cryostudio::Options o =
          parse({"cryostudio", "--run-plate", "--export-dir", "d", "--export-time", bad});
      check(has(o, "--export-time: expected") && !has(o, "--run-plate"),
            "--export-time rejects a malformed time, naming the flag");
    }
    for (const char* good : {"1970-01-01T00:00:00Z", "2026-12-31T23:59:59Z",
                             "2026-02-31T12:30:45Z"}) {  // no calendar check
      const cryostudio::Options o =
          parse({"cryostudio", "--run-cycle", "--export-dir", "d", "--export-time", good});
      check(o.parseError.empty() && o.exportTime == good, "--export-time accepts the exact form");
    }
  }

  {
    const auto surface = parse({"cryostudio", "--surface-smoke"});
    const auto benchmark = parse({"cryostudio", "--plate-preview-benchmark"});
    check(surface.surfaceSmoke && !surface.previewBenchmark, "surface smoke flag parses independently");
    check(benchmark.previewBenchmark && !benchmark.surfaceSmoke, "preview benchmark flag parses independently");
  }
  return failures == 0 ? 0 : 1;
}
