/**
 * Coupled solve-for-power engine version (D-V5-4). Stamped onto
 * ResultProvenance.coupledEngineVersion (present-IFF the coupled module produced the result) and
 * used by the validation ledger (caseRunner.currentProvenanceVersions/provenanceVersionBumped) to
 * regen-gate a coupled numeric change WITHOUT the version living in the frozen `engine` block.
 * Bump on any coupled-path numeric change (feasibility oracle, PIN_TOL, loop readout) and
 * regenerate the coupled goldens in the same commit. Native twin: cryo::coupled::COUPLED_ENGINE_VERSION.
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
export const COUPLED_ENGINE_VERSION = 'coupled-0.7.2';
