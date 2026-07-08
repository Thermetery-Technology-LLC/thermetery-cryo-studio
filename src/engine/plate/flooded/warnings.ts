/**
 * E4/P2 M1 — single home for the flooded-pool solver SimWarning codes and
 * message factories (same pattern as ../channels/warnings.ts: the solver
 * modules call these instead of constructing SimWarning literals inline).
 *
 * The message strings are PINNED: the native transliteration lane byte-copies
 * them 1:1 (parity tests compare warning messages verbatim). Do not reword.
 *
 * Threshold model:
 *  - FLOODED_CHF_MARGIN: peak submerged-face flux vs the Zuber (1959)
 *    flat-plate CHF; 'warning' at ratio >= 0.7, 'critical' at ratio >= 1.0.
 *    This is a THRESHOLD CHECK, not a dryout prediction — the message says so.
 *  - COOPER_RANGE: Cooper (1984) fitted envelope pr in [0.001, 0.9],
 *    M in [2, 200] g/mol; outside it the pool-boiling h is extrapolated.
 */
import type { SimWarning } from '../../types';

/** Every warning code this module can emit — kept in exact sync with the factories below. */
export const FLOODED_WARNING_CODES = {
  FLOOD_LEVEL_CLAMPED: 'FLOOD_LEVEL_CLAMPED',
  FLOODED_NO_WETTED: 'FLOODED_NO_WETTED',
  FLOODED_NO_SUBMERGED: 'FLOODED_NO_SUBMERGED',
  FLOODED_OUTER_NOT_CONVERGED: 'FLOODED_OUTER_NOT_CONVERGED',
  FLOODED_TABLE_MISSING: 'FLOODED_TABLE_MISSING',
  FLOODED_SOURCE_MISSING: 'FLOODED_SOURCE_MISSING',
  FLOODED_CHF_MARGIN: 'FLOODED_CHF_MARGIN',
  COOPER_RANGE: 'COOPER_RANGE',
} as const;

/** The requested flood level fell outside [0, 1] and was clamped. */
export function floodLevelClamped(raw: number, clamped: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOOD_LEVEL_CLAMPED,
    severity: 'warning',
    message: `flood level ${raw.toFixed(2)} is outside 0..1 — clamped to ${clamped.toFixed(2)}`,
  };
}

/**
 * The flood level leaves zero submerged wetted faces AND the vapor space is
 * adiabatic (floodVaporH = 0): the plate has no heat-rejection path at all, so
 * there is nothing to solve (the conduction system would be singular).
 */
export function floodedNoWetted(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_NO_WETTED,
    severity: 'critical',
    message:
      'flood level leaves no submerged faces and the vapor space is adiabatic (floodVaporH = 0) — nothing to solve',
  };
}

/**
 * The flood level leaves zero submerged wetted faces but floodVaporH > 0:
 * degrade to a single vapor-space convection solve (h is level-independent,
 * so no Picard iteration is needed).
 */
export function floodedNoSubmerged(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_NO_SUBMERGED,
    severity: 'warning',
    message: 'flood level leaves no submerged faces — solving vapor-space convection only',
  };
}

/**
 * The outer conjugate heat-transfer loop (plate conduction <-> Cooper pool
 * closure) did not converge within its iteration cap; the reported result is
 * the best-iterate fallback, not a converged solution. Shape mirrors
 * ../channels/warnings.ts outerNotConverged, but the reported quantity is the
 * WALL-FIELD residual in kelvin (the value the caller passes is fNorm) — the
 * channels template's "heat-duty residual … W" label would misstate it
 * (Gate-P2 adversarial finding; the channels mislabel is pre-existing and out
 * of P2 scope).
 */
export function floodedOuterNotConverged(fNormK: number, iterations: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_OUTER_NOT_CONVERGED,
    severity: 'warning',
    message:
      `flooded pool: Outer CHT loop did not converge after ${iterations} iterations (wall-field residual ` +
      `${fNormK.toExponential(2)} K) — reporting the best-iterate fallback rather than a ` +
      `converged solution.`,
  };
}

/** The floodedPool saturation table could not be built (worker prep returned null). */
export function floodedTableMissing(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_TABLE_MISSING,
    severity: 'critical',
    message: 'floodedPool needs a pool refrigerant and pressure — saturation table unavailable',
  };
}

/** PlateSimInput.flooded is absent: the store could not resolve a pool source. */
export function floodedSourceMissing(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_SOURCE_MISSING,
    severity: 'critical',
    message: 'floodedPool pool source unresolved — set manual refrigerant + pressure or solve the cycle first',
  };
}

/**
 * Peak submerged-face pool flux vs Zuber (1959) flat-plate CHF. 'warning' at
 * ratio >= 0.7, 'critical' at ratio >= 1.0 (severity picked from the ratio).
 */
export function floodedChfMargin(ratio: number): SimWarning {
  const severity = ratio >= 1.0 ? 'critical' : 'warning';
  return {
    code: FLOODED_WARNING_CODES.FLOODED_CHF_MARGIN,
    severity,
    message: `peak pool flux is ${(ratio * 100).toFixed(2)}% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)`,
  };
}

/**
 * The pool state falls outside the Cooper (1984) fitted envelope
 * (pr in [0.001, 0.9], M in [2, 200] g/mol) — the pool-boiling coefficient is
 * an extrapolation there. Emitted once per solve.
 */
export function cooperRange(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.COOPER_RANGE,
    severity: 'info',
    message: 'pool state outside the Cooper envelope (pr 0.001-0.9, M 2-200 g/mol) — extrapolated',
  };
}
