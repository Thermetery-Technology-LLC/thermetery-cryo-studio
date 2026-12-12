// ============================================================================================
// coupled.cpp — 1:1 transliteration of src/engine/coupled/index.ts (runCoupledPlateSim). Same
// arithmetic expressions, same control flow, same feasibility policy (single-sourced from
// cryo/plate/solve_for.hpp). Warning CODES carried verbatim (the cross-engine gate); message text
// is report-only. See coupled.hpp.
//
// v0.6 (D-V6-1..4): the TWO-STAGE redesign replaces the zero-anchored bisection. Stage 1 (cycle-only)
// finds the loop capacity ceiling x + the turndown floor, seeded from Q_ref and bracketed UPWARD on
// the boolean cycleFeasible predicate (never from 0 — the predicate is non-monotone below the floor).
// Stage 2 (plate) finds the junction/burnout bound anchored at x. The zero probe, the
// plateDegenerate-at-zero bail, and the D-V5.1 turndown/seed-pool special-casing inside evaluate() are
// DELETED. solveFor absent ⇒ the D-V6-3 coupled-forward run (refuse if the loop cannot absorb the
// load, else the floated-pool solve + the merged cycle envelope warnings).
//
// v0.7 PROBE-EFFICIENCY change set (no physics, no feasibility PREDICATE touched — every change is a
// deterministic pure function of the input, and each is documented at its site):
//   1. Stage-2 HYBRID SECANT probe selection (this module only — the plate-local solve-for in
//      plate/solve_for.cpp keeps its pure midpoint). The bracketing phase, the feasibility predicates,
//      the width() exit and the bisection cap are IDENTICAL; only the next probe point changes.
//   1b. Stage-2 Tj-RESOLUTION EXIT (amendment): a SECOND termination condition beside width() — a
//      junction-bound bracket is done once its Tj SPAN is inside the flooded closure's own 0.05 K wall
//      tolerance (kStage2TjResolutionK). This is the fix for 1×4: the plate warm start changes which
//      Picard iterate clears that tolerance, so Tj(Q_des) is non-monotone at ~2e-3 K, while width()
//      alone asks the bracket to close ~50× BELOW the closure's resolution — the secant then has no
//      usable slope and clamps to its guard band. Measured on the junction rig: 21 probes → 5.
//   2. Stage-1 RELATIVE capacity tolerance (0.05 % of the ceiling, floored at the old 0.5 W).
//   3. (WITHDRAWN — measured pessimization.) Cycle warm-start seeding was wired here and then unwired;
//      the `solveSystem` seed seam survives (cryo/cycle/seed.hpp), unused by this module. See
//      RunCache's note.
//   4. Plate CROSS-CANDIDATE warm start: each candidate's flooded solve starts from the previous
//      candidate's temperature field (types.hpp PlateWarmStart) — the plate solves dominate the budget.
//   5. Sat-table BUCKET CACHE: one table per (refrigerant, 2 % ln-P bucket) instead of one per
//      candidate, built at the bucket's canonical pressure.
// 4–5 are pure work-avoidance whose ACCEPTANCE tests are untouched; 1/1b/2 move where the search LANDS
// (always on the feasible side, always inside the model's own resolution), which is why
// COUPLED_ENGINE_VERSION bumps to coupled-0.7.0 and the 5 coupled goldens regenerate. The other 38
// goldens are frozen: the two new optional seams (cycle `seed`, plate `warmStart`) are byte-identical
// when absent, and no non-coupled caller passes either.
//
// The reported allowable is now conservative by up to the closure's resolution (landing Tj ~0.03 K
// under the limit) instead of resolving sub-noise power digits.
//
// v0.7.2 (Lane C) WALL-CLOCK CONCURRENCY — no arithmetic, no probe policy, no feasibility change, and
// therefore NO engine-version bump (results are byte-identical, which coupled::coupled_parallel
// gates directly): the two independent stage-1 searches run on two threads when the caller supplies
// the optional second property backend (`auxProps`). See runStage1 below for the design, the
// props-confinement constraint it satisfies, and why the answer cannot move. Absent ⇒ the previous
// sequential code path, verbatim.
//
// coupled-0.7.2 ADVERSARIAL REMEDIATION: bind final verification to the accepted probe's INPUT
// field, exclude CHF-over brackets from the Tj-resolution exit, reject/restart pathological warm
// fields, serialize CoolProp's process-global string error channel, and make stage-1 thread
// creation failure fall back to the exact sequential path. Lane C itself remains byte-neutral;
// these correctness repairs are why the engine version now advances.
//
// R1 (2026-08-15) — CUT REDUNDANT SOLVES OUT OF THE CONTROLLER:
//   C1. RunCache memoizes the cycle solve on the exact Qtotal (byte-neutral — see RunCache's note).
//   C2 (coupled-0.8.0). finish() is served from the ACCEPTED probe's retained result instead of
//       re-solving it: the 0.7.2 remediation made the replay byte-identical by construction, so the
//       re-solve carried no information (see ProbeSnapshot below for the proof obligations).
//       `solves` drops by one on every replayed finish — the only observable movement; the five
//       coupled goldens regenerate under this version.
//   C3 (coupled-0.8.1). CERTIFIED-CEILING bracket + floor-probe demotion: cCeil seeds the bracket's
//       upper endpoint (never re-probed — the doubling phase and its noise-sensitive re-run of the
//       ceiling are deleted), and the turndown-floor probe runs only when the authored-power probe
//       is infeasible or out of range. See the stage-2 comment at the bracket for the guarantee
//       audit; probe count/order change, so the goldens regenerate again under this version.
// ============================================================================================
#include "cryo/coupled/coupled.hpp"
#include "cryo/plate/adaptive_rebind.hpp"
#include "cryo/plate/adaptive_pool.hpp"
#include "cryo/plate/simulate.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <exception>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include "coupled_internal.hpp"       // E9/β: the mirrored internals, factored (pure code motion)
#include "cycle_htc.hpp"
#include "cryo/coupled_htc_version.hpp"
#include "cryo/cycle/cycle.hpp"       // solveSystem
#include "props_cache.hpp"            // makeCachedProps (libs/props/src — internal header)
#include "cryo/plate/channels/satTable.hpp"  // E12γ: SatInterp — rhoF(P_pool) for the jet resolution
#include "cryo/plate/simulate.hpp"    // simulatePlate (forward E4 solve when solveFor is nullopt)
#include "cryo/plate/solve_for.hpp"   // measureJunction / measureBurnout / withDesignatedPower (D-V5-1)
#include "cryo/plate/thin_features.hpp"  // ThinFeatureMeasurementCache (2C.5b: one measurement per run)

