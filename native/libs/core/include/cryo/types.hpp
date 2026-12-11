// ============================================================================================
// cryo/types.hpp — C++ mirror of the TS engine contract (src/engine/types.ts).
//
// [F]-ONLY CONTRACT FILE. Field-for-field, name-for-name mirror; port modules must not edit
// it. STRICT SI UNITS THROUGHOUT: Pa, K, J/kg, J/(kg·K), kg/s, W, m, m², m³, kg/m³, W/K,
// W/(m²·K), W/(m·K). Display conversion never happens below the UI layer.
//
// Mirroring conventions (binding for every port):
//   - TS `number`            → double (f64 everywhere; f32 only where the TS type is
//                              Float32Array, i.e. mesh positions and the plate T field).
//   - TS `field?: T`         → std::optional<T>. Absent means ABSENT — several contracts
//                              key behavior on absence (e.g. LoopLines absent ⇒ v1 path
//                              byte-identical); never substitute defaults at parse time.
//   - TS `T | null`          → std::optional<T> where null is a VALUE in a scalar position
//                              (StatePoint.quality, ChannelResult.exitQuality/dryoutS,
//                              LineProfilePoint.x). In canonical-JSON *arrays*, null encodes
//                              NaN (typed-array voids) — see tests/support/golden.hpp.
//   - TS string unions       → enum class + to/from-string helpers (below). Open string
//                              sets (warning codes, fluid names, ids) stay std::string.
//   - TS tagged unions       → std::variant of named alternative structs; the JSON tag
//                              field ('mode' / 'kind' / 'shape') selects the alternative.
//   - Typed arrays           → std::vector<double> (Float64Array), std::vector<float>
//                              (Float32Array), std::vector<uint8_t> (Uint8Array),
//                              std::vector<int32_t> (Int32Array), std::vector<int16_t>
//                              (Int16Array).
//
// JSON field names are the C++ member names verbatim (the design/golden files are the
// interchange format; nlohmann adapters in libs/core/src/design_json.* rely on this).
// ============================================================================================
#pragma once

#include "cryo/discretization.hpp"
#include "cryo/adaptive_field.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace cryo {

// --------------------------------------------------------------------------------------------
// Engine-version / policy constants (contract level)
// --------------------------------------------------------------------------------------------

