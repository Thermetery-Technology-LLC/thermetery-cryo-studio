// ============================================================================================
// cryo/plate/solve_for.hpp — the solve-for-power FEASIBILITY policy, single-sourced (D-V5-1).
//
// These helpers + constants were file-local in simulate.cpp's anonymous namespace (the E5γ
// solve-for-power orchestrator + the D-V4-8 pool-boiling feasibility). v0.5's coupled
// solve-for-power module (libs/coupled) needs the SAME numeric policy for its per-candidate
// bracket + bisection, so they are lifted here (1:1 mirror of the web exports from
// src/engine/plate/index.ts — measureJunction / measureBurnout / poolBurnoutKind /
// withDesignatedPower + the SOLVEFOR_* constants). simulate.cpp now includes this header and
// keeps calling them unqualified (it is in namespace cryo::plate) — a PURE refactor, byte-identical
// forward + solve-for results (the plate goldens + plate::system ctest are the proof).
//
// Declarations only here (cryo/core types); definitions in src/solve_for.cpp, which reaches the
// private conduction/plate headers (faces.hpp, tec.hpp, bath.hpp, bath_fluids.hpp). COOLPROP-FREE.
// ============================================================================================
#pragma once

#include <cstddef>

#include "cryo/types.hpp"  // PlateSimInput, PlateSimResult, HeatSourceRect

namespace cryo::plate {

// Fixed root-find policy (D-E5-6) — never adaptive, no wall clock, no randomness. Exported
// (D-V5-1) so the coupled module reuses the SAME numeric policy for its per-candidate bracket +
// bisection — single-sourced, no second copy to drift.
inline constexpr double kSolveForDefaultHiW = 100;
inline constexpr double kSolveForPowerCapW = 1e6;
inline constexpr double kSolveForIntervalRel = 1e-4;
inline constexpr double kSolveForIntervalAbsW = 1e-4;
inline constexpr int kSolveForMaxBisections = 40;

// --- R1/C4 (native-0.2.0, NATIVE-ONLY) — the plate-local FLOODED tail's value-informed policy ---
// The generic bisection tail stays pure midpoint for every path EXCEPT a flooded-pool (Chf)
// bracket whose upper endpoint is infeasible ON THE JUNCTION: there the probes carry a usable
// signal (near-affine Tj) and the closure carries a RESOLUTION (its Picard wall tolerance
// W_TOL_K = 0.05 K, plate/src/flooded.cpp) below which further probing bisects noise. These
// constants mirror the coupled module's kSecantGuardFraction / kStage2TjResolutionK
// (libs/coupled/src/coupled.cpp — same provenance, same rationale); the policy itself lives in
// simulate.cpp's tail comment. The web plate controller keeps its pure midpoint (2026-08-04
// open-core policy — no mirror; divergence recorded in the R1 ledger amendment).
/// Guard band for an interpolated probe, as a fraction of the current bracket width: every
/// interpolated probe is clamped into [lo + f·span, hi − f·span] so it removes ≥ this fraction.
inline constexpr double kSolveForSecantGuardFraction = 0.1;
/// Junction-temperature resolution, K — the flooded closure's own W_TOL_K: once the bracket's Tj
/// span is inside it, both endpoints are the same operating point as far as the pool solve
/// resolves, and `lo` (the feasible side) is the honest answer.
inline constexpr double kSolveForTjResolutionK = 0.05;
/// At most this many CONSECUTIVE interpolated probes before one midpoint is FORCED — the
/// alternation bound that keeps the adversarial worst case within ~2× of pure bisection (each
/// interpolated probe still removes ≥ the guard fraction; every third probe removes ≥ 50 %),
/// under the unchanged kSolveForMaxBisections cap.
inline constexpr int kSolveForMaxInterpStreak = 2;

// D-V4-8: pool-boiling FEASIBILITY for solve-for-power. A candidate power is infeasible when the
// pool burns out even under the junction limit — floodedPool: chfRatio ≥ 1; nucleatePool bath:
// peakWallSuperheat > the per-fluid film-boiling ceiling. Both monotone in power.
enum class PoolBurnout { None, Chf, FilmBoiling };
// `over` ⇒ infeasible (burnt out); `evaluable` ⇒ the bound could be computed (false ⇒ solve-for
// warns SOLVEFOR_BURNOUT_UNBOUNDED and stays Tj-only).
struct BurnoutState {
  bool over{false};
  bool evaluable{false};
};

// Measure the designated source's junction temperature from a FORWARD result (mirror of the web
// measureJunction). A junction-bearing rect (lumped R″ or on-slab) reads the label-matched
// contactSources.junctionTempPeak; an R″-absent rect reads its PEAK base temperature over its
// loaded cells (or the tecStages Tc for a usable-`tec` rect). A failed/empty result yields NaN.
double measureJunction(const cryo::PlateSimResult& r, const cryo::HeatSourceRect& rect);

// The pool-boiling burnout kind for this input (None ⇒ non-pool ⇒ Tj-only, no bindingConstraint).
// STATIC / input-determined — pool modes never take the affine path.
PoolBurnout poolBurnoutKind(const cryo::PlateSimInput& input);

// Read the burnout state of a forward result for a pool mode. IDENTICAL expressions to the web
// measureBurnout — floodedPool reads r.solveForFloodedChf; nucleatePool bath reads r.bath.
BurnoutState measureBurnout(const cryo::PlateSimResult& r, const cryo::PlateSimInput& input,
                            PoolBurnout kind);

// Clone the input with the designated rect's power replaced (all other rects shared). Mirror of
// the web withDesignatedPower — the coupled module builds each candidate plate input with it.
cryo::PlateSimInput withDesignatedPower(const cryo::PlateSimInput& input, std::size_t index,
                                        double power);

}  // namespace cryo::plate