namespace cryo::coupled {

namespace cc = cryo::conduction;

namespace {

// --- coupled feasibility policy (D-V5-3), mirror of index.ts — the bodies moved VERBATIM to
// coupled_internal.hpp (E9/β pure code motion; the coupled goldens are the byte proof) ------------
using detail::kColdLoopIndex;
using detail::kSatTableLoFactor;
using detail::kSatTableHiFactor;
using detail::kSatTableKnots;
using detail::kStage1AbsW;
using detail::kStage1CapacityRel;
using detail::hasCode;
using detail::anyPcPinned;
using detail::cycleFeasible;
using detail::withImposedLoad;
using detail::ReferenceCtx;
using detail::resolveReference;
using detail::LoopCap;
using detail::loopCapacity;
using detail::turndownFloorOf;

cryo::SimWarning W(const char* code, cryo::WarningSeverity sev, std::string msg) {
  return {code, sev, std::move(msg)};
}

struct CoupledCancelled {};
void cancellationCheckpoint(const std::function<bool()>& cancelled) {
  if(cancelled && cancelled())throw CoupledCancelled{};
}

// --- v0.7 probe-efficiency constants (mirror of index.ts) ----------------------------------------
/// SatTable bucket width as a PRESSURE RATIO (v0.7 bucket cache): consecutive bucket canonical
/// pressures differ by 2 %, so a candidate sits at most 1 % from its bucket's canonical pressure.
constexpr double kSatTableBucketRatio = 1.02;
/// ln of the bucket ratio — the bucket key is round(ln P / this). Namespace-scope so the divisor is one
/// fixed value for the whole process (a deterministic pure constant, evaluated once). `const` rather
/// than `constexpr` only because std::log is not a constant expression; the value is identical to the
/// web's module-level Math.log(1.02).
const double kSatTableBucketLn = std::log(kSatTableBucketRatio);
/// Stage-2 secant guard band, as a fraction of the current bracket width (v0.7). The proposed secant
/// point is clamped into [lo + f·(hi−lo), hi − f·(hi−lo)] so EVERY probe shrinks the bracket by at
/// least this fraction — the property a pure secant iteration lacks and the reason it can stall.
constexpr double kSecantGuardFraction = 0.1;
/**
 * Stage-2 junction-temperature RESOLUTION, K — the second stage-2 termination condition (v0.7
 * amendment 1). MIRRORS the flooded closure's wall-field tolerance W_TOL_K (plate/src/flooded.cpp):
 * that Picard loop accepts an iterate once the wall field moves less than 0.05 K, so 0.05 K is the
 * finest Tj distinction the pool solve actually resolves.
 *
 * WHY a Tj-side exit exists at all: the pre-existing width() rule is a POWER tolerance
 * (kSolveForIntervalRel·hi = 1e-4 relative). On a rig whose junction slope is ≈0.25 K/W that asks the
 * bracket to close to ≈1e-3 K in Tj — about 50× BELOW the 0.05 K the closure resolves. Every probe
 * spent under that floor is bisecting noise, not physics: the measured Tj(Q_des) of the coupled search
 * is non-monotone at the ~2e-3 K level (the cross-candidate warm start changes WHICH Picard iterate
 * clears W_TOL_K, so the accepted field — and its Tj — varies inside the closure's own tolerance).
 * That noise is what starved the secant of a usable slope and drove it into the guard band; capping the
 * search at the resolution floor removes the starved regime instead of tolerating it. Once the Tj SPAN
 * across the bracket is inside 0.05 K, both endpoints are the same operating point as far as the pool
 * solve can tell, and `lo` — the FEASIBLE side — is the honest answer.
 *
 * DETERMINISM: a fixed constant compared against two already-computed probe values. It cannot be
 * reached on a CHF- or loop-bound bracket (the guard requires hi's infeasibility to be the junction),
 * so it never short-circuits a bound whose signal is not Tj.
 */
constexpr double kStage2TjResolutionK = 0.05;

// D-V6-3: the curated cycle-envelope warnings merged into a coupled-forward plate result (codes only —
// the cross-engine gate is code-only, message text carried verbatim).
bool isCuratedCycleWarning(const std::string& code) {
  return code == "SUBATMOSPHERIC_EVAP" || code == "NEAR_CRITICAL_COND" || code == "CASCADE_DT_INVERTED" ||
         code == "HIGH_DISCHARGE_TEMP" || code == "HIGH_PRESSURE_RATIO" ||
         code == "COMPRESSOR_TURNDOWN_CLAMPED" || code == "LOOP_DEEP_VACUUM";
}

void mergeCuratedCycleWarnings(std::vector<cryo::SimWarning>& target, const cryo::SystemResult& cyc) {
  for (const cryo::SimWarning& w : cyc.warnings)
    if (isCuratedCycleWarning(w.code)) target.push_back(w);
}

// D-V5-4: stamp the coupled engine version (present-IFF-coupled). Mirror of stampCoupledProvenance
// (index.ts). ALWAYS set on the two-stage solve-for paths + the coupled-forward feasible path + the
// forward refusal; the bad-source forward path returns UNSTAMPED (harmless, mirror of index.ts).
void stampCoupledProvenance(cryo::PlateSimResult& result, const char* version = cryo::COUPLED_ENGINE_VERSION) {
  if (!result.provenance.has_value()) {
    cryo::ResultProvenance prov;
    prov.backend = cryo::Backend::Native;
    prov.precisionF64 = true;
    prov.deterministicByte = true;
    prov.engineVersion = version;
    result.provenance = prov;
  }
  result.provenance->coupledEngineVersion = version;
}

// Map a solved cold loop to a flooded pool spec — EXACTLY selectEffectiveFloodedSpec fromCycle.
cryo::FloodedPoolSpec floodedFromLoop(const cryo::LoopResult& loop,
                                      const std::optional<double>& commandedChargeKg) {
  cryo::FloodedPoolSpec flooded;
  flooded.refrigerant = loop.refrigerant;
  flooded.pressure = loop.Pe;
  if (commandedChargeKg.has_value() && *commandedChargeKg > 0 && loop.charge.has_value()) {
    double externalInventoryKg = 0;
    for (const cryo::ChargeItem& item : loop.charge->items)
      if (item.segment != cryo::ChargeSegment::Evaporator) externalInventoryKg += item.mass;
    cryo::FloodedChargeInverse ci;
    ci.commandedKg = *commandedChargeKg;
    ci.externalInventoryKg = externalInventoryKg;
    ci.mdotTotal = loop.massFlow;
    flooded.chargeInverse = ci;
  }
  return flooded;
}

// E12γ (R1): the evaporator-inlet (post-expansion) vapour quality of a solved loop — state point
// "4" of loopModel's decorated points. Absent ⇒ the flash could not be classified (CoolProp
// returned outside [0,1], or threw): see resolveJetFromCycle for why that is a REFUSAL to resolve
// and not an assumption of x = 0.
const cryo::StatePoint* evaporatorInletPoint(const cryo::LoopResult& loop) {
  for (const cryo::StatePoint& p : loop.statePoints)
    if (p.id == "4") return &p;
  return nullptr;
}

// E12γ (R1/R2) THE RESOLUTION. Rewrite a `fromCycle` jet drive into the concrete array-total
// volumetric flow the solved cold loop implies:
//
//     Q = mdot_cycle · (1 − x_in) · circulationRatio / ρf(P_pool)
//
// and return the R2 disclosure warning carrying the realized numbers. Returns nullopt when there
// was nothing to resolve OR when resolution is refused — in the refusal case the drive is LEFT AS
// AUTHORED, which is not a silent failure: the plate module's FromCycleUnresolved backstop then
// drops the credit and says so (JET_CHF_DROPPED). That is the whole reason the backstop exists.
//
// WHERE THE THREE INPUTS COME FROM, exactly:
//   mdot  = LoopResult::massFlow — the cycle's own solved mass flow (the compressor mass balance).
//   x_in  = LoopResult::statePoints["4"].quality — the EVAPORATOR-INLET quality, i.e. after the
//           expansion device. NOT the outlet, and not a saturation assumption.
//   ρf    = the SatTable's saturated-liquid density at the pool pressure, read through the SAME
//           Fritsch–Carlson interpolator the flooded seam builds its Zuber ceiling from
//           (flooded.cpp's `interp.at(P)`), off the table this run already built and cached at
//           that pressure. No new property plumbing and no new CoolProp call: resolving the drive
//           must not be able to disagree with the solve that consumes it.
//
// LIQUID-ONLY CREDIT is the recorded modeling choice (R1). Flash gas does not pass through liquid
// nozzles, so only the (1 − x_in) liquid fraction of the circulated mass is credited as jet flow.
// It is conservative in the ceiling's direction — a larger x_in buys a SMALLER credit — which is
// the direction an unvalidated choice should err in.
//
// AN ABSENT QUALITY IS A REFUSAL, NOT A ZERO. `quality` is nullopt for three different reasons —
// subcooled liquid, superheated vapour, or a property failure — and this function cannot tell them
// apart. Reading it as x = 0 would credit the FULL mass flow as liquid, the largest flow and so the
// largest ceiling credit, on precisely the case that is least understood. At a real evaporator
// inlet the flash is always classifiable, so refusing costs nothing in normal operation and is
// honest when something is wrong.
std::optional<cryo::SimWarning> resolveJetFromCycle(cryo::FloodedJetSpec& jet, double poolPressure,
                                                    const cryo::LoopResult* cold,
                                                    const std::optional<cryo::SatTable>& table) {
  if (!jet.fromCycle) return std::nullopt;  // an authored drive: nothing to resolve
  // E12ε FINDING 8 — EXCLUSIVITY IS CHECKED BEFORE RESOLUTION, NOT AFTER.
  //
  // `fromCycle` alongside an authored `nozzleVelocity` or `volumetricFlow` is TWO SUPPLIED DRIVES:
  // the D-E12-5 spec error, which every design-file reader rejects outright and which the plate
  // module already classifies as SpecInvalid (jetChf.cpp resolveDrive refuses `fromCycle` FIRST,
  // and its `fromCycleAlone` test is false in exactly this state). This resolver used to branch on
  // `jet.fromCycle` alone, so on that input it RESOLVED a flow, wrote it over the authored
  // `volumetricFlow`, and cleared the flag — and what reached the seam was an ordinary, perfectly
  // well-formed flow-driven spec that EARNED A CREDIT. A spec error was laundered into a valid
  // spec, and the number the user actually wrote was silently discarded on the way. Measured on
  // the coupled R290 rig, the laundered spec landed a 1.64x jet-informed ceiling and moved the
  // reported allowable power (coupled_test.cpp, E12ε F8).
  //
  // LEAVING THE DRIVE AS AUTHORED is the honest refusal, and it is the same shape as every other
  // refusal in this function: the spec goes on to the plate module unchanged, and the plate module
  // — the sole authority on whether a spec earns credit — hard-drops it and SAYS SO. Rewriting it
  // here, or dropping one of the two drives to "fix" it, would be this layer inventing a verdict.
  //
  // WHY BEFORE and not after: after resolution the evidence is gone. `fromCycle` has been cleared
  // and `volumetricFlow` holds the resolved number, so the spec is indistinguishable from one the
  // user authored — there is nothing left downstream to detect. The same reason the readers key
  // their XOR on presence rather than positivity (E12ε F6): the check has to happen while the
  // ambiguity is still visible.
  //
  // EVERY CARRY SITE: all three (`carryJetSpec` from the coupled-forward site, from `forwardAt`,
  // and from the solve-for probe) funnel through this function, so one guard here covers all
  // three. That is a code-structure argument, so it is not left as one — the pins run the ambiguous
  // spec through a forward site AND the solve-for probe site, per engine.
  if (jet.nozzleVelocity.has_value() || jet.volumetricFlow.has_value()) return std::nullopt;
  // THE LABELED ESCAPE HATCH SUPPRESSES RESOLUTION. When `chfMultiplier` is in force the
  // correlation is never evaluated and the drive is never read (jetChf.cpp's precedence rule), so
  // a flow resolved here would determine NOTHING — and disclosing a number that determined nothing
  // is a report the product cannot stand behind. Skipping also makes a STRUCTURALLY VALID
  // `fromCycle` + override behave identically coupled and plate-local: the override wins in both,
  // and neither invents a flow. The plate classifier still rejects drive ambiguity or an invalid
  // from-cycle CR before applying the override; the guards above deliberately preserve ambiguity.
  if (jet.chfMultiplier.has_value()) return std::nullopt;
  // No solved loop (the seed-pool fallback) or no table ⇒ refuse; the backstop reports it.
  if (cold == nullptr || !table.has_value()) return std::nullopt;
  const cryo::StatePoint* inlet = evaporatorInletPoint(*cold);
  if (inlet == nullptr || !inlet->quality.has_value()) return std::nullopt;
  const double mdot = cold->massFlow;
  const double xIn = *inlet->quality;
  const double cr = jet.circulationRatio.value_or(1.0);
  // The design readers fail fast on this closed range, but this resolver is also reached through
  // the public engine API. Refuse here too: leaving the drive authored routes it to the plate-side
  // hard drop, while resolving would grant an out-of-contract flow. E12δ (#60 AC-3): that drop now
  // names CirculationRatioOutOfRange rather than the generic FromCycleUnresolved, decided from the
  // spec's own CR — this refusal stays exactly as it was, only its reported cause got specific.
  if (!std::isfinite(mdot) || mdot <= 0 || !std::isfinite(xIn) || xIn < 0 || xIn >= 1 ||
      !std::isfinite(cr) || cr < 1.0 || cr > 10.0) {
    return std::nullopt;
  }
  cryo::plate::SatInterp interp(*table);
  const double rhoF = interp.at(poolPressure).rhoF;
  if (!std::isfinite(rhoF) || rhoF <= 0) return std::nullopt;
  const double flow = mdot * (1.0 - xIn) * cr / rhoF;
  if (!std::isfinite(flow) || flow <= 0) return std::nullopt;

  // THE REWRITE (R3). What remains is an ORDINARY flow-driven spec — indistinguishable from one the
  // user authored, which is exactly the point: the A-2 predicates, the velocity floor and ceiling,
  // the standoff derate, the cap and the floor all apply UNCHANGED, with no new envelope constant.
  // circulationRatio is CLEARED because it has been consumed: the resolved flow already contains
  // it, and leaving it would put the runtime spec in the state every design-file reader calls
  // malformed (a CR riding a non-from-cycle drive). Its realized value is surfaced by the warning
  // below, which is the designated surface for it (R2 — no result-schema change).
  jet.fromCycle = false;
  jet.circulationRatio.reset();
  jet.volumetricFlow = flow;

  // R2: the numbers must be USER-VISIBLE, and the only surface that costs no schema change is a
  // warning. Info severity — nothing went wrong; this is a disclosure of a derived quantity, the
  // COOPER_RANGE/JET_CHF_TRANSFER precedent for "here is what was actually used". Un is quoted
  // because it, not Q, is what the correlation is written in, and it is the number a reader can
  // sanity-check against the fitted 0.125–10.08 m/s band. Plain ASCII, like the other jet messages
  // (the web twin byte-copies them); the text is report-only and never a parity gate.
  const double nozzleArea = 0.25 * 3.14159265358979323846 * jet.nozzleDiameter * jet.nozzleDiameter;
  const double un = (jet.jets > 0 && nozzleArea > 0)
                        ? flow / (static_cast<double>(jet.jets) * nozzleArea)
                        : std::numeric_limits<double>::quiet_NaN();
  char buf[320];
  std::snprintf(buf, sizeof(buf),
                // x_in carries six decimals, not the two or three a reader needs: it is the one
                // input a reader can CHECK the printed flow against (Q = mdot·(1−x)·CR/ρf), and at
                // coarser precision that arithmetic stops closing.
                "jet flow from cycle: %.6g m3/s array total (mdot %.6g kg/s, x_in %.6f, CR %.2f, "
                "rhoF %.6g kg/m3) - nozzle velocity %.4g m/s.",
                flow, mdot, xIn, cr, rhoF, un);
  return W("JET_FLOW_FROM_CYCLE", cryo::WarningSeverity::Info, std::string(buf));
}

// E12 (D-E12-3): the jet block is USER configuration, not cycle-derived. floodedFromLoop REBUILDS
// the pool source from the solved cold loop (refrigerant + Pe + charge inverse), so a coupled run
// would otherwise silently DROP a jet the user asked for — while the plate-local controller kept
// it. Applied at every point a cycle-derived spec becomes a candidate's spec, so the two
// controllers see the same feature set and the composition invariant holds on both.
//
// E12γ (R1): this is ALSO the resolution seam for the from-cycle drive — the same three sites, for
// the same reason. `cold` is the solved cold loop the candidate's pool was rebuilt from, or nullptr
// when the pool came from the seed cache instead (no solved loop ⇒ nothing to resolve from).
// Returns the R2 disclosure warning, which the caller appends to THAT SOLVE'S result — exactly
// once per returned result, since every returned result is produced by exactly one of these sites.
std::optional<cryo::SimWarning> carryJetSpec(std::optional<cryo::FloodedPoolSpec>& dst,
                                             const cryo::PlateSimInput& input,
                                             const cryo::LoopResult* cold,
                                             const std::optional<cryo::SatTable>& table) {
  if (!dst.has_value() || !input.flooded.has_value()) return std::nullopt;
  dst->jet = input.flooded->jet;
  if (!dst->jet.has_value()) return std::nullopt;
  return resolveJetFromCycle(*dst->jet, dst->pressure, cold, table);
}

// E12δ (#57's coupled half, V2 item 6) THE DISCLOSURE IS NOT A GRANT.
//
// resolveJetFromCycle runs BEFORE the plate solve, so all it can honestly report is the drive it
// OFFERED to the seam. Whether the seam GRANTS the credit is decided afterwards, by eligibility
// rules the plate module owns and the coupled layer deliberately knows nothing about: a target
// rect that overlaps no eligible face (targetNoOverlap), a footprint whose canonical +z faces are
// all above the liquid line (the partially-flooded case), a spec the plate refuses outright. On
// any of those the ceiling stays plain Zuber everywhere — and JET_FLOW_FROM_CYCLE was still being
// published verbatim, as a flat statement of a resolved array flow and nozzle velocity, on a run
// where nothing received them. That is #57's own defect ("diagnostics claim an applied ceiling
// even though no face receives it") reproduced one layer up, and the owner had already recorded
// the behavior in the from-cycle artifact as an observation rather than an open item.
//
// THE MECHANISM IS THE LANDING'S OWN VERDICT, not a re-derivation. `solveForFloodedChf.jetApplied`
// is the plate module's HARD-DROP-class flag, stashed on every solved flooded result next to the
// chfRatio the solve-for exit consumes; false means no jet credit was granted and the ratio is
// against the plain Zuber ceiling. Reading it costs no schema change, no message parsing, and
// cannot disagree with the seam, because it IS the seam's answer.
//
// CONSERVATIVE BY CONSTRUCTION: the confident form is published only when the landing POSITIVELY
// confirms an applied credit. A result with no stash at all (a solve that never reached the CHF
// check) therefore gets the annotated form too — which is correct, since nothing was credited
// there either. The annotation never suppresses the realized numbers: a reader still needs them
// to see what was offered and why it was refused.
bool jetCreditLanded(const cryo::PlateSimResult& r) {
  return r.solveForFloodedChf.has_value() && r.solveForFloodedChf->jetApplied;
}

// The annotation, byte-identical to the web twin (poolMapping.ts) like every other jet message.
constexpr const char* kJetFromCycleNotApplied =
    " NOT APPLIED: the plate landing granted no jet credit, so these are the drive numbers that "
    "were offered, not a ceiling this result used - JET_CHF_DROPPED names the reason.";

// E12ε FINDING 9 — THE NO-CHECK ARM. The sentence above ends by pointing the reader at
// JET_CHF_DROPPED, which is true of a landing that REFUSED the credit and false of one that never
// evaluated it. The VAPOR-ONLY solve (no submerged face — an authored level of 0 %, or a
// from-cycle charge too small to make one) returns before the jet warnings are merged into the
// outcome (flooded.cpp, "the vapor-only path above (no CHF check runs there)"), so it publishes NO
// JET_CHF_* code whatsoever. Resolution still happens, because it reads the CYCLE and not the
// pool, so the disclosure is still published — and it was promising a warning that does not exist
// on that run, sending a reader hunting for a reason nothing ever stated.
//
// THE COPY IS NOT NEW. The plate arm of the results readout (results_panel_model.cpp
// jetChfPresentation, and its web twin resultsPanelModel.ts) already faced exactly this split and
// already has the honest clause for it — it keys on the SAME predicate, JET_CHF_DROPPED present or
// not, and its no-check tooltip says "this solve ran no CHF check at all (no submerged face - an
// empty or vapor-only pool), so the engine states no jet reason either". That clause is reused
// verbatim here, transliterated to the plain ASCII every jet ENGINE message is written in (the em
// dash becomes " - ", exactly as the confident arm already spells "used - JET_CHF_DROPPED").
// Reusing it rather than writing a second wording keeps the two surfaces — the warning list and
// the readout row — saying the same thing about the same run.
//
// WHAT DOES NOT CHANGE: severity stays Info in all forms, the realized numbers are never
// suppressed, and a GRANTED landing still gets the bare sentence with no annotation at all.
constexpr const char* kJetFromCycleNotAppliedNoCheck =
    " NOT APPLIED: the plate landing granted no jet credit, and this solve ran no CHF check at "
    "all (no submerged face - an empty or vapor-only pool), so these are the drive numbers that "
    "were offered, not a ceiling this result used, and the engine states no jet reason either.";

// The from-cycle drive was resolved, but an earlier plate refusal prevented any jet-CHF landing.
// This arm must not misdiagnose every pre-landing failure as an empty or vapor-only pool.
constexpr const char* kJetFromCycleNotAppliedEarlyExit =
    " NOT APPLIED: the plate run ended before a jet-CHF landing was reported, so these are the "
    "drive numbers that were offered, not a ceiling this result used; the plate warnings state "
    "the earlier failure.";

// True ⇒ this result carries the plate module's hard-drop warning, so naming it is honest.
// The predicate is the WARNING'S PRESENCE, not a re-derivation of the drop: the same thing the
// plate readout keys on, and it cannot disagree with what the user is actually looking at.
bool jetDropReasonWasStated(const cryo::PlateSimResult& r) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "JET_CHF_DROPPED") return true;
  return false;
}

