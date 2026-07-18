/**
 * E8/α meshed-IHS engine version (D-E8-4). Stamped onto `result.provenance.engineVersion` ONLY
 * when an `ihsBlock` is active (present-IFF-ihsBlock-active) — NEVER into the shared golden
 * `engine` block, which stays frozen at `{cycle, e1}`. The meshed IHS runs on the E0 uniform-h
 * base, which stamps no provenance of its own, so an active slab CREATES the provenance block
 * with `engineVersion = E8_IHS_ENGINE_VERSION` (the TEC-on-E0 precedent). Bumping this on a
 * numeric IHS-path fix is what the goldens:gen provenance gate detects (so an IHS fixture can be
 * regenerated without `--force`). It is the SIXTH entry in caseRunner.ts currentProvenanceVersions().
 *
 * Kept in its own leaf module so the validation provenance gate can reference it without dragging
 * in the whole plate solver (mirrors E1_ENGINE_VERSION / E7_*_ENGINE_VERSION beside their solvers).
 */
// D-V4-1: bumped 0.1.0 → 0.2.0. The meshed-IHS ContactSourceResult now carries junctionTempPeak
// (the peak-anchored junction, alongside the unchanged mean junctionTemp); all four e8-ihs golden
// fixtures carry contactSources, and none of them is shared with a non-contact fixture, so this is
// the one engine-version bump that regenerates exactly the affected IHS fixtures without touching
// any contactSources-free golden. The non-IHS contact fixtures (plate-e0-*-contact, the E0/E1
// solve-for pair, plate-tec-e0) have no isolatable owning version — E1/CYCLE live in the frozen
// engine block and E7_TEC is shared with non-contact TEC fixtures — so they regenerate via the
// delete-then-gen missing-file path instead (see the lane report / PLAN-v0.4-batch.md revision).
export const E8_IHS_ENGINE_VERSION = 'e8-ihs-0.2.0';
