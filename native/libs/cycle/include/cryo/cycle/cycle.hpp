// ============================================================================================
// cryo/cycle/cycle.hpp — 1:1 transliteration of src/engine/cycle/index.ts.
//
// solveSystem() is a pure function of (spec, props): validates the spec, wraps PropsAPI in a
// per-solve memoization layer, dispatches to the single-stage or cascade solver, converts any
// PropsError into an ok=false SystemResult instead of throwing, and attaches the ambient advisory.
// ============================================================================================
#pragma once

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSpec

namespace cryo::cycle {

/** Steady-state vapor-compression cycle solve (single stage + cascade). Never throws. */
cryo::SystemResult solveSystem(const cryo::SystemSpec& spec, cryo::PropsAPI& props);

}  // namespace cryo::cycle
