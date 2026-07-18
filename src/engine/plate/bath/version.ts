/**
 * E7α bath engine version (D-E7-15). Stamped onto `result.provenance.engineVersion` ONLY when
 * the bath path runs (post-assigned, present-IFF-bath-solved) — NEVER into the shared golden
 * `engine` block, which stays frozen at `{cycle, e1}`. Bumping this on a numeric bath-path fix
 * is what the goldens:gen provenance gate detects (so a bath fixture can be regenerated without
 * `--force`).
 *
 * Kept in its own leaf module so the contracts (α.0) and the validation provenance gate can
 * reference it before the engine (α.1) exists, and so importing the version never drags in the
 * whole bath solver (mirrors E1_ENGINE_VERSION living beside its solver).
 */
export const E7_BATH_ENGINE_VERSION = 'e7-bath-0.3.0';
