// ============================================================================================
// cryo/cycle/cascade.hpp — 1:1 transliteration of src/engine/cycle/cascade.ts.
//
// Cascade solve: two loops coupled by a cascade heat exchanger. Unknowns [ln Pe_L, ln Pc_L,
// ln Pe_H, ln Pc_H] (+ superheat per cap-tube loop, low first). See cascade.ts.
// ============================================================================================
#pragma once

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSpec

namespace cryo::cycle {

cryo::SystemResult solveCascade(const cryo::SystemSpec& spec, cryo::PropsAPI& props);

}  // namespace cryo::cycle