// True only for the established vapor-only/no-submerged no-check path.
bool noSubmergedWasStated(const cryo::PlateSimResult& r) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "FLOODED_NO_SUBMERGED") return true;
  return false;
}

// Append the R2 disclosure to the result it belongs to, in the form the landing earns.
// Severity stays Info in every form: the plate result reports the governing condition through its
// own warning, while this row only discloses a derived drive that did not land.
void appendJetFromCycleDisclosure(cryo::PlateSimResult& result,
                                  const std::optional<cryo::SimWarning>& jetInfo) {
  if (!jetInfo.has_value()) return;
  cryo::SimWarning w = *jetInfo;
  if (!jetCreditLanded(result)) {
    if (jetDropReasonWasStated(result))
      w.message += kJetFromCycleNotApplied;
    else if (noSubmergedWasStated(result))
      w.message += kJetFromCycleNotAppliedNoCheck;
    else
      w.message += kJetFromCycleNotAppliedEarlyExit;
  }
  result.warnings.push_back(std::move(w));
}

// Build the SatTable at a pool pressure — [0.4·P, 1.6·P], 128, 'eos' (prepareFloodedRun). nullopt
// when the table is unusable (empty). Mirror of buildTableAt (index.ts).
std::optional<cryo::SatTable> buildTableAt(cryo::PropsAPI& props, const std::string& refrigerant,
                                          double pressure) {
  std::vector<cryo::SimWarning> tw;
  cryo::SatTable table =
      cryo::buildSatTable(props, refrigerant, kSatTableLoFactor * pressure,
                          kSatTableHiFactor * pressure, kSatTableKnots, tw,
                          cryo::SatTableColumns::Eos);
  if (table.P.empty()) return std::nullopt;
  return table;
}

/**
 * Run-scoped cache shared by every solve of ONE coupled run (v0.7 item 5), plus the single funnel every
 * cycle solve of the run goes through:
 *
 *  - `cycleAt(Qtotal)`: the imposed-load cycle solve. SEEDLESS — see the note below. MEMOIZED on the
 *    exact double Qtotal (R1/C1, 2026-08-15): the search legitimately re-visits loads it has already
 *    solved — stage 2's ceiling probe re-solves the exact capacity value stage 1 landed on
 *    (loopCapacity returns its last feasible probe), and finish() re-solves the accepted probe's
 *    Qtotal — and a memo hit is BYTE-EQUAL to a recompute: solveSystem is deterministic in
 *    (spec, Qtotal, property values), the props memo beneath it is result-invisible by contract
 *    (props_cache.cpp: "results are identical with or without the cache"), and the backend's
 *    history-independence is gated directly by coupled::coupled (c)/(d) and coupled_parallel. The
 *    key is the exact VALUE under std::less<double> — no epsilon; note +0.0 and −0.0 are ONE key
 *    (value equivalence, not bit identity), which is correct: they impose the identical load —
 *    and non-finite loads bypass the memo (NaN keys poison ordered containers, and no legitimate
 *    revisit carries one). Per-instance, so the Lane C aux lane keeps its own memo over its own
 *    backend (thread confinement unchanged).
 *  - `table(flooded)`: the SatTable, cached per (refrigerant, 2 % ln-P bucket) instead of rebuilt per
 *    candidate — ~19 128-knot EOS table builds collapse to a handful.
 *
 * NOT SEEDED (v0.7 amendment 2, measured): `solveSystem` grew an optional warm-start `seed` in this same
 * change set (cryo/cycle/seed.hpp) and this search was its first consumer — every probe seeded from the
 * nearest already-solved Q_total. It was UNWIRED after measurement: the run-scoped props memo in
 * runCoupledPlate already makes the cold pre-sweeps nearly free, because the coordinate sweep evaluates
 * a FIXED 9-point grid over the pressure box that is identical for all ~30 stage-1 solves (cache hits
 * from the second solve onward), and the cold Newton trajectories all start from that same shaped point
 * and largely repeat too. Seeding deliberately starts each probe somewhere new, so it traded that cached
 * work for fresh CoolProp misses — 10–25 % SLOWER on the four stage-1-dominated reference rigs, and
 * byte-neutral on all five. The seam is kept (tested, zero-cost when the parameter is absent) for a later
 * speculative-evaluation lane; do not re-wire it here without re-measuring against the props memo.
 *
 * DETERMINISM: a cached table is bit-equal to the table any other candidate in its bucket would have
 * built, because it is keyed on the bucket's CANONICAL pressure, never on the candidate's own.
 */
class RunCache {
 public:
  RunCache(const cryo::SystemSpec& cycleSpec, cryo::PropsAPI& props,
           std::function<bool()> cancelled={})
      : cycleSpec_(cycleSpec), props_(props), cancelled_(std::move(cancelled)) {}

  std::optional<cryo::PlateSimResult> initializeAdaptive(const cryo::PlateSimInput& authored,
                                                       const ProgressFn& progress,cc::ConductionBackend* backend) {
    cancellationCheckpoint(cancelled_);
    if(!authored.discretization || authored.discretization->mode!=cryo::DiscretizationMode::Adaptive)return std::nullopt;
    auto initial=authored;initial.solveFor.reset();initial.warmStart.reset();
    if(progress)progress(std::nullopt,"preparing fixed adaptive mesh for cycle-coupled search");
    cancellationCheckpoint(cancelled_);
    auto preparation=cryo::plate::prepareAdaptivePlate(initial,*initial.discretization->adaptive,cancelled_);
    cancellationCheckpoint(cancelled_);
    if(!preparation.ok())return preparation.refusal;
    preparation.diffusion.execution=backend?backend->adaptiveExecution():nullptr;
    adaptive_=std::move(preparation);return std::nullopt;
  }
  cryo::PlateSimResult plateAt(const cryo::PlateSimInput& candidate,
      const std::optional<cryo::SatTable>& table,cc::ConductionBackend* backend,
      const ProgressFn& progress={}) {
    cancellationCheckpoint(cancelled_);
    if(!candidate.discretization || candidate.discretization->mode!=cryo::DiscretizationMode::Adaptive) {
      // Step 2C.5b: every candidate solves the same plate mesh, so the run shares one
      // thin-feature measurement (thinFeatures_); the warnings are the same bytes without it.
      auto result=cryo::plate::simulatePlate(candidate,table,backend,progress,std::nullopt,std::nullopt,cancelled_,
                                             &thinFeatures_);
      cancellationCheckpoint(cancelled_);return result;
    }
    const auto fail=[](const char* code,const std::string& message) {
      cryo::PlateSimResult result;result.error=message;
      result.Tmax=result.TbaseAvg=result.Rjc=std::numeric_limits<double>::quiet_NaN();
      result.warnings.push_back({code,cryo::WarningSeverity::Critical,message});return result;
    };
    if(!adaptive_)return fail("E16_PREPARATION_INVALID","Coupled Adaptive execution has no fixed prepared mesh.");
    auto rebound=cryo::plate::rebindAdaptivePlate(*adaptive_,candidate);
    if(!rebound.ok())return *rebound.refusal;
    if(progress)progress(std::nullopt,"solving cycle-coupled adaptive pool on fixed mesh");
    cancellationCheckpoint(cancelled_);
    auto pool=cryo::plate::solveAdaptivePool(std::move(rebound),table,cancelled_);
    cancellationCheckpoint(cancelled_);
    if(!pool.ok) {
      auto result=fail("E16_SOLVE_FAILED",pool.error);
      if(!pool.warnings.empty())result.warnings=std::move(pool.warnings);
      return result;
    }
    auto result=cryo::plate::publishAdaptivePool(pool.preparation,pool.solution,pool.state,pool.warnings);
    if(result.ok && result.adaptive) {
      auto field=std::make_shared<cryo::AdaptivePlateField>(*result.adaptive);
      field->resolution=cryo::AdaptiveResolutionState::NotChecked;field->levels.clear();result.adaptive=std::move(field);
      result.warnings.push_back({"E16_ADAPTIVE_FIXED_MESH",cryo::WarningSeverity::Info,
          "Cycle-coupled Adaptive execution reused one authored physical mesh throughout the cycle search; resolution convergence was not assessed."});
    }
    if(progress)progress(std::nullopt,"cycle-coupled adaptive pool complete");
    cancellationCheckpoint(cancelled_);
    return result;
  }

