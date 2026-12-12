// ============================================================================================
// cli_options.cpp — argv parsing for the native Cryo Studio shell.
// ============================================================================================
#include "cli_options.hpp"

#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <memory>
#include <utility>
#include <vector>
#include <windows.h>
#include <shellapi.h>
#endif

namespace cryostudio {

namespace {
// N-7 (β discharge): the transient test-infra flags parse via std::from_chars — the one
// float-parse discipline Lane B established for CSV ('.' decimal by construction, never the
// locale-sensitive atof). Malformed ⇒ 0.0 (the same "not set" the old atof produced for junk).
double parseDoubleArg(const char* s) {
  double v = 0.0;
  const char* last = s + std::strlen(s);
  const auto res = std::from_chars(s, last, v);
  if (res.ec != std::errc() || res.ptr != last) return 0.0;
  return v;
}

// Strict non-negative decimal integer: digits only, no sign, no blanks, no trailing text.
bool parseNonNegativeInt(const char* first, int& value) {
  const char* last = first + std::strlen(first);
  if (first == last || *first < '0' || *first > '9') return false;
  const auto parsed = std::from_chars(first, last, value);
  return parsed.ec == std::errc() && parsed.ptr == last && value >= 0;
}

#ifdef _WIN32
std::optional<std::string> encodeWindowsArgument(const wchar_t* arg, UINT codePage, DWORD flags) {
  const int size = WideCharToMultiByte(codePage, flags, arg, -1, nullptr, 0, nullptr, nullptr);
  if (size == 0) return std::nullopt;
  std::string result(static_cast<std::size_t>(size), '\0');
  if (!WideCharToMultiByte(codePage, flags, arg, -1, result.data(), size, nullptr, nullptr)) {
    return std::nullopt;
  }
  result.pop_back();
  return result;
}
#endif

// Exactly YYYY-MM-DDTHH:MM:SSZ (E17 1C.3): digits in the digit places, month 01-12, day 01-31,
// hour 00-23, minute and second 00-59. No calendar check (Feb 31 passes); the text is written
// verbatim as exported_utc.
bool isExportTime(const char* s) {
  if (std::strlen(s) != 20) return false;
  auto digit = [&](int i) { return s[i] >= '0' && s[i] <= '9'; };
  auto two = [&](int i) { return (s[i] - '0') * 10 + (s[i + 1] - '0'); };
  static constexpr const char* kShape = "dddd-dd-ddTdd:dd:ddZ";
  for (int i = 0; i < 20; ++i) {
    if (kShape[i] == 'd' ? !digit(i) : s[i] != kShape[i]) return false;
  }
  const int month = two(5);
  const int day = two(8);
  return month >= 1 && month <= 12 && day >= 1 && day <= 31 && two(11) <= 23 && two(14) <= 59 &&
         two(17) <= 59;
}

// E18 2E.7: a finite real, the whole of `text` (std::from_chars: '.' decimal by construction).
bool parseFiniteReal(std::string_view text, double& value) {
  if (text.empty()) return false;
  const char* first = text.data();
  const char* last = first + text.size();
  const auto parsed = std::from_chars(first, last, value);
  return parsed.ec == std::errc() && parsed.ptr == last && std::isfinite(value);
}

// E18 2E.7: FIELD,FROM,TO,N — exactly four comma-separated parts, a non-empty field, two finite
// reals and a non-negative integer. Shape only: the sweep command checks the field name, N's
// range and the value domain against sweep_runner before any solve.
bool parseSweepOperand(std::string_view operand, SweepOption& sweep) {
  std::string_view parts[4];
  std::size_t count = 0;
  std::size_t begin = 0;
  while (true) {
    const std::size_t comma = operand.find(',', begin);
    const std::string_view part =
        operand.substr(begin, comma == std::string_view::npos ? std::string_view::npos
                                                               : comma - begin);
    if (count == 4) return false;
    parts[count++] = part;
    if (comma == std::string_view::npos) break;
    begin = comma + 1;
  }
  if (count != 4 || parts[0].empty()) return false;
  SweepOption parsed;
  parsed.field = std::string(parts[0]);
  if (!parseFiniteReal(parts[1], parsed.from) || !parseFiniteReal(parts[2], parsed.to)) {
    return false;
  }
  const std::string points(parts[3]);
  if (!parseNonNegativeInt(points.c_str(), parsed.points)) return false;
  sweep = std::move(parsed);
  return true;
}

// E19 run window (ruling 30): fraction:<f> | note:<text> | ms:<n>, optionally ",destroy".
bool parseCancelProbeOperand(std::string_view operand, PlateCancelProbe& probe) {
  PlateCancelProbe parsed;
  parsed.text = std::string(operand);
  constexpr std::string_view kDestroy = ",destroy";
  if (operand.ends_with(kDestroy)) {
    parsed.destroy = true;
    operand.remove_suffix(kDestroy.size());
  }
  constexpr std::string_view kFraction = "fraction:";
  constexpr std::string_view kNote = "note:";
  constexpr std::string_view kMs = "ms:";
  if (operand.starts_with(kFraction)) {
    parsed.trigger = PlateCancelProbe::Trigger::Fraction;
    if (!parseFiniteReal(operand.substr(kFraction.size()), parsed.fraction) ||
        parsed.fraction < 0.0) {
      return false;
    }
  } else if (operand.starts_with(kNote)) {
    parsed.trigger = PlateCancelProbe::Trigger::Note;
    parsed.note = std::string(operand.substr(kNote.size()));
    if (parsed.note.empty()) return false;
  } else if (operand.starts_with(kMs)) {
    parsed.trigger = PlateCancelProbe::Trigger::Ms;
    const std::string digits(operand.substr(kMs.size()));
    if (!parseNonNegativeInt(digits.c_str(), parsed.ms)) return false;
  } else {
    return false;
  }
  probe = std::move(parsed);
  return true;
}

// E18 2E.7: a strict path operand (present, non-empty, not the next flag).
bool takePathOperand(int argc, char** argv, int& i, std::string& out) {
  if (i + 1 >= argc || argv[i + 1][0] == '\0' ||
      std::string_view(argv[i + 1]).starts_with("--")) {
    return false;
  }
  out = argv[++i];
  return true;
}

// E18 2E.7: the first flag on a --sweep line that selects or extends another command, or
// nullptr. A sweep writes only its CSV, so a second run or a second output is refused rather
// than silently dropped.
const char* sweepConflict(const Options& o) {
  const std::pair<bool, const char*> conflicts[] = {
      {o.runPlateHeadless, "--run-plate"},
      {o.runCycle, "--run-cycle"},
      {o.runPlateLoop, "--run-plate-loop"},
      {o.runTransient, "--run-transient"},
      {!o.dumpPlateJson.empty(), "--dump-plate-json"},
      {!o.dumpPlateLoopJson.empty(), "--dump-plate-loop-json"},
      {!o.dumpTransientJson.empty(), "--dump-transient-json"},
      {!o.dumpResultsJson.empty(), "--dump-results-json"},
      {o.plateAsync, "--plate-async"},
      {o.plateCoupled, "--plate-coupled"},
      {o.plateSolveFor.has_value(), "--plate-solve-for"},
      {o.applyLoopToEvaporator, "--apply-loop-to-evaporator"},
      {o.checkInputVsLower, "--check-input-vs-lower"},
      {!o.checkPlateMesh.empty(), "--check-plate-mesh"},
      {!o.savePlateProject.empty(), "--save-plate-project"},
      {!o.checkGolden.empty(), "--check-golden"},
      {!o.checkSpec.empty(), "--check-spec"},
      {!o.loadDemo.empty(), "--load-demo"},
      {!o.exportDir.empty(), "--export-dir"},
      {o.solveAsync, "--solve-async"},
      {!o.saveRtIn.empty(), "--save-roundtrip"},
      {!o.dumpFieldPath.empty(), "--dump-field"},
      {!o.dump3dPath.empty(), "--dump-3d"},
      {!o.dumpGraphLayout.empty(), "--dump-graph-layout"},
      {o.checkTransientGoldens, "--check-transient-goldens"},
      {o.checkSlhxValidation, "--check-slhx-validation"},
      {!o.checkCoolantTableIn.empty(), "--check-coolant-table"},
      {o.ws.anyHeadless(), "--dump-workshop, --ws-image or --ws-e2e-dump"},
      {o.ws.autoRoute, "--auto-route"},
      {!o.ws.checkRouteSpec.empty(), "--check-route-spec"},
      {o.wsSmoke, "--ws-smoke"},
      {o.surfaceSmoke, "--surface-smoke"},
      {o.listPlateDevices, "--list-plate-devices"},
      {o.previewBenchmark, "--plate-preview-benchmark"},
      {o.printCredits, "--credits"},
  };
  for (const auto& [set, flag] : conflicts) {
    if (set) return flag;
  }
  return nullptr;
}
}  // namespace

#ifdef _WIN32
Options parseWindowsCommandLine(const wchar_t* commandLine) {
  int argc = 0;
  std::unique_ptr<wchar_t*, decltype(&LocalFree)> wideArgv(
      CommandLineToArgvW(commandLine, &argc), LocalFree);
  if (!wideArgv || argc < 1) {
    Options error;
    error.parseError = "could not read the Windows command line";
    return error;
  }

  // Convert each token after splitting. Converting the whole command line to the ANSI code
  // page first can turn fullwidth punctuation into ASCII quoting or escape syntax.
  std::vector<std::string> storage;
  storage.reserve(static_cast<std::size_t>(argc));
  for (int i = 0; i < argc; ++i) {
    auto arg = encodeWindowsArgument(wideArgv.get()[i], CP_ACP, 0);
    if (!arg) {
      Options error;
      error.parseError = "could not encode a Windows command-line argument";
      return error;
    }
    storage.push_back(std::move(*arg));
  }
  std::vector<char*> argv;
  argv.reserve(storage.size());
  for (auto& arg : storage) argv.push_back(arg.data());
  return parseArgs(argc, argv.data(), argc, wideArgv.get());
}

Options parseArgs(int argc, char** argv) {
  return parseArgs(argc, argv, 0, nullptr);
}

Options parseArgs(int argc, char** argv, int wideArgc, const wchar_t* const* wideArgv) {
#else
Options parseArgs(int argc, char** argv) {
#endif
  Options o;
  // E18 2E.7 / [F] ruling 38(e): the first window or legacy flag on the line that a sweep would
  // ignore (it reads only --open, the plate-source modifiers and its own flags). A --sweep line
  // carrying one is refused below, so nothing is dropped without a message.
  const char* sweepIgnored = nullptr;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--cpu-threads") == 0) {
      if (i + 1 >= argc) {
        o.parseError = "--cpu-threads: expected an integer from 0 to 256 (0 = auto)";
        return o;
      }
      const char* first = argv[++i];
      const char* last = first + std::strlen(first);
      int value = 0;
      const auto parsed = std::from_chars(first, last, value);
      if (first == last || *first < '0' || *first > '9' || parsed.ec != std::errc() ||
          parsed.ptr != last || value < 0 ||
          value > 256) {
        o.parseError = "--cpu-threads: expected an integer from 0 to 256 (0 = auto), got '" +
                       std::string(first) + "'";
        return o;
      }
      o.cpuThreads = value;
    } else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--frames";
      o.frameLimited = true;
      o.frames = std::atoi(argv[++i]);
      if (o.frames < 0) o.frames = 0;
    } else if (std::strcmp(argv[i], "--state-dir") == 0) {
      if (i + 1 >= argc) {
        o.parseError = "--state-dir: expected a directory path";
        return o;
      }
#ifdef _WIN32
      if (wideArgc != 0 || wideArgv != nullptr) {
        if (!wideArgv || wideArgc != argc || !wideArgv[i] ||
            std::wstring_view(wideArgv[i]) != L"--state-dir" || !wideArgv[i + 1] ||
            std::wstring_view(wideArgv[i + 1]).starts_with(L"--")) {
          o.parseError = "--state-dir: could not read the directory argument from Windows";
          return o;
        }
        auto encoded = encodeWindowsArgument(wideArgv[i + 1], CP_UTF8, WC_ERR_INVALID_CHARS);
        if (!encoded || encoded->empty()) {
          o.parseError = "--state-dir: expected a nonempty UTF-16 directory path";
          return o;
        }
        o.stateDir = std::move(*encoded);
      } else
#endif
      {
        const std::string_view operand(argv[i + 1]);
        if (operand.empty() || operand.starts_with("--")) {
          o.parseError = "--state-dir: expected a directory path";
          return o;
        }
        o.stateDir = operand;
      }
      ++i;
    } else if (std::strcmp(argv[i], "--dump-field") == 0 && i + 1 < argc) {
      o.dumpFieldPath = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-3d") == 0 && i + 1 < argc) {
      o.dump3dPath = argv[++i];
    } else if (std::strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
      o.openPath = argv[++i];
    } else if (std::strcmp(argv[i], "--mesh") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--mesh";
      o.meshPath = argv[++i];
    } else if (std::strcmp(argv[i], "--solve-async") == 0) {
      o.solveAsync = true;
    } else if (std::strcmp(argv[i], "--credits") == 0) {
      o.printCredits = true;
    } else if (std::strcmp(argv[i], "--cam") == 0 && i + 2 < argc) {
      o.camAz = std::atof(argv[++i]);
      o.camEl = std::atof(argv[++i]);
    } else if (std::strcmp(argv[i], "--save-roundtrip") == 0 && i + 2 < argc) {
      o.saveRtIn = argv[++i];
      o.saveRtOut = argv[++i];
    } else if (std::strcmp(argv[i], "--load-demo") == 0 && i + 1 < argc) {
      o.loadDemo = argv[++i];
    } else if (std::strcmp(argv[i], "--run-cycle") == 0) {
      o.runCycle = true;
    } else if (std::strcmp(argv[i], "--dump-results-json") == 0 && i + 1 < argc) {
      o.dumpResultsJson = argv[++i];
    } else if (std::strcmp(argv[i], "--check-golden") == 0 && i + 1 < argc) {
      o.checkGolden = argv[++i];
    } else if (std::strcmp(argv[i], "--check-spec") == 0 && i + 1 < argc) {
      o.checkSpec = argv[++i];
    } else if (std::strcmp(argv[i], "--demo-run") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--demo-run";
      o.demoRun = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-graph-layout") == 0 && i + 1 < argc) {
      o.dumpGraphLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--check-layout") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--check-layout";
      o.checkLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--select") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--select";
      o.selectNode = argv[++i];
    } else if (std::strcmp(argv[i], "--plate-use-sample") == 0) {
      o.plateUseSample = true;
    } else if (std::strcmp(argv[i], "--run-plate") == 0) {
      o.runPlateHeadless = true;
    } else if (std::strcmp(argv[i], "--dump-plate-json") == 0 && i + 1 < argc) {
      o.dumpPlateJson = argv[++i];
    } else if (std::strcmp(argv[i], "--check-input-vs-lower") == 0) {
      o.checkInputVsLower = true;
    } else if (std::strcmp(argv[i], "--plate-async") == 0) {
      o.plateAsync = true;
    } else if (std::strcmp(argv[i], "--plate-cancel-probe") == 0) {
      // E19 run window (ruling 30): strict like --sweep; the operand's shape is checked here.
      std::string operand;
      if (!takePathOperand(argc, argv, i, operand)) {
        o.parseError = "--plate-cancel-probe: expected fraction:<f>, note:<text> or ms:<n>, "
                       "optionally followed by ,destroy";
        return o;
      }
      PlateCancelProbe probe;
      if (!parseCancelProbeOperand(operand, probe)) {
        o.parseError = "--plate-cancel-probe: expected fraction:<f>, note:<text> or ms:<n>, "
                       "optionally followed by ,destroy, got '" + operand + "'";
        return o;
      }
      o.plateCancelProbe = std::move(probe);
    } else if (std::strcmp(argv[i], "--plate-coupled") == 0) {
      o.plateCoupled = true;
    } else if (std::strcmp(argv[i], "--plate-solve-for") == 0) {
      std::string operand;
      takePathOperand(argc, argv, i, operand);
      const std::size_t sep = operand.rfind(':');
      double junctionC = 0.0;
      if (sep == std::string::npos || sep == 0 ||
          !parseFiniteReal(std::string_view(operand).substr(sep + 1), junctionC) ||
          junctionC <= -273.15) {
        o.parseError = "--plate-solve-for requires LABEL:TJC with a junction temperature in degrees Celsius above absolute zero";
        return o;
      }
      o.plateSolveFor = PlatePowerTarget{operand.substr(0, sep), junctionC};
    } else if (std::strcmp(argv[i], "--apply-loop-to-evaporator") == 0) {
      o.applyLoopToEvaporator = true;
    } else if (std::strcmp(argv[i], "--run-plate-loop") == 0) {
      o.runPlateLoop = true;
    } else if (std::strcmp(argv[i], "--dump-plate-loop-json") == 0 && i + 1 < argc) {
      o.dumpPlateLoopJson = argv[++i];
    } else if (std::strcmp(argv[i], "--list-plate-devices") == 0) {
      o.listPlateDevices = true;
    } else if (std::strcmp(argv[i], "--plate-device") == 0) {
      if (!takePathOperand(argc, argv, i, o.plateDevice) || o.plateDevice.size() != 32 ||
          o.plateDevice.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
        o.parseError = "--plate-device: expected a 32-digit hex ID from --list-plate-devices";
        return o;
      }
      for (char& digit : o.plateDevice) {
        if (digit >= 'A' && digit <= 'F') digit = static_cast<char>(digit - 'A' + 'a');
      }
    } else if (std::strcmp(argv[i], "--plate-backend") == 0 && i + 1 < argc) {
      o.plateBackend = argv[++i];
      if (o.plateBackend != "cpu" && o.plateBackend != "gpu") {
        // Reject rather than default: headless treats non-"gpu" as CPU, so a typo would let a
        // GPU gate report success without exercising the GPU backend.
        std::fprintf(stderr, "--plate-backend: expected 'cpu' or 'gpu', got '%s'\n",
                     o.plateBackend.c_str());
        std::exit(2);
      }
    } else if (std::strcmp(argv[i], "--run-transient") == 0) {
      o.runTransient = true;
    } else if (std::strcmp(argv[i], "--dump-transient-json") == 0 && i + 1 < argc) {
      o.dumpTransientJson = argv[++i];
    } else if (std::strcmp(argv[i], "--transient-duration") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--transient-duration";
      o.transientDurationS = parseDoubleArg(argv[++i]);
    } else if (std::strcmp(argv[i], "--transient-dtmax") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--transient-dtmax";
      o.transientDtMaxS = parseDoubleArg(argv[++i]);
    } else if (std::strcmp(argv[i], "--transient-gamma") == 0) {
      if (sweepIgnored == nullptr) sweepIgnored = "--transient-gamma";
      o.transientGamma = true;  // E9/γ test-infra: enable the EXPERIMENTAL flag (default knobs)
    } else if (std::strcmp(argv[i], "--open-transient") == 0) {
      if (sweepIgnored == nullptr) sweepIgnored = "--open-transient";
      o.openTransient = true;
    } else if (std::strcmp(argv[i], "--check-transient-goldens") == 0) {
      o.checkTransientGoldens = true;
    } else if (std::strcmp(argv[i], "--gen-transient-goldens") == 0) {
      o.checkTransientGoldens = true;  // gen implies the check pass (missing files are written)
      o.genTransientGoldens = true;
    } else if (std::strcmp(argv[i], "--check-slhx-validation") == 0) {
      o.checkSlhxValidation = true;
    } else if (std::strcmp(argv[i], "--check-coolant-table") == 0 && i + 2 < argc) {
      o.checkCoolantTableIn = argv[++i];
      o.checkCoolantTableOut = argv[++i];
    } else if (std::strcmp(argv[i], "--plate-demo") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--plate-demo";
      o.plateDemo = argv[++i];
    } else if (std::strcmp(argv[i], "--view3d") == 0 && i + 1 < argc) {
      o.view3d = std::atoi(argv[++i]);
      if (o.view3d == 0) o.view3d = -1;
    } else if (std::strcmp(argv[i], "--import-stl") == 0 && i + 1 < argc) {
      o.importStl = argv[++i];
    } else if (std::strcmp(argv[i], "--accept-legacy-bindings") == 0) {
      o.acceptLegacyBindings = true;
    } else if (std::strcmp(argv[i], "--save-plate-project") == 0 && i + 1 < argc) {
      o.savePlateProject = argv[++i];
    } else if (std::strcmp(argv[i], "--check-plate-mesh") == 0 && i + 1 < argc) {
      o.checkPlateMesh = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-workshop") == 0 && i + 1 < argc) {
      o.ws.dumpWorkshop = argv[++i];
    } else if (std::strcmp(argv[i], "--check-workshop") == 0 && i + 1 < argc) {
      if (sweepIgnored == nullptr) sweepIgnored = "--check-workshop";
      o.ws.checkWorkshop = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-image") == 0 && i + 1 < argc) {
      o.ws.wsImage = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-camera") == 0 && i + 1 < argc) {
      o.ws.wsCamera = argv[++i];
    } else if (std::strcmp(argv[i], "--auto-route") == 0) {
      o.ws.autoRoute = true;
    } else if (std::strcmp(argv[i], "--ws-e2e-dump") == 0 && i + 1 < argc) {
      o.ws.wsE2eDump = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-demo") == 0) {
      o.ws.wsDemo = true;
    } else if (std::strcmp(argv[i], "--check-route-spec") == 0 && i + 1 < argc) {
      o.ws.checkRouteSpec = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-smoke") == 0) {
      o.wsSmoke = true;
    } else if (std::strcmp(argv[i], "--surface-smoke") == 0) {
      o.surfaceSmoke = true;
    } else if (std::strcmp(argv[i], "--plate-preview-benchmark") == 0) {
      o.previewBenchmark = true;
    } else if (std::strcmp(argv[i], "--simulate-close-at") == 0) {
      // E17 1A.2, hidden verification flag (not in the README): strict like --cpu-threads.
      if (i + 1 >= argc) {
        o.parseError = "--simulate-close-at: expected a frame count (an integer >= 0)";
        return o;
      }
      const char* first = argv[++i];
      int value = 0;
      if (!parseNonNegativeInt(first, value)) {
        o.parseError = "--simulate-close-at: expected a frame count (an integer >= 0), got '" +
                       std::string(first) + "'";
        return o;
      }
      o.simulateCloseAt = value;
    } else if (std::strcmp(argv[i], "--export-dir") == 0) {
      // E17 1C.3: strict like --state-dir (an operand starting with "--" is the next flag, not a
      // path). The directory itself is checked by the run.
      if (i + 1 >= argc || argv[i + 1][0] == '\0' ||
          std::string_view(argv[i + 1]).starts_with("--")) {
        o.parseError = "--export-dir: expected a directory path";
        return o;
      }
      o.exportDir = argv[++i];
    } else if (std::strcmp(argv[i], "--export-time") == 0) {
      if (i + 1 >= argc || argv[i + 1][0] == '\0' ||
          std::string_view(argv[i + 1]).starts_with("--")) {
        o.parseError = "--export-time: expected YYYY-MM-DDTHH:MM:SSZ (UTC)";
        return o;
      }
      const char* value = argv[++i];
      if (!isExportTime(value)) {
        o.parseError = "--export-time: expected YYYY-MM-DDTHH:MM:SSZ (UTC), got '" +
                       std::string(value) + "'";
        return o;
      }
      o.exportTime = value;
    } else if (std::strcmp(argv[i], "--sweep") == 0) {
      // E18 2E.7: strict like --export-dir; the operand's shape is checked here.
      std::string operand;
      if (!takePathOperand(argc, argv, i, operand)) {
        o.parseError = "--sweep: expected FIELD,FROM,TO,N (for example heatLoad,100,300,5)";
        return o;
      }
      SweepOption sweep;
      if (!parseSweepOperand(operand, sweep)) {
        o.parseError = "--sweep: expected FIELD,FROM,TO,N (for example heatLoad,100,300,5), got '" +
                       operand + "'";
        return o;
      }
      o.sweep = std::move(sweep);
    } else if (std::strcmp(argv[i], "--sweep-node") == 0) {
      if (!takePathOperand(argc, argv, i, o.sweepNode)) {
        o.parseError = "--sweep-node: expected a node id";
        return o;
      }
    } else if (std::strcmp(argv[i], "--dump-sweep-csv") == 0) {
      if (!takePathOperand(argc, argv, i, o.dumpSweepCsv)) {
        o.parseError = "--dump-sweep-csv: expected an output file path";
        return o;
      }
    }
  }
  if (!o.plateDevice.empty()) {
    if (o.plateBackend == "cpu") {
      o.parseError = "--plate-device requires a GPU backend";
      return o;
    }
    o.plateBackend = "gpu";
  }
  // E19 run window (rulings 30, 41): the cancel probe is a mode of --run-plate (a coupled run
  // with --plate-coupled or a design admitted as one), of --run-plate-loop and of --run-transient
  // that writes nothing, so it refuses the flags that compare, dump, export or extend a result and
  // the other run paths, among them every command selectHeadlessCommand picks before the run it
  // probes (it would run instead and drop the probe silently). It probes one run: --run-transient
  // beside --run-plate or --run-plate-loop is refused (the transient command would take it).
  if (o.plateCancelProbe.has_value()) {
    if (!o.runPlateHeadless && !o.runPlateLoop && !o.runTransient) {
      o.parseError = "--plate-cancel-probe requires --run-plate, --run-plate-loop or --run-transient";
      return o;
    }
    const std::pair<bool, const char*> probeConflicts[] = {
        {o.plateAsync, "--plate-async"},
        {!o.dumpPlateJson.empty(), "--dump-plate-json"},
        {!o.dumpPlateLoopJson.empty(), "--dump-plate-loop-json"},
        {o.applyLoopToEvaporator, "--apply-loop-to-evaporator"},
        {!o.exportDir.empty(), "--export-dir"},
        {o.runTransient && (o.runPlateHeadless || o.runPlateLoop), "--run-transient"},
        {!o.dumpTransientJson.empty(), "--dump-transient-json"},
        {o.listPlateDevices, "--list-plate-devices"},
        {o.wsSmoke, "--ws-smoke"},
        {o.surfaceSmoke, "--surface-smoke"},
        {o.previewBenchmark, "--plate-preview-benchmark"},
        {!o.dumpFieldPath.empty(), "--dump-field"},
        {!o.dump3dPath.empty(), "--dump-3d"},
        {o.solveAsync, "--solve-async"},
        {!o.saveRtIn.empty(), "--save-roundtrip"},
        {o.checkTransientGoldens, "--check-transient-goldens"},
        {o.checkSlhxValidation, "--check-slhx-validation"},
        {!o.checkCoolantTableIn.empty(), "--check-coolant-table"},
    };
    for (const auto& [set, flag] : probeConflicts) {
      if (set) {
        o.parseError = std::string("--plate-cancel-probe cannot be combined with ") + flag;
        return o;
      }
    }
  }
  if (o.simulateCloseAt.has_value() && !o.frameLimited) {
    o.parseError = "--simulate-close-at requires --frames";
    return o;
  }
  // E18 2E.7: the sweep flags. Checked before the export rules below, because a sweep takes
  // --export-time without --export-dir.
  if (!o.sweep.has_value()) {
    if (!o.sweepNode.empty()) {
      o.parseError = "--sweep-node requires --sweep";
      return o;
    }
    if (!o.dumpSweepCsv.empty()) {
      o.parseError = "--dump-sweep-csv requires --sweep";
      return o;
    }
  } else {
    if (const char* conflict = sweepConflict(o)) {
      o.parseError = std::string("--sweep cannot be combined with ") + conflict +
                     " (a sweep writes only its --dump-sweep-csv file)";
      return o;
    }
    if (sweepIgnored != nullptr) {
      o.parseError = std::string("--sweep does not use ") + sweepIgnored +
                     " (a sweep reads only --open, the plate-source flags and its own flags); "
                     "remove it";
      return o;
    }
    if (o.openPath.empty()) {
      o.parseError = "--sweep requires --open <design.json>";
      return o;
    }
    if (o.dumpSweepCsv.empty()) {
      o.parseError = "--sweep requires --dump-sweep-csv <out.csv>";
      return o;
    }
    return o;  // --export-time stands alone on a sweep line (exported_utc of the CSV)
  }
  if ((!o.exportDir.empty() || !o.exportTime.empty()) &&
      !(o.runPlateHeadless || o.runPlateLoop || o.runCycle)) {
    o.parseError =
        "--export-dir and --export-time require --run-plate, --run-plate-loop or --run-cycle";
    return o;
  }
  if (!o.exportTime.empty() && o.exportDir.empty()) {
    o.parseError = "--export-time requires --export-dir";
  }
  return o;
}

}  // namespace cryostudio
