// ============================================================================================
// cryo/cycle/cycle.hpp — 1:1 transliteration of src/engine/cycle/index.ts.
//
// solveSystem() is a pure function of (spec, props, seed): validates the spec, wraps PropsAPI in a
// per-solve memoization layer, dispatches to the single-stage or cascade solver, converts any
// PropsError into an ok=false SystemResult instead of throwing, and attaches the ambient advisory.
//
// v0.7 (probe-efficiency change set) adds the optional WARM-START `seed` — the previous nearby
// solve's unknown vector. Present + evaluable ⇒ Newton starts there and the mandatory pre-sweeps are
// skipped; a seeded solve that fails to converge cleanly is DISCARDED and the entire cold path is
// rerun, so worst-case robustness is unchanged. ABSENT ⇒ no branch is taken and results are
// byte-identical to pre-v0.7. Contract + determinism rationale: cryo/cycle/seed.hpp.
//
// NO PRODUCTION CALLER PASSES `seed` TODAY. Wired experimentally into the coupled two-stage search
// 2026-08-12 and UNWIRED the same day: with the run-scoped props memo the cold pre-sweeps are nearly
// free (fixed probe grid ⇒ cache hits across all stage-1 solves), and seeding replaced that cached
// work with fresh cache misses — measured 10–25 % slower on stage-1-dominated rigs. Kept as tested,
// zero-cost-when-absent infrastructure (cycle_seed_test.cpp) for a later speculative-evaluation
// lane. Re-wire only with a fresh measurement against the props memo.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/props.hpp"  // PropsAPI
#include "cryo/types.hpp"  // SystemResult, SystemSeed, SystemSpec

namespace cryo::cycle {

/** Steady-state vapor-compression cycle solve (single stage + cascade). Never throws. */
cryo::SystemResult solveSystem(const cryo::SystemSpec& spec, cryo::PropsAPI& props,
                               const std::optional<cryo::SystemSeed>& seed = std::nullopt);

}  // namespace cryo::cycle
