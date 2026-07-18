/**
 * E7β single-phase (waterblock) engine version (D-E7-15). Stamped onto
 * `result.provenance.engineVersion` ONLY when the single-phase path runs (post-assigned,
 * present-IFF-single-phase) — NEVER into the shared golden `engine` block, which stays frozen
 * at `{cycle, e1}`. Bumping this on a numeric single-phase-path fix is what the goldens:gen
 * provenance gate detects (so the sp fixture can be regenerated without `--force`).
 *
 * Kept in its own leaf module (the `bath/version.ts` precedent) so the contracts (β.0) and the
 * validation provenance gate can reference it before the engine (β.1) exists, and so importing
 * the version never drags in the whole single-phase solver.
 */
export const E7_SP_ENGINE_VERSION = 'e7-sp-0.2.0';
