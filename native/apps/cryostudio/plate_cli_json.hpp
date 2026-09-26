// ============================================================================================
// plate_cli_json.hpp — app-lane whole Plate input/result canonical diagnostic JSON.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>

namespace cryo {
struct PlateSimInput;
struct PlateSimResult;
struct PlateLoopSpec;
struct PlateLoopResult;
}

namespace cryostudio {

// These deliberately remain app-only free functions; do not add whole-result adapters to core.
nlohmann::json canonicalPlateInputJson(const cryo::PlateSimInput& input);
nlohmann::json canonicalPlateResultJson(const cryo::PlateSimResult& result);

// E13/P2 (D-E13-17): the loop-of-plates dump. The spec side carries the resolved manifold inlet
// and every station's canonical plate input; the result side carries the split bookkeeping, the
// mixed exit, the LOOP_* warnings and each station's canonical plate result. Same conventions as
// the pair above: non-finite doubles serialize as null, optionals are present-IFF-set.
nlohmann::json canonicalPlateLoopSpecJson(const cryo::PlateLoopSpec& spec);
nlohmann::json canonicalPlateLoopResultJson(const cryo::PlateLoopResult& result);

}  // namespace cryostudio
