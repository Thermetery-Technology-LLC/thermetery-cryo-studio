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
#include <limits>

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
/// At most this many CONSECUTIVE interpolated probes before one midpoint is FORCED. Exact
/// worst-case arithmetic (adversarial review, 2026-08-15): an I,I,M cycle shrinks the bracket by
/// at least 0.9 · 0.9 · 0.5 = 0.405 per 3 probes, i.e. log2(1/0.405)/3 ≈ 0.4346 bits/probe vs
/// midpoint's 1 bit/probe — a 3/log2(1/0.405) ≈ 2.31× probe-count factor, NOT "~2×". Pure
/// midpoint's documented worst case (the default 1e6 W bracket down to the 1e-4 W floor) is
/// ≤ 34 probes; the armed scheme's proved bound is therefore ceil(2.31 · 34) = 79, and the ARMED
/// path carries its own cap below so the guarantee "an armed search can always close the default
/// bracket before its cap" is restored — under the old shared 40-probe cap an adversarially
/// concave junction-bound rig could have returned SOLVEFOR_NOT_CONVERGED where pre-C4 midpoint
/// always converged. (Realized counts sit at 4–7 probes; the reviewer's physically-shaped
/// concave calibration rig ran 11 vs midpoint's 18.)
inline constexpr int kSolveForMaxInterpStreak = 2;
/// The iteration cap for the ARMED (value-informed) tail: ceil(2.31 · 34) — see the derivation
/// above. Byte-neutral for every committed rig (none exceeds 17 tail iterations); the DISARMED
/// paths keep kSolveForMaxBisections verbatim.
inline constexpr int kSolveForMaxBisectionsValueInformed = 79;

