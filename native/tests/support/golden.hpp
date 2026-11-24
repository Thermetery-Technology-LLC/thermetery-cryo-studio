// ============================================================================================
// tests/support/golden.hpp — golden-fixture loading + comparison for the native ctest
// suites (D-N7). [F]-AUTHORED SPEC; implementation in golden.cpp is executor work (N1.1).
//
// System fixtures live in the repo-root validation/ ledger:
//   validation/golden/cases/<caseId>.json               system-level case inputs + gates
//   validation/golden/expected/wasm-cpu/<caseId>.json   canonical expected results
//
// Native module fixtures live separately:
//   native/tests/fixtures/modules/<module>/<case>.json
//                                                       native-owned inputs + expected results
//
// The module fixture tree was detached from the retired web/native mirror on
// 2026-08-04. It is intentionally not generated or byte-gated by TypeScript:
// native changes that alter a fixture-covered result must update the native
// fixture in the same reviewed change. See native/tests/fixtures/README.md.

// Canonical-JSON conventions preserved by the imported fixture format:
//   - Numbers are shortest-round-trip doubles; nlohmann's strtod path parses them
//     bit-exactly. Never post-process through float.
//   - In ARRAYS, null encodes NaN (typed-array voids — e.g. the plate T field). Scalar
//     nulls in object positions are genuine nulls (e.g. ChannelResult.exitQuality) and map
//     to std::nullopt. loadF64Array applies the array rule; object adapters apply the
//     scalar rule.
//   - Warning-set identity = order-normalized MULTISET of (code, severity) pairs; message
//     text is report-only (never gated).
//   - System-level web fixtures may record platform/nodeMajor. Native module
//     reference tests select their own explicit tolerances or bit gates; they
//     never depend on the retired TypeScript byte gate.
// ============================================================================================
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace cryo::testing {

// --------------------------------------------------------------------------------------------
// Discovery
// --------------------------------------------------------------------------------------------

/// Resolve the validation/ root: $CRYO_VALIDATION_DIR when set (ctest exports it; CMake
/// bakes the default), else the compile-time default passed by the build
/// (CRYO_VALIDATION_DIR_DEFAULT). Throws std::runtime_error with a self-explanatory message
/// when the directory does not exist — a missing ledger must fail loudly, never skip.
std::filesystem::path validationRoot();

/// List <caseId>s present under golden/cases (sorted, deterministic).
std::vector<std::string> listSystemCaseIds();

/// Resolve the native fixture root: $CRYO_NATIVE_FIXTURES_DIR when set, else
/// CRYO_NATIVE_FIXTURES_DIR_DEFAULT. Missing fixtures fail loudly, never skip.
std::filesystem::path nativeFixturesRoot();

/// List native-owned module reference case ids (sorted).
std::vector<std::string> listModuleCaseIds(const std::string& module);

/// Parse a JSON file (UTF-8, LF). Throws on parse failure with the path in the message.
nlohmann::json loadJsonFile(const std::filesystem::path& p);

nlohmann::json loadSystemCase(const std::string& caseId);      ///< golden/cases/<id>.json
nlohmann::json loadSystemExpected(const std::string& caseId);  ///< expected/wasm-cpu/<id>.json
/// Load one native-owned module reference fixture.
nlohmann::json loadModuleCase(const std::string& module, const std::string& caseId);

/// Fail-closed ownership record from golden/native-ownership.json. `ledgerMode` is one of
/// run-cycle, run-plate-e0, or delegated; `nativeGate` names the ctest that owns the case.
struct SystemCaseOwnership {
  std::string caseId;
  std::string kind;
  std::string ledgerMode;
  std::string nativeGate;
};

/// Load and validate the native ownership ledger. Throws when its case-id set differs from
/// golden/cases, an expected result is missing, or an entry is malformed/uses an unknown mode.
std::vector<SystemCaseOwnership> loadSystemCaseOwnership();

/// Sorted case ids assigned to one native ctest gate (derived from the validated ledger).
std::vector<std::string> systemCaseIdsForGate(const std::string& nativeGate);

// --------------------------------------------------------------------------------------------
// Canonical-array decoding
// --------------------------------------------------------------------------------------------

/// JSON array of numbers-or-nulls → f64 vector; null → quiet NaN (array convention above).
/// Throws on any non-number, non-null element.
std::vector<double> loadF64Array(const nlohmann::json& arr);

/// Same, narrowing to f32 with the single round-to-nearest the TS Float32Array store did.
std::vector<float> loadF32Array(const nlohmann::json& arr);

std::vector<int32_t> loadI32Array(const nlohmann::json& arr);   ///< Throws on null/fraction.
std::vector<uint8_t> loadU8Array(const nlohmann::json& arr);

// --------------------------------------------------------------------------------------------
// Comparators
// --------------------------------------------------------------------------------------------

/// memcmp-style equality with NaN canonicalized (any-NaN == any-NaN). For the bit-exact
/// module gates (stl/voxelize/label/geodesic).
bool bitEqualF64(const std::vector<double>& a, const std::vector<double>& b);
bool bitEqualF32(const std::vector<float>& a, const std::vector<float>& b);

/// ULP distance between two finite doubles (monotone integer reinterpretation); large
/// sentinel (INT64_MAX) across sign/NaN/Inf mismatches.
int64_t ulpDistance(double a, double b);

/// |a−b| ≤ absTol + relTol·max(|a|,|b|), with NaN==NaN true (void voxels compare equal).
bool approxEqual(double a, double b, double relTol, double absTol = 0.0);

/// Element-wise approxEqual over arrays; reports the FIRST failing index and the worst
/// offender so a ctest log names the exact drifting element (mirror of firstJsonDiff).
struct ArrayCompareReport {
  bool pass{true};
  size_t firstFailIndex{0};
  size_t worstIndex{0};
  double worstAbsErr{0};
  double worstRelErr{0};
  int64_t worstUlp{0};
  std::string describe() const;  ///< One-line human summary for assertion messages.
};
ArrayCompareReport compareF64Arrays(const std::vector<double>& expected,
                                    const std::vector<double>& actual, double relTol,
                                    double absTol = 0.0);

/// Order-normalized multiset comparison of (code, severity) pairs. `expected` comes from a
/// fixture's warnings/warningCodes block; `actual` from a native solve. Returns a report
/// whose describe() lists missing/extra pairs; message strings are NEVER compared.
/// One filter (E18 spec 2C, a recorded deviation of the retired parity gate): an ACTUAL entry
/// whose code starts with THIN_FEATURE_ is dropped when the expected side holds no entry with
/// that code, because web-authored goldens never carry the native-only thin-feature check.
/// Nothing else is filtered, and an expected thin code is compared like any other.
struct WarningSetReport {
  bool pass{true};
  std::vector<std::string> missing;  ///< In expected, absent in actual ("CODE/severity").
  std::vector<std::string> extra;    ///< In actual, absent in expected.
  std::string describe() const;
};
WarningSetReport compareWarningSets(const std::vector<std::pair<std::string, std::string>>& expected,
                                    const std::vector<std::pair<std::string, std::string>>& actual);

// --------------------------------------------------------------------------------------------
// Mini assertion harness (no third-party test framework — matches the N0.2 ctest style)
// --------------------------------------------------------------------------------------------

/// Register a failure (prints "FAIL: <what> — <detail>" to stderr) and mark the process
/// exit code 1; execution continues so one run reports every failure in a suite.
void fail(const std::string& what, const std::string& detail);

/// Convenience: check + fail() with the report's describe() when not passing.
void check(bool pass, const std::string& what, const std::string& detail = "");

/// Exit code for main(): 0 iff no fail() was recorded.
int exitCode();

}  // namespace cryo::testing
