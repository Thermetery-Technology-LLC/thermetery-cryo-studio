/**
 * Coupled solve-for-power engine version (D-V5-4). Stamped onto
 * ResultProvenance.coupledEngineVersion (present-IFF the coupled module produced the result) and
 * used by the validation ledger (caseRunner.currentProvenanceVersions/provenanceVersionBumped) to
 * regen-gate a coupled numeric change WITHOUT the version living in the frozen `engine` block.
 * Bump on any coupled-path numeric change (feasibility oracle, PIN_TOL, loop readout) and
 * regenerate the coupled goldens in the same commit. Native twin: cryo::coupled::COUPLED_ENGINE_VERSION.
 *
 * coupled-0.7.1 — the v0.7 warm-start SINGULARITY GUARD: a warm field sampled from a colder
 * pool state falls back to the cold uniform-flux bootstrap when it cannot seed a single pool
 * Robin entry (no submerged face with w > Tsat). Found by the native transliteration lane;
 * also fires (legitimately, ~1e-5 K drift) on the junction rig whose warm field silently
 * seeded zero pool entries under floodVaporH = 40.
 * coupled-0.7.0 — the PROBE-EFFICIENCY change set (see coupled/index.ts's header for the full list):
 * stage-2 hybrid-secant probe selection, a relative stage-1 capacity tolerance, cycle warm-start
 * seeding (cycle/seed.ts), the plate cross-candidate warm start (types.ts PlateWarmStart), and a
 * run-scoped sat-table bucket cache. No physics and no feasibility semantics changed; the first two
 * move where the search lands and the last three change how many evaluations each solve costs, so all
 * five shift result bytes on the coupled path only — the 5 coupled goldens regenerate, the other 38 do
 * NOT (the new cycle/plate seams are byte-identical when their optional inputs are absent).
 */
export const COUPLED_ENGINE_VERSION = 'coupled-0.7.1';