/// TS engine versions the goldens are pinned to (parity comparators ignore provenance
/// backend/engineVersion by contract — Gate C1 amendment — but ports reference these when
/// reasoning about fixture provenance).
inline constexpr const char* TS_CYCLE_ENGINE_VERSION = "cycle-2.2.0";
inline constexpr const char* TS_E1_ENGINE_VERSION = "e1-0.3.0";
/// E7α bath engine version (D-E7-15) — stamped onto ResultProvenance.engineVersion ONLY when
/// the bath path runs (present-IFF-bath-solved); NEVER into the frozen golden `engine` block.
/// Mirror of src/engine/plate/bath/version.ts (E7_BATH_ENGINE_VERSION).
inline constexpr const char* E7_BATH_ENGINE_VERSION = "e7-bath-0.3.0";
/// E7β single-phase (waterblock) engine version (D-E7-15) — stamped onto
/// ResultProvenance.engineVersion ONLY when the Uniform single-phase path runs
/// (present-IFF-single-phase), and onto ResultProvenance.channelsEngineVersion when Adaptive
/// single-phase channels run; NEVER into the frozen golden `engine` block.
/// E18 spec 2D (D-E18-6): NATIVE ONLY since e7-sp-native-1.0.0 (duct-shape friction, port losses,
/// mid-flux acceleration, developing laminar h). The mirror of
/// src/engine/plate/channels/singlePhase/version.ts is BROKEN ON PURPOSE: the web engine stays at
/// e7-sp-0.3.0 (the E18 2B.1 joint value) under the 2026-10-31 per-engine policy. This is the one
/// definition: cryo::plate::E7_SP_ENGINE_VERSION_NATIVE (singlePhase/couple.hpp) is an alias of it.
/// E18 2D.8 ([F] ruling 44): e7-sp-native-1.1.0. Uniform takes A_c from the section between the
/// ports, the duct shape from one of N parallel legs, and marches every bin at G_c = mdot/A_c.
inline constexpr const char* E7_SP_ENGINE_VERSION = "e7-sp-native-1.1.0";
/// Uniform single-phase channel solution with active, fixed-current TEC footprints.
inline constexpr const char* E7_SP_TEC_ENGINE_VERSION = "e7-sp-tec-native-1.0.0";
/// E7γ TEC engine version (D-E7-15) — stamped onto ResultProvenance ONLY when the TEC path runs
/// (present-IFF any rect carries `tec`): as `engineVersion` when the base stamps no provenance
/// (E0/flooded), else as `tecEngineVersion` beside the base version (E1/bath). NEVER into the
/// frozen golden `engine` block. Mirror of src/engine/plate/tec/version.ts (E7_TEC_ENGINE_VERSION).
inline constexpr const char* E7_TEC_ENGINE_VERSION = "e7-tec-0.2.0";
/// E7ζ supercritical (sCO2) engine version (D-E7-29 — EXPERIMENTAL) — stamped onto
/// ResultProvenance.engineVersion ONLY when a supercritical solve produced a result
/// (present-IFF-solve-produced-result; the SC_SUBCRITICAL_PRESSURE refusal carries neither this
/// nor SC_EXPERIMENTAL); NEVER into the frozen golden `engine` block. Mirror of
/// src/engine/plate/channels/supercritical/version.ts (E7_SC_ENGINE_VERSION).
inline constexpr const char* E7_SC_ENGINE_VERSION = "e7-sc-0.2.0";
/// E8/α meshed-IHS engine version (D-E8-4) — stamped onto ResultProvenance.engineVersion ONLY
/// when an ihsBlock is active (present-IFF-ihsBlock-active); an active slab CREATES the block on
/// the E0 base (the TEC-on-E0 precedent). NEVER into the frozen golden `engine` block. Mirror of
/// src/engine/plate/ihs/version.ts (E8_IHS_ENGINE_VERSION).
/// D-V4-1: bumped 0.1.0 → 0.2.0 — the meshed-IHS ContactSourceResult gained junctionTempPeak.
inline constexpr const char* E8_IHS_ENGINE_VERSION = "e8-ihs-0.2.0";
/// D-V5-4: coupled solve-for-power engine version — stamped onto
/// ResultProvenance.coupledEngineVersion ONLY when the coupled module (libs/coupled) produced the
/// result (present-IFF-coupled): as `engineVersion` when the flooded base stamps no provenance of
/// its own, else as `coupledEngineVersion` beside the base version (an IHS-lidded flooded plate).
/// NEVER into the frozen golden `engine` block. Mirror of src/engine/coupled/version.ts.
///
/// coupled-0.7.2 — 2026-08-12 adversarial-review remediation. Final verification now reuses the
/// warm-field INPUT of the accepted lo probe (not a later rejected probe's output); Tj-resolution
/// cannot terminate a CHF-over bracket; and flooded warm starts are rejected or cold-restarted when
/// their seeded Cooper conductance is inadequate or their first Picard step diverges. Native-only
/// hardening also serializes CoolProp's process-global string error channel and degrades a failed
/// stage-1 thread spawn to the exact sequential path. The first three repairs can move coupled result
/// bytes, so the five coupled goldens regenerate; non-coupled callers remain byte-identical.
///
/// coupled-0.8.0 — R1/C2 (2026-08-15): finish()'s verification solve is served from the ACCEPTED
/// probe when it replays that probe — which, since the 0.7.2 remediation bound verification to the
/// accepted probe's input warm field, it does byte-identically BY CONSTRUCTION (same designated
/// power, same memoized cycle solve, same bucket table, same warm-field input; see coupled.cpp's
/// ProbeSnapshot note for the full argument). The returned result is still a verified solve at the
/// returned power — verified by the very probe whose solve the search landed on: the ACCEPTING lo
/// probe on converged paths, and the certifying (rejected) floor probe on the
/// LIMIT_UNREACHABLE-at-floor path, where the replay proves the landing infeasible rather than
/// admitting it (adversarial-review wording fix). The ONLY observable movement is
/// `solveForResult.solves`, which honestly drops by one on every replayed finish (it counts plate
/// forwards actually run), plus this provenance string — which is exactly what the five regenerated
/// coupled goldens' diffs show, and is the recorded byte-identity proof. Paths with no probe behind
/// them (the infeasible-at-zero finish(0)) and every notConverged/bad-source path replay as before.
///
/// coupled-0.9.0 — CHF-MARGIN RESOLUTION EXIT on the stage-2 bracket (2026-08-17, both engines —
/// the plate-local controller's twin; constant + derivation in cryo/plate/solve_for.hpp,
/// kSolveForChfResolutionRel = 5e-3). A burnout-signal (`over`) bracket — the population the
/// v0.7-amendment-1 Tj exit deliberately refuses — terminates once the span of the stashed
/// chfRatio across it is inside the flooded closure's own margin resolution, landing `lo`
/// CONVERGED. MINOR bump: CHF-bound stage-2 landings MOVE (fewer probes, a landing conservative
/// by up to the band). NO committed coupled golden exercises a multi-probe CHF bracket (the five
/// land loop×4 / junction×1), so the five fixtures regenerate with provenance-strings-only diffs
/// — the recorded byte-identity proof that loop- and junction-bound coupled solve-for is frozen;
/// the movement evidence lives in the native ctest CHF rigs (geometric-tightening solves 18 → 13)
/// and the canonical-dump SHA matrix's cp-chf leg.
///
/// coupled-0.8.1 — R1/C3 (2026-08-15): CERTIFIED-CEILING stage-2 bracket + floor-probe demotion.
/// The infeasible ceiling probe (cCeil) now seeds the bracket's upper endpoint directly — the
/// doubling phase, whose `hi = xDes` paths RE-RAN the ceiling's designated power under a different
/// warm field (and could contradict cCeil's verdict within the closure's ~2e-3 K noise, flipping
/// the loop/junction classification on noise), is deleted; and the turndown-floor probe runs only
/// when the authored-power probe is infeasible or out of range (a feasible authored power already
/// seeds the bracket, and LIMIT_UNREACHABLE is false by definition once any feasible point exists).
/// Guarantees unchanged: LIMIT_UNREACHABLE is still certified only by an actual infeasible floor
/// probe (same landing, same classification), loop-limited classification lives at its two
/// certified sites (acceptFeasible(cCeil) and xDes ≤ 0), and the hybrid-secant loop (width +
/// Tj-resolution exits, cap, feasible-side landing) is untouched. Probe COUNT and ORDER change —
/// the warm-start chain reorders — so bracket-path landings move within the closure's own
/// resolution and the five coupled goldens regenerate.
///
/// coupled-0.7.1 — the v0.7 warm-start SINGULARITY GUARD: a warm field sampled from a colder pool
/// state falls back to the cold uniform-flux bootstrap when it cannot seed a single pool Robin entry
/// (no submerged face with w > Tsat). Found by the native transliteration lane; also fires
/// (legitimately, ~1e-5 K drift) on the junction rig whose warm field silently seeded zero pool
/// entries under floodVaporH = 40. Guard lives in libs/plate/src/flooded.cpp (warmWallUsable).
///
/// coupled-0.7.0 — the PROBE-EFFICIENCY change set (see libs/coupled/src/coupled.cpp's header for
/// the full list): stage-2 hybrid-secant probe selection + the Tj-resolution exit, a relative
/// stage-1 capacity tolerance, the cycle warm-start seed seam (cryo/cycle/seed.hpp), the plate
/// cross-candidate warm start (PlateWarmStart below), and a run-scoped sat-table bucket cache. No
/// physics and no feasibility semantics changed; the first two move where the search lands and the
/// last two change how many evaluations each solve costs, so FOUR of the five shift result bytes on the
/// coupled path only — the 5 coupled goldens regenerate, the other 38 do NOT (the new cycle/plate
/// seams are byte-identical when their optional inputs are absent).
inline constexpr const char* COUPLED_ENGINE_VERSION = "coupled-0.9.0";
/// Stamped by the native truth backend (ResultProvenance.engineVersion).
// native-0.1.1 — the GPU conduction engine's Chebyshev–Jacobi preconditioner (2026-08-13,
// CG_KERNELS.md Chebyshev section). GPU-only: the CPU engine and every golden are untouched;
// GPU results move within the existing 1e-3 K / 5e-4 parity bands. Audit-trail bump only —
// nothing regenerates from this constant (it is deliberately absent from the web
// caseRunner's provenance gate).
// native-0.1.2 — the GPU conduction engine's geometric-multigrid V-cycle preconditioner
// becomes the default (2026-08-14, CG_KERNELS.md multigrid section). GPU-only, same as above:
// the CPU engine and every golden are untouched. The coarsening floor (kMgMinCoarseN = 30000)
// means only LARGE solves change iterate sequence at all — every parity fixture, the 1 mm
// ladder and the determinism rigs fall into the degenerate branch and reproduce the
// native-0.1.1 Chebyshev bytes exactly. Audit-trail bump only; nothing regenerates.
// native-0.1.3 — the GPU conduction engine's TWO-TIER deterministic chunk schedule (R3,
// 2026-08-15, CG_KERNELS.md invariant 3 amendment): 10-iteration fine chunks for the first 50
// iterations, 50-iteration coarse chunks after, so a solve that converges within 50 iterations
// exits within 10 of its true convergence point instead of executing a full 50. GPU-only. The
// boundary set is a strict superset of the old multiples-of-50 set; the PROVABLE consequence
// is that the executed count never exceeds the pre-R3 count, and equals it (byte-identical T)
// whenever no ADDED boundary satisfies an exit test and maxIterations > 50 — the added
// boundaries run the same exit tests, so true fine-phase convergence (the warm-started-probe
// population), a below-tolerance recursive-rr dip, or a non-finite trip can each legitimately
// fire earlier (src/vk/cg_gpu.hpp enumerates them; movement stays within the existing
// 1e-3 K / 5e-4 parity bands). maxIterations ∈ [1, 50] edge: the fine phase caps at
// 10·ceil(max/10) instead of the old 50-overshoot — closer to the CPU per-iteration cap
// semantics. CRYO_GPU_CHUNK=uniform is the one-line runtime rollback. Audit-trail bump only;
// the CPU engine and every golden are untouched; nothing regenerates.
// native-0.1.4 — plate-local solve-for PROBE warm start (R2, 2026-08-15): the simulate.cpp
// orchestrator threads each NON-POOL probe's field into the next probe via
// PlateSimInput::warmStart (the coupled v0.7 idiom), and the E0 uniform-h branch now consumes
// warmStart into ConductionProblem::initialT (both backends — the warm start is a pure
// function of the input, never of the engine). POOL-MODE probes (flooded/bath) stay COLD:
// measured on plate-flooded-solvefor-chf-r1150, a warm-started Picard probe moves the
// CHF-bound landing power at ~1e-3 relative — past the 5e-4 cross-engine gate — because this
// controller lacks the coupled module's Tj-resolution exit (simulate.cpp's scoping note; the
// gate is never widened, the injection is scoped instead). The FINAL verification replay
// stays COLD, so the RETURNED artifact is unchanged on bisection paths (same probe-count
// policy, same dyadic landing, cold finish) except measure-zero feasibility knife-edges; the
// affine path's closed-form power moves at ~1e-5 relative. Probe-internal results move within
// the solver tolerance on both engines. No goldens regenerate (native gates are tolerance vs
// the web oracle; warmStart absent ⇒ byte-identical for every plain forward). NATIVE-ONLY:
// the web plate controller stays cold (2026-08-04 open-core policy).
// native-0.2.0 — plate-local FLOODED solve-for tail: value-informed probes + resolution exit
// (R1/C4, 2026-08-15). On a floodedPool bracket whose upper endpoint is infeasible ON THE
// JUNCTION, the simulate.cpp tail replaces blind midpoint probes with a guarded Illinois
// false-position (10 % guard band, stale-endpoint halving, at most 2 consecutive interpolated
// probes before a forced midpoint) and terminates once the bracket's Tj span is inside the
// flooded closure's own 0.05 K wall tolerance (kSolveForTjResolutionK — the coupled
// kStage2TjResolutionK provenance, including the 0.7.2 `over` exclusion). MINOR bump, not a
// patch: solve-for results MOVE on that path (fewer probes, a landing conservative by up to the
// closure's resolution). Frozen by the guard: CHF-bound flooded brackets (every infeasible upper
// endpoint is `over` ⇒ the exact pre-C4 midpoint sequence — the committed flooded-CHF golden is
// untouched, gated by plate::flooded_coolprop), all non-pool paths (E0/E1/bath), the affine path,
// and the COLD verification replay (the R2 strong-equivalence contract). This exit is the
// enabling piece for the recorded pool-warm-start follow-up (R2 scoped pool probes cold for want
// of exactly this). NATIVE-ONLY: the web plate controller keeps its pure midpoint (2026-08-04
// open-core policy). No goldens regenerate.
// native-0.3.0 — CHF-MARGIN RESOLUTION EXIT on the plate-local flooded solve-for tail
// (2026-08-17, BOTH ENGINES — the prerequisite recorded by the pool warm-start negative result,
// validation/reports/pool-warmstart-negative-b780640.txt). A burnout-signal (`over`) bracket —
// the population the R1/C4 Tj exit deliberately refuses — now terminates once the span of the
// stashed chfRatio across the bracket is inside kSolveForChfResolutionRel = 5e-3 (solve_for.hpp
// carries the measured + analytic derivation), landing `lo` CONVERGED. Probe policy stays pure
// midpoint on those brackets (no CHF-margin interpolation). MINOR bump: CHF-bound solve-for
// landings MOVE (fewer probes; a landing conservative by up to the band — chfRatio(landing) in
// (1 − band, 1)). This is an OUTPUT-MOVING change on the gated flooded solve-for path, so it
// lands in BOTH engines and plate-flooded-solvefor-chf-r1150 REGENERATED (delete+missing, the
// D-V4-1 no-isolatable-owning-version precedent) — solves 17 → 11 there, landing
// 367.041015625 → 365.625 W. Frozen: junction-bound (armed) brackets, σ-unavailable
// (inevaluable ratio ⇒ NaN guard), all non-pool paths, the affine path, the cold replay.
// (NO BUMP) E12 jet-impingement effective-CHF, tier 1 (2026-08-18, feat/jet-chf-tier1) —
// deliberately NOT a version event, recorded here because a reader looking for the jet arc in the
// ledger must find the reason rather than a gap. This ledger is a MOVEMENT ledger, not a feature
// ledger: FloodedJetSpec is OPT-IN and absent from every pre-E12 input, and with it absent the
// flooded peak walk keeps every value's identity (q/1.0 is exact in IEEE-754), so no
// previously-expressible input's output moves and no fixture regenerates. Proved, not asserted:
// the 12-leg jet-absent dump-SHA matrix is byte-identical vs main@d260749 in both engines' shared
// native population, and goldens:check byte-matches all 43 pre-E12 fixtures
// (validation/reports/jet-chf-tier1-5dda2d6.txt, D5). COUPLED_ENGINE_VERSION is held at
// coupled-0.9.0 for the same reason AND a stronger one — it sits inside the web caseRunner
// provenance gate, so a cosmetic bump would force the five committed coupled goldens to
// regenerate, violating the very byte discipline the bump would be advertising. THE NEXT BUMP:
// the first change that MOVES an already-shipped jet-enabled population — a correlation retune, a
// cap change, or an F1-driven retune of kSolveForChfResolutionRel — takes native-0.4.0 /
// coupled-0.10.0 (MINOR, the native-0.3.0 "landings MOVE" precedent) and regenerates the three
// E12 fixtures with it.
// (NO BUMP) E12δ COUPLED HONESTY FIXES (2026-08-28, feat/jet-from-cycle) — #60 AC-3 and #57's
// coupled half. Two coupled-visible output changes, both confined to runs that were ALREADY
// refusing or dropping the jet credit, so nothing that previously produced a number produces a
// different one:
//   * an out-of-contract circulationRatio now hard-drops as JetChfReason::CirculationRatioOutOfRange
//     instead of the generic FromCycleUnresolved. The RESOLVER's behavior is unchanged — it
//     already refused exactly these values (E12γ/#60); only the reason spelling the plate seam
//     prints for them moves, and only for specs the readers already reject.
//   * JET_FLOW_FROM_CYCLE gains a trailing verdict clause when the landing granted no jet credit.
//     Same code, same Info severity, same registry row; only the human text moves, and only on a
//     run that already carried a JET_CHF_DROPPED.
// Not a version event by this ledger's own rule: no committed fixture authors an out-of-contract
// CR, and no committed fixture carries a from-cycle drive that hard-drops — the from-cycle golden
// lands with the credit APPLIED, so its disclosure is byte-unchanged. Proved, not asserted:
// goldens:check byte-matches every committed case across the change.
//
// (NO BUMP) E12γ FROM-CYCLE JET DRIVE (2026-08-19, feat/jet-from-cycle) — the same decision as
// E12's directly above, recorded separately because this arc DOES touch engine code (the coupled
// layer resolves the drive at all three carryJetSpec sites; the plate layer gained one refusal
// branch) and so cannot be assumed to inherit E12's entry. Still not a version event: this is a
// MOVEMENT ledger, and the from-cycle drive adds OUTPUTS ONLY. `FloodedJetSpec::fromCycle` and
// `::circulationRatio` are new OPTIONAL fields on an already-opt-in spec — absent, the spec is
// byte-identical to a pre-E12γ one and takes the identical path; the new hard-drop reason
// `FromCycleUnresolved` is reachable only from a spec that authors the new field; and the new
// JET_FLOW_FROM_CYCLE disclosure is emitted only when a from-cycle drive actually resolves. No
// previously-expressible input's output moves. Proved, not asserted: goldens:check byte-matches
// all 46 pre-E12γ fixtures and `git diff --diff-filter=M b89c7b5..978a9d6 --
// validation/golden/expected` is EMPTY (empty against main@d260749 as well, so the whole jet train
// has modified no expected byte). The 47th fixture,
// coupled-singlestage-r290-jet-fromcycle-chf, is authored against these live tags and is gated
// natively by coupled::coupled_golden at exact cross-engine agreement (allowable 151.250000 both,
// solves 12 both). COUPLED_ENGINE_VERSION is held at coupled-0.9.0 for the same reason and the
// same stronger one E12 gives — it sits inside the web caseRunner provenance gate, so a cosmetic
// bump would force six committed coupled goldens to regenerate for a change that moved none of
// their numerics. Evidence: validation/reports/jet-fromcycle-978a9d6.txt. THE NEXT BUMP is
// unchanged from E12's statement above, and now regenerates FOUR jet fixtures rather than three.
//
// (NO BUMP) E14/M0 SOURCE BODIES UNDER INTERNAL CHANNELS (2026-09-26, e14-m0, D-E13-21 adopted by
// the owner's Q5 answer; the D-E14-15 ledger obligation for this increment) — recorded because a
// reader looking for the bodies-under-channels arc must find the reason rather than a gap. Not a
// version event by this ledger's own MOVEMENT rule: with no source body PLACED, every one of the
// four changed seams is the shipped call with the shipped arguments. `CoupleArgs::{addedLayers,
// cellK, interfaces}` and their singlePhase/supercritical twins are declared LAST with {}
// defaults and are written ONLY under `prep.bodiesActive`; `collectBoundaryFaces` and
// `resolvePorts` take `baseLayers = 0`, which is textually the shipped isBottomPlane rule and the
// shipped leak scan; `cellK` null with `interfaces` empty keeps assemble.cpp on its verbatim
// SCALAR branch (assemble.cpp perFace gate); and `finalizeResult`'s bodyTracks pointer is
// present-IFF-PLACED, so an empty vector emits no `sourceBodies` block. The one BEHAVIOUR change
// is that a body + channels design now SOLVES where it previously refused with
// SOURCE_BODY_MODE_UNSUPPORTED — a refusal producing no numbers cannot have moved any, so no
// previously-expressible input's output moves. Proved, not asserted: the full
// `--dump-plate-json` documents (28,800-cell f32 T field included) for the channels-without-
// bodies design and for the E0 two-dies design are BYTE-IDENTICAL across the change, and the
// native ledger gates `coupled::coupled_golden` / `cpu::conduction_golden` pass unchanged.
// NATIVE_ENGINE_VERSION stays native-0.3.0 and COUPLED_ENGINE_VERSION stays coupled-0.9.0; THE
// NEXT BUMP statement above is unchanged.
//
// (NO BUMP) E14/M4 POST-AUGMENT CAP RE-CHECK AND PLACEMENT KEYS (2026-10-28, feat/e14-completion,
// D-E14-14/15 — the ledger obligation for this increment) — recorded separately because M4
// touches engine code and so cannot be assumed to inherit M0's entry above. ONE BEHAVIOUR CHANGE
// reaches inputs main already accepted: a BOX source body carrying `regions` (M1, shipped in
// v0.10.0) whose augmentation crosses maxTotalCells or maxSolidCells now REFUSES with
// GRID_CAP_EXCEEDED_AFTER_AUGMENT (voxelize.cpp augmentGridForBodies `e14Caps`, simulate_prep.hpp)
// where main solved it through the cap hole. That is D-E14-14's planned behaviour, gated exactly
// as the kickoff states (regions OR components); gating on components alone was considered and
// rejected because D-E14-14 names both. Not a bump: only a hand-authored region-bearing box
// design that crosses a cap is affected, and no committed fixture or golden is one — the seven
// committed native/tests/fixtures/*.design.json that predate M4 dump BYTE-IDENTICAL `--dump-plate-
// json` documents to the base build (the two channel fixtures, in a light no-CoolProp build, as
// the identical error document), and the E14 component-assembly demo is unchanged (sha256
// 41236353...0e4). Region-free box bodies and the IHS augment keep the hole bit-for-bit
// (component_body_test "equal-extent legacy box still succeeds with same cap"); closing it for
// them remains the separate version event D-E14-14 names. Three text-only changes, no number
// moves: LOAD_FACE_UNSUPPORTED keeps its code, severity and every refusal it made on box/IHS
// faces, with the stale "until E14/M4" wording replaced; SOURCE_BODY_OVERLAP gains a trailing
// clause for a dropped COMPONENT only (a population M4 introduces; the box text is verbatim);
// and a heat-region placement key is qualified ("<bodyId>.<regionId>", then "#2", "#3" in
// emission order) ONLY when it would repeat a key already emitted in the same loadPlacements
// block — so for a design whose keys collide, and for it alone, the `key` string of its
// loadPlacements rows and the text of SOURCE_BODY_REGION_EMPTY / LOAD_FOOTPRINT_QUANTIZED change;
// every non-colliding design keeps its bytes. One more seam is NOT a change: the app-layer
// single-phase and supercritical property-table prep (solver_thread.cpp prepareSinglePhaseRun /
// prepareSupercriticalRun, native-only) counts source-body watts in the table span ONLY when some
// body carries `component`, a population M4 introduces, so no shipped input's table moves.
// Single-phase / supercritical designs with an analytic box body (region-bearing or not) keep the
// rect-only span v0.10.0 gave them — a pre-existing narrow-table limitation, unchanged here, and
// widening it for them would be a version event (cryostudio::solver_thread
// checkBodyPowerTableSpan pins both the component and the box-only span).
// NATIVE_ENGINE_VERSION stays native-0.3.0 and COUPLED_ENGINE_VERSION stays coupled-0.9.0; THE
// NEXT BUMP statement above is unchanged.
//
// (NO BUMP) E15/M0 COOLANT FLUID SOURCE (2026-10-30, e15/alpha, D-E15-2/3/4/12 — the ledger
// obligation for this increment) — recorded because M0 touches cryo_core (`LiquidPropTable::freezeT`,
// declared LAST with a {} default) and the single-phase property-table prep. Not a version event by
// this ledger's own MOVEMENT rule: with no `channels.fluid` key authored, the prep calls
// `buildCoolantTable` with the implicit `{coolprop, "Water"}` spec, whose arm is the former
// `buildAppLiquidPropTable` body VERBATIM (same `Q = 0` Tsat read, same `Tsat − 0.5 K` clamp, same
// 64-knot grid, same per-row drop, same ≥4-valid floor) and leaves `freezeT` absent; the
// `ChannelFlowSpec::refrigerant` string stays "Water" byte for byte; the plate-loop prep's
// single-phase arm takes the same route with `inlet.fluid`. The new kinds (INCOMP solution,
// library isopropanol, custom constants + slopes) are reachable ONLY from an authored `fluid`
// object, and every new warning (COOLANT_*) is emitted only on that population; the
// SP_BOILING_ONSET → COOLANT_TABLE_CEILING remap is gated on a dome-less table, which no shipped
// input builds. Proved, not asserted: the `--dump-plate-json` SHA matrix over the seven committed
// native/tests/fixtures/*.design.json, the E14 assembly demo and both `--dump-plate-loop-json`
// loop fixtures is byte-identical before and after (docs/design/e15-coolant-loop-status.md, M0
// row (i)). NATIVE_ENGINE_VERSION stays native-0.3.0, COUPLED_ENGINE_VERSION stays coupled-0.9.0
// and PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0; THE NEXT BUMP statement above is unchanged.
//
// (NO BUMP) E15/M1 SECONDARY COOLANT LOOP (2026-10-30, e15/beta, D-E15-1/5/6/7/8/9/11/12/13/14/17
// — the ledger obligation for this increment, recorded in BOTH ledgers per D-E15-12; the loop
// ledger's own entry sits at cryo/plate_loop.hpp beside PLATE_LOOP_ENGINE_VERSION). This file is
// textually UNTOUCHED by M1 apart from this entry: the new types (SecondaryLoopSpec, PumpSpec,
// SinkSpec, SecondaryLineSpec — a LineSpec plus an ambient pair — and the present-IFF
// SecondaryLoopResult) live in cryo/plate_loop.hpp as the trailing `secondary{}` fields of
// PlateLoopSpec / PlateLoopResult. Not a version event: the closure driver is reached ONLY when a
// design authors `plate.loop.sink`; absent, runPlateLoop / runPlateLoopWith run the shipped
// orchestration textually unchanged (the dispatch is one `has_value()` branch), so both committed
// loop fixtures dump SHA-identical before and after. New warning codes LINE_LAMINAR{info} and
// SECONDARY_LOOP_SINGLE_PHASE_ONLY{crit} are registered; COOLANT_FREEZE_MARGIN gains its emitter.
// NATIVE_ENGINE_VERSION stays native-0.3.0, COUPLED_ENGINE_VERSION stays coupled-0.9.0 and
// PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0; THE NEXT BUMP statement above is unchanged.
//
// (NO BUMP) E15/M2 EVAPORATOR-UA SINK AND THE LOOP FIXED POINT (2026-10-30, e15/gamma,
// D-E15-7(b)/9 — recorded in BOTH ledgers per D-E15-12; the loop ledger's own entry sits at
// cryo/plate_loop.hpp). This file is textually UNTOUCHED by M2 apart from this entry: the
// `evaporatorUA` sink and the damped Picard + secant closure live in
// libs/coupled/src/secondary_loop.cpp and are reached ONLY when a design authors
// `plate.loop.sink.kind == "evaporatorUA"`; the setpoint path runs the M1 arithmetic in the M1
// order through a shared single-evaluation helper, so the committed setpoint loop fixture and both
// E13 loop fixtures dump SHA-identical before and after (docs/design/e15-coolant-loop-status.md,
// M2 row (v)). SecondaryLoopResult gains three trailing optional fields present IFF the sink is
// evaporatorUA. New warning codes LOOP_CLOSURE_NOT_CONVERGED{warn} and LOOP_SINK_INCAPABLE{crit}
// are registered. NATIVE_ENGINE_VERSION stays native-0.3.0, COUPLED_ENGINE_VERSION stays
// coupled-0.9.0 and PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0; THE NEXT BUMP statement
// above is unchanged.
//
// (NO BUMP) E15/M3 BUILDER COUPLING — THE EVAPORATOR PART IS THE SINK (2026-10-30, e15/delta,
// D-E15-7(c)/10 — recorded in BOTH ledgers per D-E15-12; the loop ledger's own entry sits at
// cryo/plate_loop.hpp). This file is textually UNTOUCHED by M3 apart from this entry: the
// `fromCycle` sink lives in libs/coupled/src/secondary_loop.cpp (the M2 closure with the sink
// law replaced by a cycle re-solve per iterate through `withThermalEvaporator`, the thermal
// sibling of `withImposedLoad` in the NEW libs/coupled/src/cycle_sink.cpp — `coupled.cpp` and
// `coupled_internal.hpp` are textually untouched, the seven plate-coupled goldens byte-frozen)
// and is reached ONLY when a design authors `plate.loop.sink.kind == "fromCycle"`; the setpoint
// and evaporatorUA paths run the M1/M2 arithmetic in the M1/M2 order, so the three committed
// loop fixtures (setpoint, 2x1, series-e0) and the UA fixture dump SHA-identical before and
// after (docs/design/e15-coolant-loop-status.md, M3 row (iii)). SecondaryLoopResult gains ONE
// trailing `std::optional<SecondaryCycleSink> cycle` present IFF the sink is fromCycle. New
// warning code SECONDARY_LOOP_NEEDS_THERMAL_EVAPORATOR{crit} is registered; LOOP_SINK_INCAPABLE
// gains a fromCycle emitter (a cycle that does not solve at an iterate). NATIVE_ENGINE_VERSION
// stays native-0.3.0, COUPLED_ENGINE_VERSION stays coupled-0.9.0 and PLATE_LOOP_ENGINE_VERSION
// stays plate-loop-0.1.0; THE NEXT BUMP statement above is unchanged.
//
// (NO BUMP) E15/M4 PUMP CURVE, OPERATING POINT, PUMP HEAT, PRESSURE FLOOR (2026-10-31,
// e15/epsilon, D-E15-8 — recorded in BOTH ledgers per D-E15-12; the loop ledger's own entry
// sits at cryo/plate_loop.hpp). This file is textually UNTOUCHED by M4 apart from this entry:
// the fixed-40 bisection on ln ṁ, pump heat (`heatToFluid`, curve pump only) and the
// absolute-pressure floor live in libs/coupled/src/secondary_loop.cpp and the five new
// SecondaryLoopResult optionals are present IFF a curve pump / pump heat is authored. The
// fixed-flow path runs the M1–M3 arithmetic in their order, so every committed loop fixture
// dumps SHA-identical before and after (docs/design/e15-coolant-loop-status.md, M4). New warning
// codes PUMP_CURVE_NO_INTERSECTION{crit} and LOOP_PRESSURE_BELOW_FLOOR{crit} are registered.
// NATIVE_ENGINE_VERSION stays native-0.3.0, COUPLED_ENGINE_VERSION stays coupled-0.9.0 and
// PLATE_LOOP_ENGINE_VERSION stays plate-loop-0.1.0; THE NEXT BUMP statement above is unchanged.
inline constexpr const char* NATIVE_ENGINE_VERSION = "native-0.3.0";

