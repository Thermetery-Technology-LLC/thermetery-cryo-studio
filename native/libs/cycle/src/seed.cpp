// ============================================================================================
// seed.cpp — 1:1 transliteration of src/engine/cycle/seed.ts (the two accessor functions).
//
// The web pair is Object.defineProperty(result, '__cycleSolvedSeed', { enumerable: false, ... }) and
// the matching read. Natively the "non-enumerable" half is structural: SystemResult.solvedSeed is a
// plain optional field that to_json(SystemResult) deliberately does not write (json_adapters.cpp is
// an explicit allowlist), so the stash cannot reach a serialized fixture. See seed.hpp.
// ============================================================================================
#include "cryo/cycle/seed.hpp"

#include <optional>
#include <utility>

namespace cryo::cycle {

void stashSystemSeed(cryo::SystemResult& result, cryo::SystemSeed seed) {
  result.solvedSeed = std::move(seed);
}

std::optional<cryo::SystemSeed> readSystemSeed(const cryo::SystemResult& result) {
  return result.solvedSeed;
}

}  // namespace cryo::cycle
