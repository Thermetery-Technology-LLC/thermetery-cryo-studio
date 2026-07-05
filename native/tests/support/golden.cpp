// ============================================================================================
// tests/support/golden.cpp — implementation of the [F]-authored golden.hpp spec (N1.1, D-N7).
// ============================================================================================
#include "golden.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>

#ifndef CRYO_VALIDATION_DIR_DEFAULT
#define CRYO_VALIDATION_DIR_DEFAULT ""
#endif

namespace cryo::testing {

namespace fs = std::filesystem;

// --------------------------------------------------------------------------------------------
// Discovery
// --------------------------------------------------------------------------------------------
fs::path validationRoot() {
  // $CRYO_VALIDATION_DIR wins (ctest exports it), else the compile-time baked default.
  std::string dir;
  if (const char* env = std::getenv("CRYO_VALIDATION_DIR"); env != nullptr && env[0] != '\0') {
    dir = env;
  } else {
    dir = CRYO_VALIDATION_DIR_DEFAULT;
  }
  if (dir.empty()) {
    throw std::runtime_error(
        "validationRoot: neither $CRYO_VALIDATION_DIR nor CRYO_VALIDATION_DIR_DEFAULT is set");
  }
  fs::path p(dir);
  if (!fs::exists(p) || !fs::is_directory(p)) {
    throw std::runtime_error("validationRoot: directory does not exist: " + p.string() +
                             " (set $CRYO_VALIDATION_DIR to the repo-root validation/ ledger)");
  }
  return p;
}

static std::vector<std::string> listJsonStems(const fs::path& dir) {
  std::vector<std::string> ids;
  if (!fs::exists(dir) || !fs::is_directory(dir)) return ids;
  for (const auto& entry : fs::directory_iterator(dir)) {
    if (entry.is_regular_file() && entry.path().extension() == ".json") {
      ids.push_back(entry.path().stem().string());
    }
  }
  std::sort(ids.begin(), ids.end());
  return ids;
}

std::vector<std::string> listSystemCaseIds() {
  return listJsonStems(validationRoot() / "golden" / "cases");
}

std::vector<std::string> listModuleCaseIds(const std::string& module) {
  return listJsonStems(validationRoot() / "golden" / "modules" / module);
}

nlohmann::json loadJsonFile(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  if (!in) {
    throw std::runtime_error("loadJsonFile: cannot open " + p.string());
  }
  try {
    nlohmann::json j;
    in >> j;
    return j;
  } catch (const std::exception& e) {
    throw std::runtime_error("loadJsonFile: parse error in " + p.string() + ": " + e.what());
  }
}

nlohmann::json loadSystemCase(const std::string& caseId) {
  return loadJsonFile(validationRoot() / "golden" / "cases" / (caseId + ".json"));
}
nlohmann::json loadSystemExpected(const std::string& caseId) {
  return loadJsonFile(validationRoot() / "golden" / "expected" / "wasm-cpu" / (caseId + ".json"));
}
nlohmann::json loadModuleCase(const std::string& module, const std::string& caseId) {
  return loadJsonFile(validationRoot() / "golden" / "modules" / module / (caseId + ".json"));
}

// --------------------------------------------------------------------------------------------
// Canonical-array decoding (null == NaN in ARRAYS)
// --------------------------------------------------------------------------------------------
std::vector<double> loadF64Array(const nlohmann::json& arr) {
  if (!arr.is_array()) throw std::runtime_error("loadF64Array: not an array");
  std::vector<double> out;
  out.reserve(arr.size());
  for (const auto& e : arr) {
    if (e.is_null()) {
      out.push_back(std::numeric_limits<double>::quiet_NaN());
    } else if (e.is_number()) {
      out.push_back(e.get<double>());
    } else {
      throw std::runtime_error("loadF64Array: element is neither number nor null");
    }
  }
  return out;
}

std::vector<float> loadF32Array(const nlohmann::json& arr) {
  if (!arr.is_array()) throw std::runtime_error("loadF32Array: not an array");
  std::vector<float> out;
  out.reserve(arr.size());
  for (const auto& e : arr) {
    if (e.is_null()) {
      out.push_back(std::numeric_limits<float>::quiet_NaN());
    } else if (e.is_number()) {
      // Single round-to-nearest, matching the TS Float32Array store.
      out.push_back(static_cast<float>(e.get<double>()));
    } else {
      throw std::runtime_error("loadF32Array: element is neither number nor null");
    }
  }
  return out;
}

std::vector<int32_t> loadI32Array(const nlohmann::json& arr) {
  if (!arr.is_array()) throw std::runtime_error("loadI32Array: not an array");
  std::vector<int32_t> out;
  out.reserve(arr.size());
  for (const auto& e : arr) {
    if (!e.is_number()) throw std::runtime_error("loadI32Array: element is null or non-number");
    if (e.is_number_float()) {
      double d = e.get<double>();
      double r = std::trunc(d);
      if (r != d) throw std::runtime_error("loadI32Array: fractional element");
      out.push_back(static_cast<int32_t>(r));
    } else {
      out.push_back(e.get<int32_t>());
    }
  }
  return out;
}

std::vector<uint8_t> loadU8Array(const nlohmann::json& arr) {
  if (!arr.is_array()) throw std::runtime_error("loadU8Array: not an array");
  std::vector<uint8_t> out;
  out.reserve(arr.size());
  for (const auto& e : arr) {
    if (!e.is_number()) throw std::runtime_error("loadU8Array: element is null or non-number");
    out.push_back(e.get<uint8_t>());
  }
  return out;
}

// --------------------------------------------------------------------------------------------
// Comparators
// --------------------------------------------------------------------------------------------
bool bitEqualF64(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const double x = a[i], y = b[i];
    if (std::isnan(x) && std::isnan(y)) continue;  // any-NaN == any-NaN
    uint64_t bx, by;
    std::memcpy(&bx, &x, sizeof bx);
    std::memcpy(&by, &y, sizeof by);
    if (bx != by) return false;
  }
  return true;
}