  /// Cycle solve at an imposed cold-loop load (seedless, memoized — see the class note above).
  cryo::SystemResult cycleAt(double Qtotal) {
    cancellationCheckpoint(cancelled_);
    if (!std::isfinite(Qtotal)) {
      auto result=cryo::cycle::solveSystem(withImposedLoad(cycleSpec_, Qtotal), props_);
      cancellationCheckpoint(cancelled_);return result;
    }
    const auto it = cycles_.find(Qtotal);
    if (it != cycles_.end()) return it->second;
    // Move into the map, return the stored entry — one SystemResult copy per miss, not two
    // (adversarial-review polish).
    const auto stored = cycles_.emplace(
        Qtotal, cryo::cycle::solveSystem(withImposedLoad(cycleSpec_, Qtotal), props_));
    cancellationCheckpoint(cancelled_);
    return stored.first->second;
  }

  /// Bucketed SatTable for a pool spec (nullopt cached too — a fluid whose table fails, fails once).
  std::optional<cryo::SatTable> table(const cryo::FloodedPoolSpec& flooded) {
    cancellationCheckpoint(cancelled_);
    const double P = flooded.pressure;
    // A non-finite / non-positive pressure never reaches the cache: bucketing it is meaningless
    // (ln P is −∞ or NaN), so build at the raw pressure exactly as pre-v0.7 did — buildSatTable owns
    // the refusal and returns nullopt.
    if (!(std::isfinite(P) && P > 0)) {
      auto result=buildTableAt(props_, flooded.refrigerant, P);
      cancellationCheckpoint(cancelled_);return result;
    }
    // CROSS-ENGINE KNIFE EDGE: V8 and MSVC libm may differ by an ulp in log(P),
    // so an exact half-integer quotient can choose adjacent buckets. Their
    // canonical pressures are only 2% apart (about a 1.81% knot offset), and the
    // resulting Tj drift is about 1e-4 K: below both the observed closure noise
    // (~2e-3 K) and its 0.05 K wall tolerance. No epsilon guard repairs this
    // symmetrically, and rebuilding at each candidate's P would destroy the
    // within-engine cache invariant. The measure-zero boundary is accepted; the
    // native coupled golden policy documents exact discrete-gate triage.
    const double bucket = std::round(std::log(P) / kSatTableBucketLn);
    const std::string key =
        flooded.refrigerant + "|" + std::to_string(static_cast<long long>(bucket));
    // `find` (not a truthiness test) is what makes a cached NULL a real hit — a fluid whose table
    // build fails must fail ONCE, not once per candidate.
    const auto it = tables_.find(key);
    if (it != tables_.end()) return it->second;
    // Built at the bucket's CANONICAL pressure, NOT the candidate's: that is what makes one table
    // legitimately serve every candidate in the bucket. The candidate is then at most 1 % from the
    // canonical pressure, so the [0.4, 1.6]× window still brackets it with ≈0.4×/1.58× margins —
    // deeply inside the table's range, nowhere near the edge extrapolation the interpolant guards.
    std::optional<cryo::SatTable> built =
        buildTableAt(props_, flooded.refrigerant, std::pow(kSatTableBucketRatio, bucket));
    cancellationCheckpoint(cancelled_);
    tables_.emplace(key, built);
    return built;
  }

 private:
  std::optional<cryo::plate::AdaptivePlatePreparation> adaptive_; // one owning runtime cache, primary thread only
  const cryo::SystemSpec& cycleSpec_;
  cryo::PropsAPI& props_;
  std::function<bool()> cancelled_;
  std::map<std::string, std::optional<cryo::SatTable>> tables_;
  std::map<double, cryo::SystemResult> cycles_;  ///< R1/C1: exact-Qtotal cycle-solve memo.
  /// Step 2C.5b: the thin-feature measurement of the run's one plate mesh, taken by the first
  /// Uniform candidate and reused by the rest (spec 2C's risks table). Primary thread only.
  cryo::plate::ThinFeatureMeasurementCache thinFeatures_;
};

// =================================================================================================
// v0.7.2 (Lane C) — CONCURRENT STAGE 1.
//
// The two stage-1 searches (loopCapacity, turndownFloorOf) are INDEPENDENT pure boolean searches
// over the same predicate, both seeded from Q_ref, and neither reads the other's bracket. Stage 1 is
// cycle-only, so it is also the part of a coupled run the plate/GPU work cannot overlap: on the
// cascade rigs it is most of the wall clock. Running them on two threads turns
// `capacity + turndown` into `max(capacity, turndown)`.
//
// WHY THIS NEEDS A SECOND BACKEND (the props-confinement constraint)
// -----------------------------------------------------------------
// The predicate is pure, but the PATH to it is not thread-safe at three separate layers, and none of
// them may be shared:
//   1. this module's run-scoped `makeCachedProps` memo — an unsynchronized unordered_map;
//   2. the CoolProp backend's trivial / pmin / dome caches and its per-fluid AbstractState handle
//      cache — unsynchronized, and `AbstractState::update` MUTATES the handle, so even a "read-only"
//      concurrent property lookup on one backend is a data race, not merely a cache race;
//   3. CoolProp's own process-global lazy singletons (the JSON fluid library, the predefined-mixture
//      and binary-pair libraries, the parameter-information table) — all plain
//      `if (empty) load();` / `if (!p) p = new …;` with no guard.
//   4. CoolProp's string PropsSI/Props1SI failure channel and errstring are process-global, so an
//      invocation and its error read must be atomic with respect to every other string-path call.
// Layers 1–2 are solved by giving the second search a property path of its OWN, end to end: its own
// memo wrapper over its own backend. This module cannot construct that backend — props ownership is
// the caller's ("the worker owns props") — hence the optional `auxProps` parameter, which
// SolverThread's coupled job fills with a second worker-owned makeCoolPropBackend().
// Layer 3 is solved by WARMING the aux path on THIS thread before the worker starts (warmAuxProps
// below): every global those searches can touch is force-initialized single-threaded first.
// Layer 4 is discharged inside coolprop_backend.cpp by a file-local function-static mutex around
// every string invocation plus its errstring read. Successful low-level AbstractState calls remain
// lock-free.
//
// WHY RESULTS ARE UNCHANGED. Each search's answer is a function of the predicate alone, and the
// predicate is cycleFeasible(solveSystem(withImposedLoad(spec, Q), props)) — deterministic in
// (spec, Q). The property layer contributes only memoized values, and a memo is by construction
// invisible to results (props_cache.cpp: "results are identical with or without the cache"); the
// backend beneath it is likewise history-independent, which coupled::coupled (c) already gates by
// polluting it with a maximally divergent solve between two runs and demanding byte-equality. What
// the split DOES change is which cache each solve hits — the aux lane's cycle solves no longer warm
// the primary memo, so a later primary solve may recompute a value it would have found cached. That
// is a timing difference, not a value difference. coupled::coupled_parallel is the direct proof.
//
// NOT parallelized: everything downstream. Stage 2's probes are strictly sequential (each bracket
// update depends on the previous probe's verdict), the seed pool, the decoration fallbacks and the
// final `finish()` solve all stay on the primary path, and the aux backend is never touched again
// after the join. There is exactly ONE fork/join per run, at exactly one place.
// =================================================================================================

/// Force-initialize every CoolProp process-global the stage-1 aux lane can reach, on the CALLING
/// thread, before any worker exists (layer 3 above). Touching the four trivial scalars plus Pmin per
/// loop refrigerant covers all of them: `Pmin` runs a real PdewAtT flash, which constructs the aux
/// backend's per-fluid AbstractState — and THAT is what pulls in the fluid library, the
/// predefined-mixture / binary-pair libraries and the parameter-information table. Failures are
/// swallowed: this is a warm-up, not a probe, and it must not perturb control flow. It is also
/// result-neutral by the memo argument above — it only pre-populates pure caches.
void warmAuxProps(cryo::PropsAPI& aux, const cryo::SystemSpec& cycleSpec,
                  const std::function<bool()>& cancelled) {
  for (const cryo::LoopSpec& loop : cycleSpec.loops) {
    const std::string& fluid = loop.refrigerant;
    cancellationCheckpoint(cancelled);
    try { (void)aux.Pcrit(fluid); } catch (...) {}
    cancellationCheckpoint(cancelled);
    try { (void)aux.Tcrit(fluid); } catch (...) {}
    cancellationCheckpoint(cancelled);
    try { (void)aux.Tmin(fluid); } catch (...) {}
    cancellationCheckpoint(cancelled);
    try { (void)aux.Pmin(fluid); } catch (...) {}
  }
}

struct Stage1Out {
  LoopCap cap;
  double turndownFloor;
};

/// Stage 1, sequential (auxProps null) or concurrent (auxProps non-null). `cycFeasibleAt` is the
/// PRIMARY predicate and always drives the capacity search — on the calling thread, so the primary
/// property path is never touched by more than one thread. The turndown search gets the aux path.
///
/// EXCEPTION ORDER is preserved exactly: sequentially, a throw from the capacity search means the
/// turndown search never runs, so the capacity exception is the one that escapes. Here both may
/// throw; the worker's is captured, the thread is ALWAYS joined, and the capacity exception is
/// rethrown first — the same exception the sequential code would have surfaced.
Stage1Out runStage1(const std::function<bool(double)>& cycFeasibleAt,
                    const cryo::SystemSpec& cycleSpec, double Qref, cryo::PropsAPI* auxProps,
                    const std::function<bool()>& cancelled) {
  if (auxProps == nullptr) {
    // The pre-Lane-C path, verbatim: capacity then turndown, both on the primary property path.
    const LoopCap cap = loopCapacity(cycFeasibleAt, Qref);
    return {cap, turndownFloorOf(cycFeasibleAt, Qref)};
  }

  // The aux lane's OWN memo over the caller's OWN second backend — the same two-layer shape the
  // primary lane has, so the two searches evaluate the identical pure predicate through structurally
  // identical (but disjoint) caches.
  std::unique_ptr<cryo::PropsAPI> auxCached = cryo::makeCachedProps(*auxProps);
  cryo::PropsAPI& aux = *auxCached;
  warmAuxProps(aux, cycleSpec,cancelled);
  cancellationCheckpoint(cancelled);
  RunCache auxRun(cycleSpec, aux,cancelled);
  const std::function<bool(double)> auxFeasibleAt = [&](double Qtotal) -> bool {
    return cycleFeasible(auxRun.cycleAt(Qtotal), aux);
  };

  double turndownFloor = std::numeric_limits<double>::quiet_NaN();
  std::exception_ptr auxError;
  // Two threads is a FIXED constant of this algorithm (two independent searches), never derived from
  // the machine — the determinism guard's ban on hardware-derived thread counts is structural here.
  std::optional<std::thread> turndownWorker;
  try {
    turndownWorker.emplace([&]() {
      try {
        turndownFloor = turndownFloorOf(auxFeasibleAt, Qref);
      } catch (...) {
        auxError = std::current_exception();
      }
    });
  } catch (const std::system_error&) {
    // Resource exhaustion must not turn an optional optimization into a failed solve.
    // No primary work has started yet, so this is the pre-Lane-C sequential path verbatim.
    const LoopCap cap = loopCapacity(cycFeasibleAt, Qref);
    return {cap, turndownFloorOf(cycFeasibleAt, Qref)};
  }

  LoopCap cap{std::numeric_limits<double>::quiet_NaN(), false};
  std::exception_ptr capError;
  try {
    cap = loopCapacity(cycFeasibleAt, Qref);
  } catch (...) {
    capError = std::current_exception();
  }

  if (turndownWorker.has_value()) turndownWorker->join();  // worker borrows this frame's locals
  if (capError) std::rethrow_exception(capError);
  if (auxError) std::rethrow_exception(auxError);
  return {cap, turndownFloor};
}

// The reference (seed) pool used by the decoration fallbacks (bad-source / stale-seed forward solves).
// Prefer the caller-supplied input.flooded; else reconstruct by solving the cycle once at Q_ref.
// Lazily resolved ONCE. (v0.6: the two-stage search never probes below the turndown floor, so the
// turndown-region seed-pool usage is retired — this survives only for the decoration fallbacks.)
struct SeedPoolCache {
  const cryo::PlateSimInput& input;
  RunCache& run;
  std::optional<double> commandedChargeKg;
  cryo::PropsAPI& props;
  double Qref;
  std::optional<cryo::SystemResult> referenceSolve;  // the as-given thermal reference solve (MAJOR-1)
  bool resolved{false};
  std::optional<cryo::FloodedPoolSpec> flooded{};
  std::optional<cryo::SatTable> table{};
  double poolTemp{std::numeric_limits<double>::quiet_NaN()};  // dew T at Pe (loop-readout convention)