// --- CHF-margin resolution exit (BOTH ENGINES — the 0.7.x/coupled-0.8.x precedent, not revived
// mirror doctrine: the exit moves the landing of the gated flooded solve-for path, so the web
// plate controller carries the identical exit and the wasm-cpu oracle regenerated with it) -----
/// CHF-margin resolution, RELATIVE TO THE CHF DENOMINATOR (a chfRatio band, never an absolute
/// flux): a burnout-signal (`over`) bracket terminates once ratio(hi) − ratio(lo) < this band,
/// landing `lo` (the feasible side) — the burnout-signal analogue of kSolveForTjResolutionK,
/// the recorded prerequisite from the pool warm-start negative result (validation/reports/
/// pool-warmstart-negative-b780640.txt). The exit consumes the SAME stashed chfRatio that
/// measureBurnout consumes (PlateSimResult::solveForFloodedChf / the web FloodedChfDiagnostics),
/// so a future effective-CHF multiplier (jet-impingement arc) rescales the verdict and the exit
/// TOGETHER — composition with zero interaction, the design invariant of record (its committed
/// source: docs/PLAN-v2.md, Amendment 2026-08-17).
///
/// DERIVATION (measured 2026-08-17 on the two committed CHF rigs; W_TOL_K = 0.05 K,
/// plate/src/flooded.cpp):
///   * ANALYTIC PERMISSION (the W_TOL_K → q″ propagation through the Cooper slope): the closure
///     solves q″ = (K·ΔT)^(1/0.33), so ∂ln q″ = (1/0.33)·∂ΔT/ΔT and the Picard acceptance
///     tolerance permits a peak-flux uncertainty up to (1/0.33)·W_TOL_K/ΔT_wall relative —
///     9.1e-3 on the synthetic CHF rig (ΔT_wall = 16.62 K at its crossing) and 1.62e-2 on
///     plate-flooded-solvefor-chf-r1150 (ΔT_wall = 9.33 K). NOTE (measured, recorded): this is
///     an upper PERMISSION, not a realized floor — the accepted Picard iterate converges well
///     past its acceptance threshold, so the realized displacement is ~7–13× smaller. Freezing
///     the band at the permission (≥ 9.1e-3) would quantize landings at ~1% for no measured
///     benefit; the constant is deliberately frozen BELOW it and ABOVE every measurement.
///   * MEASURED DISPLACEMENT (what the exit must absorb — the warm-start crossing displacement
///     of the negative result): end-to-end realized ~1.2e-3 relative on BOTH rigs (b780640);
///     the fixed-power warm-seed chfRatio distribution spans up to 2.55e-3 for realistic
///     late-search seed distances (≤ ±5 % of P*) and up to 4.20e-3 over the full adversarial
///     single-hop envelope (seeds 0.5×–2× of P*, r1150; 3.54e-3 synthetic).
///   * FROZEN: 5e-3 — ≥ the worst measured displacement (4.20e-3, 19 % headroom) and ≤ 0.55× the
///     tightest analytic permission (9.1e-3). This satisfies the sizing note of record (the
///     b780640 report: "the derived resolution constant must come out at or above that
///     displacement", the ~1.2e-3 crossing displacement) with the whole measured envelope
///     absorbed, not just the one realization. FLAGGED (this arc's recorded consequence): the
///     landing quantum at the exit is ~c/slope ≈ 4.4e-3 relative power (slope dln ratio/dln P ≈
///     1.09–1.13 measured), far coarser than a 5e-4 power-equality criterion — which is why the
///     r1150 cross-engine gate was amended to the RATIO-metric landing criterion for CHF-bound
///     fixtures (flooded_coolprop_test, gate amendment 2026-08-17): under the exit a power
///     equality is BIMODAL (0 when both engines run the identical sequence — the realized case —
///     or one full quantum on a knife-edge verdict flip), never graded. An ulp-level
///     cross-engine disagreement at the exit threshold (or the pre-existing ratio ≥ 1
///     over-verdict) would displace landings by the exit quantum — the same knife-edge class as
///     every existing verdict boundary, empirically bit-exact, accepted and recorded.
///   * SCOPE OF THE MEASURED HEADROOM (per-rig-family): the sandwich above was established on
///     rigs with ΔT_wall between 9.3 and 16.6 K at the crossing. The analytic permission scales
///     as 1/ΔT_wall, so the "band ≤ permission" ordering inverts for a rig family with
///     ΔT_wall ≳ 30 K — DEGRADATION IS GRACEFUL there (the exit lands earlier than the closure
///     could resolve, i.e. a coarser but still feasible-side, still `over`-certified landing;
///     the width() rule still bounds every bracket), never an invalid landing. Re-measure the
///     envelope when a new family shifts the operating superheat materially — e.g. the
///     jet-impingement effective-CHF multiplier (the PLAN-v2 2026-08-17 invariant).
///   * THIRD RIG, measured 2026-08-18 (the jet arc's own F1 re-measure — recorded here because
///     this is where a reader looks, not only in the artifact): a dT_wall 20.11 K family. Its
///     adversarial single-hop worst case measured 5.433e-3 relative, ABOVE this band — but in a
///     quantity this family NEVER REALIZES (the warm-hop seed distance that produces it does not
///     occur in the search), while its REALIZED crossing displacement stays in-band. NO RETUNE:
///     the constant is unchanged and the breach is escalated, not absorbed. Full measurement and
///     the escalation record: validation/reports/jet-chf-tier1-<sha>.txt, section F1.
///   * FOURTH RIG, measured 2026-08-19 (E12γ's from-cycle F1 re-measure; SUPERSEDES the third
///     rig's number as the population worst): an R290 COUPLED rig, dT_wall 16.96 K jet-absent /
///     19.58 K from-cycle. Its adversarial jet-absent single-hop worst case measured 5.691905e-3
///     relative — worse than the third rig's 5.433e-3, taking the band from 0.9202x to 0.8784x of
///     the worst hop (headroom -13.84 % rather than -8.66 %). It is the SAME never-realized
///     quantity as above (a warm-hop seed distance the search does not visit), and all three
///     FROM-CYCLE quantities are inside the band. NO RETUNE, and the escalation is UNCHANGED: E12
///     open item 3 stays open, now sized against the worse number. The coupled-vs-plate protocol
///     explanation offered for the delta is an UNTESTED HYPOTHESIS — that measurement changed rig,
///     protocol and engine at once. Full record: validation/reports/jet-fromcycle-<sha>.txt, F1
///     (iv).
inline constexpr double kSolveForChfResolutionRel = 5e-3;

// D-V4-8: pool-boiling FEASIBILITY for solve-for-power. A candidate power is infeasible when the
// pool burns out even under the junction limit — floodedPool: chfRatio ≥ 1; nucleatePool bath:
// peakWallSuperheat > the per-fluid film-boiling ceiling. Both monotone in power.
enum class PoolBurnout { None, Chf, FilmBoiling };
// `over` ⇒ infeasible (burnt out); `evaluable` ⇒ the bound could be computed (false ⇒ solve-for
// warns SOLVEFOR_BURNOUT_UNBOUNDED and stays Tj-only). `chfRatio` is the SAME stashed ratio the
// `over` verdict is decided from (PlateSimResult::solveForFloodedChf) — NaN unless kind == Chf
// AND the bound is evaluable — surfaced here so the CHF-margin resolution exit and the verdict
// consume one value (the jet-arc composition invariant; see kSolveForChfResolutionRel).
struct BurnoutState {
  bool over{false};
  bool evaluable{false};
  double chfRatio{std::numeric_limits<double>::quiet_NaN()};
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
