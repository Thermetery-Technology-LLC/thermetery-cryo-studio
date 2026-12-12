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
    check(o.plateBackend.empty() && o.plateDevice.empty() && !o.listPlateDevices && o.view3d == 0,
          "default plate options");
    check(o.cpuThreads == 0 && o.parseError.empty(), "CPU solver width defaults to auto");
    check(o.ws.wsCamera == "default" && !o.ws.anyHeadless(), "default workshop options");
  }
  {
    const auto target = parse({"cryostudio", "--run-plate", "--plate-solve-for", "module:die:85"});
    check(target.plateSolveFor && target.plateSolveFor->label == "module:die" &&
              target.plateSolveFor->junctionC == 85.0, "plain plate run accepts a labeled power target");
    for (const char* bad : {"die", ":85", "die:", "die:85K", "die:nan", "die:-273.15"}) {
      check(!parse({"cryostudio", "--plate-solve-for", bad}).parseError.empty(),
            "invalid inverse temperature is refused");
    }
    check(!parse({"cryostudio", "--plate-solve-for"}).parseError.empty(), "missing power target refused");
  }
  {
    const char* id = "ABCDEF00000000001234567890abcdef";
    const auto selected = parse({"cryostudio", "--plate-device", id});
    check(selected.parseError.empty() && selected.plateBackend == "gpu" &&
              selected.plateDevice == "abcdef00000000001234567890abcdef",
          "a device ID requests GPU and normalizes hex case");
    check(!parse({"cryostudio", "--plate-backend", "cpu", "--plate-device", id}).parseError.empty() &&
              !parse({"cryostudio", "--plate-device", id, "--plate-backend", "cpu"}).parseError.empty(),
          "CPU and a specific GPU conflict in either order");
    check(!parse({"cryostudio", "--plate-device"}).parseError.empty() &&
              !parse({"cryostudio", "--plate-device", "wrong"}).parseError.empty(),
          "a missing or malformed device ID is rejected");
    check(parse({"cryostudio", "--list-plate-devices"}).listPlateDevices, "device listing parses");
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
    // E18 2E.7: --sweep FIELD,FROM,TO,N, --sweep-node and --dump-sweep-csv, strict, and refused
    // beside any flag that selects or extends another run. Every refusal names the flag.
    auto has = [](const cryostudio::Options& o, const char* what) {
      return o.parseError.find(what) != std::string::npos;
    };
    const cryostudio::Options none = parse({"cryostudio", "--open", "d.json"});
    check(!none.sweep.has_value() && none.sweepNode.empty() && none.dumpSweepCsv.empty() &&
              none.parseError.empty(),
          "sweep flags are absent by default");

    const cryostudio::Options plate = parse({"cryostudio", "--open", "d.json", "--sweep",
                                             "heatLoad,100,300,5", "--dump-sweep-csv", "out.csv"});
    check(plate.parseError.empty() && plate.sweep.has_value() && plate.sweep->field == "heatLoad" &&
              plate.sweep->from == 100.0 && plate.sweep->to == 300.0 &&
              plate.sweep->points == 5 && plate.dumpSweepCsv == "out.csv" &&
              plate.sweepNode.empty(),
          "--sweep heatLoad,100,300,5 --dump-sweep-csv parses");
    check(!plate.runPlateHeadless && !plate.runCycle && plate.dumpPlateJson.empty(),
          "--sweep sets no other family's flag");

    const cryostudio::Options cyc = parse(
        {"cryostudio", "--sweep", "condenserInletT,288.15,308.15,5", "--sweep-node", "demo1-cond",
         "--dump-sweep-csv", "c.csv", "--open", "demo1.json", "--cpu-threads", "4"});
    check(cyc.parseError.empty() && cyc.sweep.has_value() &&
              cyc.sweep->field == "condenserInletT" && cyc.sweep->from == 288.15 &&
              cyc.sweep->to == 308.15 && cyc.sweep->points == 5 &&
              cyc.sweepNode == "demo1-cond" && cyc.openPath == "demo1.json" &&
              cyc.cpuThreads == 4,
          "a cycle sweep with --sweep-node parses (flag order does not matter)");

    const cryostudio::Options reals = parse({"cryostudio", "--open", "d.json", "--sweep",
                                             "coolantT,-1.5e2,2.5E+2,50", "--dump-sweep-csv", "o"});
    check(reals.parseError.empty() && reals.sweep->from == -150.0 && reals.sweep->to == 250.0 &&
              reals.sweep->points == 50,
          "--sweep reads signed and exponent reals (the domain is the sweep command's)");
    const cryostudio::Options unknownField = parse(
        {"cryostudio", "--open", "d.json", "--sweep", "bogus,1,2,3", "--dump-sweep-csv", "o"});
    check(unknownField.parseError.empty() && unknownField.sweep->field == "bogus",
          "--sweep leaves the field name to the sweep command (shape only here)");

    const cryostudio::Options modifiers = parse(
        {"cryostudio", "--open", "d.json", "--plate-use-sample", "--import-stl", "cad.stl",
         "--accept-legacy-bindings", "--plate-backend", "cpu", "--sweep", "heatLoad,1,2,2",
         "--dump-sweep-csv", "o.csv", "--export-time", "2026-01-01T00:00:00Z"});
    check(modifiers.parseError.empty() && modifiers.plateUseSample &&
              modifiers.importStl == "cad.stl" && modifiers.exportTime == "2026-01-01T00:00:00Z",
          "a sweep takes the plate-source modifiers and --export-time without --export-dir");

    for (const char* bad : {"heatLoad,100,300", "heatLoad,100,300,5,6", ",100,300,5",
                            "heatLoad,,300,5", "heatLoad,100,,5", "heatLoad,100,300,",
                            "heatLoad,x,300,5", "heatLoad,100,300,2.5", "heatLoad,100,300,-5",
                            "heatLoad,100,300,+5", "heatLoad,nan,300,5", "heatLoad,100,inf,5",
                            "heatLoad,1e999,300,5", "heatLoad, 100,300,5", "heatLoad,100,300,5 ",
                            "heatLoad;100;300;5"}) {
      const cryostudio::Options o = parse(
          {"cryostudio", "--open", "d.json", "--sweep", bad, "--dump-sweep-csv", "o.csv"});
      check(has(o, "--sweep: expected FIELD,FROM,TO,N") && !o.sweep.has_value(),
            "--sweep rejects a malformed operand, naming the flag");
    }
    check(has(parse({"cryostudio", "--sweep"}), "--sweep: expected"), "--sweep needs an operand");
    check(has(parse({"cryostudio", "--sweep", "--open", "d.json"}), "--sweep: expected"),
          "--sweep rejects an operand that starts with --");
    check(has(parse({"cryostudio", "--sweep", ""}), "--sweep: expected"),
          "--sweep rejects an empty operand");
    check(has(parse({"cryostudio", "--sweep", "heatLoad,1,2,2", "--sweep-node"}),
              "--sweep-node: expected"),
          "--sweep-node needs an operand");
    check(has(parse({"cryostudio", "--sweep", "heatLoad,1,2,2", "--dump-sweep-csv", "--open",
                     "d.json"}),
              "--dump-sweep-csv: expected"),
          "--dump-sweep-csv rejects an operand that starts with --");

    check(has(parse({"cryostudio", "--open", "d.json", "--sweep", "heatLoad,1,2,2"}),
              "--sweep requires --dump-sweep-csv"),
          "--sweep without --dump-sweep-csv is rejected");
    check(has(parse({"cryostudio", "--sweep", "heatLoad,1,2,2", "--dump-sweep-csv", "o.csv"}),
              "--sweep requires --open"),
          "--sweep without --open is rejected");
    check(has(parse({"cryostudio", "--open", "d.json", "--sweep-node", "n"}),
              "--sweep-node requires --sweep"),
          "--sweep-node without --sweep is rejected");
    check(has(parse({"cryostudio", "--open", "d.json", "--dump-sweep-csv", "o.csv"}),
              "--dump-sweep-csv requires --sweep"),
          "--dump-sweep-csv without --sweep is rejected");

    const std::vector<std::vector<std::string>> conflicts = {
        {"--run-plate"}, {"--run-cycle"}, {"--run-plate-loop"}, {"--run-transient"},
        {"--dump-plate-json", "p.json"}, {"--dump-plate-loop-json", "l.json"},
        {"--dump-transient-json", "t.json"}, {"--dump-results-json", "r.json"},
        {"--plate-async"}, {"--plate-coupled"}, {"--plate-solve-for", "die:85"},
        {"--apply-loop-to-evaporator"}, {"--check-input-vs-lower"},
        {"--check-plate-mesh", "1x1x1,0.1"}, {"--save-plate-project", "e.json"},
        {"--check-golden", "g.json"}, {"--check-spec", "s.json"}, {"--load-demo", "demo"},
        {"--export-dir", "out"}, {"--solve-async"}, {"--save-roundtrip", "a", "b"},
        {"--dump-field", "f.bmp"}, {"--dump-3d", "s.bmp"}, {"--dump-graph-layout", "l.json"},
        {"--check-transient-goldens"}, {"--check-slhx-validation"},
        {"--check-coolant-table", "f.json", "t.json"}, {"--auto-route"},
        {"--check-route-spec", "r.json"}, {"--ws-smoke"}, {"--surface-smoke"},
        {"--plate-preview-benchmark"}, {"--credits"}};
    for (const std::vector<std::string>& extra : conflicts) {
      std::vector<std::string> args = {"cryostudio", "--open", "d.json", "--sweep",
                                       "heatLoad,1,2,2", "--dump-sweep-csv", "o.csv"};
      args.insert(args.end(), extra.begin(), extra.end());
      std::vector<char*> argv;
      for (std::string& a : args) argv.push_back(a.data());
      const cryostudio::Options o =
          cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data());
      const std::string want = "--sweep cannot be combined with " + extra.front();
      if (o.parseError.find(want) == std::string::npos) {
        std::fprintf(stderr, "FAIL: %s beside --sweep: got '%s'\n", extra.front().c_str(),
                     o.parseError.c_str());
        ++failures;
      }
    }
    for (const char* ws : {"--dump-workshop", "--ws-image", "--ws-e2e-dump"}) {
      const cryostudio::Options o =
          parse({"cryostudio", "--open", "d.json", "--sweep", "heatLoad,1,2,2",
                 "--dump-sweep-csv", "o.csv", ws, "x"});
      check(has(o, "--sweep cannot be combined with --dump-workshop, --ws-image or --ws-e2e-dump"),
            "--sweep refuses a headless Workshop flag");
    }
    // [F] ruling 38(e): the window and legacy flags a sweep would ignore are refused by name,
    // whatever their operand (a 0 operand included), and wherever they sit on the line.
    const std::vector<std::vector<std::string>> ignored = {
        {"--mesh", "m.stl"},          {"--frames", "0"},         {"--select", "n1"},
        {"--demo-run", "demo1"},      {"--plate-demo", "p.json"}, {"--check-layout", "l.json"},
        {"--transient-duration", "0"}, {"--transient-dtmax", "0"}, {"--transient-gamma"},
        {"--open-transient"},         {"--check-workshop", "w.json"}};
    for (const std::vector<std::string>& extra : ignored) {
      for (const bool first : {true, false}) {
        std::vector<std::string> args = {"cryostudio"};
        if (first) args.insert(args.end(), extra.begin(), extra.end());
        for (const char* a : {"--open", "d.json", "--sweep", "heatLoad,1,2,2", "--dump-sweep-csv",
                              "o.csv"})
          args.emplace_back(a);
        if (!first) args.insert(args.end(), extra.begin(), extra.end());
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        const cryostudio::Options o =
            cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data());
        const std::string want = "--sweep does not use " + extra.front();
        if (o.parseError.find(want) == std::string::npos) {
          std::fprintf(stderr, "FAIL: %s beside --sweep: got '%s'\n", extra.front().c_str(),
                       o.parseError.c_str());
          ++failures;
        }
      }
      // Without --sweep the flag keeps its old meaning (no sweep message).
      std::vector<std::string> args = {"cryostudio"};
      args.insert(args.end(), extra.begin(), extra.end());
      std::vector<char*> argv;
      for (std::string& a : args) argv.push_back(a.data());
      const cryostudio::Options o =
          cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data());
      check(o.parseError.find("--sweep") == std::string::npos,
            "a window flag without --sweep raises no sweep message");
    }
  }

  {
    const auto surface = parse({"cryostudio", "--surface-smoke"});
    const auto benchmark = parse({"cryostudio", "--plate-preview-benchmark"});
    check(surface.surfaceSmoke && !surface.previewBenchmark, "surface smoke flag parses independently");
    check(benchmark.previewBenchmark && !benchmark.surfaceSmoke, "preview benchmark flag parses independently");
  }
  // E19 run window (ruling 30): --plate-cancel-probe.
  {
    using Trigger = cryostudio::PlateCancelProbe::Trigger;
    check(!parse({"cryostudio", "--run-plate"}).plateCancelProbe.has_value(),
          "--plate-cancel-probe is absent by default");
    const cryostudio::Options f =
        parse({"cryostudio", "--open", "d.json", "--run-plate", "--plate-cancel-probe",
               "fraction:0.3"});
    check(f.parseError.empty() && f.plateCancelProbe &&
              f.plateCancelProbe->trigger == Trigger::Fraction &&
              f.plateCancelProbe->fraction == 0.3 && !f.plateCancelProbe->destroy &&
              f.plateCancelProbe->text == "fraction:0.3",
          "--plate-cancel-probe fraction:0.3 parsed");
    const cryostudio::Options n =
        parse({"cryostudio", "--run-plate", "--plate-cancel-probe", "note:voxelizing mesh"});
    check(n.parseError.empty() && n.plateCancelProbe &&
              n.plateCancelProbe->trigger == Trigger::Note &&
              n.plateCancelProbe->note == "voxelizing mesh",
          "--plate-cancel-probe note:<text> parsed");
    const cryostudio::Options m =
        parse({"cryostudio", "--run-plate", "--plate-cancel-probe", "ms:250,destroy"});
    check(m.parseError.empty() && m.plateCancelProbe &&
              m.plateCancelProbe->trigger == Trigger::Ms && m.plateCancelProbe->ms == 250 &&
              m.plateCancelProbe->destroy && m.plateCancelProbe->text == "ms:250,destroy",
          "--plate-cancel-probe ms:<n>,destroy parsed");
    const cryostudio::Options two =
        parse({"cryostudio", "--run-plate", "--plate-cancel-probe", "fraction:2"});
    check(two.parseError.empty() && two.plateCancelProbe && two.plateCancelProbe->fraction == 2.0,
          "--plate-cancel-probe accepts a fraction that can never be reached");
    for (const char* bad : {"fraction:", "fraction:x", "fraction:-0.1", "fraction:nan",
                            "note:", "note:,destroy", "ms:", "ms:-3", "ms:1.5", "seconds:2",
                            "destroy", ",destroy"}) {
      const cryostudio::Options o = parse({"cryostudio", "--run-plate", "--plate-cancel-probe", bad});
      if (o.parseError.find("--plate-cancel-probe: expected") == std::string::npos) {
        std::fprintf(stderr, "FAIL: --plate-cancel-probe accepted '%s' (parseError '%s')\n", bad,
                     o.parseError.c_str());
        ++failures;
      }
    }
    check(parse({"cryostudio", "--run-plate", "--plate-cancel-probe"})
                  .parseError.find("--plate-cancel-probe: expected") != std::string::npos,
          "--plate-cancel-probe needs an operand");
    check(parse({"cryostudio", "--run-plate", "--plate-cancel-probe", "--plate-async"})
                  .parseError.find("--plate-cancel-probe: expected") != std::string::npos,
          "--plate-cancel-probe rejects an operand that starts with --");
    check(parse({"cryostudio", "--open", "d.json", "--plate-cancel-probe", "fraction:0.3"})
                  .parseError == "--plate-cancel-probe requires --run-plate, --run-plate-loop or --run-transient",
          "--plate-cancel-probe without --run-plate, --run-plate-loop or --run-transient is a usage error");
    {
      // E19 ruling 41: the transient lane's probe (a march).
      const cryostudio::Options o = parse({"cryostudio", "--open", "d.json", "--plate-use-sample",
                                           "--run-transient", "--transient-duration", "5",
                                           "--transient-dtmax", "1", "--plate-cancel-probe", "fraction:0.3"});
      check(o.parseError.empty() && o.runTransient && o.plateCancelProbe.has_value(),
            "--plate-cancel-probe with --run-transient parses (the transient lane)");
    }
    check(parse({"cryostudio", "--open", "d.json", "--run-transient", "--plate-cancel-probe", "fraction:0.3",
                 "--dump-transient-json", "t.json"})
                  .parseError == "--plate-cancel-probe cannot be combined with --dump-transient-json",
          "the transient probe refuses the transient dump");
    check(parse({"cryostudio", "--open", "d.json", "--run-transient", "--run-plate-loop",
                 "--plate-cancel-probe", "fraction:0.3"})
                  .parseError == "--plate-cancel-probe cannot be combined with --run-transient",
          "the probe takes one run: --run-transient beside --run-plate-loop is refused");
    // Ruling 41: the probe also drives the loop lane and the coupled lane.
    const cryostudio::Options loopProbe =
        parse({"cryostudio", "--open", "d.json", "--run-plate-loop", "--plate-cancel-probe", "fraction:0.3"});
    check(loopProbe.parseError.empty() && loopProbe.runPlateLoop && loopProbe.plateCancelProbe &&
              loopProbe.plateCancelProbe->fraction == 0.3,
          "--plate-cancel-probe with --run-plate-loop parses (the loop lane)");
    const cryostudio::Options coupledProbe =
        parse({"cryostudio", "--open", "d.json", "--run-plate", "--plate-coupled", "--plate-solve-for",
               "die:85", "--plate-cancel-probe", "ms:250"});
    check(coupledProbe.parseError.empty() && coupledProbe.plateCoupled && coupledProbe.plateCancelProbe &&
              coupledProbe.plateCancelProbe->trigger == Trigger::Ms,
          "--plate-cancel-probe with --run-plate --plate-coupled parses (the coupled lane)");
    check(parse({"cryostudio", "--open", "d.json", "--run-plate-loop", "--plate-cancel-probe", "fraction:0.3",
                 "--dump-plate-loop-json", "l.json"})
                  .parseError == "--plate-cancel-probe cannot be combined with --dump-plate-loop-json",
          "the loop probe refuses the loop dump");
    check(parse({"cryostudio", "--open", "d.json", "--run-plate-loop", "--plate-cancel-probe", "fraction:0.3",
                 "--apply-loop-to-evaporator"})
                  .parseError == "--plate-cancel-probe cannot be combined with --apply-loop-to-evaporator",
          "the loop probe refuses --apply-loop-to-evaporator");
    const std::vector<std::vector<std::string>> probeConflicts = {
        {"--plate-async"}, {"--dump-plate-json", "p.json"},
        {"--dump-plate-loop-json", "l.json"}, {"--export-dir", "out"},
        {"--run-transient"},
        // Every command selectHeadlessCommand picks before the plate run (it would run instead).
        {"--dump-transient-json", "t.json"}, {"--list-plate-devices"}, {"--ws-smoke"},
        {"--surface-smoke"}, {"--plate-preview-benchmark"}, {"--dump-field", "f.json"},
        {"--dump-3d", "s.json"}, {"--solve-async"}, {"--save-roundtrip", "a.json", "b.json"},
        {"--check-transient-goldens"}, {"--gen-transient-goldens"}, {"--check-slhx-validation"},
        {"--check-coolant-table", "in.json", "out.json"}};
    for (const std::vector<std::string>& extra : probeConflicts) {
      std::vector<std::string> args = {"cryostudio", "--open", "d.json", "--run-plate",
                                       "--plate-cancel-probe", "fraction:0.3"};
      args.insert(args.end(), extra.begin(), extra.end());
      std::vector<char*> argv;
      for (std::string& a : args) argv.push_back(a.data());
      const cryostudio::Options o =
          cryostudio::parseArgs(static_cast<int>(argv.size()), argv.data());
      const std::string flag =
          extra.front() == "--gen-transient-goldens" ? "--check-transient-goldens" : extra.front();
      const std::string want = "--plate-cancel-probe cannot be combined with " + flag;
      if (o.parseError != want) {
        std::fprintf(stderr, "FAIL: %s beside --plate-cancel-probe: got '%s'\n",
                     extra.front().c_str(), o.parseError.c_str());
        ++failures;
      }
    }
  }

  return failures == 0 ? 0 : 1;
}
