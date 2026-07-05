// ============================================================================================
// constants.cpp — translation unit anchor for cryo/cycle/constants.hpp.
//
// The policy constants are `inline constexpr` in the header (header-only usable, mirroring the
// TS `export const` shape). This TU exists so `constants.{hpp,cpp}` compiles as a pair and to
// provide an out-of-line, ODR-safe echo of CYCLE_ENGINE_VERSION for callers that need the
// version string at runtime through a stable symbol (the validation-ledger metadata path).
// ============================================================================================
#include "cryo/cycle/constants.hpp"

namespace cryo::cycle {

// Runtime echo of the cycle-engine version (constants.ts CYCLE_ENGINE_VERSION = 'cycle-2.2.0').
// Returns the same string_view the header exposes; keeps a real symbol in this TU so a linked
// consumer can reference the version without pulling in a header-only inline constant.
std::string_view cycleEngineVersion() { return CYCLE_ENGINE_VERSION; }

}  // namespace cryo::cycle