bool bitEqualF32(const std::vector<float>& a, const std::vector<float>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const float x = a[i], y = b[i];
    if (std::isnan(x) && std::isnan(y)) continue;
    uint32_t bx, by;
    std::memcpy(&bx, &x, sizeof bx);
    std::memcpy(&by, &y, sizeof by);
    if (bx != by) return false;
  }
  return true;
}

int64_t ulpDistance(double a, double b) {
  // Sentinel for sign / NaN / Inf mismatches (monotone integer reinterpretation only holds
  // for two finite same-sign — but the standard trick below handles opposite signs via the
  // two's-complement flip; we still sentinel on NaN and on Inf-vs-finite mismatch).
  const bool aNan = std::isnan(a), bNan = std::isnan(b);
  if (aNan || bNan) {
    return (aNan && bNan) ? 0 : INT64_MAX;
  }
  const bool aInf = std::isinf(a), bInf = std::isinf(b);
  if (aInf || bInf) {
    // Equal infinities of the same sign are 0 apart; anything else is the sentinel.
    if (aInf && bInf && ((a > 0) == (b > 0))) return 0;
    return INT64_MAX;
  }
  int64_t ia, ib;
  std::memcpy(&ia, &a, sizeof ia);
  std::memcpy(&ib, &b, sizeof ib);
  // Map the sign-magnitude bit pattern to a monotone two's-complement ordering.
  if (ia < 0) ia = INT64_MIN - ia;
  if (ib < 0) ib = INT64_MIN - ib;
  int64_t d = ia > ib ? ia - ib : ib - ia;
  if (d < 0) return INT64_MAX;  // overflow across the whole range
  return d;
}

bool approxEqual(double a, double b, double relTol, double absTol) {
  if (std::isnan(a) && std::isnan(b)) return true;  // void voxels compare equal
  if (std::isnan(a) || std::isnan(b)) return false;
  const double diff = std::fabs(a - b);
  const double scale = std::max(std::fabs(a), std::fabs(b));
  return diff <= absTol + relTol * scale;
}

std::string ArrayCompareReport::describe() const {
  std::ostringstream os;
  if (pass) {
    os << "arrays match (worst |err|=" << worstAbsErr << ", relErr=" << worstRelErr
       << ", ulp=" << worstUlp << ")";
    return os.str();
  }
  os << "array mismatch: first fail at index " << firstFailIndex << "; worst offender at index "
     << worstIndex << " (absErr=" << worstAbsErr << ", relErr=" << worstRelErr
     << ", ulp=" << worstUlp << ")";
  return os.str();
}

