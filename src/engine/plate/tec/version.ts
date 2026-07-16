/**
 * E7γ TEC engine version (D-E7-15). Stamped onto `result.provenance` ONLY when the TEC path runs
 * (post-assigned, present-IFF any rect carries `tec`) — NEVER into the shared golden `engine`
 * block, which stays frozen at `{cycle, e1}`. On an E0/flooded base (no provenance of its own)
 * TEC creates the provenance block with `engineVersion = E7_TEC_ENGINE_VERSION`; on an E1/bath
 * base it rides `provenance.tecEngineVersion` so the base version is not overwritten (D-E7-15,
 * review contracts#7). Bumping this on a numeric TEC-path fix is what the goldens:gen provenance
 * gate detects (so a TEC fixture can be regenerated without `--force`).
 *
 * Kept in its own leaf module so the contracts (γ.0) and the validation provenance gate can
 * reference it before the engine (γ.1) exists, and so importing the version never drags in the
 * whole TEC solver (mirrors E1_ENGINE_VERSION / E7_BATH_ENGINE_VERSION living beside their solvers).
 */
export const E7_TEC_ENGINE_VERSION = 'e7-tec-0.1.0';