/// Suction-flange pressure floor as a fraction of Pe (loopModel.ts contract):
///   P1 = max(Pe − ΔP_suc − evapDP, SUCTION_P1_FLOOR · Pe)
/// pressureBounds() clamps Pe near the EOS floor and P1 = Pe − ΔP could undercut it —
/// flooring P1 keeps the EOS from throwing mid-Newton; SUCTION_DP_EXCESSIVE fires (at
/// decoration) long before the floor is reached. The distributed-line march reuses the same
/// fraction as its internal pressure floor on the suction role.
inline constexpr double SUCTION_P1_FLOOR = 0.6;

// --------------------------------------------------------------------------------------------
// Warnings
// --------------------------------------------------------------------------------------------

enum class WarningSeverity : uint8_t { Info, Warning, Critical };

inline constexpr const char* toString(WarningSeverity s) {
  switch (s) {
    case WarningSeverity::Info: return "info";
    case WarningSeverity::Warning: return "warning";
    case WarningSeverity::Critical: return "critical";
  }
  return "info";
}

struct SimWarning {
  std::string code;      ///< e.g. "HIGH_DISCHARGE_TEMP", "DRYOUT_RISK" (open set; byte-matches TS)
  WarningSeverity severity{WarningSeverity::Info};
  /// Human text. NEVER part of a parity gate (JS/C++ number formatting differs) — gates use
  /// the order-normalized multiset of (code, severity) pairs only.
  std::string message;
};

// --------------------------------------------------------------------------------------------
// Observability / provenance (E1+)
// --------------------------------------------------------------------------------------------

/// Honest accuracy tier for a reported number.
enum class AccuracyClass : uint8_t {
  Exact,           ///< "exact" — geometry/mass bookkeeping
  Discretization,  ///< "discretization" — grid-limited only
  Correlation20,   ///< "correlation20" — boiling h, GW/Kandlikar class (±20–25%)
  Correlation30,   ///< "correlation30" — homogeneous two-phase ΔP class (±30%)
};

/// Nested solver levels, exactly the five the TS engine reports.
enum class AuditLevel : uint8_t { OuterCHT, FlowSplit, ChannelMarch, WallFlux, Cg };

inline constexpr const char* toString(AuditLevel l) {
  switch (l) {
    case AuditLevel::OuterCHT: return "outerCHT";
    case AuditLevel::FlowSplit: return "flowSplit";
    case AuditLevel::ChannelMarch: return "channelMarch";
    case AuditLevel::WallFlux: return "wallFlux";
    case AuditLevel::Cg: return "cg";
  }
  return "cg";
}

/// Iteration audit for one nested solver level.
struct SolveAudit {
  AuditLevel level{AuditLevel::Cg};
  int iterations{0};   ///< Iterations actually used.
  int cap{0};          ///< Fixed cap — never adapts at runtime (determinism rulebook).
  double residual{0};  ///< Final residual, level-appropriate norm.
  bool converged{false};  ///< false ⇒ a warning was emitted; result is the best iterate.
};

enum class Backend : uint8_t { WasmCpu, WebGpuPreview, Native };

inline constexpr const char* toString(Backend b) {
  switch (b) {
    case Backend::WasmCpu: return "wasm-cpu";
    case Backend::WebGpuPreview: return "webgpu-preview";
    case Backend::Native: return "native";
  }
  return "native";
}

/// Stamped on results from E1+ solver paths. Determinism policy: truth results are
/// byte-identical per backend (per environment); f32 previews are device-stable, always
/// badged, never persisted.
struct ResultProvenance {
  Backend backend{Backend::Native};
  bool precisionF64{true};       ///< TS 'precision': "f64" | "f32".
  bool deterministicByte{true};  ///< TS 'deterministic': "byte" | "device-stable".
  std::string engineVersion{NATIVE_ENGINE_VERSION};  ///< Solver semver — never a build stamp.
  /// E7γ (D-E7-15): TEC engine version, present IFF any rect carries `tec` AND the base already
  /// stamps `engineVersion` (E1/bath). On an E0/flooded base TEC instead writes `engineVersion`
  /// directly and leaves this absent. Absent ⇒ key absent (writeOpt) — byte-identical.
  std::optional<std::string> tecEngineVersion;
  /// E8/α (D-E8-4, review engine MAJOR-1): meshed-IHS engine version, present IFF an ihsBlock is
  /// active AND another block owns the top level (bath/E1/sp/sc bases, or TEC-on-E0 — the
  /// tecEngineVersion precedent). Plain E0 + IHS instead CREATES the block with
  /// engineVersion = E8_IHS_ENGINE_VERSION and leaves this absent (the α-golden standalone shape).
  std::optional<std::string> ihsEngineVersion;
  /// D-V5-4: coupled solve-for-power engine version, present IFF the coupled module (libs/coupled)
  /// produced the result AND another block owns the top level (an IHS-lidded flooded plate — the
  /// tecEngineVersion/ihsEngineVersion precedent). A flooded base with no provenance instead CREATES
  /// the block with engineVersion = COUPLED_ENGINE_VERSION and leaves this absent (the standalone
  /// shape). Absent ⇒ key absent (writeOpt) — byte-identical. Mirror of src/engine/types.ts.
  std::optional<std::string> coupledEngineVersion;
  /// E18 spec 2D (D-E18-6): channel-closure engine version, present IFF Adaptive single-phase
  /// channels produced the result, stamped E7_SP_ENGINE_VERSION beside the Adaptive
  /// algorithmVersion in engineVersion (the tecEngineVersion precedent: the closure moves without
  /// bumping algorithmVersion). Uniform single-phase stamps E7_SP_ENGINE_VERSION as engineVersion
  /// and leaves this absent; every two-phase, supercritical, bath, E0 and transient result leaves it
  /// absent. Absent ⇒ key absent (writeOpt) — byte-identical. Native only (no web mirror).
  std::optional<std::string> channelsEngineVersion;
  std::vector<SolveAudit> audits;
};

// --------------------------------------------------------------------------------------------
// Cycle: state points and components
// --------------------------------------------------------------------------------------------

struct StatePoint {
  std::string id;     ///< '1' suction, '2' discharge, '2s' isentropic, '3' cond out, '4' evap in
  std::string label;
  double P{0};    ///< Pa
  double T{0};    ///< K
  double h{0};    ///< J/kg
  double s{0};    ///< J/(kg·K)
  double rho{0};  ///< kg/m³
  std::optional<double> quality;  ///< 0..1, nullopt when single-phase (TS null).
};

struct CompressorParams {
  double displacement{0};   ///< Swept volume per revolution, m³.
  double speed{0};          ///< Shaft speed, rev/s.
  double etaVolumetric{0};  ///< Volumetric efficiency at reference PR (0..1].
  /// Optional linear degradation: etaVol_eff = etaVolumetric − etaVolSlope·(PR − 1),
  /// clamped to [0.05, 1]. Absent ⇒ 0 (constant).
  std::optional<double> etaVolSlope;
  double etaIsentropic{0};    ///< Isentropic efficiency (0..1].
  double heatLossFraction{0}; ///< Fraction of shaft work rejected to ambient (0..0.5).
};

struct CondenserParams {
  double UA{0};            ///< W/K.
  double mediumInletT{0};  ///< K.
  /// W/K; +Infinity encodes a fixed-temperature reservoir. NOTE: serialized as the STRING
  /// "Infinity" in design JSON — the (de)serializer transform is key-scoped to exactly this
  /// field (designFile.ts contract).
  double mediumFlowCapacity{0};
  double subcooling{0};    ///< K, ≥ 0.
};

/// EvaporatorSpec — TS tagged union on 'mode'.
struct EvaporatorThermal {
  // mode: "thermal" — ε-NTU balance against a medium stream.
  double UA{0};                  ///< W/K.
  double mediumInletT{0};        ///< K.
  double mediumFlowCapacity{0};  ///< W/K; +Infinity = fixed-T source.
};
struct EvaporatorImposedLoad {
  // mode: "imposedLoad" — solver floats Pe until capacity matches Q.
  double Q{0};  ///< W.
  /// Flooded evaporator cycle exit (E4/P4): suction pinned to saturated vapor (x = 1); the
  /// TXV superheat setpoint is bypassed (accumulator assumption). Emitted iff true — the web
  /// compile emit-rule mirror (--check-spec parity).
  std::optional<bool> flooded;
};
using EvaporatorSpec = std::variant<EvaporatorThermal, EvaporatorImposedLoad>;

/// ExpansionSpec — TS tagged union on 'kind'.
struct ExpansionTxv {
  // kind: "txv" — enforces fixed suction superheat.
  double superheat{0};  ///< K above dew at Pe.
};
struct ExpansionCapTube {
  // kind: "captube" — empirical power-law model; superheat becomes an output.
  double diameter{0};  ///< Inner diameter, m.
  double length{0};    ///< m.
  /// Suction-line heat-exchange length, m (NATIVE-ONLY; the open-core web engine does not
  /// model it). Emitted iff set — the web compile emit-rule mirror (--check-spec parity).
  /// Absent ⇒ adiabatic tube ⇒ results bit-identical to the web engine. Declared LAST so
  /// native brace-init literals stay arity-stable (the E5 field-order rule).
  std::optional<double> lengthHX;
};
using ExpansionSpec = std::variant<ExpansionTxv, ExpansionCapTube>;

// --------------------------------------------------------------------------------------------
// Refrigerant lines (v2 + M11 distributed segments)
// --------------------------------------------------------------------------------------------

/// One physical leg of a refrigerant line, in flow order (M11). A leg is one straight run
/// plus its trailing fillet arc; a trailing straight has bendCount 0.
struct LineSegment {
  double length{0};         ///< Developed length (straight + arc), m. > 0.
  double innerDiameter{0};  ///< m. > 0 (may differ per segment — reducers).
  double bendCount{0};      ///< Fillet arcs inside this segment. ≥ 0. (TS number.)
  std::optional<double> totalBendAngle;  ///< rad.
  /// This segment's share of the line heat gain, W. When absent on a segmented line,
  /// LineSpec.heatGain is distributed by length share; when ANY segment carries it, the
  /// per-segment values are authoritative.
  std::optional<double> heatGain;
};

