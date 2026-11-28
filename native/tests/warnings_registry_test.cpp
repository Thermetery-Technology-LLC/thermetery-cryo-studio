// ============================================================================================
// warnings_registry_test.cpp (N1.1, label cpu). Asserts:
//   1. the (code, severities) registry is duplicate-free on code;
//   2. every severity list is non-empty and itself duplicate-free;
//   3. the registry covers every warning code that appears in ANY committed golden fixture
//      (scanning validation/golden/**/*.json for warningCodes[] and warnings[].code);
//   4. for the codes that carry an explicit severity in a golden, that (code, severity) pair
//      is a registered pair (membership test).
//   5. the E18/2C thin-feature codes register at their D-E18-4 severities (spec 2C test 8).
// ============================================================================================
#include <exception>
#include <filesystem>
#include <set>
#include <string>

#include "golden.hpp"
#include "json_adapters.hpp"
#include "warnings_registry.hpp"

namespace fs = std::filesystem;
using namespace cryo;
using namespace cryo::testing;

// Recursively collect warning codes (and any code/severity pairs) from a fixture tree.
static void scanNode(const nlohmann::json& j, std::set<std::string>& codes,
                     std::set<std::pair<std::string, std::string>>& pairs) {
  if (j.is_object()) {
    for (auto it = j.begin(); it != j.end(); ++it) {
      if (it.key() == "warningCodes" && it->is_array()) {
        for (const auto& c : *it) {
          if (c.is_string()) codes.insert(c.get<std::string>());
        }
      }
      // A warnings[] array of {code, severity, message} objects (system + module fixtures).
      if (it.key() == "warnings" && it->is_array()) {
        for (const auto& w : *it) {
          if (w.is_object() && w.contains("code") && w["code"].is_string()) {
            const std::string code = w["code"].get<std::string>();
            codes.insert(code);
            if (w.contains("severity") && w["severity"].is_string()) {
              pairs.insert({code, w["severity"].get<std::string>()});
            }
          }
        }
      }
      scanNode(it.value(), codes, pairs);
    }
  } else if (j.is_array()) {
    for (const auto& e : j) scanNode(e, codes, pairs);
  }
}

static void run() {
  const auto& reg = warningsRegistry();

  // 1 + 2: duplicate-free on code; non-empty, duplicate-free severity lists.
  std::set<std::string> seen;
  for (const auto& e : reg) {
    const std::string code = e.code;
    check(seen.insert(code).second, "registry duplicate code", code);
    check(!e.severities.empty(), "registry empty severity list", code);
    std::set<int> sevSeen;
    for (WarningSeverity s : e.severities) {
      check(sevSeen.insert(static_cast<int>(s)).second, "registry duplicate severity", code);
    }
  }

  // 3 + 4: scan every committed golden fixture.
  std::set<std::string> goldenCodes;
  std::set<std::pair<std::string, std::string>> goldenPairs;
  const fs::path root = validationRoot() / "golden";
  size_t filesScanned = 0;
  for (const auto& entry : fs::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".json") continue;
    ++filesScanned;
    const nlohmann::json j = loadJsonFile(entry.path());
    scanNode(j, goldenCodes, goldenPairs);
  }
  check(filesScanned > 0, "no golden fixtures found under golden/", root.string());

  for (const std::string& code : goldenCodes) {
    check(isRegisteredCode(code), "golden code not in registry", code);
  }
  for (const auto& p : goldenPairs) {
    WarningSeverity sev = parseWarningSeverity(p.second);
    check(isRegisteredWarning(p.first, sev),
          "golden (code, severity) not a registered pair", p.first + "/" + p.second);
  }

  // Sanity: the specific multi-severity codes must list both severities.
  check(isRegisteredWarning("HIGH_DISCHARGE_TEMP", WarningSeverity::Warning) &&
            isRegisteredWarning("HIGH_DISCHARGE_TEMP", WarningSeverity::Critical),
        "HIGH_DISCHARGE_TEMP must be warning+critical");
  check(isRegisteredWarning("FLOW_MALDISTRIBUTION", WarningSeverity::Info) &&
            isRegisteredWarning("FLOW_MALDISTRIBUTION", WarningSeverity::Warning),
        "FLOW_MALDISTRIBUTION must be info+warning");
  check(isRegisteredWarning("DRYOUT_RISK", WarningSeverity::Warning) &&
            isRegisteredWarning("DRYOUT_RISK", WarningSeverity::Critical),
        "DRYOUT_RISK must be warning+critical");
  // A bogus pair must be rejected.
  check(!isRegisteredWarning("CORRELATION_RANGE", WarningSeverity::Critical),
        "CORRELATION_RANGE is info-only, critical must be rejected");
  check(!isRegisteredCode("NOT_A_REAL_CODE"), "unknown code must not register");

  // E18 / spec 2C acceptance test 8: the three thin-feature pairs (D-E18-4) register, and a
  // wrong severity is rejected.
  check(isRegisteredWarning("THIN_FEATURE_LOST", WarningSeverity::Warning),
        "THIN_FEATURE_LOST/warning registers");
  check(isRegisteredWarning("THIN_FEATURE_UNRESOLVED", WarningSeverity::Warning),
        "THIN_FEATURE_UNRESOLVED/warning registers");
  check(isRegisteredWarning("THIN_FEATURE_CHECK_SKIPPED", WarningSeverity::Info),
        "THIN_FEATURE_CHECK_SKIPPED/info registers");
  check(!isRegisteredWarning("THIN_FEATURE_LOST", WarningSeverity::Critical),
        "THIN_FEATURE_LOST is warning-only, critical must be rejected");
}

int main() {
  try {
    run();
  } catch (const std::exception& e) {
    fail("warnings_registry_test threw", e.what());
  }
  return exitCode();
}
