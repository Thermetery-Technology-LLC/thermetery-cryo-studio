// ============================================================================================
// cli_options.cpp — argv parsing for the native Cryo Studio shell.
// ============================================================================================
#include "cli_options.hpp"

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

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
      o.demoRun = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-graph-layout") == 0 && i + 1 < argc) {
      o.dumpGraphLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--check-layout") == 0 && i + 1 < argc) {
      o.checkLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--select") == 0 && i + 1 < argc) {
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
    } else if (std::strcmp(argv[i], "--plate-coupled") == 0) {
      o.plateCoupled = true;
    } else if (std::strcmp(argv[i], "--plate-solve-for") == 0 && i + 1 < argc) {
      o.plateSolveFor = argv[++i];
    } else if (std::strcmp(argv[i], "--apply-loop-to-evaporator") == 0) {
      o.applyLoopToEvaporator = true;
    } else if (std::strcmp(argv[i], "--run-plate-loop") == 0) {
      o.runPlateLoop = true;
    } else if (std::strcmp(argv[i], "--dump-plate-loop-json") == 0 && i + 1 < argc) {
      o.dumpPlateLoopJson = argv[++i];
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
      o.transientDurationS = parseDoubleArg(argv[++i]);
    } else if (std::strcmp(argv[i], "--transient-dtmax") == 0 && i + 1 < argc) {
      o.transientDtMaxS = parseDoubleArg(argv[++i]);
    } else if (std::strcmp(argv[i], "--transient-gamma") == 0) {
      o.transientGamma = true;  // E9/γ test-infra: enable the EXPERIMENTAL flag (default knobs)
    } else if (std::strcmp(argv[i], "--open-transient") == 0) {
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
    }
  }
  if (o.simulateCloseAt.has_value() && !o.frameLimited) {
    o.parseError = "--simulate-close-at requires --frames";
    return o;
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