/// One refrigerant line run. Absent or zero length ⇒ v1 behavior exactly.
struct LineSpec {
  double length{0};         ///< Developed centerline length, m.
  double innerDiameter{0};  ///< m.
  double bendCount{0};      ///< Fillet arcs along the route. (TS number.)
  /// Sum of bend angles, rad; absent ⇒ each bend treated as 90°.
  std::optional<double> totalBendAngle;
  std::optional<double> heatGain;  ///< W into the line (meaningful on suction). Absent ⇒ 0.
  /// M11 per-leg refinement. AUTHORITATIVE for the ΔP/charge march when present — the
  /// scalars above are then a denormalized summary (the loader drops `segments` and keeps
  /// the lumped scalars when aggregates disagree beyond 0.1%). Absent ⇒ lumped v2 exactly.
  std::optional<std::vector<LineSegment>> segments;
};

struct LoopLines {
  std::optional<LineSpec> suction;    ///< Evap outlet → compressor suction.
  std::optional<LineSpec> discharge;  ///< Compressor discharge → condenser/cascade-hot inlet.
  std::optional<LineSpec> liquid;     ///< Condenser outlet → expansion inlet.
  std::optional<LineSpec> twoPhase;   ///< Expansion outlet → evaporator inlet.
};

/// Per-component refrigerant-side internal volumes for charge inventory, m³.
struct ComponentVolumes {
  std::optional<double> condenser;
  std::optional<double> evaporator;
};

/// One state sample at a segment boundary of a segmented line march (M11, decoration only).
struct LineProfilePoint {
  double s{0};    ///< Cumulative position from the flow inlet, m.
  double P{0};    ///< Pa.
  double h{0};    ///< J/kg.
  std::optional<double> x;  ///< Quality 0..1; nullopt in single-phase vapor roles (TS null).
  double rho{0};  ///< kg/m³.
};

/// Pressure drop per line role, Pa (+ optional M11 decoration profiles).
struct LineDrops {
  double suction{0};
  double discharge{0};
  double liquid{0};
  double twoPhase{0};
  struct Profiles {
    std::optional<std::vector<LineProfilePoint>> suction;
    std::optional<std::vector<LineProfilePoint>> discharge;
    std::optional<std::vector<LineProfilePoint>> liquid;
    std::optional<std::vector<LineProfilePoint>> twoPhase;
  };
  /// Present only for roles whose LineSpec carried `segments` (decoration-time only).
  std::optional<Profiles> profiles;
};

enum class ChargeSegment : uint8_t {
  SuctionLine, DischargeLine, LiquidLine, TwoPhaseLine, Condenser, Evaporator,
};

inline constexpr const char* toString(ChargeSegment s) {
  switch (s) {
    case ChargeSegment::SuctionLine: return "suctionLine";
    case ChargeSegment::DischargeLine: return "dischargeLine";
    case ChargeSegment::LiquidLine: return "liquidLine";
    case ChargeSegment::TwoPhaseLine: return "twoPhaseLine";
    case ChargeSegment::Condenser: return "condenser";
    case ChargeSegment::Evaporator: return "evaporator";
  }
  return "evaporator";
}

/// One entry of the refrigerant-charge inventory.
struct ChargeItem {
  ChargeSegment segment{ChargeSegment::Evaporator};
  double volume{0};       ///< m³.
  double meanDensity{0};  ///< kg/m³.
  double mass{0};         ///< kg.
  /// M11: "lumped" | "segmented". Present only when the LOOP contains ≥1 segmented line
  /// (absent keeps pre-M11 results byte-identical). Exactly one ChargeItem per line role.
  std::optional<std::string> model;
  struct SubSegment {
    double length{0};
    double volume{0};
    double meanDensity{0};
    double mass{0};
  };
  /// Per-segment inventory when model == "segmented" (line roles only).
  std::optional<std::vector<SubSegment>> segments;
};

// --------------------------------------------------------------------------------------------
// Loop / system spec
// --------------------------------------------------------------------------------------------

struct CascadeHXSpec {
  double UA{0};  ///< W/K between low-stage condensing and high-stage evaporating refrigerant.
};

/// Ambient air state (dew-point/condensation advisory only — never changes cycle numbers).
struct AmbientConditions {
  double T{0};  ///< Dry-bulb, K.
  std::optional<double> relHumidity;  ///< 0–1; enables dew point + condensation warnings.
};

struct LoopSpec {
  std::string id;
  std::string refrigerant;  ///< CoolProp name, e.g. "R290", "R507A".
  CompressorParams compressor;
  std::optional<CondenserParams> condenser;   ///< Absent on a cascade low stage.
  std::optional<EvaporatorSpec> evaporator;   ///< Absent on a cascade high stage.
  ExpansionSpec expansion{ExpansionTxv{}};
  std::optional<double> cascadeSubcooling;    ///< K, low stage only. Absent ⇒ 2.
  std::optional<LoopLines> lines;             ///< Absent ⇒ v1 behavior exactly.
  std::optional<ComponentVolumes> volumes;
  /// Commanded system charge, kg (E4/P3 M2; compiled from the compressor node's grams).
  /// The cycle solver never reads it; present iff the node key was > 0 (web compile mirror).
  std::optional<double> refrigerantCharge;
  /// E1: evaporator-internal ΔP, Pa (PlateLab "Apply to loop"). Added as a constant term to
  /// the suction-line ΔP in pass 2 of the fixed two-pass update; P1 floors at
  /// SUCTION_P1_FLOOR·Pe. Absent or 0 ⇒ v1/v2 behavior exactly.
  std::optional<double> evapDP;
};

enum class SystemKind : uint8_t { Single, Cascade };

inline constexpr const char* toString(SystemKind k) {
  return k == SystemKind::Single ? "single" : "cascade";
}

struct SystemSpec {
  SystemKind kind{SystemKind::Single};
  /// 'single': loops = [only]. 'cascade': loops = [low, high]; low has evaporator + no
  /// condenser, high has condenser + no evaporator.
  std::vector<LoopSpec> loops;
  std::optional<CascadeHXSpec> cascadeHX;
  std::optional<AmbientConditions> ambient;
};

// --------------------------------------------------------------------------------------------
// Cycle: results
// --------------------------------------------------------------------------------------------

struct LoopResult {
  std::string loopId;
  std::string refrigerant;
  double Pe{0};  ///< Evaporating pressure, Pa.
  double Pc{0};  ///< Condensing pressure, Pa.
  double Te{0};  ///< Dew temperature at Pe, K.
  double Tc{0};  ///< Dew temperature at Pc, K.
  double massFlow{0};  ///< kg/s.
  double Qevap{0};     ///< W absorbed.
  double Qcond{0};     ///< W rejected.
  double Wcomp{0};     ///< W shaft power.
  double COP{0};       ///< Qevap / Wcomp.
  double pressureRatio{0};
  double dischargeT{0};       ///< K.
  double suctionSuperheat{0}; ///< K (defined at the compressor flange: T1 − Te).
  double subcooling{0};       ///< K.
  std::vector<StatePoint> statePoints;
  std::vector<SimWarning> warnings;
  std::optional<LineDrops> lineDrops;  ///< Present iff the spec had active lines.
  struct Charge {
    double total{0};
    std::vector<ChargeItem> items;
  };
  std::optional<Charge> charge;  ///< Present iff any line/volume was given.
  /// Compressor-flange pressures (P1 = Pe − ΔPsuc − evapDP, P2 = Pc + ΔPdis), Pa. Present
  /// iff active lines OR evapDP > 0; absent ⇒ flange pressures equal Pe/Pc exactly (v1 fast
  /// path).
  std::optional<double> P1;
  std::optional<double> P2;
  /// Evaporator-outlet temperature (dew(Pe) + evaporator superheat), K — UPSTREAM end of the
  /// suction line, before suction heat gain. Present iff active lines OR the SLHX term is
  /// active (the solved evaporator-outlet superheat is Te-relative via this field;
  /// suctionSuperheat stays compressor-flange). NOTE Te + suctionSuperheat is NOT a substitute
  /// (that sum is algebraically T1).
  std::optional<double> TevapOut;
  /// SLHX duty moved from the liquid line into the suction gas, W. Present IFF the cap-tube's
  /// native-only lengthHX > 0 (open-core: the web engine never emits it).
  std::optional<double> qSuctionHX;
};

/// v0.7 cycle warm-start seed — ONE loop's initial unknowns. Mirror of src/engine/cycle/seed.ts
/// SystemSeedLoop. `superheat` is meaningful for a CAP-TUBE loop only (a TXV loop's superheat is a
/// fixed setpoint, not an unknown); it is ignored when the loop has no cap tube.
struct SystemSeedLoop {
  double Pe{0};  ///< Evaporating pressure, Pa (the solver's exp(ln Pe)).
  double Pc{0};  ///< Condensing pressure, Pa (the solver's exp(ln Pc)).
  /// Cap-tube floating suction superheat, K. Absent ⇒ the cold default is used.
  std::optional<double> superheat;
};

/// v0.7 cycle warm-start seed — the cycle solver's UNKNOWN VECTOR in physical units, per loop and in
/// `SystemSpec.loops` order (single: [loop]; cascade: [low, high]). Mirror of the web SystemSeed.
/// The contract, the accept-or-rerun-cold rule and the UNWIRED status live in cryo/cycle/seed.hpp.
struct SystemSeed {
  std::vector<SystemSeedLoop> loops;
};

struct SystemResult {
  bool ok{false};
  std::vector<LoopResult> loops;  ///< Same order as SystemSpec.loops.
  double netCapacity{0};          ///< Cold-end capacity, W (low-stage Qevap).
  double systemCOP{0};
  std::optional<double> cascadeQ;  ///< W through the cascade HX (cascade only).
  int iterations{0};
  double residual{0};
  std::vector<SimWarning> warnings;
  std::optional<std::string> error;  ///< Set when ok == false.
  struct AmbientEcho {
    double T{0};
    std::optional<double> relHumidity;
    std::optional<double> dewPoint;  ///< K, Magnus; present iff relHumidity was given.
  };
  std::optional<AmbientEcho> ambient;
  /// v0.7 solved-unknown-vector stash — the native mirror of the web's NON-ENUMERABLE
  /// `__cycleSolvedSeed` property (seed.ts): `canonicalize()`/`JSON.stringify` walk Object.keys
  /// there, and here `to_json(SystemResult)` is an explicit allowlist that does NOT write this
  /// field, so the stash is invisible to every golden fixture — the same device
  /// PlateSimResult.solveForFloodedChf uses. Written by stashSystemSeed on every solve that reached
  /// an evaluable point (seeded or not); read with readSystemSeed. Absent on the no-eval / spec-error
  /// shapes. NEVER a design-file field.
  std::optional<SystemSeed> solvedSeed;
};

// --------------------------------------------------------------------------------------------
// Cold plate / evaporator FDM
// --------------------------------------------------------------------------------------------

/// Triangle soup in meters. positions has 9 floats per triangle (x,y,z × 3 vertices).
/// f32 BY CONTRACT — the STL parser stores exactly the double→float rounding the TS parser
/// produces; voxelizer parity depends on these bits.
struct TriangleMesh {
  std::vector<float> positions;
};

/// Rectangle heat source on the plate's bottom face (z = min), meters, plate-local coords.
/// E7γ (D-E7-11/D-E7-12): single-stage thermoelectric (Peltier) cooler on one heat source.
/// Datasheet MAXIMA at the reference hot-side temperature `thRef` + the user drive `current` +
/// an optional module count; the engine (tec.cpp) inverts the maxima to (α, R, K). Mirror of
/// src/engine/types.ts TecStageSpec. `modules` is optional (default 1). Single-stage only for v1.
struct TecStageSpec {
  double qMax{0};    ///< Datasheet max cooling at ΔT = 0, W (per module). Cross-check only.
  double dtMax{0};   ///< Datasheet max temperature lift ΔTmax at Qc = 0, K (per module).
  double iMax{0};    ///< Datasheet max drive current Imax, A.
  double vMax{0};    ///< Datasheet max voltage Vmax, V (per module).
  double thRef{0};   ///< Reference hot-side temperature the maxima are quoted at, K.
  double current{0}; ///< User-set drive current, A.
  std::optional<double> modules;  ///< Series/parallel count scaling (α, R, K); absent ⇒ 1.
};

/// E14 (D-E14-5): the OUTWARD face normal a load enters through. The values ARE the shipped
/// `cryo::conduction::BoundaryFaces::dir` convention (faces.hpp:47-52) so a cast is the dir index;
/// do not reorder. Distinct from `cryo::app::LoadFace`, which is a mesh-IMPORT orientation applied
/// before voxelization (D-E14-19) — the two never mix.
enum class LoadFaceDir : uint8_t { NegX = 0, PosX = 1, NegY = 2, PosY = 3, NegZ = 4, PosZ = 5 };

inline constexpr const char* toString(LoadFaceDir f) {
  switch (f) {
    case LoadFaceDir::NegX: return "-x";
    case LoadFaceDir::PosX: return "+x";
    case LoadFaceDir::NegY: return "-y";
    case LoadFaceDir::PosY: return "+y";
    case LoadFaceDir::NegZ: return "-z";
    case LoadFaceDir::PosZ: return "+z";
  }
  return "-z";
}

/// E14 (D-E14-3): a sub-volume of a SourceBody carrying its own power — "700 W of this 750 W
/// package comes out of HERE". Body-local box: x/y from the body's footprint min corner, z measured
/// DOWNWARD from the mating plane (the datum `SourceBodySpec::h` already uses), so a region
/// survives a body drag and matches how a die is dimensioned on a package drawing. Membership uses
/// the body fill's eps-EXCLUSIVE convention (D-E14-16). Power is absolute WATTS (D-E14-4): Σ over a
/// body's regions must be ≤ the body's power, and oversubscription REFUSES.
/// For a mesh-backed component body (`SourceBodySpec::component`, E14/M4) the datum is the
/// component's CAD bbox instead: x/y from its min corner and z DOWNWARD from its MAX z
/// (heat_region.hpp partitionBodyRegions `componentDatum`). A component has no single mating
/// plane; for one ABOVE the plate, z = 0 is therefore the face farthest from the plate.
/// Membership still intersects the component's actual voxel outline.
struct HeatRegionSpec {
  std::string id;
  double x{0};      ///< body-local min-corner x, m.
  double y{0};      ///< body-local min-corner y, m.
  /// Depth, m, measured downward from the body's top datum: below the mating plane for a box
  /// body (0 = at the plate interface); below the CAD bbox max z for a component body.
  double z{0};
  double w{0};      ///< x extent, m.
  double d{0};      ///< y extent, m.
  double h{0};      ///< z extent, m.
  double power{0};  ///< W, uniform over the region's cells.
};

