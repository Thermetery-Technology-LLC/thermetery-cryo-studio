// ============================================================================================
// plate_cli_json_test.cpp — independent app dump shape and optional-presence contract.
// ============================================================================================
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/plate/simulate.hpp"
#include "plate_cli_json.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  {
    cryo::PlateSimInput input;
    const nlohmann::json json = cryostudio::canonicalPlateInputJson(input);
    check(json.at("channels").is_null() && json.at("flooded").is_null() &&
              json.at("floodLevel").is_null() && json.at("floodVaporH").is_null() &&
              json.at("hAmbient").is_null() && json.at("Tambient").is_null() &&
              json.at("maxIterations").is_null() && json.at("tolerance").is_null(),
          "input CLI schema null-emits its unavailable optional fields");

    cryo::FloodedPoolSpec flooded;
    flooded.refrigerant = "R290";
    flooded.pressure = 300000;
    flooded.chargeInverse = cryo::FloodedChargeInverse{0.5, 0.1, 0.02};
    input.flooded = flooded;
    const nlohmann::json present = cryostudio::canonicalPlateInputJson(input);
    check(present.at("flooded").at("refrigerant") == "R290" &&
              present.at("flooded").at("chargeInverse").at("commandedKg") == 0.5,
          "input CLI schema includes flooded charge-inverse data when present");
  }

  {
    cryo::PlateSimResult result;
    result.T = {std::numeric_limits<float>::quiet_NaN()};
    nlohmann::json json = cryostudio::canonicalPlateResultJson(result);
    check(json.at("error").is_null() && json.at("channels").is_null(),
          "result CLI schema retains its established null error/channels diagnostics");
    check(!json.contains("flooded") && !json.contains("contactSources"),
          "result-only opt-in decorations are absent when unavailable");
    const nlohmann::json reparsed = nlohmann::json::parse(json.dump());
    check(reparsed.at("T").at(0).is_null(), "non-finite temperature serializes as null");

    cryo::FloodedChargeResult flooded;
    flooded.levelFraction = 0.4;
    flooded.converged = true;
    result.flooded = flooded;
    cryo::ContactSourceResult unlabeled;
    unlabeled.TbaseAvg = 280;
    cryo::ContactSourceResult labeled;
    labeled.label = "CPU";
    labeled.junctionTemp = 300;
    result.contactSources = std::vector<cryo::ContactSourceResult>{unlabeled, labeled};
    json = cryostudio::canonicalPlateResultJson(result);
    check(json.contains("flooded") && json.at("flooded").at("converged") == true,
          "flooded result decoration is emitted when present");
    check(!json.at("contactSources").at(0).contains("label") &&
              json.at("contactSources").at(1).at("label") == "CPU",
          "contact label is elided or emitted per-entry");
  }

  return failures == 0 ? 0 : 1;
}