ArrayCompareReport compareF64Arrays(const std::vector<double>& expected,
                                    const std::vector<double>& actual, double relTol,
                                    double absTol) {
  ArrayCompareReport rep;
  if (expected.size() != actual.size()) {
    rep.pass = false;
    rep.firstFailIndex = std::min(expected.size(), actual.size());
    rep.worstIndex = rep.firstFailIndex;
    rep.worstAbsErr = std::numeric_limits<double>::infinity();
    rep.worstRelErr = std::numeric_limits<double>::infinity();
    rep.worstUlp = INT64_MAX;
    return rep;
  }
  bool foundFirst = false;
  for (size_t i = 0; i < expected.size(); ++i) {
    const double e = expected[i], a = actual[i];
    const bool ok = approxEqual(e, a, relTol, absTol);
    // Track worst offender by absolute error (NaN-safe: a NaN mismatch is maximal).
    double absErr, relErr;
    int64_t ulp;
    if ((std::isnan(e) && std::isnan(a))) {
      absErr = 0;
      relErr = 0;
      ulp = 0;
    } else if (std::isnan(e) || std::isnan(a)) {
      absErr = std::numeric_limits<double>::infinity();
      relErr = std::numeric_limits<double>::infinity();
      ulp = INT64_MAX;
    } else {
      absErr = std::fabs(e - a);
      const double scale = std::max(std::fabs(e), std::fabs(a));
      relErr = scale > 0 ? absErr / scale : 0.0;
      ulp = ulpDistance(e, a);
    }
    if (absErr > rep.worstAbsErr || (std::isinf(absErr) && rep.worstUlp != INT64_MAX)) {
      rep.worstAbsErr = absErr;
      rep.worstRelErr = relErr;
      rep.worstUlp = ulp;
      rep.worstIndex = i;
    }
    if (!ok && !foundFirst) {
      rep.firstFailIndex = i;
      foundFirst = true;
    }
    if (!ok) rep.pass = false;
  }
  return rep;
}

// --------------------------------------------------------------------------------------------
// Warning multiset comparator
// --------------------------------------------------------------------------------------------
namespace {
std::string pairKey(const std::pair<std::string, std::string>& p) {
  return p.first + "/" + p.second;
}
}  // namespace

std::string WarningSetReport::describe() const {
  if (pass) return "warning sets match";
  std::ostringstream os;
  os << "warning-set mismatch:";
  if (!missing.empty()) {
    os << " missing[";
    for (size_t i = 0; i < missing.size(); ++i) os << (i ? ", " : "") << missing[i];
    os << "]";
  }
  if (!extra.empty()) {
    os << " extra[";
    for (size_t i = 0; i < extra.size(); ++i) os << (i ? ", " : "") << extra[i];
    os << "]";
  }
  return os.str();
}

WarningSetReport compareWarningSets(
    const std::vector<std::pair<std::string, std::string>>& expected,
    const std::vector<std::pair<std::string, std::string>>& actual) {
  WarningSetReport rep;
  std::map<std::string, int> counts;
  for (const auto& p : expected) counts[pairKey(p)] += 1;
  for (const auto& p : actual) counts[pairKey(p)] -= 1;
  // Deterministic order: std::map iterates keys sorted.
  for (const auto& [key, n] : counts) {
    if (n > 0) {
      for (int i = 0; i < n; ++i) rep.missing.push_back(key);
    } else if (n < 0) {
      for (int i = 0; i < -n; ++i) rep.extra.push_back(key);
    }
  }
  rep.pass = rep.missing.empty() && rep.extra.empty();
  return rep;
}

// --------------------------------------------------------------------------------------------
// Mini assertion harness
// --------------------------------------------------------------------------------------------
namespace {
int g_exitCode = 0;
}

void fail(const std::string& what, const std::string& detail) {
  g_exitCode = 1;
  std::cerr << "FAIL: " << what;
  if (!detail.empty()) std::cerr << " — " << detail;
  std::cerr << std::endl;
}

void check(bool pass, const std::string& what, const std::string& detail) {
  if (!pass) fail(what, detail);
}

int exitCode() { return g_exitCode; }

}  // namespace cryo::testing
