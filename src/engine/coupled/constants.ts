/** Shared coupled-solver policy constants.  Keep their values and use sites stable: they define
 * deterministic feasibility and table-preparation behaviour. */
export const COLD_LOOP_INDEX = 0;
export const PC_CEILING_FRACTION = 0.95;
export const PIN_TOL = 1e-4;
export const SATTABLE_LO_FACTOR = 0.4;
export const SATTABLE_HI_FACTOR = 1.6;
export const SATTABLE_KNOTS = 128;
export const STAGE1_ABS_W = 0.5;

export const STAGE1_CAPACITY_REL = 5e-4;
export const SATTABLE_BUCKET_RATIO = 1.02;
export const SATTABLE_BUCKET_LN = Math.log(SATTABLE_BUCKET_RATIO);
export const SECANT_GUARD_FRACTION = 0.1;
export const STAGE2_TJ_RESOLUTION_K = 0.05;
/** Cycle-envelope warnings surfaced by coupled forward and verification solves. */
export const CURATED_CYCLE_WARNINGS: ReadonlySet<string> = new Set([
  'SUBATMOSPHERIC_EVAP',
  'NEAR_CRITICAL_COND',
  'CASCADE_DT_INVERTED',
  'HIGH_DISCHARGE_TEMP',
  'HIGH_PRESSURE_RATIO',
  'COMPRESSOR_TURNDOWN_CLAMPED',
  'LOOP_DEEP_VACUUM',
]);