struct HeatSourceRect {
  double x{0};      ///< min-corner x from mesh bbox min, m.
  double y{0};      ///< min-corner y, m.
  double w{0};      ///< width (x extent), m.
  double d{0};      ///< depth (y extent), m.
  double power{0};  ///< W, spread uniformly over the rectangle.
  std::optional<std::string> label;
  /// E5/α: effective die→plate contact resistance R″ above this source (lumped TIM(s)+IHS
  /// stack), K·mm²/W (D-E5-2). Decoration-only — never feeds back into the solve (D-E5-1).
  /// Absent ⇒ no contactSources entry; results stay byte-identical. Declared WITH a
  /// default member initializer so the positional brace-init literals (presets.cpp etc.)
  /// stay valid under -Wmissing-field-initializers.
  std::optional<double> contactResistance{};
  /// E7γ (D-E7-11): optional single-stage TEC on this source. Unlike contactResistance, a TEC
  /// CHANGES the solve (applies Qh instead of power, die junction at Tc below the base). Absent
  /// ⇒ direct load, byte-identical. Declared AFTER contactResistance — brace-init arity-stable.
  std::optional<TecStageSpec> tec{};
  /// E8/α (D-E8-3): split-TIM contact for a MESHED-IHS source, K·mm²/W (canonical-absent-at-0).
  /// Meaningful ONLY for a source fully inside an active ihsBlock: tim1R is charged at die flux,
  /// tim2R at the post-spread flux (D-E8-4). Setting either without an active slab or on an
  /// off-slab source ⇒ IHS_TIM_SPLIT_IGNORED and both ignored; contactResistance on an on-slab
  /// source is likewise ignored (the two representations never mix). Declared AFTER tec with `{}`
  /// default member initializers — the E5α arity-stability rule for positional brace-init literals.
  std::optional<double> tim1R{};
  std::optional<double> tim2R{};
  /// E14 (D-E14-5/6): the face this load enters through. ABSENT ⇒ the shipped behaviour exactly —
  /// `findLoadedCells` on the plate underside — so every pre-E14 design is byte-identical, and an
  /// explicit `NegZ` is required to behave identically to absent (D-E14-10). Loads on DIFFERENT
  /// faces compose in ONE solve (D-E14-2 plural requirement: RAM cooled from above, loaded from the
  /// sides). Declared AFTER tim2R with a `{}` default — the E5α arity-stability rule.
  std::optional<LoadFaceDir> face{};
};

struct LoadMap {
  std::vector<HeatSourceRect> sources;
};

struct PlateMaterial {
  std::string name;
  double k{0};  ///< W/(m·K).
  /// E9/α (D-E9-6): optional solid density (kg/m³) and specific heat (J/(kg·K)), 300 K
  /// reference values — together they make the material transient-capable (ρcp = density·cp
  /// feeds the D-E9-3 mass term). Declared AFTER k with `{}` defaults — the E5α
  /// arity-stability rule for positional brace-init literals. Absent ⇒ steady-only material,
  /// byte-identical everywhere (canonical JSON: absent key ⇔ nullopt).
  std::optional<double> density{};
  std::optional<double> cp{};
};

/// FloodedPool (design v5, E4): flooded pool-boiling evaporator — schema-accepted since
/// E4/P1; the SOLVER branch lands in E4/P2 (simulatePlate rejects it until then).
/// Bath (E7α, D-E7-1): the bath family (LN2 pot / dry-ice bath) — liquid poured INSIDE a sealed
/// interior cavity (wetted set = the enclosed VOID_INTERNAL, collected internalChannels-style,
/// NOT allExceptBase — D-E7-18). Pool state comes from a runtime-only BathSpec.
enum class WettedMode : uint8_t { InternalChannels, AllExceptBase, FloodedPool, Bath };

/// SWITCH, not a ternary (E4/P1): a ternary silently mis-serialized any third enum value as
/// "allExceptBase" — round-trip corruption that parses cleanly. Pinned by the v5 round-trip
/// byte test.
inline constexpr const char* toString(WettedMode m) {
  switch (m) {
    case WettedMode::InternalChannels: return "internalChannels";
    case WettedMode::AllExceptBase: return "allExceptBase";
    case WettedMode::FloodedPool: return "floodedPool";
    case WettedMode::Bath: return "bath";
  }
  return "internalChannels";
}

// ---- E1 channel spec (declared before PlateSimInput which carries it) ----

/// User-designated port region, plate-local meters. Doubles as a flood-fill seal.
/// TS tagged union on 'shape'.
struct PortBox {
  std::array<double, 3> min{};
  std::array<double, 3> max{};
};
struct PortSphere {
  std::array<double, 3> center{};
  double radius{0};
};
using PortRegion = std::variant<PortBox, PortSphere>;

// ---- E7α bath family (declared before PlateSimInput which carries it) ----

/// Bath family discriminant (D-E7-1) — the PHYSICS closure, not the fluid. Mirror of the web
/// BathFamily string union.
enum class BathFamily : uint8_t { NucleatePool, NaturalConvection };

inline constexpr const char* toString(BathFamily f) {
  switch (f) {
    case BathFamily::NucleatePool: return "nucleatePool";
    case BathFamily::NaturalConvection: return "naturalConvection";
  }
  return "nucleatePool";
}

/// E7ε (D-E7-22) vapor-loop discriminant. Absent (std::nullopt) ⇒ Open — byte-identical to the
/// pre-ε bath goldens, which never author the key. Closed is valid only with NucleatePool.
enum class BathLoop : uint8_t { Open, Closed };

inline constexpr const char* toString(BathLoop l) {
  switch (l) {
    case BathLoop::Open: return "open";
    case BathLoop::Closed: return "closed";
  }
  return "open";
}

/// Poured coolant amount (D-E7-3a). The web is a DISCRIMINATED union { volumeM3 } | { massKg };
/// the native mirror keeps two optionals for brace-init simplicity and PINS the rule at the
/// solver: volumeM3 wins when both present (BATH_POURED_AMBIGUOUS info); neither ⇒ BATH_EMPTY.
struct BathPoured {
  std::optional<double> volumeM3;
  std::optional<double> massKg;
};

/// Bath pool conditions (E7α, D-E7-1/D-E7-3a/D-E7-18). RUNTIME-ONLY — never a design-file
/// section (mirror of the web BathSpec). `family` selects the per-face closure; `pressure` is
/// meaningful for NucleatePool (open-pot pressure, absent ⇒ 101325) and `bathTemp` for
/// NaturalConvection (fixed bath bulk temperature, absent ⇒ 194.7). `seal` is a logical
/// top-seal over the pot rim so the interior classifies VOID_INTERNAL (a classification device,
/// not a physical lid).
struct BathSpec {
  BathFamily family{BathFamily::NucleatePool};
  std::string fluid;
  std::optional<BathLoop> loop;     ///< E7ε vapor loop (D-E7-22). Absent ⇒ Open (byte-identical).
  std::optional<double> pressure;   ///< NucleatePool open-pot pressure, Pa. Absent ⇒ 101325.
  std::optional<double> bathTemp;   ///< NaturalConvection bath temperature, K. Absent ⇒ 194.7.
  BathPoured poured;
  PortRegion seal{PortBox{}};
};

/// Bath solve readouts (E7α, D-E7-7). Present IFF a bath solve produced a result (post-assigned,
/// the channels/flooded presence rule — early-error bath paths set nothing here). Declared field
/// order is for the mirror + readability only (the golden canonicalizer sorts keys). LN2-only,
/// dry-ice-only, and non-finite-guarded scalars are OPTIONAL and set only when finite (D-E7-21).
struct BathResult {
  BathFamily family{BathFamily::NucleatePool};
  double levelFraction{0};   ///< Fraction of the interior-cavity z-extent, 0..1.
  double levelHeightM{0};    ///< The same level as a height above the solid z-min, m.
  double submergedArea{0};   ///< Submerged interior wetted area at the solved level, m².
  double poolDuty{0};        ///< Polished pool duty at the converged field, W.
  std::optional<double> boiloffKgS;        ///< LN2 boil-off, kg/s (nucleatePool only).
  std::optional<double> boiloffLh;         ///< LN2 boil-off, L/h (nucleatePool only).
  std::optional<double> timeToDryS;        ///< Quasi-static time-to-dry, s (finite-guarded).
  std::optional<double> chfRatio;          ///< Peak pool flux / Zuber CHF (finite-guarded).
  std::optional<double> Tbath;             ///< Bath bulk temperature, K (naturalConvection).
  std::optional<double> peakWallSuperheat; ///< Peak wall superheat, K (nucleatePool).
};

enum class BoilingCorrelation : uint8_t { GungorWinterton, Kandlikar };

inline constexpr const char* toString(BoilingCorrelation c) {
  return c == BoilingCorrelation::GungorWinterton ? "gungorWinterton" : "kandlikar";
}

/// E7β single-phase discriminant on ChannelFlowSpec (D-E7-8). Absent ⇒ TwoPhase EXACTLY (the two
/// plate-e1-* goldens stay byte-identical). Supercritical (E7ζ, D-E7-25 — EXPERIMENTAL) is the
/// sCO2 Jackson march; requires operating P > Pcrit (else SC_SUBCRITICAL_PRESSURE REFUSES).
/// Mirror of the web `ChannelPhase`.
enum class ChannelPhase : uint8_t { TwoPhase, SinglePhase, Supercritical };

inline constexpr const char* toString(ChannelPhase p) {
  // EXHAUSTIVE switch, no default (review contracts#7): a future 4th ChannelPhase fails to compile
  // here (-Werror=switch) instead of silently serializing as "supercritical" (the old catch-all
  // ternary's final arm), matching the no-default dispatch guard in simulate.cpp.
  switch (p) {
    case ChannelPhase::TwoPhase:
      return "twoPhase";
    case ChannelPhase::SinglePhase:
      return "singlePhase";
    case ChannelPhase::Supercritical:
      return "supercritical";
  }
  return "twoPhase";  // unreachable (switch is exhaustive); a ChannelPhase absent ⇒ TwoPhase anyway.
}

/// Present ⇒ the E1 per-channel march replaces the uniform coolant BC.
struct ChannelFlowSpec {
  std::string refrigerant;   ///< CoolProp name.
  double mdotTotal{0};       ///< kg/s into the plate.
  double inletPressure{0};   ///< Pa.
  double inletEnthalpy{0};   ///< J/kg.
  /// Optional inlet quality 0–1. When present the WORKER-equivalent layer overwrites
  /// inletEnthalpy with hF + x·hfg from the built saturation table at inletPressure (callers
  /// pass inletEnthalpy = 0 alongside it). The native shell mirrors this resolution rule.
  std::optional<double> inletQuality;
  PortRegion inlet{PortBox{}};
  PortRegion outlet{PortBox{}};
  std::optional<BoilingCorrelation> correlation;   ///< Absent ⇒ gungorWinterton.
  std::optional<int> maxOuterIterations;           ///< Absent ⇒ 12 (30 for strict TEC/transient water); clamped to [2, 30].
  /// E7β (D-E7-8). Absent ⇒ TwoPhase EXACTLY (byte-identical two-phase path); SinglePhase selects
  /// the sensible-enthalpy waterblock march.
  std::optional<ChannelPhase> phase;
  /// E7β single-phase drive input, K (D-E7-8) — the subcooled inlet temperature. inletEnthalpy
  /// STAYS carried (single-phase callers author inletEnthalpy = 0 and the worker-equivalent layer
  /// resolves it to h(inletTemperature, inletPressure) off the built LiquidPropTable).
  std::optional<double> inletTemperature;
};

/// Level-from-charge inverse inputs (E4/P3 M2). Present iff the compressor carries a
/// commanded charge AND the cycle result supplies the external inventory; absent ⇒ M1
/// user-set level. Runtime-only (mirror of the web FloodedPoolSpec.chargeInverse).
struct FloodedChargeInverse {
  double commandedKg{0};          ///< Commanded total system charge, kg.
  double externalInventoryKg{0};  ///< Σ ChargeItem.mass over segments ≠ 'evaporator', kg.
  double mdotTotal{0};            ///< Loop mass flow, kg/s (Zivi characteristic quality).
};

/// Level-from-charge solve readouts (E4/P3 M2) — the pinned result contract for the
/// quasi-static duty↔void↔level↔h outer loop (mirror of the web FloodedChargeResult).
struct FloodedChargeResult {
  double levelFraction{0};   ///< Solved liquid level, fraction of the solid z-extent 0..1.
  double levelHeightM{0};    ///< The same level as a height above the solid z-min, m.
  double swellFraction{0};   ///< Void (swell) fraction of the liquid column, 0..1.
  double liquidMassKg{0};    ///< Liquid inventory below the level, kg.
  double vaporMassKg{0};     ///< Vapor-space inventory above the level, kg.
  /// Peak pool flux / EFFECTIVE CHF at the converged state — i.e. the FLOODED_CHF_MARGIN ratio.
  /// Under E12 the denominator is the jet-multiplied ceiling inside the jet footprint and the
  /// plain Zuber value outside it; with no jet spec it is Zuber CHF exactly, as before. This is a
  /// SERIALIZED M2 output, and it is the second carrier of the effective ratio alongside the
  /// (never-serialized) SolveForFloodedChf stash — review B-4/MINOR-4.
  double chfRatio{0};
  int outerIterations{0};    ///< Outer quasi-static iterations consumed (cap 6).
  bool converged{true};      ///< False ⇒ FLOODED_LEVEL_NOT_CONVERGED, best iterate.
};

/// E12 (D-E12-1): the jet-impingement target region — a rect on the plate in plate-local
/// METERS (mesh-bbox-min origin), the SAME convention as HeatSourceRect / IhsBlockSpec. Carried
/// as a nested member rather than flattened onto FloodedJetSpec so `d` (rect depth) can never be
/// confused with the nozzle diameter.
struct FloodedJetTarget {
  double x{0};  ///< min-corner x, m (plate-local).
  double y{0};  ///< min-corner y, m.
  double w{0};  ///< width (x extent), m.
  double d{0};  ///< depth (y extent), m.
};

/// Structural upper bound for an authored flooded-jet count. This is the shared signed 32-bit
/// input domain and is deliberately distinct from the correlation database ceiling (36), above
/// which valid arrays merely receive a transfer warning. Web twin: FLOODED_JET_COUNT_MAX.
inline constexpr int FLOODED_JET_COUNT_MAX = 2'147'483'647;

/// E12δ (#60 AC-3). The published CLOSED contract range for FloodedJetSpec::circulationRatio,
/// named once so the four sites that enforce it cannot drift apart: the design readers, the
/// coupled resolver (coupled.cpp resolveJetFromCycle), and the plate module's reason classifier
/// (jetChf.cpp — JetChfReason::CirculationRatioOutOfRange). Closed on both ends: 1 and 10 are
/// VALID. Web twins: FLOODED_JET_CIRCULATION_RATIO_MIN / _MAX (src/engine/types.ts).
inline constexpr double FLOODED_JET_CIRCULATION_RATIO_MIN = 1.0;
inline constexpr double FLOODED_JET_CIRCULATION_RATIO_MAX = 10.0;

