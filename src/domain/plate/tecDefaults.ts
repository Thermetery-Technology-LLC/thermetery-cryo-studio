/**
 * Default TEC datasheet seed for the Plate-Lab TEC stage UI (E7γ, D-E7-11/D-E7-12).
 *
 * These are the published maxima of a common TEC1-12706 module at a 300 K hot-side reference — the
 * same user-facing datasheet numbers a user would type in, NOT solver knowledge: the (α, R, K)
 * derivation and the coupled solve live entirely in the engine (src/engine/plate/tec/). This seed
 * only pre-fills the entry fields when a user first toggles a TEC on, mirroring how the load-map
 * presets seed geometry (the `designPresets.ts` "user-facing values, no solver constants" posture).
 */
import type { TecStageSpec } from '../../engine/types';

/** TEC1-12706 datasheet maxima @ Th_ref = 300 K, single module, seeded at a modest 3 A drive. */
export function defaultTecStageSpec(): TecStageSpec {
  return { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3 };
}
