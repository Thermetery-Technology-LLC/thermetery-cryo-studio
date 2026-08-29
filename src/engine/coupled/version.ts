/**
 * Coupled solve-for-power engine version (D-V5-4). Stamped onto
 * ResultProvenance.coupledEngineVersion (present-IFF the coupled module produced the result) and
 * used by the validation ledger (caseRunner.currentProvenanceVersions/provenanceVersionBumped) to
 * regen-gate a coupled numeric change WITHOUT the version living in the frozen `engine` block.
 * Bump on any coupled-path numeric change (feasibility oracle, PIN_TOL, loop readout) and
 * regenerate the coupled goldens in the same commit. Native twin: cryo::coupled::COUPLED_ENGINE_VERSION.
 *
 * (NO BUMP) E12δ COUPLED HONESTY FIXES (2026-08-28, feat/jet-from-cycle) — #60 AC-3 and #57's
 * coupled half. Two coupled-visible output changes, both confined to runs that were ALREADY
 * refusing or dropping the jet credit, so nothing that previously produced a number produces a
 * different one:
 *   • an out-of-contract `circulationRatio` now hard-drops as `circulationRatioOutOfRange`
 *     instead of the generic `fromCycleUnresolved`. The RESOLVER's behavior is unchanged — it
 *     already refused exactly these values (E12γ/#60); only the reason spelling the plate seam
 *     prints for them moves, and only for specs the readers already reject.
 *   • JET_FLOW_FROM_CYCLE gains a trailing verdict clause when the landing granted no jet credit.
 *     Same code, same `info` severity, same registry row; only the human text moves, and only on
 *     a run that already carried a JET_CHF_DROPPED.
 * Not a version event by this ledger's own rule: no committed fixture authors an out-of-contract
 * CR, and no committed fixture carries a from-cycle drive that hard-drops — the from-cycle golden
 * lands with the credit APPLIED, so its disclosure is byte-unchanged. Proved, not asserted:
 * goldens:check byte-matches every committed case across the change. THE NEXT BUMP is unchanged
 * from E12's statement below.
 *
 * (NO BUMP) E12γ FROM-CYCLE JET DRIVE (2026-08-19, feat/jet-from-cycle) — the same decision as
 * E12's below, on a change that DOES touch coupled code, which is why it is owed an entry rather
 * than assumed to inherit one. The coupled layer gained the resolution itself: at each of the
 * three carryJetSpec sites a jet whose drive is `fromCycle` has its array-total flow rewritten
 * from the solved cold loop as mdot*(1-x_in)*CR/rhoF(P_pool) before the plate solve sees it, plus
 * the info-severity JET_FLOW_FROM_CYCLE disclosure that says what was used. Still not a version
 * event, because this ledger records MOVEMENT and nothing that was previously expressible moves:
 * the drive is a NEW optional field on an already-opt-in spec (`fromCycle` absent ⇒ the spec is
 * byte-identical to a pre-E12γ one and takes the identical path), the new hard-drop reason
 * `fromCycleUnresolved` is reachable only from a spec that authors the new field, and the new
 * warning fires only when a from-cycle drive actually resolves. Outputs are purely ADDITIVE.
 * Proved, not asserted: goldens:check byte-matches all 46 pre-E12γ fixtures and
 * `git diff --diff-filter=M b89c7b5..978a9d6 -- validation/golden/expected` is EMPTY (it is empty
 * against main@d260749 too, so the whole jet train has modified no expected byte). The 47th
 * fixture, coupled-singlestage-r290-jet-fromcycle-chf, is authored against these live tags and
 * lands 96.09375 → 151.25 W with binding `chf` on both engines. The bump-would-cost-bytes argument
 * from E12 applies here unchanged and is now one fixture stronger. Evidence:
 * validation/reports/jet-fromcycle-978a9d6.txt. THE NEXT BUMP is unchanged from E12's statement
 * below.
 *
 * (NO BUMP) E12 jet-impingement effective-CHF, tier 1 (2026-08-18, feat/jet-chf-tier1) —
 * deliberately NOT a version event, recorded so the jet arc is a decision in this ledger rather
 * than a gap. Bump-on-numeric-change is the rule, and nothing coupled that was previously
 * expressible changed: `FloodedJetSpec` is opt-in, absent from every pre-E12 input, and with it
 * absent the flooded peak walk keeps every value's identity (q/1.0 is exact in IEEE-754). The
 * coupled surface added is carryJetSpec — it re-attaches a USER-AUTHORED jet spec at the three
 * sites where a cycle-derived pool spec becomes a candidate's spec, and re-attaches nothing when
 * there is nothing to re-attach. Bumping anyway would be actively harmful here: this constant sits
 * inside caseRunner's provenanceVersionBumped gate, so a cosmetic bump would force the five
 * committed coupled goldens to regenerate for a change that moved none of their numerics — the
 * opposite of what a bump is for. (Wording corrected on review: the coupled-0.9.0 entry directly
 * above frames the SAME provenance-strings-only regeneration of the SAME five fixtures as "the
 * recorded byte-identity proof", so calling it a VIOLATION here contradicts the precedent this
 * ledger sets. The decision stands on its own terms — a movement ledger should not record a
 * movement that did not happen — and the byte cost is a reason not to pay it, not a violation.) Evidence: the 12-leg jet-absent
 * dump-SHA matrix (incl. cp-loop / cp-jn / cp-chf) byte-identical vs main@d260749, and
 * goldens:check byte-matching all 43 pre-E12 fixtures — validation/reports/jet-chf-tier1-5dda2d6.txt.
 * THE NEXT BUMP: the first change that MOVES an already-shipped jet-enabled population — a
 * correlation retune, a cap change, or an F1-driven retune of SOLVEFOR_CHF_RESOLUTION_REL — takes
 * coupled-0.10.0 / native-0.4.0 (MINOR, the coupled-0.9.0 "landings MOVE" precedent) and
 * regenerates the three E12 fixtures with it.
 *
 * coupled-0.9.0 — CHF-MARGIN RESOLUTION EXIT on the stage-2 bracket (2026-08-17, both engines —
 * the plate-local controller's twin; constant + derivation at SOLVEFOR_CHF_RESOLUTION_REL,
 * src/engine/plate/solveFor.ts; native twin cryo::plate::kSolveForChfResolutionRel). A
 * burnout-signal (`over`) bracket — the population the Tj-resolution exit deliberately refuses —
 * terminates once the span of the stashed chfRatio across it is inside the flooded closure's own
 * margin resolution (5e-3, relative to the CHF denominator), landing `lo` CONVERGED. MINOR bump:
 * CHF-bound stage-2 landings MOVE (fewer probes, a landing conservative by up to the band). NO
 * committed coupled golden exercises a multi-probe CHF bracket (the five land loop×4 /
 * junction×1), so the five fixtures regenerate with provenance-strings-only diffs — the recorded
 * byte-identity proof that loop- and junction-bound coupled solve-for is frozen.
 *
 * coupled-0.8.0 — R1/C2 (2026-08-15): finish()'s verification solve is served from the ACCEPTED
 * probe when it replays that probe — which, since the 0.7.2 remediation bound verification to the
 * accepted probe's input warm field, it does byte-identically BY CONSTRUCTION (same designated
 * power, same deterministic cycle solve, same bucket table, same warm-field input, plus the
 * probe's own burnout diagnostics retained beside it; see solveFor.ts's ProbeSnapshot note for
 * the full argument). The returned result is still a verified solve at the returned power —
 * verified by the very probe whose solve the search landed on: the ACCEPTING lo probe on
 * converged paths, and the certifying (rejected) floor probe on the LIMIT_UNREACHABLE-at-floor
 * path, where the replay proves the landing infeasible rather than admitting it
 * (adversarial-review wording fix). The ONLY observable movement is
 * `solveForResult.solves`, which honestly drops by one on every replayed finish (it counts plate
 * forwards actually run), plus this provenance string — which is exactly what the five
 * regenerated coupled goldens' diffs show, and is the recorded byte-identity proof. Paths with no
 * probe behind them (the infeasible-at-zero finish(0)) and every notConverged/bad-source path
 * replay as before.
 *
 * coupled-0.8.1 — R1/C3 (2026-08-15): CERTIFIED-CEILING stage-2 bracket + floor-probe demotion.
 * The infeasible ceiling probe (cCeil) now seeds the bracket's upper endpoint directly — the
 * doubling phase, whose `hi = xDes` paths RE-RAN the ceiling's designated power under a different
 * warm field (and could contradict cCeil's verdict within the closure's ~2e-3 K noise, flipping
 * the loop/junction classification on noise), is deleted; and the turndown-floor probe runs only
 * when the authored-power probe is infeasible or out of range (a feasible authored power already
 * seeds the bracket, and LIMIT_UNREACHABLE is false by definition once any feasible point
 * exists). Guarantees unchanged: LIMIT_UNREACHABLE is still certified only by an actual
 * infeasible floor probe (same landing, same classification), loop-limited classification lives
 * at its two certified sites (acceptFeasible(cCeil) and xDes <= 0), and the hybrid-secant loop
 * (width + Tj-resolution exits, cap, feasible-side landing) is untouched. Probe COUNT and ORDER
 * change — the warm-start chain reorders — so bracket-path landings move within the closure's own
 * resolution and the five coupled goldens regenerate.
 *
 * coupled-0.7.2 — the 2026-08-12 ADVERSARIAL-REVIEW REMEDIATION of the coupled perf epic. Three of
 * the nine findings move coupled result bytes and therefore land here:
 *   • finish/probe IDENTITY (finding 0): `finish` re-solved the landing power with the LAST probe's
 *     warm field instead of the field that was INPUT to the accepting `lo` probe, so the published
 *     solve was no longer the probe that established feasibility and could report
 *     achievedJunctionTemp above maxJunctionTemp with converged:true. The search now tracks that
 *     field (`loField`) and hands it to finish — byte-identity restored, gated by a junction-bound
 *     achieved ≤ limit assertion on both engines.
 *   • tjResolved CHF GUARD (finding 1): the Tj-resolution exit never tested `hiC.over`, so an upper
 *     endpoint infeasible on BOTH CHF and junction could fire it — contradicting the documented
 *     "cannot be reached on a CHF-bound bracket" invariant. `if (hiC.over) return false;` restores it.
 *   • warm-start ADEQUACY + DIVERGENCE RESTART (finding 4, MAJOR): warmWallUsable accepted a field
 *     whose seeded Cooper conductance could not carry the applied load (the marginal band just under
 *     the previous wall band's top), and the Picard loop had no divergence detection — the 12-eval cap
 *     shipped a garbage best-fNorm iterate with no tell probePlate reads. Two layers now close it
 *     (plate/flooded/index.ts WARMSTART_MAX_IMPLIED_SUPERHEAT_K / WARMSTART_DIVERGENCE_FNORM_K).
 * The other six findings are comment/policy-only (the stale seeded-cycle wording, the sat-table
 * bucket knife-edge sizing note) or native-only (the CoolProp errstring mutex, the stage-1 thread
 * spawn-failure degrade) and move no bytes.
 *
 * coupled-0.7.1 — the v0.7 warm-start SINGULARITY GUARD: a warm field sampled from a colder
 * pool state falls back to the cold uniform-flux bootstrap when it cannot seed a single pool
 * Robin entry (no submerged face with w > Tsat). Found by the native transliteration lane;
 * also fires (legitimately, ~1e-5 K drift) on the junction rig whose warm field silently
 * seeded zero pool entries under floodVaporH = 40.
 * coupled-0.7.0 — the PROBE-EFFICIENCY change set (see coupled/index.ts's header for the full list):
 * stage-2 hybrid-secant probe selection, a relative stage-1 capacity tolerance, cycle warm-start
 * seeding (cycle/seed.ts; wired then WITHDRAWN after measurement — the seam is byte-neutral when
 * absent, and this module never passes it), the plate cross-candidate warm start (types.ts
 * PlateWarmStart), and a run-scoped sat-table bucket cache. No physics and no feasibility semantics
 * changed; the first two move where the search lands and the last two change how many evaluations each
 * solve costs, so FOUR of the five shift result bytes on the coupled path only (the withdrawn seeding
 * shifts none) — the 5 coupled goldens regenerate, the other 38 do NOT (the new cycle/plate seams are
 * byte-identical when their optional inputs are absent).
 */
export const COUPLED_ENGINE_VERSION = 'coupled-0.9.0';