/// E12 (D-E12-1..6) OPT-IN jet-impingement effective-CHF spec on the flooded pool. Present ⇒ the
/// flooded post-solve peak walk divides the local face flux by a CLAMPED multiplier inside the
/// target footprint (M_face·qCHF inside, qCHF outside) — the CHF CEILING moves, the Cooper
/// closure does NOT. Absent ⇒ byte-identical to the pre-E12 flooded path (the byte-frozen
/// guarantee, D-E12-3). Mirror of the web FloodedJetSpec in src/engine/types.ts.
///
/// AUTHORED, since E12β, from the design file — the B-3 "no authoring surface anywhere" note this
/// comment used to carry is superseded. The design-file key is `plate.jet` (a block of jets,
/// nozzleDiameter, pitch, standoff, target{x,y,w,d}, the drive — nozzleVelocity XOR volumetricFlow
/// XOR fromCycle, three-way since E12γ R7 — the optional circulationRatio that rides the from-cycle
/// drive, and the optional chfMultiplier: the canonical input dump's key order). It is an APP-OWNED
/// plate-section key, like `plate.transient` and `plate.meshImport`: DesignFile::PlateView does not
/// model it and DesignFile::open() reads the plate object const, so it survives parse → save
/// untouched. Its producers:
///   - native authoring: the Plate-Lab jet group (cryostudio ui/platelab/controls_panel.cpp) over
///     cryo::app::PlateJetUI, serialized by cryo::app::plateSectionToOjson and lowered onto this
///     type by AppState::effectiveFloodedSpec(); the from-cycle drive is offered there only while
///     the pool source is cycle-linked (R7), which is the one routing that resolves it;
///   - native CLI/standalone: cryo::plate::lowerDesign's carryJetSpec, reading the same block, so
///     a saved jet design solves identically on both paths;
///   - the shipped `thermetery-2hp-404a-14900k-jet` design preset (cryo::app::plateDesignPresets);
///   - the engine API and the golden-fixture readers, as before.
/// Absent block ⇒ absent spec ⇒ the byte-identical pre-E12 flooded path, unchanged.
///
/// Drive is `nozzleVelocity` XOR `volumetricFlow` XOR `fromCycle` (E12γ) — the array total; the
/// per-jet exit velocity is Q/(N·π·d²/4). Supplying two of the three, or none, is a spec error
/// that DROPS the credit rather than guessing — the clamp-and-warn rule of record (D-E12-5).
struct FloodedJetSpec {
  int jets{1};                 ///< Integer jet count N in [1, FLOODED_JET_COUNT_MAX].
  double nozzleDiameter{0};    ///< Nozzle exit diameter d, m.
  std::optional<double> nozzleVelocity;  ///< Nozzle-exit velocity Un, m/s. XOR the other drives.
  std::optional<double> volumetricFlow;  ///< ARRAY-TOTAL volumetric flow, m³/s. XOR the others.
  /// E12γ (R1) THE THIRD DRIVE. True ⇒ the array-total volumetric flow is not authored at all: it
  /// is RESOLVED FROM THE SOLVED COLD LOOP, in the COUPLED layer, before the plate solve ever sees
  /// this spec —
  ///
  ///     volumetricFlow = mdot_cycle · (1 − x_in) · circulationRatio / ρf(P_pool)
  ///
  /// with mdot_cycle the solved cycle mass flow (LoopResult::massFlow) and x_in the
  /// EVAPORATOR-INLET (post-expansion) vapour quality (LoopResult::statePoints, id "4"). The
  /// (1 − x_in) factor is the recorded modeling choice — LIQUID-ONLY CREDIT: flash gas does not
  /// pass through liquid nozzles, so only the liquid fraction of the circulated mass is credited
  /// as jet flow. It is conservative in the ceiling's direction.
  ///
  /// LAYERING (R1): the plate lib NEVER learns about cycles. The coupled carryJetSpec sites
  /// REWRITE this drive into a concrete `volumetricFlow` and clear `fromCycle`, so everything
  /// downstream of resolution is the ordinary flow-driven path (R3: no new envelope machinery).
  /// A spec that reaches jetChfMultiplier with `fromCycle` still set was not successfully
  /// resolved — because the run had no usable cycle state, or because the coupled resolver refused
  /// an invalid public-API input — and is a HARD-DROP
  /// (JetChfReason::FromCycleUnresolved), never a silent guess at a flow.
  bool fromCycle{false};
  /// E12γ (R1) recirculation multiplier on the resolved flow, dimensionless. Absent ⇒ 1.0, the
  /// CONSERVATIVE FLOOR (a direct-fed jet passes the cycle's own liquid throughput exactly once).
  /// Recirculating flooded systems run a pump loop at several times the evaporated flow, and this
  /// is the labeled escape hatch for them. Valid range [1, 10]; outside it is MALFORMED at parse
  /// in every reader — never clamped, because a CR the user did not mean is a wrong flow, not an
  /// out-of-envelope one. Meaningful ONLY with `fromCycle`; the two authored drives carry their
  /// own array total already. The three design-file readers reject invalid values at parse. The
  /// coupled resolver independently enforces the same closed range as a public-API invariant: an
  /// invalid value produces no flow and no successful JET_FLOW_FROM_CYCLE disclosure, leaving the
  /// authored drive for the plate-side hard drop.
  ///
  /// E12δ (#60 AC-3): that hard drop NAMES THE CAUSE — JetChfReason::CirculationRatioOutOfRange,
  /// not the generic FromCycleUnresolved umbrella, which keeps its other causes (no solved loop,
  /// no SatTable, an unclassifiable evaporator-inlet flash). The plate library reads CR for THAT
  /// classification only: it never derives a flow from it, never lets it reach the correlation,
  /// and never consults a cycle to make the call — it checks this field against the domain this
  /// comment publishes, which is ordinary spec well-formedness. The range is named once, as
  /// FLOODED_JET_CIRCULATION_RATIO_MIN / _MAX above.
  std::optional<double> circulationRatio;
  double pitch{0};             ///< Centre-to-centre jet pitch, m (square array cell).
  double standoff{0};          ///< Nozzle-exit-to-plate standoff H, m.
  FloodedJetTarget target;     ///< Footprint the credit applies inside (plate-local, m).
  /// D-E12-6 LABELED escape hatch: an explicit user multiplier that BYPASSES the correlation
  /// (and every envelope test on the correlation inputs) but NOT the structural jet-count, target,
  /// drive-XOR, or from-cycle circulation-ratio contracts. It keeps the SAME cap and the same
  /// jetChfApplied labeling. Mutually exclusive with the correlation path by precedence — when
  /// present the correlation is never evaluated. Absent ⇒ the correlation path.
  std::optional<double> chfMultiplier;
};

/// floodedPool pool conditions (E4/P2). RUNTIME-ONLY — never a design-file section; the
/// app/lowering layers assemble it from the channels source keys (mirror of the web
/// FloodedPoolSpec in src/engine/types.ts).
struct FloodedPoolSpec {
  std::string refrigerant;  ///< CoolProp fluid name of the pool refrigerant.
  double pressure{0};       ///< Pool (evaporating) pressure, Pa.
  std::optional<FloodedChargeInverse> chargeInverse;  ///< E4/P3 M2; absent ⇒ M1.
  /// E12 (D-E12-3): OPT-IN jet-impingement effective-CHF spec. Present ⇒ the flooded post-solve
  /// peak walk divides the local face flux by a clamped multiplier inside the target footprint.
  /// Declared AFTER chargeInverse with an `{}` default — the E5α arity-stability rule for
  /// positional brace-init literals. Absent ⇒ BYTE-IDENTICAL to the pre-E12 flooded path.
  std::optional<FloodedJetSpec> jet{};
};

/// E5γ (D-E5-6) solve-for-power designation. `label` must match exactly one HeatSourceRect.
struct SolveForSpec {
  std::string label;
  double maxJunctionTemp{0};  ///< Junction-temperature limit, K.
};

/// v0.7 cross-solve warm start (see `PlateSimInput.warmStart`). `T` is a FULL-GRID temperature field
/// indexed exactly like `PlateSimResult.T` / `ConductionSolution.T` (length nx·ny·nz, NaN allowed at
/// void cells — non-finite entries fall back to the cold guess per cell).
///
/// APPROXIMATE BY DESIGN: the coupled orchestrator's source is `PlateSimResult.T`, which is
/// std::vector<float> (the published-rounding contract, the web's Float32Array), widened back to f64
/// here. The warm start is therefore a rounded copy of the previous field, and it is used ONLY as a
/// starting guess — no result is derived from it. Mirror of the web PlateWarmStart (types.ts).
struct PlateWarmStart {
  std::vector<double> T;  ///< Full-grid temperature field, K (length nx·ny·nz).
};

/// E8/α (D-E8-1) procedural IHS/lid slab. Footprint {x,y,w,d} in METERS, plate-local (mesh-bbox-min
/// origin) — the SAME convention as HeatSourceRect. thicknessMm is the ONE mm-suffixed field,
/// converted once at the boundary (t = thicknessMm * 1e-3). After voxelization the grid extends
/// DOWNWARD by ceil(t/dx) layers (origin.z shifts) and slab voxels are marked solid under the
/// footprint. Allowed ONLY with internalChannels / bath (D-E8-2). Absent ⇒ byte-identical.
struct IhsBlockSpec {
  double x{0};            ///< footprint min-corner x, m (plate-local).
  double y{0};            ///< footprint min-corner y, m.
  double w{0};            ///< footprint width (x extent), m.
  double d{0};            ///< footprint depth (y extent), m.
  double thicknessMm{0};  ///< slab thickness, MILLIMETERS (t = thicknessMm * 1e-3 at the boundary).
};

/// E13/P0 (D-E13-1): a 3-D heat-source body hung from the plate's underside. Footprint {x,y,w,d}
/// in METERS, plate-local (mesh-bbox-min origin — the HeatSourceRect convention); h is the body
/// height in METERS, extending DOWNWARD from the mating plane (P0: the plate's bottom bbox plane,
/// D-E13-2). `power` (W) is spread uniformly over the body volume (q‴ = P/V) and enters the solve
/// as per-cell Neumann power — the same RHS path a rect uses. P0 bodies inherit the plate
/// material (the E8 IHS rule); `material`, `matesTo` (body stacks) and an explicit `z` are P1.
/// Absent/empty ⇒ byte-identical.
struct SourceBodySpec {
  std::string id;
  double x{0};      ///< footprint min-corner x, m (plate-local).
  double y{0};      ///< footprint min-corner y, m.
  double w{0};      ///< footprint width (x extent), m.
  double d{0};      ///< footprint depth (y extent), m.
  double h{0};      ///< body height, m (downward from the mating plane).
  double power{0};  ///< W, uniform volumetric generation over the body.
  /// E13/P1 (D-E13-7): per-body material (Si die, Cu IHS…). Absent ⇒ inherits the plate
  /// material (the P0 rule, byte-identical to P0). Present ⇒ the per-face operator with
  /// dx·harmonic(k) across every face the body shares with different-k cells. Declared with a
  /// `{}` default (the E5α arity-stability rule for positional brace-init literals).
  std::optional<PlateMaterial> material{};
  /// E14 (D-E14-3/4): sub-volumes of this body with their own wattage. EMPTY ⇒ the shipped uniform
  /// scatter expression, division and push order (`simulate_prep.hpp:827`) ⇒ byte-identical.
  /// Unclaimed cells share the body's remaining power. Declared AFTER material{} (E5α).
  std::vector<HeatRegionSpec> regions{};
  /// E14 (D-E14-12): index into the imported assembly's `splitComponents` output, naming the
  /// component whose voxels ARE this body (an outline-fidelity GPU package). Absent ⇒ the shipped
  /// axis-aligned box from x/y/w/d/h. Component order is pinned deterministic (`stl.hpp:56-66`),
  /// the same index space `MeshImportSettings::hiddenBodies` already persists.
  std::optional<int> component{};
};

/// E13/P0 (D-E13-4): contact interface between a body and what it mates to. `resistance` is R″ in
/// K·mm²/W (the contactResistance unit) — the die-height-variance model: a per-body TIM gap. P0
/// applies it POST-solve at the body's mating plane (decoration, the E5/E8 pattern); P1 puts it in
/// the matrix as a face conductance. `b` is "plate" in P0.
struct InterfaceSpec {
  std::string a;           ///< body id.
  std::string b{"plate"};  ///< body id or "plate" (P0/P1: "plate" only).
  double resistance{0};    ///< K·mm²/W — the contact term (or the whole R″ when no TIM layer).
  /// E13/P1 (D-E13-4): optional TIM layer composed the E5 way (contactLayerResistance:
  /// t/k·1e3 K·mm²/W) and ADDED to `resistance`: R″_eff = resistance + timThicknessMm/timK·1e3.
  /// Both must be present (finite, > 0) to count; either alone is ignored with a warning.
  std::optional<double> timThicknessMm{};
  std::optional<double> timK{};  ///< W/(m·K).
};

