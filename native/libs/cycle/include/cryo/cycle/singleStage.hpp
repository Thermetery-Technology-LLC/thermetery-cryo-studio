// ============================================================================================
// cryo/cycle/singleStage.hpp — 1:1 transliteration of src/engine/cycle/singleStage.ts.
//
// Single-stage solve. Unknowns [ln Pe, ln Pc] (+ superheat for a cap tube). Residuals: evaporator
// balance, condenser balance, (+ cap-tube mass-flow). See singleStage.ts.
//
// v0.7 (probe-efficiency change set): an optional WARM-START `seed` may replace the cold initial
// guess and skip the mandatory pre-sweep. See cryo/cycle/seed.hpp for the contract; the
// accept-or-rerun-cold rule is implemented at the `solveBounded` call site in singleStage.cpp.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSeed, SystemSpec

namespace cryo::cycle {

cryo::SystemResult solveSingleStage(const cryo::SystemSpec& spec, cryo::PropsAPI& props,
                                    const std::optional<cryo::SystemSeed>& seed = std::nullopt);

}  // namespace cryo::cycle
