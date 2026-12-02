// ============================================================================================
// plate_cli_json.hpp — app-lane whole Plate input/result canonical diagnostic JSON.
// ============================================================================================
#pragma once

#include <nlohmann/json.hpp>
#include <vector>

namespace cryo {
struct PlateSimInput;
struct PlateSimResult;
struct TecStageResult;
struct PlateLoopSpec;
struct PlateLoopResult;
}

namespace cryostudio {

/// E17 1C.1: how the canonical input dumps write mesh buffers. Full (the default) writes every
/// `positions` array, so every existing --dump-* output stays byte-identical. Omit writes every
/// `positions` array as [] — the submission fingerprint hashes the raw float32 bytes instead.
enum class MeshEncoding { Full, Omit };

// These deliberately remain app-only free functions; do not add whole-result adapters to core.
nlohmann::json canonicalPlateInputJson(const cryo::PlateSimInput& input,
                                       MeshEncoding meshes = MeshEncoding::Full);
nlohmann::json canonicalPlateResultJson(const cryo::PlateSimResult& result);
nlohmann::json tecStagesJson(const std::vector<cryo::TecStageResult>& stages);

// E13/P2 (D-E13-17): the loop-of-plates dump. The spec side carries the resolved manifold inlet
// and every station's canonical plate input; the result side carries the split bookkeeping, the
// mixed exit, the LOOP_* warnings and each station's canonical plate result. Same conventions as
// the pair above: non-finite doubles serialize as null, optionals are present-IFF-set.
/// `meshes` is forwarded to every station input.
nlohmann::json canonicalPlateLoopSpecJson(const cryo::PlateLoopSpec& spec,
                                          MeshEncoding meshes = MeshEncoding::Full);
nlohmann::json canonicalPlateLoopResultJson(const cryo::PlateLoopResult& result);

}  // namespace cryostudio
