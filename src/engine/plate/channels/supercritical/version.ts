/**
 * E7ζ supercritical (sCO2) engine version (D-E7-29 — EXPERIMENTAL). Stamped onto
 * `result.provenance.engineVersion` ONLY when a supercritical solve produced a result
 * (post-assigned, present-IFF-a-supercritical-solve-produced-a-result — the verified-fact-#7
 * discipline, matching bath/sp) — NEVER into the shared golden `engine` block, which stays frozen
 * at `{cycle, e1}`. The `SC_SUBCRITICAL_PRESSURE` refusal returns a bare result carrying neither
 * this provenance nor `SC_EXPERIMENTAL` (the `BATH_NO_INTERIOR_VOID` precedent).
 *
 * Bumping this on a numeric supercritical-path fix is what the goldens:gen provenance gate detects
 * (so the sc fixture can be regenerated without `--force`). Kept in its own leaf module (the
 * `bath/version.ts` / `singlePhase/version.ts` precedent) so the contracts (ζ.0) and the validation
 * provenance gate can reference it before the engine exists.
 */
export const E7_SC_ENGINE_VERSION = 'e7-sc-0.2.0';
