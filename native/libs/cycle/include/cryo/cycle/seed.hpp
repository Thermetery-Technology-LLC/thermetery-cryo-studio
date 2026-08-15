// ============================================================================================
// cryo/cycle/seed.hpp — 1:1 transliteration of src/engine/cycle/seed.ts.
//
// Cycle warm-start seeds (v0.7 probe-efficiency change set).
//
// A `SystemSeed` (cryo/types.hpp — the data contract lives with SystemResult so the stash can ride
// on it) is the cycle solver's UNKNOWN VECTOR in physical units, per loop and in `SystemSpec.loops`
// order: the evaporating/condensing pressures the solver carries as [ln Pe, ln Pc] plus, for a
// cap-tube loop, its third unknown (the floating suction superheat). See singleStage.cpp /
// cascade.cpp for the vector layouts this maps onto.
//
// WHY a seed at all: `solveSystem` is robust by construction — it runs mandatory coordinate
// pre-sweeps (1 single-stage, 2 cascade) to shape a COLD initial guess before Newton, and each
// sweep costs `n · (grid 9 + up to 20 bisections)` residual evaluations. A caller sweeping a
// MONOTONE parameter axis re-solves from a few percent away from an already-solved operating point
// every time, so those pre-sweeps look like pure waste and the seeded Newton converges in a handful
// of steps.
//
// STATUS — INFRASTRUCTURE, WIRED AND UNWIRED BY MEASUREMENT (v0.7 amendment 2). The coupled
// two-stage search was this seam's first consumer and was UNWIRED the day it landed (2026-08-12)
// after measurement: that module's run-scoped props memo already makes the cold pre-sweeps nearly
// free, because the coordinate sweep evaluates a FIXED 9-point grid over the pressure box, identical
// for all ~30 stage-1 solves, so everything after the first solve is a cache HIT — and the cold
// Newton trajectories start from that same shaped point and largely repeat too. Seeding deliberately
// starts each solve somewhere new, so it traded cached work for fresh CoolProp misses: 10–25 %
// slower on the stage-1-dominated rigs, byte-neutral on all five. Everything here is retained,
// exercised by cycle_seed_test.cpp, and costs nothing when the parameter is absent (the one
// unconditional cost is `stashSystemSeed`'s single optional assignment per solve — no property
// evaluations, no arithmetic). The intended next consumer is a speculative-evaluation lane, which
// needs the solved vector regardless. NO PRODUCTION CALLER PASSES `seed` TODAY.
//
// DETERMINISM: a seed is data, not a schedule — it only moves the Newton START point. Two rules keep
// the outcome a pure function of the inputs:
//  - a seeded solve is ACCEPTED only when it converges below SOLVE_TOL; otherwise the ENTIRE cold
//    path (pre-sweeps included) is rerun and its outcome is the one reported, so worst-case
//    robustness and every non-convergence verdict are exactly the cold-path verdicts;
//  - an ABSENT seed changes nothing — no branch, no arithmetic, byte-identical to pre-v0.7 (this is
//    what keeps the 38 non-coupled goldens frozen).
// A future caller's seed CHOICE must be deterministic too — a seed picked from wall-clock order, or
// from whichever speculative solve happened to finish first, would break that even though everything
// in this module stayed pure.
//
// The solved seed rides back on the result in `SystemResult.solvedSeed`, which `to_json(SystemResult)`
// (an explicit allowlist) does NOT write — the native mirror of the web's non-enumerable
// `__cycleSolvedSeed` property, so the stash is invisible to the golden fixtures exactly as it is in
// the web engine. It is the same device PlateSimResult.solveForFloodedChf uses.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/types.hpp"  // SystemSeed, SystemSeedLoop, SystemResult

namespace cryo::cycle {

/**
 * Attach the solved unknown vector to a SystemResult. Called on every solve that reached an
 * evaluable point, seeded or not (a future orchestrator's FIRST solves are cold ones, and their
 * solutions are exactly the seeds the later probes need).
 */
void stashSystemSeed(cryo::SystemResult& result, cryo::SystemSeed seed);

/** Read a solve's own solved unknowns, or nullopt when the solve never evaluated a point. */
std::optional<cryo::SystemSeed> readSystemSeed(const cryo::SystemResult& result);

}  // namespace cryo::cycle
