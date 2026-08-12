/**
 * Cycle-solver policy constants. SI units throughout.
 */

/**
 * Cycle-engine semantic version — bumped only when the cycle solver's numerics
 * change. Recorded in the validation-ledger fixture metadata (M10.1) so a golden
 * diff can distinguish an intentional numeric change (version bumped in the same
 * commit) from silent drift. It is NOT stamped onto SystemResult — the result
 * shape is unchanged (design D-8).
 */
export const CYCLE_ENGINE_VERSION = 'cycle-2.2.1';

/** Outer iteration cap for the damped-Newton / bisection solver. */
export const MAX_ITERATIONS = 150;

/** Converged when max |scaled residual| drops below this. */
export const SOLVE_TOL = 1e-7;

/**
 * Above this max |scaled residual| the result is reported ok=false with a
 * NO_CONVERGENCE critical warning (never silently-wrong numbers).
 * Residuals are scaled by a characteristic heat flow, so 1e-3 = 0.1%.
 */
export const OK_RESIDUAL = 1e-3;

/** Cap-tube superheat unknown bounds, K. */
export const SH_MIN = 0.5;
export const SH_MAX = 40;

/** Enforced minimum condensing/evaporating pressure ratio. */
export const PC_OVER_PE_MIN = 1.02;

/** Default subcooling at the cascade condenser outlet (low stage), K. */
export const DEFAULT_CASCADE_SUBCOOL = 2;

/** Minimum characteristic heat flow used to scale residuals, W. */
export const Q_CHAR_FLOOR = 50;

/** Below this superheat/subcooling the saturated endpoint is used directly, K. */
export const SAT_EPS_K = 0.05;