  void resolve() {
    if (resolved) return;
    resolved = true;
    flooded = input.flooded;
    if (!flooded.has_value()) {
      std::optional<cryo::SystemResult> refLocal;
      const cryo::SystemResult* ref = nullptr;
      if (referenceSolve.has_value()) {
        ref = &*referenceSolve;
      } else if (Qref > 0) {
        refLocal = run.cycleAt(Qref);
        ref = &*refLocal;
      }
      if (ref != nullptr && kColdLoopIndex < ref->loops.size() &&
          std::isfinite(ref->loops[kColdLoopIndex].Pe)) {
        flooded = floodedFromLoop(ref->loops[kColdLoopIndex], commandedChargeKg);
        poolTemp = ref->loops[kColdLoopIndex].Te;  // dew temperature at Pe
      }
    }
    if (flooded.has_value() && std::isfinite(flooded->pressure)) {
      table = run.table(*flooded);
      if (!std::isfinite(poolTemp)) {
        try {
          poolTemp = props.TdewAtP(flooded->refrigerant, flooded->pressure);
        } catch (...) {
          poolTemp = std::numeric_limits<double>::quiet_NaN();
        }
      }
    }
  }
};

enum class PoolSource { Loop, Seed };

struct ForwardOut {
  cryo::PlateSimResult result;
  cryo::SystemResult cyc;
  PoolSource poolSource{PoolSource::Loop};
};

// One forward solve at an imposed cold-loop load (mirror of forwardAt in index.ts).
//
// `warmStart` (v0.7) is the previous plate solve's field, threaded in explicitly (never defaulted) so
// every call site states whether one exists — the returned solve is the expensive one, and it re-solves
// a state the search already visited.
ForwardOut forwardAt(const cryo::PlateSimInput& input, RunCache& run,
                     const std::optional<double>& commandedChargeKg, cryo::PropsAPI& props,
                     cc::ConductionBackend* backend, double Qtotal, double Qref, SeedPoolCache& seed,
                     const std::optional<std::vector<double>>& warmStart,
                     const ProgressFn& onProgress, std::optional<std::size_t> index,
                     std::optional<double> Qdes) {
  const cryo::SystemResult cyc = run.cycleAt(Qtotal);
  const bool hasCold = kColdLoopIndex < cyc.loops.size();
  std::optional<cryo::FloodedPoolSpec> flooded;
  std::optional<cryo::SatTable> tableOpt;
  PoolSource poolSource;
  if (hasCold && (cycleFeasible(cyc, props) || Qtotal >= Qref)) {
    const cryo::FloodedPoolSpec spec = floodedFromLoop(cyc.loops[kColdLoopIndex], commandedChargeKg);
    flooded = spec;
    tableOpt = run.table(spec);
    poolSource = PoolSource::Loop;
  } else {
    seed.resolve();
    flooded = seed.flooded;
    tableOpt = seed.table;
    poolSource = PoolSource::Seed;
  }
  cryo::PlateSimInput cand = (index.has_value() && Qdes.has_value())
                                 ? cryo::plate::withDesignatedPower(input, *index, *Qdes)
                                 : input;
  cand.flooded = flooded;
  // E12γ: resolvable ONLY on the loop branch — a seed-pool candidate has no solved cold loop, so a
  // from-cycle drive stays unresolved there and the plate backstop reports it.
  const std::optional<cryo::SimWarning> jetInfo = carryJetSpec(
      cand.flooded, input,
      poolSource == PoolSource::Loop ? &cyc.loops[kColdLoopIndex] : nullptr, tableOpt);
  cand.solveFor = std::nullopt;
  if (warmStart.has_value()) cand.warmStart = cryo::PlateWarmStart{*warmStart};
  cryo::PlateSimResult result = run.plateAt(cand, tableOpt, backend, onProgress);
  // R2 disclosure, emitted before the curated cycle warnings the callers merge — the resolution
  // happened before the solve, and the warning order says so.
  appendJetFromCycleDisclosure(result, jetInfo);
  return {std::move(result), cyc, poolSource};
}

// Attach the loop readout (mirror of attachLoopReadout, index.ts).
void attachLoopReadout(cryo::SolveForResult& sfr, const cryo::SystemResult& cyc, PoolSource poolSource,
                       SeedPoolCache& seed) {
  if (poolSource == PoolSource::Loop && kColdLoopIndex < cyc.loops.size()) {
    const cryo::LoopResult& cold = cyc.loops[kColdLoopIndex];
    if (std::isfinite(cold.Pe) && std::isfinite(cold.Te) && std::isfinite(cyc.residual)) {
      cryo::SolveForLoopReadout lr;
      lr.poolPressure = cold.Pe;
      lr.poolTemp = cold.Te;
      lr.cycleResidual = cyc.residual;
      lr.cycleConverged = cyc.ok;
      sfr.loop = lr;
    }
  } else if (poolSource == PoolSource::Seed) {
    seed.resolve();
    if (seed.flooded.has_value() && std::isfinite(seed.flooded->pressure) &&
        std::isfinite(seed.poolTemp) && std::isfinite(cyc.residual)) {
      cryo::SolveForLoopReadout lr;
      lr.poolPressure = seed.flooded->pressure;
      lr.poolTemp = seed.poolTemp;
      lr.cycleResidual = cyc.residual;
      lr.cycleConverged = false;
      sfr.loop = lr;
    }
  }
}

// A bare failed forward result (D-V6-3 refusal) — the emptyResult shape, ok:false, no plate solve.
cryo::PlateSimResult failedForwardResult(std::string error, std::vector<cryo::SimWarning> warnings) {
  cryo::PlateSimResult r;
  r.ok = false;
  r.Tmax = std::numeric_limits<double>::quiet_NaN();
  r.TbaseAvg = std::numeric_limits<double>::quiet_NaN();
  r.Rjc = std::numeric_limits<double>::quiet_NaN();
  r.energyBalance.relError = std::numeric_limits<double>::quiet_NaN();
  r.residual = std::numeric_limits<double>::quiet_NaN();
  r.warnings = std::move(warnings);
  r.error = std::move(error);
  return r;
}

// D-V6-3 coupled-FORWARD run (solveFor absent). One cycle solve at Q_total = Σ input powers.
cryo::PlateSimResult coupledForward(const cryo::PlateSimInput& input, RunCache& run,
                                    const std::optional<double>& commandedChargeKg, cryo::PropsAPI& props,
                                    cc::ConductionBackend* backend, const ProgressFn& onProgress) {
  double Qtotal = 0;
  for (const auto& r : input.load.sources) Qtotal += r.power;
  // One cycle solve, so there is no seed to warm-start from and no second table to cache — the run
  // cache rides this path only to keep ONE solve/table code path for both modes.
  const cryo::SystemResult cyc = run.cycleAt(Qtotal);
  const bool hasCold = kColdLoopIndex < cyc.loops.size();
  if (!cycleFeasible(cyc, props) || !hasCold || !std::isfinite(cyc.loops[kColdLoopIndex].Pe)) {
    std::vector<cryo::SimWarning> warnings;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", Qtotal);
    warnings.push_back(W("LOOP_CAPACITY_EXCEEDED", cryo::WarningSeverity::Critical,
                         std::string("The attached cycle has no sub-critical operating point at the "
                                     "imposed load ") +
                             buf +
                             " W — the loop capacity is exceeded; reduce the load or increase "
                             "compressor capacity."));
    cryo::PlateSimResult result = failedForwardResult("Loop capacity exceeded", std::move(warnings));
    stampCoupledProvenance(result);
    return result;
  }
  const cryo::LoopResult& cold = cyc.loops[kColdLoopIndex];
  const cryo::FloodedPoolSpec flooded = floodedFromLoop(cold, commandedChargeKg);
  const std::optional<cryo::SatTable> table = run.table(flooded);
  cryo::PlateSimInput cand = input;
  cand.flooded = flooded;
  const std::optional<cryo::SimWarning> jetInfo =
      carryJetSpec(cand.flooded, input, &cold, table);
  cand.solveFor = std::nullopt;
  cryo::PlateSimResult result = run.plateAt(cand, table, backend, onProgress);
  appendJetFromCycleDisclosure(result, jetInfo);
  cryo::CoupledForwardLoop fl;
  fl.poolPressure = cold.Pe;
  fl.poolTemp = cold.Te;
  fl.cycleResidual = cyc.residual;
  fl.cycleConverged = cyc.ok;
  result.forwardLoop = fl;  // capacity absent — a forward run does one cycle solve, no bisection
  mergeCuratedCycleWarnings(result.warnings, cyc);
  stampCoupledProvenance(result);
  return result;
}

}  // namespace

