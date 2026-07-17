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
export const E8_IHS_ENGINE_VERSION = 'e8-ihs-0.1.0';
