// ============================================================================================
// cryo/cycle/singleStage.hpp — 1:1 transliteration of src/engine/cycle/singleStage.ts.
//
// Single-stage solve. Unknowns [ln Pe, ln Pc] (+ superheat for a cap tube). Residuals: evaporator
// balance, condenser balance, (+ cap-tube mass-flow). See singleStage.ts.
// ============================================================================================
#pragma once

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSpec

namespace cryo::cycle {

cryo::SystemResult solveSingleStage(const cryo::SystemSpec& spec, cryo::PropsAPI& props);

}  // namespace cryo::cycle
