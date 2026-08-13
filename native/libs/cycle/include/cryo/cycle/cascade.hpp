// ============================================================================================
// cryo/cycle/cascade.hpp — 1:1 transliteration of src/engine/cycle/cascade.ts.
//
// Cascade solve: two loops coupled by a cascade heat exchanger. Unknowns [ln Pe_L, ln Pc_L,
// ln Pe_H, ln Pc_H] (+ superheat per cap-tube loop, low first). See cascade.ts.
//
// v0.7 (probe-efficiency change set): an optional WARM-START `seed` may replace the cold initial
// guess and skip the mandatory pre-sweeps (2 here — the most expensive shaping in the solver). See
// cryo/cycle/seed.hpp for the contract; the accept-or-rerun-cold rule is at the `solveBounded` call
// site in cascade.cpp.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSeed, SystemSpec

namespace cryo::cycle {

cryo::SystemResult solveCascade(const cryo::SystemSpec& spec, cryo::PropsAPI& props,
                               const std::optional<cryo::SystemSeed>& seed = std::nullopt);

}  // namespace cryo::cycle