struct PlateSimInput {
  std::optional<DiscretizationSpec> discretization;
  TriangleMesh mesh;
  double voxelSize{0};  ///< Voxel edge length, m (uniform).
  PlateMaterial material;
  double hCoolant{0};   ///< W/(m²·K).
  double Tcoolant{0};   ///< K (evaporating Tsat, or manual).
  WettedMode wettedMode{WettedMode::InternalChannels};
  /// floodedPool only (design v5): liquid level as a FRACTION of the solid z-extent (0..1).
  /// Ignored by the other modes; solver consumption lands in E4/P2.
  std::optional<double> floodLevel;
  /// floodedPool only (design v5 amendment, E4/P2): vapor-side Robin h at Tsat above the
  /// level, W/(m²·K). 0 (and absent) = adiabatic — those faces get no Robin entry. The
  /// design file's canonical form of 0 is an ABSENT key (mirror of src/engine/types.ts).
  std::optional<double> floodVaporH;
  /// floodedPool only (E4/P2): pool fluid + pressure. Runtime-only, never serialized.
  std::optional<FloodedPoolSpec> flooded;
  LoadMap load;
  std::optional<double> hAmbient;  ///< W/(m²·K); absent ⇒ adiabatic exterior.
  std::optional<double> Tambient;  ///< K.
  std::optional<int> maxIterations;   ///< Absent ⇒ 5000.
  std::optional<double> tolerance;    ///< Relative residual; absent ⇒ 1e-6.
  /// D-V4-2 total grid-cell cap. Absent ⇒ no total cap below MAX_STRUCTURAL_CELLS (E19 no-cap; the
  /// frozen web engine keeps its 2,500,000 default). An explicit value is the cap, enforced as the
  /// web engine enforces it; a value above MAX_STRUCTURAL_CELLS (2^31−1) is refused
  /// (GRID_CAP_UNSUPPORTED). Persists as an additive optional plate-section design key. Mirror of
  /// src/engine/types.ts PlateSimInput.maxTotalCells.
  std::optional<int64_t> maxTotalCells;
  /// D-V4-7 solid-cell cap. Absent ⇒ no solid cap below MAX_STRUCTURAL_CELLS (E19 no-cap; the web
  /// keeps its 600,000 default). An explicit value is the solver's solid-unknown cap, enforced as
  /// the web engine enforces it; a value above MAX_STRUCTURAL_CELLS (2^31−1) is refused
  /// (GRID_CAP_UNSUPPORTED, same guard as maxTotalCells). Persists as an additive optional
  /// plate-section design key. Mirror of PlateSimInput.maxSolidCells.
  std::optional<int64_t> maxSolidCells;
  /// E19 no-cap: the host memory one run may use, bytes, set by the app from the machine
  /// (cryo/app/host_memory.hpp). RUNTIME-ONLY, never serialized; absent means no memory admission.
  std::optional<std::uint64_t> hostMemoryBudgetBytes;
  /// E1: absent ⇒ E0 behavior byte-identical.
  std::optional<ChannelFlowSpec> channels;
  /// E7α bath family (LN2 pot / dry-ice bath). Present ⇒ the wettedMode Bath interior-cavity
  /// pool solve runs; hCoolant/Tcoolant are unused. RUNTIME-ONLY — never serialized. Absent ⇒
  /// byte-identical.
  std::optional<BathSpec> bath;
  /// E5γ (D-E5-6): inverse solve-for-power under a junction-temperature limit. Present ⇒ the
  /// returned result is the FORWARD SOLVE AT THE FOUND ALLOWABLE POWER of the designated
  /// source; zero/multiple label matches ⇒ SOLVEFOR_BAD_SOURCE + forward at input powers.
  /// Absent contactResistance on the designated source ⇒ R″ = 0 (a base-temperature limit).
  /// RUNTIME-ONLY — never serialized. Absent ⇒ byte-identical.
  std::optional<SolveForSpec> solveFor;
  /// E8/α (D-E8-1): optional meshed-IHS slab. Present ⇒ the grid is augmented downward by a fused
  /// copper slab under the footprint (origin.z shifts), on-slab sources land on the slab underside
  /// and get the split-TIM decoration (D-E8-4). Supported in EVERY wetted mode (D-E8γ-3 lifted the
  /// D-E8-2 base-wetting restriction): the slab and mounting annulus are adiabatic load-face-region
  /// faces (collectBoundaryFaces baseLayers, D-E8γ-1). A design-file plate-section field (D-E8-8),
  /// not raw-adoption. Absent ⇒ byte-identical.
  std::optional<IhsBlockSpec> ihsBlock;
  /// E13/P0 (D-E13-1/4): 3-D source bodies + their contact interfaces. PERSISTED plate-section
  /// fields (`plate.sourceBodies[]`, `plate.interfaces[]`, D-E13-9). Empty ⇒ byte-identical (no
  /// grid augmentation, no result block). P0 supports the E0 uniform-h base only (internalChannels /
  /// allExceptBase without channels, TEC, solve-for, an IHS slab, flooded or bath) — anything else
  /// refuses with SOURCE_BODY_MODE_UNSUPPORTED rather than silently dropping heat (D-E13-3).
  std::vector<SourceBodySpec> sourceBodies;
  std::vector<InterfaceSpec> interfaces;
  /// v0.7 (coupled probe-efficiency change set): CROSS-SOLVE warm start — a full-grid temperature
  /// field from a PREVIOUS solve of the SAME geometry, used only as an initial guess. RUNTIME-ONLY —
  /// assembled by the solve-for orchestrators between their candidate solves (the coupled module
  /// since v0.7, for its flooded candidates; the plate-local controller in simulate.cpp since R2 /
  /// native-0.1.4, for its NON-POOL probes only — pool probes stay cold because that controller's
  /// pure width() bisection lacks the Tj-resolution exit the coupled module uses to absorb
  /// warm-start-induced closure noise; see simulate.cpp's scoping note); never serialized into the
  /// design file (canonicalPlateInputJson is an explicit allowlist and does not write it), never
  /// authored by a user. Absent ⇒ byte-identical (the flooded goldens are frozen against this).
  ///
  /// Consumed by TWO branches of the forward dispatcher — everywhere else it is ignored:
  ///   * the floodedPool solver (libs/plate/src/flooded.cpp): seeds the first ladder conduction
  ///     solve and, in place of the uniform-flux bootstrap EVALUATION, bootstraps the Picard wall
  ///     field by sampling the field at the wetted faces;
  ///   * the E0 uniform-h branch (simulate.cpp, R2): threads the field into
  ///     ConductionProblem::initialT so consecutive solve-for probes stop restarting the CG from
  ///     the constant-field guess.
  /// A field whose length does not match the voxel grid total is IGNORED (the cheap, explicit
  /// guard against a geometry mismatch); convergence tests are untouched either way, so the warm
  /// start can only change how many evaluations the fixed point costs — never whether the
  /// accepted iterate satisfies the tolerances.
  std::optional<PlateWarmStart> warmStart;
  /// E14/M4 runtime geometry, indexed by the imported assembly's stable split-component index.
  /// Null entries mean missing/hidden components. The mesh above contains only the visible
  /// untagged plate components; each resolved source mesh uses the SAME world coordinates.
  /// Never serialized: only SourceBodySpec::component is persisted.
  std::vector<std::optional<TriangleMesh>> sourceBodyComponents{};
};

struct VoxelGridInfo {
  int nx{0};
  int ny{0};
  int nz{0};
  double dx{0};  ///< Voxel size, m.
  std::array<double, 3> origin{};  ///< World position of voxel (0,0,0) min corner, m.
};

// ---- E1 channel results (declared before PlateSimResult which carries them) ----

/// E18 spec 2D (D-E18-6): a single-phase channel's pressure drop by part, Pa, as the native march
/// charges them (singlePhase/march.hpp). friction ≥ 0 (apparent, developing + fully developed),
/// ports ≥ 0 (plenum entrance and exit), acceleration signed (mid-flux). Native only.
struct ChannelDpParts {
  double friction{0};      ///< Pa.
  double ports{0};         ///< Pa.
  double acceleration{0};  ///< Pa.
};

struct ChannelResult {
  int id{0};  ///< 0-based, deterministic (first-encounter order in the linear voxel scan).
  int cellCount{0};
  double length{0};  ///< Geodesic inlet→outlet, m.
  double volume{0};  ///< m³.
  double avgHydraulicDiameter{0};  ///< m.
  double mdot{0};    ///< kg/s.
  double dP{0};      ///< Pa.
  std::optional<double> exitQuality;  ///< nullopt when superheated at exit (TS null).
  double exitSuperheat{0};  ///< K; 0 while two-phase at exit.
  bool dryout{false};
  std::optional<double> dryoutS;  ///< Onset position, m; nullopt when none (TS null).
  /// Continuous margin to the dryout threshold (positive = margin remaining), K-equivalent.
  /// Flag-parity gates key off this margin (|marginK| < marginEscapeK escape), not the bool.
  double dryoutMarginK{0};
  double hMean{0};   ///< Area-weighted mean h over wetted faces, W/(m²·K).
  double charge{0};  ///< kg (Zivi mean density per bin).
  // Per-bin profiles, sized to THIS channel's bin count (self-describing).
  std::vector<double> s;    ///< m.
  std::vector<double> h;    ///< W/(m²·K).
  std::vector<double> x;    ///< Quality (clamped for regime tests).
  std::vector<double> P;    ///< Pa.
  std::vector<double> Tf;   ///< K, local fluid temperature.
  std::vector<double> qpp;  ///< W/m², wall heat flux.
  /// E7β (D-E7-10). Present (SinglePhase) ⇒ this channel ran the sensible march. Absent ⇒
  /// two-phase (byte-identical). Post-assigned (the presence rule).
  std::optional<ChannelPhase> phase;
  /// E18 spec 2D (D-E18-6; [F] ruling 30(c)): the split of `dP`. Present IFF this channel ran the
  /// native single-phase march, the pressure floor did not act on it and its drop was not clamped
  /// at zero, so wherever it is present friction + ports + acceleration = dP (to rounding). A
  /// floored channel carries the existing CHANNEL_MARCH_PRESSURE_FLOOR warning and no split.
  /// Absent on every two-phase and supercritical channel (byte-identical). Post-assigned (the
  /// presence rule). Native only (no web mirror).
  std::optional<ChannelDpParts> dPParts;
};

struct PlateChannelsResult {
  std::vector<ChannelResult> channels;
  int nBins{0};       ///< Largest per-channel bin count.
  double totalDP{0};  ///< Common inlet→outlet ΔP, Pa.
  double mixedExitEnthalpy{0};   ///< J/kg.
  double mixedExitSuperheat{0};  ///< K.
  double duty{0};     ///< Heat into the refrigerant at convergence, W.
  int outerIterations{0};
  bool converged{false};
  std::vector<int32_t> channelId;  ///< Per-voxel channel id, −1 = not fed. Indexing = solid.
  std::vector<int16_t> sBin;       ///< Per-voxel s-bin index, −1 = n/a.
  /// E7β (D-E7-10). Present (SinglePhase) ⇒ the single-phase waterblock path ran. Absent ⇒
  /// two-phase (byte-identical). Post-assigned (the presence rule).
  std::optional<ChannelPhase> phase;
  /// E7β mixed exit TEMPERATURE, K (D-E7-10) — the meaningful single-phase output (ṁ-weighted
  /// mix of per-channel exit temperatures). Present IFF `phase` is SinglePhase; post-assigned.
  std::optional<double> mixedExitTemperature;
};

/// E5/α per-source contact-resistance readouts. One entry per load rect that carries
/// contactResistance AND landed on solid cells (LOAD_OUTSIDE_PLATE rects emit nothing).
/// Field order is the pinned serialization order (mirrors src/engine/types.ts).
struct ContactSourceResult {
  std::optional<std::string> label;  ///< Echo of HeatSourceRect.label.
  double TbaseAvg{0};          ///< Mean base T over THIS rect's loaded cells (finite only), K.
  double appliedPower{0};      ///< W this rect applied to the solve.
  double contactResistance{0}; ///< Echo of the input R″, K·mm²/W (0 on-slab — the lumped R″ is ignored).
  /// Lumped: TbaseAvg + (appliedPower/(w·d))·R″·1e-6. Meshed on-slab (E8α, D-E8-4):
  /// TbaseAvg(underside) + q″·tim1R·1e-6 + (q″/spreadRatio)·tim2R·1e-6, q″ = appliedPower/(w·d).
  double junctionTemp{0};
  /// D-V4-1 PEAK-anchored junction T, K — same stack arithmetic as junctionTemp with the base
  /// anchor replaced by the PEAK finite base T over this rect's cells (TbasePeak) not the mean.
  /// junctionTempPeak ≥ junctionTemp always; a TEC-anchored rect (scalar cold-side Tc, no field)
  /// has peak === mean bit-for-bit. NaN rules mirror TbaseAvg. Mirrors src/engine/types.ts.
  double junctionTempPeak{0};
  /// E8/α (D-E8-4): meshed-IHS extras, present IFF this source is ON-SLAB (post-assigned, the
  /// presence rule — absent on every lumped/off-slab source so pre-E8 results stay byte-identical).
  std::optional<bool> onIhs;
  std::optional<double> spreadRatio;
  std::optional<double> tim1R;
  std::optional<double> tim2R;
};

/// D-V5-4: coupled solve-for-power loop readout — the CYCLE state at the loop-limited allowable.
/// Post-assigned present-IFF the coupled module (libs/coupled) produced the result (the presence
/// rule ⇒ the plate goldens, which never run the coupled path, gain no key). Mirror of the web
/// SolveForResult.loop shape (src/engine/types.ts).
struct SolveForLoopReadout {
  double poolPressure{0};    ///< Pool (evaporating) pressure at the allowable, Pa — low loop Pe.
  double poolTemp{0};        ///< Pool boiling temperature at the allowable, K — low loop dew(Pe).
  double cycleResidual{0};   ///< Cycle solver max scaled residual at the final (allowable) re-solve.
  bool cycleConverged{false};  ///< Cycle solver `ok` at the final (allowable) re-solve.
  /// D-V6-2: the stage-1 loop capacity ceiling `x` (Q_total, W) — max cold-loop imposed load the
  /// cycle sustains sub-critically. Present-IFF the loop capped below SOLVEFOR_POWER_CAP_W (a loop
  /// generous to the cap leaves this absent). NOT the designated-source allowable.
  std::optional<double> capacity;
  /// D-V6-2: the loop turndown floor (Q_total, W) — min cold-loop imposed load at which the cycle
  /// still converges. Present when finite. A NUMERIC solver limit, not a validated compressor min.
  std::optional<double> turndownFloor;
};

/// D-V6-2/D-V6-3: coupled-FORWARD loop readout — the CYCLE state at the imposed load on a plain
/// (non-solve-for) From-cycle flooded-pool run. Mirror of the web CoupledForwardLoop
/// (src/engine/types.ts). Present-IFF the coupled-forward FEASIBLE path produced the result.
struct CoupledForwardLoop {
  double poolPressure{0};    ///< Pool (evaporating) pressure at the imposed load, Pa — low loop Pe.
  double poolTemp{0};        ///< Pool boiling temperature at the imposed load, K — low loop dew(Pe).
  double cycleResidual{0};   ///< Cycle solver max scaled residual at the forward re-solve.
  bool cycleConverged{false};  ///< Cycle solver `ok` at the forward re-solve.
  /// The stage-1 loop capacity, W — absent on the forward path (one cycle solve, no bisection).
  std::optional<double> capacity;
};

/// E5γ (D-E5-6) solve-for-power readouts. allowablePower/achievedJunctionTemp are
/// finite-guarded optionals (the D-E7-21 rule); both are present on every non-degenerate
/// path. Field order mirrors src/engine/types.ts (the golden canonicalizer sorts keys).
struct SolveForResult {
  std::string label;    ///< Echo of the matched designated-source label.
  std::string method;   ///< "affine" (pure-E0 closed form) | "bisection" (generic root-find).
  int solves{0};        ///< Total forward solves consumed (diagnostic metadata, D-E5-6).
  /// False ⇒ SOLVEFOR_NOT_CONVERGED was pushed (non-finite probe, unbracketable limit at the
  /// 1e6 W cap, or the bisection iteration cap); the carrying result is then the forward solve
  /// at the best-known power (the original input powers when no finite estimate exists).
  bool converged{false};
  std::optional<double> allowablePower;        ///< W; absent when no finite estimate exists.
  std::optional<double> achievedJunctionTemp;  ///< K at allowablePower; absent when non-finite.
  /// D-V4-8: which constraint bound the allowable power. Present-IFF a POOL-BOILING wetted mode
  /// (floodedPool, or a nucleatePool bath) ran the solve-for — the presence rule keeps every
  /// non-pool solve-for byte-identical (the two frozen E0/E1 solve-for goldens gain no key).
  /// "junction" — the maxJunctionTemp limit bound first; "chf" — the flooded Zuber-CHF burnout
  /// bound (chfRatio ≥ 1) bound below the junction limit (achievedJunctionTemp then sits BELOW the
  /// limit); "filmBoiling" — the bath's per-fluid nucleate-boiling superheat ceiling bound first.
  std::optional<std::string> bindingConstraint;
  /// D-V5-4: "loop" — the coupled module found no sub-critical cycle operating point above the load;
  /// coupled loop readout below, present-IFF the coupled module produced the result (post-assigned,
  /// the presence rule — absent on every plate-local solve-for so the frozen goldens gain no key).
  std::optional<SolveForLoopReadout> loop;
};

