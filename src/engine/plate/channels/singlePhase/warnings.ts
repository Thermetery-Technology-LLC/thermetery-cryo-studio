/**
 * E7β — single home for the single-phase waterblock SimWarning codes and message factories
 * (D-E7-10). The three codes are FROZEN at β.0 and registered in the native
 * `warnings_registry.cpp`. The single-phase orchestrator (couple.ts) and the props prep
 * (`prepareSinglePhaseRun`) call these instead of constructing SimWarning literals inline.
 *
 * Honesty model:
 *  - `SP_BOILING_ONSET` (warning): any local wall temperature crossed `Tsat(P)` — the coolant
 *    is actually boiling, so the single-phase h is an UNDER-prediction and the block is being run
 *    past its regime. h stays honestly single-phase (the boiling closure is never invoked); the
 *    warning is the honest flag.
 *  - `SP_HIGH_EXIT_DT` (info): the coolant temperature rise is a large fraction of the available
 *    subcooling — property variation across the channel is significant relative to the
 *    fixed-pressure table.
 *  - `SP_PROPS_RANGE` (critical): the LiquidPropTable could not be built — the solve degraded to
 *    the uniform-h fallback (the E1 table-missing discipline).
 *
 * The E1 split warnings FLOW_MALDISTRIBUTION / CHANNEL_SPLIT_NOT_CONVERGED /
 * CHANNEL_OUTER_NOT_CONVERGED are reused as-is (still meaningful for parallel single-phase
 * channels). LEDINEGG_RISK is DROPPED on this path (single-phase ΔP(ṁ) is monotone — review
 * physics#9): the single-phase orchestrator never emits it.
 */
import type { SimWarning } from '../../../types';

/** Every warning code this path can emit — kept in exact sync with the factories below. */
export const SP_WARNING_CODES = {
  SP_PROPS_RANGE: 'SP_PROPS_RANGE',
  SP_BOILING_ONSET: 'SP_BOILING_ONSET',
  SP_HIGH_EXIT_DT: 'SP_HIGH_EXIT_DT',
} as const;

/**
 * The single-phase liquid-property table could not be built over the requested
 * `[T_in, T_in + ΔT_max]` band at the operating pressure — the single-phase march has no
 * property source, so the solve falls back to the uniform-h (E0) path (the E1 table-missing
 * fallback discipline, D-E7-9).
 */
export function spPropsRange(fluid: string, message: string): SimWarning {
  return {
    code: SP_WARNING_CODES.SP_PROPS_RANGE,
    severity: 'critical',
    message:
      `Single-phase liquid-property table for ${fluid} could not be built ` +
      `(${message}) — fell back to the uniform-h solve.`,
  };
}

/**
 * A local wall temperature crossed the saturation temperature at the operating pressure — the
 * coolant is boiling and the single-phase model under-predicts h (the waterblock is being run
 * past its single-phase regime). The reported h stays honestly single-phase (the boiling closure
 * is never invoked); this warning is the honesty flag (D-E7-10).
 */
export function spBoilingOnset(peakWallT: number, Tsat: number): SimWarning {
  return {
    code: SP_WARNING_CODES.SP_BOILING_ONSET,
    severity: 'warning',
    message:
      `Single-phase waterblock: peak wall temperature ${peakWallT.toFixed(2)} K crossed the ` +
      `saturation temperature Tsat = ${Tsat.toFixed(2)} K at the operating pressure — the coolant ` +
      `is boiling here and the single-phase model under-predicts h; the block is being run past ` +
      `its single-phase regime.`,
  };
}

/**
 * A liquid-property lookup during the single-phase march fell outside the tabulated `[T_in, tHi]`
 * band and was clamped to the nearest endpoint (the sticky LiquidInterp clamp flags) — every
 * property near the affected bin(s) holds the endpoint value, so Re/Pr/h there may be inaccurate.
 * Mirrors the two-phase `PROPS_TABLE_CLAMP` honesty flag; shares the `SP_PROPS_RANGE` code (props
 * out of the single-phase liquid range) at INFO severity — the build-failure form is critical.
 * Review physics#1 / parity#4.
 */
export function spPropsRangeClamp(fluid: string): SimWarning {
  return {
    code: SP_WARNING_CODES.SP_PROPS_RANGE,
    severity: 'info',
    message:
      `Single-phase waterblock: a liquid-property lookup for ${fluid} fell outside the tabulated ` +
      `band and was clamped to the nearest endpoint — Re/Pr/h near the affected bin(s) may be inaccurate.`,
  };
}

/**
 * The coolant temperature rise across the plate is a large fraction of the available subcooling
 * (Tsat − T_inlet) — property variation across the channel is significant relative to the
 * fixed-pressure LiquidPropTable, and the exit is approaching the boiling regime (D-E7-10).
 */
export function spHighExitDt(exitDtK: number, subcoolingK: number): SimWarning {
  return {
    code: SP_WARNING_CODES.SP_HIGH_EXIT_DT,
    severity: 'info',
    message:
      `Single-phase waterblock: coolant temperature rise ΔT = ${exitDtK.toFixed(2)} K is a large ` +
      `fraction of the available subcooling (${subcoolingK.toFixed(2)} K to Tsat) — property ` +
      `variation across the channel is significant and the exit is approaching the boiling regime.`,
  };
}
