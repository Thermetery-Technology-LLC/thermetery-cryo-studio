/**
 * E9/α transient engine version (D-E9-11). Stamped onto the native `plate-e9-*` golden family's
 * TransientResult provenance and carried in `cryo::plate::E9_ENGINE_VERSION` (the native twin in
 * `native/libs/plate/include/cryo/plate/transient.hpp`). Bump + regenerate semantics are identical
 * to `E1_ENGINE_VERSION` / `COUPLED_ENGINE_VERSION`.
 *
 * The α transient orchestration is NATIVE-ONLY (D-E9-2): the web engine runs only the mirrored
 * mass-term primitive (the `fdm` module-parity golden), never the transient march. This module is
 * therefore the version-only WEB HOME of the constant (the `bath`/`tec`/`ihs` `version.ts` house
 * pattern) — it has no web solver consumer and is deliberately NOT wired into
 * `caseRunner.currentProvenanceVersions()` (no web-generated golden stamps it; the native golden
 * family owns its provenance gate). It exists so the two engines share one spelled constant and a
 * future web transient port has its home already carved. The shared spelling IS gated:
 * `version.test.ts` pins this constant against the `engineVersion` stamped inside every committed
 * `validation/golden/expected/native-transient/*.json` dump (review F-8), so a native bump without
 * regeneration byte-fails natively and a regeneration without moving this constant fails here.
 */
export const E9_ENGINE_VERSION = 'e9-0.1.0';