static cryo::PlateSimResult runCoupledPlateImpl(const CoupledPlateArgs& args, cryo::PropsAPI& rawProps,
                                     cc::ConductionBackend* backend, const ProgressFn& onProgress,
                                     cryo::PropsAPI* auxProps,const std::function<bool()>& cancelled) {
  if (auto refusal = cryo::plate::plateDiscretizationRefusal(args.input)) return std::move(*refusal);
  // An explicit flooded seed selects the existing pool controller. The DX HTC request carries
  // only the empirical film coefficient; its refrigerant state comes from the authored cycle.
  if (args.input.solveFor && !args.input.flooded &&
      (args.input.wettedMode == WettedMode::InternalChannels ||
       args.input.wettedMode == WettedMode::AllExceptBase)) {
    auto result = detail::solveCycleHtcPower(args, rawProps, backend, onProgress, cancelled);
    stampCoupledProvenance(result, COUPLED_HTC_ENGINE_VERSION);
    return result;
  }
  if (args.input.discretization && args.input.discretization->mode == cryo::DiscretizationMode::Adaptive &&
      (args.input.wettedMode!=cryo::WettedMode::FloodedPool || args.input.channels || args.input.bath ||
       !args.input.sourceBodies.empty() || args.input.ihsBlock ||
       (args.commandedChargeKg && *args.commandedChargeKg>0) ||
       (args.input.flooded && (args.input.flooded->chargeInverse || args.input.flooded->jet)) ||
       std::any_of(args.input.load.sources.begin(),args.input.load.sources.end(),[](const auto& source){return source.tec.has_value();}))) {
    cryo::PlateSimResult result;
    result.error="Cycle-coupled Adaptive execution currently requires prescribed-level flooded solids without charge inverse, jet, channel, body, IHS or TEC compositions. Select Uniform/manual for those modes.";
    result.warnings.push_back({"E16_ADAPTIVE_UNAVAILABLE", cryo::WarningSeverity::Critical, *result.error});
    return result;
  }
  // Run-scoped props memo (byte-safe: makeCachedProps is purely functional, exact-float keys) —
  // the TS twin shadows its `props` parameter the same way. solveSystem re-wraps per solve, but
  // THIS wrapper spans the whole two-stage search: the ~48 cycle solves and ~19 table builds of
  // a solve-for overlap heavily in evaluated states, and per-solve caches discard all of it.
  // (R1/C1: the WHOLE-solve revisits — the stage-2 ceiling probe at stage 1's landing, finish()'s
  // re-solve of the accepted probe's Qtotal — are now absorbed one level up by RunCache's
  // cycle-solve memo; this props memo still carries the heavy lifting BETWEEN distinct loads.)
  std::unique_ptr<cryo::PropsAPI> cachedProps = cryo::makeCachedProps(rawProps);
  cryo::PropsAPI& props = *cachedProps;
  // Lane C safety belt: a caller that hands us the SAME backend twice would get two memos over one
  // unsynchronized CoolProp instance — a data race, not a slowdown. Degrade to sequential instead of
  // trusting the contract, since the failure mode is silent corruption and the check is one compare.
  if (auxProps == &rawProps) auxProps = nullptr;
  const cryo::PlateSimInput& input = args.input;
  const cryo::SystemSpec& cycleSpec = args.cycleSpec;
  const std::optional<double>& commandedChargeKg = args.commandedChargeKg;
  // v0.7 run-scoped seedless-cycle funnel + bucketed-sat-table cache (see RunCache): created ONCE per
  // run so every solve of this run, in both modes, shares them.
  RunCache run(cycleSpec, props,cancelled);
  if(auto refusal=run.initializeAdaptive(input,onProgress,backend))return std::move(*refusal);

  // --- D-V6-3 coupled-FORWARD mode -------------------------------------------------------------
  // A forward run does ONE cycle solve and no stage-1 search, so there is nothing to overlap: the
  // aux backend is simply never touched on this path (Lane C).
  if (!input.solveFor.has_value()) {
    return coupledForward(input, run, commandedChargeKg, props, backend, onProgress);
  }

  // v0.7 plate cross-candidate warm start: the LAST plate solve's temperature field, handed to the
  // next one as an initial guess. The coupled module is the sole owner of `input.warmStart` (a
  // runtime-only field no caller supplies), and every plate solve of a run shares one geometry — same
  // mesh, voxel size and ihsBlock — so the field always matches the grid. It is APPROXIMATE by design:
  // `PlateSimResult.T` is std::vector<float> (the published-rounding contract, the web's
  // Float32Array), widened back to f64 here.
  std::optional<std::vector<double>> warmField;
  // Probe identity is the warm-field INPUT to a candidate, not the field it
  // produces. finish() must replay the accepted lo probe from that same input;
  // using the live warmField would instead seed it from a later rejected hi.
  std::optional<std::vector<double>> probeField;
  std::optional<std::vector<double>> loField;
  /**
   * R1/C2 (coupled-0.8.0) — the ACCEPTED-PROBE REPLAY CACHE. finish()'s verification solve replays
   * the probe that last set loField byte-identically BY CONSTRUCTION: same designated power (the
   * exact double travels from the probe site into finish unmodified), same Qtotal (`power +
   * sumOthers` is the same IEEE sum evaluate() formed), same deterministic cycle solve (RunCache's
   * memo — R1/C1 — literally returns the same SystemResult), same bucket table (RunCache::table map
   * hit), same candidate (withDesignatedPower + flooded + solveFor=nullopt), and — the coupled-0.7.2
   * invariant this cache is keyed to — the same warm-field INPUT (`loField` IS the probeField
   * snapshot taken before that probe ran; loProbe binds at exactly the loField assignment sites so
   * the two can never desynchronize). `onProgress` is the one argument the probe lacked, and it
   * feeds reporting only (simulate.cpp's progress()), never arithmetic. So the controller RETAINS
   * the probe's full plate + cycle results and finish() returns them instead of re-solving —
   * the returned result is still a VERIFIED solve at the returned power: the ACCEPTING lo probe on
   * converged paths, the certifying (rejected) floor probe on the LIMIT_UNREACHABLE-at-floor path
   * (there the replay proves the landing infeasible rather than admitting it). The 0.7.2 bug class
   * (verification seeded from a later rejected probe's OUTPUT field) cannot reappear: there is no
   * re-solve left to mis-seed.
   *
   * `solves` intentionally does NOT count a replayed finish — it reports plate forwards actually
   * run (the golden gates' "plate-forward count"), which is why COUPLED_ENGINE_VERSION bumps and
   * the five coupled goldens regenerate with this change (the fixture diff is solves + provenance
   * ONLY — the recorded byte-identity proof).
   */
  struct ProbeSnapshot {
    double Qdes{std::numeric_limits<double>::quiet_NaN()};
    cryo::PlateSimResult plate;
    cryo::SystemResult cyc;
  };
  std::optional<ProbeSnapshot> lastProbe;  // the most recent stage-2 probe (any verdict)
  std::optional<ProbeSnapshot> loProbe;    // the probe finish() may replay (binds with loField)
  const auto keepWarm = [&](const cryo::PlateSimResult& result) -> void {
    // A failed/empty result (refusal shapes carry a zero-length T) leaves the previous field in place
    // rather than clearing it — a guess is never worse for being one candidate stale.
    if (!result.T.empty()) warmField = std::vector<double>(result.T.begin(), result.T.end());
  };

  // --- Q_ref + the reference (seed) pool, for the decoration fallbacks + the stage-1 seed --------
  cancellationCheckpoint(cancelled);
  ReferenceCtx refCtx = resolveReference(cycleSpec, props);
  cancellationCheckpoint(cancelled);
  const double Qref = refCtx.Qref;
  SeedPoolCache seedCache{input, run, commandedChargeKg, props, Qref, std::move(refCtx.referenceSolve)};

  // --- designation validation: the label must match EXACTLY ONE source (mirror runCoupledPlateSim) --
  std::vector<std::size_t> matches;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i) {
    const auto& lbl = input.load.sources[i].label;
    if (lbl.has_value() && *lbl == input.solveFor->label) matches.push_back(i);
  }
  if (matches.size() != 1 || !std::isfinite(input.solveFor->maxJunctionTemp)) {
    double totalInput = 0;
    for (const auto& r : input.load.sources) totalInput += r.power;
    cryo::PlateSimResult result =
        forwardAt(input, run, commandedChargeKg, props, backend, totalInput, Qref, seedCache,
                  warmField, onProgress, std::nullopt, std::nullopt)
            .result;
    result.warnings.push_back(W("SOLVEFOR_BAD_SOURCE", cryo::WarningSeverity::Critical,
                                "solveFor is invalid (label must match exactly one heat source and "
                                "maxJunctionTemp must be finite) — solved forward at the input powers."));
    return result;
  }
  const std::size_t index = matches[0];
  const cryo::HeatSourceRect& rect = input.load.sources[index];
  const double Tlimit = input.solveFor->maxJunctionTemp;
  const std::string label = input.solveFor->label;
  double sumOthers = 0;
  for (std::size_t i = 0; i < input.load.sources.size(); ++i)
    if (i != index) sumOthers += input.load.sources[i].power;

  // Every cycle solve of the search goes through the run cache — the ONE funnel that owns the solve
  // (v0.7 item 3, whose seeding was measured and withdrawn: the funnel stayed, the seed did not).
  const auto solveCycleAt = [&](double Qtotal) -> cryo::SystemResult { return run.cycleAt(Qtotal); };
  const std::function<bool(double)> cycFeasibleAt = [&](double Qtotal) -> bool {
    return cycleFeasible(solveCycleAt(Qtotal), props);
  };

  // A stage-2 candidate: the cycle result at Q_total AND — IFF the loop was feasible — the plate probe.
  // `chfRatio` is the SAME stashed ratio the `over` verdict was decided from (measureBurnout's
  // stash; NaN when the loop was infeasible or the bound inevaluable) — the CHF-resolution exit's
  // signal (chfResolved below).
  struct Candidate {
    bool loopFeasible{false};
    double Tj{0};  // NaN when the loop was infeasible (no plate solve)
    bool over{false};
    double chfRatio{std::numeric_limits<double>::quiet_NaN()};
    cryo::SystemResult cyc;
  };
  struct PlateProbe {
    double Tj{0};
    bool over{false};
    double chfRatio{std::numeric_limits<double>::quiet_NaN()};
  };
  int plateSolves = 0;
  const auto probePlate = [&](double Qdes, const cryo::FloodedPoolSpec& flooded,
                              const std::optional<cryo::SatTable>& tableOpt,
                              const cryo::LoopResult& cold) -> PlateProbe {
    // Snapshot before keepWarm mutates warmField to this probe's OUTPUT.
    probeField = warmField;
    cryo::PlateSimInput cand = cryo::plate::withDesignatedPower(input, index, Qdes);
    cand.flooded = flooded;
    // E12γ: every probe re-resolves against ITS OWN operating point. That is not redundancy — the
    // search moves the load, which moves mdot and x_in, which moves the resolved flow, U_n and
    // therefore the multiplier M. M is operating-point-dependent inside a coupled solve-for, and
    // the composition invariant holds anyway because the exit consumes the SAME stashed chfRatio
    // measureBurnout stashes at each probe (R3 — verified by pin, never by editing the exit).
    const std::optional<cryo::SimWarning> jetInfo =
        carryJetSpec(cand.flooded, input, &cold, tableOpt);
    cand.solveFor = std::nullopt;
    // v0.7 item 4: hand the previous candidate's field to this one. Consecutive candidates differ by a
    // few percent of load on the same grid, so the sampled wall field replaces the flooded solver's
    // uniform-flux bootstrap EVALUATION outright — the dominant cost at fine grids. The candidate's own
    // field then becomes the next one's guess. Convergence tests are untouched (types.hpp / flooded).
    if (warmField.has_value()) cand.warmStart = cryo::PlateWarmStart{*warmField};
    cryo::PlateSimResult pr = run.plateAt(cand, tableOpt, backend);
    // Pushed onto the PROBE's own result, before the snapshot below: when finish() serves the
    // accepted probe from the R1/C2 replay cache, the returned result already carries exactly one
    // disclosure — the one for the operating point it actually landed on.
    appendJetFromCycleDisclosure(pr, jetInfo);
    plateSolves++;
    keepWarm(pr);
    const double Tj = cryo::plate::measureJunction(pr, rect);
    const cryo::plate::BurnoutState b =
        cryo::plate::measureBurnout(pr, cand, cryo::plate::PoolBurnout::Chf);
    // R1/C2: retain the full probe result for the finish() replay cache (evaluate() composes the
    // snapshot with its cycle result). Moved, not copied — `pr` was previously discarded here.
    lastProbe = ProbeSnapshot{Qdes, std::move(pr), cryo::SystemResult{}};
    return {Tj, b.over, b.chfRatio};
  };
  const auto evaluate = [&](double Qdes) -> Candidate {
    const double Qtotal = Qdes + sumOthers;
    const cryo::SystemResult cyc = solveCycleAt(Qtotal);
    if (cycleFeasible(cyc, props)) {
      const cryo::FloodedPoolSpec flooded = floodedFromLoop(cyc.loops[kColdLoopIndex], commandedChargeKg);
      const PlateProbe tp =
          probePlate(Qdes, flooded, run.table(flooded), cyc.loops[kColdLoopIndex]);
      if (lastProbe.has_value()) lastProbe->cyc = cyc;  // R1/C2: complete the snapshot
      return {true, tp.Tj, tp.over, tp.chfRatio, cyc};
    }
    return {false, std::numeric_limits<double>::quiet_NaN(), false,
            std::numeric_limits<double>::quiet_NaN(), cyc};
  };

  // feasible(Q_des) = loopFeasible ∧ (Tj ≤ L) ∧ !over. (R1/C3: the STRICT bracketing predicate
  // (Tj < L) retired with the doubling phase — every remaining acceptance is the ≤ L rule.)
  const auto acceptFeasible = [&](const Candidate& c) {
    return c.loopFeasible && c.Tj <= Tlimit && !c.over;
  };
  const auto plateDegenerate = [&](const Candidate& c) {
    return c.loopFeasible && !std::isfinite(c.Tj);
  };
  // bindingConstraint at the final infeasible upper bracket (stage 2 only reaches this when the plate
  // binds): junction → chf (loop is handled by the ceiling check).
  const auto classify = [&](const Candidate& hi) -> std::string {
    return hi.Tj > Tlimit ? "junction" : "chf";
  };

  // Final verification solve at `power` — the RETURNED result. Mirror of finish (index.ts).
  const auto finish = [&](double power, bool converged, const std::optional<cryo::SimWarning>& extra,
                          const std::string& binding, const std::optional<double>& capacity,
                          double turndownFloor) -> cryo::PlateSimResult {
    // R1/C2 (coupled-0.8.0): serve the verification from the accepted probe when it IS that probe —
    // see ProbeSnapshot above for the byte-identity argument. The exact-double key is sufficient:
    // `power` only ever takes the value of a probe point that set loField (lo / hi / xDes / loDes),
    // and loProbe binds at those same sites. The one caller with NO probe behind it — the
    // xDes ≤ 0 LIMIT_UNREACHABLE finish(0) — misses (loProbe is empty there) and replays as before.
    cryo::PlateSimResult result;
    cryo::SystemResult cyc;
    PoolSource poolSource;
    if (loProbe.has_value() && loProbe->Qdes == power) {
      result = std::move(loProbe->plate);
      cyc = std::move(loProbe->cyc);
      // Move-assign leaves the optional ENGAGED around a moved-from snapshot whose Qdes (a
      // trivially-copyable double) SURVIVES the move — a hypothetical second finish() at the same
      // power would silently return an empty result. finish() is terminal today; the reset makes
      // the hazard structural rather than conventional (adversarial-review remediation).
      loProbe.reset();
      // Probes exist only where evaluate() saw a FEASIBLE cycle, so the replayed pool source is the
      // loop by construction (forwardAt would re-derive exactly this branch from the same cyc).
      poolSource = PoolSource::Loop;
      // NOT plateSolves++ — `solves` reports plate forwards actually run (the golden gates'
      // "plate-forward count"), and the cached return runs none. The probe itself ran without a
      // progress channel, so emit the terminal event the replay used to produce (report-only).
      if (onProgress) onProgress(std::optional<double>(100.0), cryo::plate::kDoneProgressNote);
    } else {
      ForwardOut fo = forwardAt(input, run, commandedChargeKg, props, backend, power + sumOthers,
                                Qref, seedCache, loField, onProgress, index, power);
      plateSolves++;
      result = std::move(fo.result);
      cyc = std::move(fo.cyc);
      poolSource = fo.poolSource;
    }
    // C-2 (v0.6 review): surface the final operating point's cycle envelope (near-critical /
    // subatmospheric at a loop-limited ceiling) — merge the SAME curated set the coupled-forward path
    // merges, after the plate warnings and before the SOLVEFOR_* verdict. Mirror of index.ts.
    mergeCuratedCycleWarnings(result.warnings, cyc);
    const double achieved = cryo::plate::measureJunction(result, rect);
    // D-V4-8 parity (mirror of index.ts): the coupled route is ALWAYS a flooded pool, so the
    // burnout bound is always requested — but probePlate above keeps only `.over` and discards
    // `.evaluable`, and nothing re-measured it here. A From-cycle solve whose accepted state has
    // chfEvaluable == false reported an allowable power with bindingConstraint "junction" plus a
    // "CHF ratio 0.0 %" row and NO tell, while the same geometry on the plate-local route warned.
    // The DISCLOSURE was lost, not the bound (`over` is ANDed into both feasibility predicates).
    // Emitted before `extra` so the warning order matches the web twin. (`input` is unused by
    // measureBurnout for Chf — it reads the result's flooded CHF block, cached with the probe.)
    if (std::isfinite(achieved) &&
        !cryo::plate::measureBurnout(result, input, cryo::plate::PoolBurnout::Chf).evaluable) {
      result.warnings.push_back(
          W("SOLVEFOR_BURNOUT_UNBOUNDED", cryo::WarningSeverity::Warning,
            "solveFor(\"" + label +
                "\"): the pool-boiling burnout bound could not be evaluated (critical heat flux "
                "unavailable at the pool state) — the allowable power is limited by the junction "
                "temperature ONLY; verify it against the pool's dryout limit separately."));
    }
    if (extra.has_value()) result.warnings.push_back(*extra);
    if (binding == "loop") {
      result.warnings.push_back(
          W("SOLVEFOR_LOOP_LIMITED", cryo::WarningSeverity::Warning,
            "solveFor(\"" + label +
                "\"): the allowable power is capped by the attached cycle — the loop has no "
                "sub-critical operating point above this load, though the die stays under its junction limit."));
    }
    cryo::SolveForResult sfr;
    sfr.label = label;
    sfr.method = "bisection";
    sfr.solves = plateSolves;
    sfr.converged = converged;
    if (std::isfinite(power)) sfr.allowablePower = power;
    if (std::isfinite(achieved)) sfr.achievedJunctionTemp = achieved;
    sfr.bindingConstraint = binding;
    attachLoopReadout(sfr, cyc, poolSource, seedCache);
    if (sfr.loop.has_value()) {
      // NOTE-8 (v0.6 review): mirror index.ts's `capacity !== undefined && Number.isFinite(capacity)`
      // belt exactly (behaviorally identical — capacity is always finite when bounded — but faithful).
      if (capacity.has_value() && std::isfinite(*capacity)) sfr.loop->capacity = *capacity;
      if (std::isfinite(turndownFloor)) sfr.loop->turndownFloor = turndownFloor;
    }
    result.solveForResult = std::move(sfr);
    stampCoupledProvenance(result);
    return result;
  };

  const auto notConverged = [&](const std::string& why) -> cryo::PlateSimResult {
    double totalInput = 0;
    for (const auto& r : input.load.sources) totalInput += r.power;
    ForwardOut fo = forwardAt(input, run, commandedChargeKg, props, backend, totalInput, Qref,
                              seedCache, warmField, onProgress, std::nullopt, std::nullopt);
    plateSolves++;
    // C-2 (v0.6 review): merge the input-powers operating point's curated cycle envelope (D3:
    // finish() AND notConverged()). Byte-safe for the goldens — none reach notConverged. Mirror.
    mergeCuratedCycleWarnings(fo.result.warnings, fo.cyc);
    fo.result.warnings.push_back(W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                                   "solveFor(\"" + label + "\") could not determine an allowable power (" +
                                       why + ") — solved forward at the input powers instead."));
    cryo::SolveForResult sfr;
    sfr.label = label;
    sfr.method = "bisection";
    sfr.solves = plateSolves;
    sfr.converged = false;
    attachLoopReadout(sfr, fo.cyc, fo.poolSource, seedCache);
    fo.result.solveForResult = std::move(sfr);
    stampCoupledProvenance(fo.result);
    return std::move(fo.result);
  };

  const auto fmt1 = [](double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.1f", v);
    return std::string(buf);
  };
  const auto fmt3 = [](double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.3f", v);
    return std::string(buf);
  };

  // === STAGE 1 (cycle-only): the loop capacity ceiling x + the turndown floor (D-V6-1) ==========
  if (!(std::isfinite(Qref) && Qref > 0) || !cycFeasibleAt(Qref)) {
    return notConverged("the attached cycle does not converge at its reference load");
  }
  // v0.7.2 (Lane C): the capacity ceiling and the turndown floor are independent searches over the
  // same pure predicate, so they run CONCURRENTLY when the caller handed us a second property
  // backend (see runStage1 for the full design + the byte-identity argument). auxProps null ⇒ the
  // pre-Lane-C sequential pair, unchanged.
  const Stage1Out stage1 = runStage1(cycFeasibleAt, cycleSpec, Qref, auxProps,cancelled);
  const LoopCap cap = stage1.cap;
  const double x = cap.x;
  const double tf = stage1.turndownFloor;
  const std::optional<double> capacity = cap.bounded ? std::optional<double>(x) : std::nullopt;
  const double xDes = x - sumOthers;

  // === STAGE 2 (plate): the junction/burnout bound y, ANCHORED at x (D-V6-1) ====================
  if (xDes <= 0) {
    return finish(0, true,
                  W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the attached cycle has no sub-critical operating point even at zero "
                        "designated power (the other sources alone exceed the loop capacity) — the "
                        "allowable power is 0 W."),
                  "loop", capacity, tf);
  }

  const Candidate cCeil = evaluate(xDes);
  if (plateDegenerate(cCeil))
    return notConverged("the probe at the loop ceiling " + fmt1(xDes) + " W is not finite");
  if (acceptFeasible(cCeil)) {
    loField = probeField;
    loProbe = std::move(lastProbe);  // R1/C2: the replay-cache binding rides every loField update
    lastProbe.reset();  // fail-safe: a hypothetical re-bind must MISS (empty), never hit a moved-from
    return finish(xDes, true, std::nullopt, "loop", capacity, tf);
  }

  /**
   * R1/C3 (coupled-0.8.1) — CERTIFIED-CEILING bracket + floor-probe demotion.
   *
   * cCeil is already a certified INFEASIBLE upper endpoint (we are past the acceptFeasible return),
   * so it seeds the bracket directly: hi = xDes, hiC = cCeil, and `hi` only ever moves DOWN. The
   * v0.6 doubling phase — and its `if (hi <= lo) hi = xDes` / rect.power ≥ xDes paths that RE-RAN
   * evaluate(xDes) — is deleted outright. That re-probe was not verbatim: it re-ran the identical
   * designated power under a DIFFERENT warm field (the v0.7 cross-candidate chain), so within the
   * closure's ~2e-3 K noise it could contradict cCeil's verdict and flip the loop/junction
   * classification at the old bracketFeasible(th)-at-xDes exit on noise alone. Loop-limited
   * classification remains reachable exactly where it is CERTIFIED: the acceptFeasible(cCeil)
   * return above and the xDes ≤ 0 return.
   *
   * The turndown-floor probe (cLo) is DEMOTED to a fallback. It exists to certify
   * SOLVEFOR_LIMIT_UNREACHABLE ("even the minimum sustainable load is infeasible") and to seed the
   * bracket's feasible side — but when the AUTHORED power (the old bracket start) is itself
   * feasible, it already IS a feasible lo, and the floor probe proves nothing the search needs:
   * if ANY feasible point exists, LIMIT_UNREACHABLE is false by definition. So the authored power
   * is probed first (interior points only), and the floor is probed only when that probe is
   * infeasible or out of range. Certification is UNCHANGED where it matters: LIMIT_UNREACHABLE is
   * still issued only after an actual infeasible floor probe, still classified from that probe,
   * still landed at loDes — and finish() still replays that probe (the C2 cache binds on it).
   *
   * The hybrid-secant loop below keeps the C3 shape (width() exit, Tj-resolution exit, guard band,
   * kSolveForMaxBisections cap, feasible-side landing). On a junction-bound bracket the secant is
   * insensitive to the wider initial span (near-affine Tj — see nextProbe); on a CHF-bound bracket
   * the loop bisects [lo, hi] by midpoint — since 2026-08-17 terminated by the CHF-margin
   * resolution exit (chfResolved below) once the bracket's chfRatio span is inside the closure's
   * own margin resolution, instead of grinding to the 1e-4-relative width() floor.
   * `loTj` tracks the junction temperature AT `lo` for the secant and follows every lo update,
   * exactly as before (`loRatio` rides the same updates for chfResolved).
   */
  double hi = xDes;
  Candidate hiC = cCeil;
  double lo = std::numeric_limits<double>::quiet_NaN();
  double loTj = std::numeric_limits<double>::quiet_NaN();
  // CHF-resolution exit: the stashed chfRatio AT `lo` (NaN when unknown/inevaluable). Follows
  // every lo update, exactly like loTj.
  double loRatio = std::numeric_limits<double>::quiet_NaN();
  bool haveLo = false;
  const double loDes = std::max(0.0, tf - sumOthers);
  const double p0 = std::min(rect.power > 0 ? rect.power : cryo::plate::kSolveForDefaultHiW, xDes);
  if (loDes < p0 && p0 < xDes) {
    const Candidate c0 = evaluate(p0);
    if (plateDegenerate(c0)) return notConverged("the probe at " + fmt1(p0) + " W is not finite");
    if (acceptFeasible(c0)) {
      loField = probeField;
      loProbe = std::move(lastProbe);  // R1/C2: the replay-cache binding rides every loField update
      lastProbe.reset();  // fail-safe: a hypothetical re-bind must MISS, never hit a moved-from
      lo = p0;
      loTj = c0.Tj;
      loRatio = c0.chfRatio;
      haveLo = true;
    } else {
      hi = p0;
      hiC = c0;
    }
  }
  if (!haveLo) {
    const Candidate cLo = evaluate(loDes);
    if (plateDegenerate(cLo)) return notConverged("the probe at " + fmt3(loDes) + " W is not finite");
    loField = probeField;
    loProbe = std::move(lastProbe);  // R1/C2: the replay-cache binding rides every loField update
    lastProbe.reset();  // fail-safe: a hypothetical re-bind must MISS, never hit a moved-from
    if (!acceptFeasible(cLo)) {
      return finish(loDes, true,
                    W("SOLVEFOR_LIMIT_UNREACHABLE", cryo::WarningSeverity::Warning,
                      "solveFor(\"" + label +
                          "\"): even the minimum sustainable load keeps the junction above its limit — "
                          "no feasible power exists; the allowable power is the minimum sustainable load."),
                    classify(cLo), capacity, tf);
    }
    lo = loDes;
    loTj = cLo.Tj;
    loRatio = cLo.chfRatio;
  }
  /**
   * R1/C3 refinement (measured): a CHF-OVER ceiling gives the secant no usable signal — Tj is not
   * the binding function on an `over` endpoint (the 0.7.2 tjResolved exclusion's argument), so a
   * wide [lo, xDes] bracket under a CHF-over cCeil would grind hi down by midpoint / guard-band
   * steps (measured +3 probes on the CHF-bound reference leg vs the v0.6 doubling). Restore the
   * v0.6 geometric tightening for EXACTLY that case: double UP from the feasible lo until an
   * interior infeasible point tightens hi. Unlike v0.6 this never probes xDes itself (cCeil stays
   * the certified endpoint; the candidate is strictly below it), and it never runs when the
   * ceiling is infeasible on the junction alone — the secant's own regime, where a wide bracket
   * costs nothing (near-affine Tj). `lo > 0` guards the degenerate floor-at-zero shape, whose
   * bracket was equally wide pre-C3 (the old flow re-probed xDes there and midpoint-bisected).
   */
  while (hiC.over && hi >= xDes && lo > 0 && lo * 2 < xDes) {
    const double next = lo * 2;
    const Candidate cd = evaluate(next);
    if (plateDegenerate(cd)) return notConverged("the probe at " + fmt1(next) + " W is not finite");
    if (acceptFeasible(cd)) {
      loField = probeField;
      loProbe = std::move(lastProbe);  // R1/C2: the replay-cache binding rides every loField update
      lastProbe.reset();  // fail-safe: a hypothetical re-bind must MISS, never hit a moved-from
      lo = next;
      loTj = cd.Tj;
      loRatio = cd.chfRatio;
    } else {
      hi = next;
      hiC = cd;
    }
  }
  int iter = 0;
  const auto width = [&]() {
    return std::max(cryo::plate::kSolveForIntervalRel * hi, cryo::plate::kSolveForIntervalAbsW);
  };
  /**
   * v0.7 item 1 — HYBRID SECANT probe selection. This is the ONLY thing that changed in the stage-2
   * root-find: the bracket invariant (feasible lo, infeasible hi), the two feasibility boundaries, the
   * width() exit, the kSolveForMaxBisections cap and the lo=feasible-side landing are all untouched,
   * so a probe policy change can never alter WHICH answer is admissible — only how fast it is found.
   *
   * WHY: on the junction-bound branch, Tj(Q_des) is very nearly AFFINE (conduction is linear in the
   * load; the Cooper pool closure adds mild curvature through h ∝ q″^0.67), so the root of
   * Tj(Q) = Tlimit is what the bracket is actually hunting. Bisection ignores the two junction
   * temperatures it already paid for and needs log2(span/width) ≈ 14 probes; the secant through
   * (lo, loTj)–(hi, hiTj) lands near the root immediately. Each probe is a cycle solve + sat table +
   * FLOODED plate solve, so this is the most expensive place in the run to throw information away.
   *
   * WHEN (all four conditions, else plain midpoint — the conservative default):
   *   - both endpoints have FINITE Tj (a loop-infeasible endpoint carries NaN, and `lo` may never have
   *     been probed with a finite Tj at all);
   *   - lo is genuinely under the limit (loTj < Tlimit);
   *   - hi's INFEASIBILITY IS THE JUNCTION (hiTj > Tlimit). When hi is infeasible on CHF or the loop
   *     instead, Tj is not the binding function there and its secant would extrapolate the wrong curve
   *     entirely — midpoint is the honest choice.
   * The clamp to [lo + 0.1·span, hi − 0.1·span] is what makes this SAFE rather than merely fast: a pure
   * secant can propose a point arbitrarily close to an endpoint and stall forever, so the guard band
   * forces every probe to remove ≥10 % of the bracket. That is a WEAKER per-step guarantee than
   * bisection's 50 % (0.9^n vs 0.5^n), so a hypothetical rig that clamped on every single probe AND
   * landed feasible every time could reach kSolveForMaxBisections with the bracket still ≈1.5 % of its
   * initial span — which is not a correctness hole: that path already exists, reports the best FEASIBLE
   * iterate, and says so with SOLVEFOR_NOT_CONVERGED. It also needs Tj to be strongly CONVEX near the
   * root, and pool boiling is the opposite (h rises with flux, so ΔT ∝ q″^0.33 makes Tj concave) — on a
   * concave Tj the chord root sits at or above the true root, every clamped probe lands infeasible, and
   * the bracket collapses by 90 % per step instead.
   *
   * DETERMINISM: a pure, closed-form function of two already-computed probe values and the bracket —
   * no adaptivity, no history, no tolerance-dependent branching, and every guard is a total comparison
   * (the NaN cases fall through to midpoint rather than propagating).
   */
  const auto nextProbe = [&]() -> double {
    const double span = hi - lo;
    const double mid = 0.5 * (lo + hi);
    const double hiTj = hiC.Tj;
    if (!std::isfinite(loTj) || !std::isfinite(hiTj)) return mid;
    if (!(loTj < Tlimit) || !(hiTj > Tlimit)) return mid;
    const double secant = lo + ((Tlimit - loTj) * span) / (hiTj - loTj);
    if (!std::isfinite(secant)) return mid;
    const double guard = kSecantGuardFraction * span;
    const double qLo = lo + guard;
    const double qHi = hi - guard;
    if (secant < qLo) return qLo;
    if (secant > qHi) return qHi;
    return secant;
  };
  /**
   * v0.7 amendment 1 — the SECOND stage-2 termination condition, sitting alongside (never replacing)
   * the width() power tolerance: the bracket is DONE once its two endpoints are indistinguishable to
   * the pool solve, i.e. the Tj SPAN across it is inside kStage2TjResolutionK. See that constant for
   * the full rationale (width() asks for ≈1e-3 K on a 0.25 K/W rig, ~50× under the closure's 0.05 K
   * wall tolerance, so the tail of the search bisects the closure's own noise).
   *
   * GUARDED to junction-bound brackets only — both endpoints finite AND hi infeasible ON THE JUNCTION
   * (hiTj > Tlimit). A CHF-bound or loop-bound upper endpoint carries a Tj that is not the binding
   * signal (it can even be far BELOW the limit), so its Tj span says nothing about how resolved the
   * answer is; loop-bound brackets keep the pure width() rule, and CHF-bound brackets carry a
   * resolution exit of their own on THEIR signal (chfResolved below, 2026-08-17).
   *
   * This is a CONVERGED exit, not a give-up: the landing is unchanged (`lo`, the feasible side, which
   * satisfies cycle feasibility ∧ Tj ≤ Tlimit ∧ !over), and `classify(hiC)` necessarily reads
   * "junction" here. Only the kSolveForMaxBisections cap still produces SOLVEFOR_NOT_CONVERGED — which
   * is why the post-loop guard below tests !tjResolved() too: without that, EVERY junction-bound solve
   * that exits on this condition would emit a spurious SOLVEFOR_NOT_CONVERGED.
   */
  const auto tjResolved = [&]() -> bool {
    // A CHF-over upper endpoint is not a pure junction bracket even when its
    // temperature also exceeds the limit; its Tj span cannot resolve the binding
    // burnout boundary.
    if (hiC.over) return false;
    const double hiTj = hiC.Tj;
    if (!std::isfinite(loTj) || !std::isfinite(hiTj)) return false;
    if (!(hiTj > Tlimit)) return false;  // CHF/loop-bound upper endpoint: Tj is not the signal
    return hiTj - loTj < kStage2TjResolutionK;
  };
  /**
   * The CHF-MARGIN RESOLUTION EXIT (2026-08-17, both engines — the plate-local controller's twin,
   * simulate.cpp chfResolved; constant + derivation in cryo/plate/solve_for.hpp): the population
   * tjResolved refuses — a burnout-signal (`over`) upper endpoint — terminates once the span of
   * the STASHED chfRatio across the bracket is inside kSolveForChfResolutionRel. The ratios are
   * the same values the `over` verdicts were decided from (measureBurnout's stash, carried on the
   * Candidate), so over(hi) ⇒ ratio(hi) ≥ 1 and feasible lo ⇒ ratio(lo) < 1: the landing's ratio
   * sits in (1 − band, 1) — the same operating point as far as the closure resolves its CHF
   * margin, where the pre-exit width() rule ground the C3-tightened bracket down by midpoint
   * steps against ~1e-3-relative closure noise (the pool warm-start negative result's mechanism,
   * which the coupled cross-candidate warm start feeds on every probe). Loop-infeasible and
   * inevaluable endpoints carry NaN and fall through to the width() rule. CONVERGED landing at
   * `lo`, exactly the tjResolved semantics; classify(hiC) reads 'chf' under the guard unless the
   * final hi is junction-over too (unchanged classification rule).
   */
  const auto chfResolved = [&]() -> bool {
    if (!hiC.over) return false;
    if (!(std::isfinite(loRatio) && std::isfinite(hiC.chfRatio))) return false;
    return hiC.chfRatio - loRatio < cryo::plate::kSolveForChfResolutionRel;
  };
  /**
   * Recorded, accepted (v0.7.2 / Lane C): stage-2 SPECULATIVE OVERLAP — precomputing candidate k+1's
   * cycle solve + sat table on the CPU while candidate k's plate solve runs — was evaluated here and
   * NOT implemented. Four reasons, in the order they kill it:
   *
   *  1. The probe point is not knowable in advance. `nextProbe()` is a pure function of the bracket
   *     AFTER k resolves, and k's verdict (acceptFeasible) is what moves lo or hi — so true
   *     speculation must evaluate BOTH successor points, feasible and infeasible. Every step would
   *     buy one useful cycle solve by paying for two, and the hybrid secant deliberately makes the
   *     two successors far apart (the whole point of item 1), so neither is a usable approximation
   *     of the other.
   *  2. The overlap it targets is the cheap half. Stage 2 costs cycle solve + sat table + FLOODED
   *     PLATE solve, and the plate solve dominates — that is exactly why v0.7 items 4 and 5 attack
   *     it. Speculating the cycle solve overlaps ~10 % of an iteration at 2× the cycle cost, while
   *     the plate solve itself CANNOT be speculated at all: item 4 seeds candidate k+1's Picard loop
   *     from candidate k's converged FIELD, so it does not exist until k finishes.
   *  3. It needs a THIRD property backend (props is thread-confined; see runStage1) and, unlike
   *     stage 1, its output is not a pure boolean that both lanes would compute identically — the
   *     speculative SystemResult and SatTable would be ADOPTED into the returned answer. That moves
   *     a result-bearing value across backends, a far stronger claim than stage 1 makes.
   *  4. It is observably stateful. The speculative lane would write RunCache's bucket table map
   *     (changing WHICH candidate builds a bucket's table, and needing a lock), and a discarded
   *     branch must be proven to leak no warning — but the warning ORDER of a stage-2 solve is
   *     gated exactly (coupled::coupled_golden's warning multiset, the web byte gate).
   *
   * Stage 1 has none of these properties, which is why the concurrency landed there instead: two
   * searches that are independent by construction, both producing a single number from a pure
   * predicate. Revisit only with a design that keeps the speculative lane's output out of the result.
   */
  while (hi - lo > width() && !tjResolved() && !chfResolved() &&
         iter < cryo::plate::kSolveForMaxBisections) {
    const double mid = nextProbe();
    const Candidate tm = evaluate(mid);
    if (plateDegenerate(tm)) return notConverged("the probe at " + fmt3(mid) + " W is not finite");
    if (acceptFeasible(tm)) {
      loField = probeField;
      loProbe = std::move(lastProbe);  // R1/C2: the replay-cache binding rides every loField update
      lastProbe.reset();  // fail-safe: a hypothetical re-bind must MISS (empty), never hit a moved-from
      lo = mid;
      loTj = tm.Tj;
      loRatio = tm.chfRatio;
    } else {
      hi = mid;
      hiC = tm;
    }
    iter++;
  }
  if (hi - lo > width() && !tjResolved() && !chfResolved()) {
    return finish(lo, false,
                  W("SOLVEFOR_NOT_CONVERGED", cryo::WarningSeverity::Warning,
                    "solveFor(\"" + label +
                        "\"): the bisection iteration cap was reached; the reported allowable power "
                        "is the best feasible iterate."),
                  classify(hiC), capacity, tf);
  }
  // P* = lo, the FEASIBLE side: the returned solve satisfies the cycle feasibility, the junction limit,
  // and the pool CHF bound — reached because the POWER bracket closed (width()), the Tj span closed
  // (tjResolved, v0.7 amendment 1), or the chfRatio span closed inside the closure's own CHF-margin
  // resolution (chfResolved, 2026-08-17 both engines). The plate binds below the loop ceiling.
  return finish(lo, true, std::nullopt, classify(hiC), capacity, tf);
}

cryo::PlateSimResult runCoupledPlate(const CoupledPlateArgs& args,cryo::PropsAPI& props,
    cc::ConductionBackend* backend,const ProgressFn& progress,cryo::PropsAPI* auxiliary,
    const std::function<bool()>& cancelled) {
  try {
    cancellationCheckpoint(cancelled);
    auto result=runCoupledPlateImpl(args,props,backend,progress,auxiliary,cancelled);
    cancellationCheckpoint(cancelled);return result;
  } catch(const CoupledCancelled&) {
    cryo::PlateSimResult result;result.error="Coupled solve cancelled; no candidate field was published.";
    result.Tmax=result.TbaseAvg=result.Rjc=result.residual=std::numeric_limits<double>::quiet_NaN();
    result.warnings.push_back({"E16_CANCELLED",cryo::WarningSeverity::Critical,*result.error});return result;
  }
}

}  // namespace cryo::coupled
