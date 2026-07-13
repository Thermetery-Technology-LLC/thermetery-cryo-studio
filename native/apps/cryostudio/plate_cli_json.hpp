// ============================================================================================
// plate_cli_json.hpp — app-lane whole Plate input/result canonical diagnostic JSON.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>

namespace cryo {
struct PlateSimInput;
struct PlateSimResult;
}

namespace cryostudio {

// These deliberately remain app-only free functions; do not add whole-result adapters to core.
nlohmann::json canonicalPlateInputJson(const cryo::PlateSimInput& input);
nlohmann::json canonicalPlateResultJson(const cryo::PlateSimResult& result);

}  // namespace cryostudio