/// E7γ (D-E7-14) per-stage TEC readouts. One entry per load rect carrying `tec` that landed on
/// solid cells. Field order is the pinned serialization order (mirrors src/engine/types.ts).
/// `COP` is optional + finite-guarded (post-assigned only when powerElec > 0, D-E7-21).
struct TecStageResult {
  std::optional<std::string> label;  ///< Echo of HeatSourceRect.label.
  double current{0};   ///< Drive current used, A.
  double alpha{0};     ///< Derived Seebeck coefficient α (scaled by modules), V/K.
  double R{0};         ///< Derived electrical resistance R (scaled by modules), Ω.
  double K{0};         ///< Derived thermal conductance K (scaled by modules), W/K.
  double Tc{0};        ///< Solved cold-side (die-junction) temperature, K.
  double Th{0};        ///< Solved hot-side (plate-base) temperature, K.
  double Qc{0};        ///< Cold-side heat pumped (= die load Q_die), W.
  double Qh{0};        ///< Hot-side heat rejected into the plate (= Qc + P_elec), W.
  double powerElec{0}; ///< Electrical power drawn, W (= V·I = Qh − Qc).
  std::optional<double> COP;  ///< Qc/P_elec; absent when powerElec ≤ 0 (D-E7-21).
};

/// E13 (D-E13-5): per-body readouts, present IFF the input carried sourceBodies. Temperatures are
/// the SOLVED body field. Two tiers, named by `fidelity`:
///   "p0-geometry"   — no body material, no interface and no component outline: the body solves
///                     at plate k with a perfect mating contact; interfaceDrop = 0,
///                     junctionTemp = TpeakBody.
///   "p1-in-matrix"  — E13/P1 (D-E13-4/6/7): body materials and/or interfaces ARE in the matrix
///                     (per-face conductances), or the body is a mesh-backed component (E14/M4)
///                     whose own outline and derived mating faces are. With an interface,
///                     `interfaceDrop` is then RECOVERED from the solved mating-face fluxes (mean
///                     over faces of q_f·R″_eff·1e-6/dx²), which by conservation equals
///                     q″·R″_eff·1e-6 to solver tolerance; `junctionTemp` = TpeakBody (the drop
///                     already lives in the field).
struct SourceBodyResult {
  std::string id;
  double appliedPower{0};  ///< W scattered into the body's cells (0 when the body was excluded).
  int64_t cellCount{0};    ///< body voxels placed.
  double TmeanBody{0};     ///< mean solved T over body cells, K (NaN when none finite).
  double TpeakBody{0};     ///< max solved T over body cells, K.
  double TmatingAvg{0};    ///< mean solved T over the body's top (mating) layer, K.
  std::optional<double> interfaceR;  ///< K·mm²/W, the EFFECTIVE R″ applied; absent ⇒ no interface.
  double interfaceDrop{0};  ///< K, measured mean mating-face ΔT (0 without an interface).
  double junctionTemp{0};   ///< K, the hottest body temperature (== TpeakBody).
  std::string fidelity{"p0-geometry"};
};

/// E14 (D-E14-11): the realized footprint of one placed load (a rect, a face load, or a body
/// region). `landedArea` is cellCount·dx² for a face load and the region's mating-plane area for a
/// region; `fluxDensity` is appliedPower/landedArea; `depthSpanCells` is how many cells deep the
/// placement reached (1 for a classic surface rect). `LOAD_FOOTPRINT_QUANTIZED` fires when the
/// landed area differs from the authored area by more than 5 %.
struct LoadPlacementResult {
  /// Rect label (or generated "rect#3"), or region id. A region key that repeats an earlier key in
  /// the same block is qualified as "<bodyId>.<id>", then "#2", "#3" in emission order; a region
  /// with no id is "<bodyId>#regionN"; rect-row keys are never rewritten.
  std::string key;
  std::string kind;         ///< "rect" | "region".
  double appliedPower{0};   ///< W actually scattered (net of dropped/excluded).
  int64_t cellCount{0};
  double landedArea{0};     ///< m².
  double fluxDensity{0};    ///< W/m².
  int depthSpanCells{0};
};

struct PlateSimResult {
  bool ok{false};
  // E16 native opt-in result. Legacy grid/T are empty on adaptive results.
  std::shared_ptr<const AdaptivePlateField> adaptive;
  VoxelGridInfo grid;
  /// 1 = solid, 0 = void. Length nx·ny·nz, x-fastest (i + nx*(j + ny*k)).
  std::vector<uint8_t> solid;
  /// Temperature per voxel, K. NaN for void voxels (canonical JSON encodes NaN as null).
  /// f32 BY CONTRACT (matches the TS Float32Array; the f64 solve rounds on publish).
  std::vector<float> T;
  double Tmax{0};  ///< K.
  std::array<double, 3> TmaxLocation{};  ///< World coords, m.
  double TbaseAvg{0};  ///< Area-weighted average over heated base cells, K.
  double Rjc{0};       ///< (TbaseAvg − Tcoolant) / totalPower, K/W.
  double totalPower{0};   ///< W.
  double wettedArea{0};   ///< m².
  struct EnergyBalance {
    double Qin{0};
    double Qout{0};
    double relError{0};
  };
  EnergyBalance energyBalance;
  int iterations{0};
  double residual{0};
  std::vector<SimWarning> warnings;
  std::optional<std::string> error;
  std::optional<PlateChannelsResult> channels;  ///< Present iff input carried channels.
  /// Flooded level-from-charge readouts (E4/P3 M2). Present IFF the input carried
  /// flooded.chargeInverse (the M1 user-set-level solve emits nothing here — the
  /// channels-result presence rule keeps the P2 golden byte-stable).
  std::optional<FloodedChargeResult> flooded;
  /// E5/α per-source junction/case readouts. Present IFF any load rect carries
  /// contactResistance (the channels/flooded presence rule) — inputs without it keep
  /// results byte-identical to pre-E5.
  /// Explicit Adaptive execution publishes all source observables, including R=0,
  /// so consumers never reconstruct junctions from a nonexistent uniform lattice.
  std::optional<std::vector<ContactSourceResult>> contactSources;
  /// E13/P0 (D-E13-5): per-body readouts. Present IFF the input carried sourceBodies (the
  /// channels/flooded/contactSources presence rule); absent ⇒ byte-identical.
  std::optional<std::vector<SourceBodyResult>> sourceBodies;
  /// E14 (D-E14-11): what each load ACTUALLY landed on. Present IFF at least one placement was
  /// recorded; absent ⇒ byte-identical. Exists because the shipped junction readout computes q″
  /// from the AUTHORED `w·d` while the field is charged over the LANDED cells — a 4.5 K gap on the
  /// reference fixture that is grid ALIGNMENT, not resolution, and is invisible today.
  std::optional<std::vector<LoadPlacementResult>> loadPlacements;
  /// E7α bath solve readouts. Present IFF a bath solve produced a result (post-assigned, the
  /// channels/flooded presence rule). Absent on every non-bath path ⇒ byte-identical.
  std::optional<BathResult> bath;
  /// E7γ per-stage TEC readouts (D-E7-14, rev. post-γ-review contracts#5). Present IFF a TEC solve
  /// produced VALID stages — NOT merely "IFF a rect carries `tec`": ABSENT on thermal runaway
  /// (D-E7-20), on an unusable datasheet (TEC_DATASHEET_INCONSISTENT), and on the deferred E1/E4
  /// base modes (TEC_UNSUPPORTED_MODE). Post-assigned; absent on every non-TEC path ⇒ byte-identical.
  std::optional<std::vector<TecStageResult>> tecStages;
  /// E5γ (D-E5-6) solve-for-power readout. Present IFF the input carried `solveFor` AND its
  /// label matched exactly one HeatSourceRect (the SOLVEFOR_BAD_SOURCE path emits nothing
  /// here). The carrying result IS the forward solve at the found allowable power.
  std::optional<SolveForResult> solveForResult;
  /// D-V6-2/D-V6-3: coupled-FORWARD loop readout. Present IFF a plain (non-solve-for) From-cycle
  /// flooded-pool run was routed through the coupled module and the cycle was FEASIBLE at the imposed
  /// load. Post-assigned; absent on every plate-local forward run and every solve-for run so all
  /// existing results stay byte-identical.
  std::optional<CoupledForwardLoop> forwardLoop;
  std::optional<ResultProvenance> provenance;   ///< E1+ / bath / TEC paths.
  /// D-V4-8 solve-for flooded-CHF scratch — the mirror of the web non-enumerable scratch. Attached
  /// on flooded forward solves so the solve-for orchestrator can read the pool's CHF feasibility;
  /// NEVER serialized (canonicalPlateResultJson does not write it) and never a design-file field, so
  /// the frozen M1 flooded goldens stay byte-identical. Absent on non-flooded paths.
  struct SolveForFloodedChf {
    bool evaluable{false};  ///< qCHF finite & positive AND a face submerged ⇒ the CHF bound holds.
    /// Peak submerged-face flux / EFFECTIVE CHF (0 when not evaluable). Under E12 the denominator
    /// is the jet-multiplied ceiling inside the footprint and the plain Zuber value outside, so
    /// this stays THE single scalar every downstream consumer reads — and the solve-for
    /// CHF-margin resolution exit inherits the jet ceiling with no code change (the composition
    /// invariant, docs/PLAN-v2.md Amendment 2026-08-17).
    double ratio{0};
    /// E12 flooded diagnostics, carried NEXT TO `evaluable` (never serialized, like the rest of
    /// this stash). `jetApplied` is the HARD-DROP-class flag: false ⇒ no jet credit was granted
    /// and `ratio` is against the plain Zuber ceiling everywhere. `jetMultiplier` is the applied
    /// multiplier (exactly 1 when not applied); `jetCapped` records that the 3.0 cap bound and
    /// `jetFloored` that the sub-unity floor bound, so a reader can state "capped at 3.0x Zuber"
    /// / "floored at 1.0x" rather than quoting a correlation value the model did not use.
    /// NEVER SERIALIZED (this whole stash is absent from canonicalPlateResultJson and from the
    /// golden expected files), so a jet-absent byte cannot move when a field is added here.
    bool jetApplied{false};
    double jetMultiplier{1};
    bool jetCapped{false};
    bool jetFloored{false};
  };
  std::optional<SolveForFloodedChf> solveForFloodedChf;
};

// --------------------------------------------------------------------------------------------
// E1 saturation table (built by the props layer; the plate module stays CoolProp-free)
// --------------------------------------------------------------------------------------------

/// Precomputed saturation-property table. All arrays share one length, P ascending
/// log-spaced; interpolation is Fritsch–Carlson monotone cubic in ln P (C¹). Accessors clamp
/// to the table range and warn (PROPS_TABLE_CLAMP) — never NaN. The march table defaults to
/// n = 128 knots, mirroring the TS builder knot-for-knot (Amendment 2, N2.1).
struct SatTable {
  std::string fluid;
  double Pcrit{0};      ///< Pa.
  double Tcrit{0};      ///< K.
  double molarMass{0};  ///< kg/mol.
  std::vector<double> P;
  std::vector<double> Tbubble;
  std::vector<double> Tdew;
  std::vector<double> hF;
  std::vector<double> hG;
  std::vector<double> rhoF;
  std::vector<double> rhoG;
  std::vector<double> muF;
  std::vector<double> muG;
  std::vector<double> kF;
  std::vector<double> kG;
  std::vector<double> cpF;
  std::vector<double> cpG;
  std::vector<double> sigma;  ///< N/m.
  /// E8/γ (D-E8γ-4): present (and false) IFF the table was built in the 'eos' column mode AND at
  /// least one transport column (muF/muG/kF/kG) had zero valid rows and was zero-filled — the
  /// transport-dependent closures are unavailable, the EOS/cp/sigma columns usable. nullopt ⇒
  /// transport valid (the 'full' default + every eos build whose transport resolved).
  std::optional<bool> transportValid;
};

/// E7β subcooled-liquid property table for the single-phase waterblock march (D-E7-9). A
/// SatTable-shaped twin, keyed on TEMPERATURE at one operating pressure (the SatTable liquid side
/// is REJECTED — it samples saturated-liquid props at Tsat(P), ~2× wrong for a cold subcooled
/// block). Built worker-side from PropsSI('H'/'D'/'V'/'L'/'C', 'T', T, 'P', pressure, fluid) over
/// [T_in, T_in + ΔT_max]; C¹-interpolated in T (Fritsch–Carlson). h is ascending (cp > 0) — its
/// own knot set is inverted to resolve the local T = T(h_local). Mirror of the web LiquidPropTable.
struct LiquidPropTable {
  std::string fluid;
  double pressure{0};  ///< Operating pressure the table was sampled at, Pa.
  double Tsat{0};      ///< Saturation temperature at `pressure`, K (the SP_BOILING_ONSET reference).
  std::vector<double> T;    ///< Temperature knots, K (ascending).
  std::vector<double> h;    ///< Specific enthalpy h(T, pressure), J/kg (ascending — the T↔h key).
  std::vector<double> rho;  ///< Density ρ(T, pressure), kg/m³.
  std::vector<double> mu;   ///< Dynamic viscosity μ(T, pressure), Pa·s.
  std::vector<double> k;    ///< Thermal conductivity k(T, pressure), W/(m·K).
  std::vector<double> cp;   ///< Specific heat cp(T, pressure), J/(kg·K).
  /// E15/M0 (D-E15-3): the coolant's freezing temperature, K — present IFF the fluid source knows
  /// one (INCOMP `T_freeze`, the library band floor, an authored custom value); absent for the
  /// HEOS kind (Water keeps today's bytes). Declared LAST, {} default (the E5α arity rule). Read by
  /// the E15 loop freeze guard, never by the single-phase closure.
  std::optional<double> freezeT{};
  /// Optional bubble-point curve (ascending pressure in Pa, temperature in K).
  /// A strict HEOS water/channel run supplies it to check the local wall at
  /// the marched pressure. A prescribed/domeless table uses its fixed ceiling.
  std::vector<std::array<double, 2>> saturationByPressure{};
};
inline constexpr double SP_PRESSURE_FLOOR_FRACTION = 0.5;

/// E7ζ supercritical property table for the sCO2 Jackson march (D-E7-26 rev — EXPERIMENTAL). The
/// LiquidPropTable's structural twin (T-keyed at one operating pressure P > Pcrit; h ascending —
/// the T↔h inverse key), but the node placement is NON-UNIFORM: a uniform base grid plus the
/// accuracy-based deterministic refinement (bisect the Tpc-containing interval) with a ≥90%
/// cp-capture build assertion. No Tsat (supercritical — no saturation dome); Tpc replaces it.
/// Mirror of the web SupercriticalPropTable.
struct SupercriticalPropTable {
  std::string fluid;
  double pressure{0};  ///< Operating pressure the table was sampled at, Pa (> Pcrit).
  double Pcrit{0};     ///< Critical pressure of the fluid, Pa.
  double Tpc{0};       ///< Pseudo-critical temperature at `pressure`, K (argmax cp over the band).
  double cpMax{0};     ///< CoolProp cp maximum over the band, J/(kg·K) (capture reference).
  double ipc{0};       ///< Enthalpy at Tpc, J/kg — the SBO deterioration denominator (D-E7-28).
  std::vector<double> T;    ///< Temperature knots, K (ascending; non-uniform after refinement).
  std::vector<double> h;    ///< Specific enthalpy h(T, pressure), J/kg (ascending).
  std::vector<double> rho;  ///< Density ρ(T, pressure), kg/m³.
  std::vector<double> mu;   ///< Dynamic viscosity μ(T, pressure), Pa·s.
  std::vector<double> k;    ///< Thermal conductivity k(T, pressure), W/(m·K).
  std::vector<double> cp;   ///< Specific heat cp(T, pressure), J/(kg·K).
};

}  // namespace cryo
