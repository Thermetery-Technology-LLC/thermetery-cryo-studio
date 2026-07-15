/**
 * E7α — single home for the bath-family (LN2 pot / dry-ice bath) SimWarning codes and message
 * factories (same pattern as ../flooded/warnings.ts and ../channels/warnings.ts: the solver
 * modules call these instead of constructing SimWarning literals inline).
 *
 * The message strings are PINNED: the native transliteration lane (bath.cpp / warnings.cpp)
 * byte-copies them 1:1 and warning-parity gates compare the code multiset (messages are never
 * gated, but keeping them verbatim keeps the two engines honest). Do not reword.
 *
 * The full code SET is FROZEN at α.0 (D-E7-7); every code is registered with its severities in
 * native/libs/core/src/warnings_registry.cpp. Message factories land alongside the emission
 * sites: the dispatch-time ones (α.0) plus the solve/decoration ones (α.1/α.2).
 */
import type { SimWarning } from '../../types';

/** Every warning code the bath family can emit — kept in exact sync with the native registry. */
export const BATH_WARNING_CODES = {
  BATH_NO_INTERIOR_VOID: 'BATH_NO_INTERIOR_VOID',
  BATH_POURED_AMBIGUOUS: 'BATH_POURED_AMBIGUOUS',
  BATH_EMPTY: 'BATH_EMPTY',
  BATH_OVERFILLED: 'BATH_OVERFILLED',
  BATH_NO_SUBMERGED: 'BATH_NO_SUBMERGED',
  BATH_OUTER_NOT_CONVERGED: 'BATH_OUTER_NOT_CONVERGED',
  BATH_CHF_MARGIN: 'BATH_CHF_MARGIN',
  BATH_FILM_BOILING_RISK: 'BATH_FILM_BOILING_RISK',
  BATH_OPEN_ATMOSPHERE: 'BATH_OPEN_ATMOSPHERE',
  BATH_SLURRY_UNCERTAINTY: 'BATH_SLURRY_UNCERTAINTY',
  BATH_IPA_PROPS_RANGE: 'BATH_IPA_PROPS_RANGE',
  BATH_TABLE_MISSING: 'BATH_TABLE_MISSING',
  BATH_SOURCE_MISSING: 'BATH_SOURCE_MISSING',
} as const;

/**
 * No enclosed interior cavity (VOID_INTERNAL) was found for a bath geometry — a
 * missing/ineffective top-seal or a genuinely open wide vessel (D-E7-18). The bath solve is
 * refused with a bare grid result; there is NO silent fall-back to exterior immersion (that
 * would reintroduce the pot-exterior-wetting blocker).
 */
export function bathNoInteriorVoid(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_NO_INTERIOR_VOID,
    severity: 'critical',
    message:
      'bath: no enclosed interior cavity found — add a top-seal over the pot rim so the interior classifies as an internal void; the bath is not solved (no immersion fallback)',
  };
}

/** PlateSimInput.bath is absent on a wettedMode 'bath' run: the store could not resolve a bath source. */
export function bathSourceMissing(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_SOURCE_MISSING,
    severity: 'critical',
    message: 'bath source unresolved — set a bath family, fluid and poured amount',
  };
}

/** The bath property table (Nitrogen SatTable / IPA liquid table) could not be built. */
export function bathTableMissing(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_TABLE_MISSING,
    severity: 'critical',
    message: 'bath needs a fluid property table — Nitrogen saturation / IPA liquid table unavailable',
  };
}

/** Both a poured volume AND a poured mass were given: volumeM3 wins (D-E7-3a). */
export function bathPouredAmbiguous(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_POURED_AMBIGUOUS,
    severity: 'info',
    message: 'bath poured amount gives both a volume and a mass — using the volume',
  };
}

/** Zero/negative poured amount: level pins to 0 — nothing to solve (D-E7-3). */
export function bathEmpty(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_EMPTY,
    severity: 'critical',
    message: 'bath poured amount is zero — no liquid in the pot (level 0)',
  };
}

/** Poured amount exceeds the interior free volume: level pins to 1 (D-E7-3). */
export function bathOverfilled(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_OVERFILLED,
    severity: 'warning',
    message: 'bath poured amount exceeds the interior cavity free volume — filled to the brim (level 1)',
  };
}

/**
 * The poured level leaves zero submerged wetted faces and the vapor space is adiabatic (open
 * pot): the plate has no heat-rejection path, so there is nothing to solve.
 */
export function bathNoSubmerged(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_NO_SUBMERGED,
    severity: 'critical',
    message:
      'bath: the poured amount leaves no submerged faces and the vapor space is adiabatic — nothing to solve',
  };
}

/**
 * The outer conjugate heat-transfer loop (plate conduction ↔ bath closure) did not converge
 * within its cap; the reported result is the best-iterate fallback (wall-field residual in K).
 */
export function bathOuterNotConverged(fNormK: number, iterations: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_OUTER_NOT_CONVERGED,
    severity: 'warning',
    message:
      `bath: outer CHT loop did not converge after ${iterations} iterations (wall-field residual ` +
      `${fNormK.toExponential(2)} K) — reporting the best-iterate fallback rather than a ` +
      `converged solution.`,
  };
}

/**
 * Peak submerged-face pool flux vs Zuber (1959) CHF (LN2 pot). 'warning' at ratio ≥ 0.7,
 * 'critical' at ratio ≥ 1.0 (the flooded threshold model with a bath-namespaced code so the
 * message is honest — "LN2 pot", not "flooded pool"). Threshold check, not a dryout prediction.
 */
export function bathChfMargin(ratio: number): SimWarning {
  const severity = ratio >= 1.0 ? 'critical' : 'warning';
  return {
    code: BATH_WARNING_CODES.BATH_CHF_MARGIN,
    severity,
    message: `LN2 pot: peak pool flux is ${(ratio * 100).toFixed(2)}% of Zuber CHF — film-boiling / dryout risk (threshold check, not a prediction)`,
  };
}

/**
 * The peak wall superheat exceeds the pinned nucleate-validity threshold (LN2 pot): the Cooper
 * nucleate correlation is out of validity and E7 explicitly does NOT model film/transition
 * boiling — the reported h is a large over-extrapolation, which this warning exists to say.
 */
export function bathFilmBoilingRisk(peakSuperheatK: number, thresholdK: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_FILM_BOILING_RISK,
    severity: 'warning',
    message:
      `LN2 pot: peak wall superheat ${peakSuperheatK.toFixed(1)} K exceeds the nucleate-boiling ` +
      `validity threshold (~${thresholdK.toFixed(0)} K) — the pool is likely in film/transition ` +
      `boiling, which E7 does not model; the reported h is an over-extrapolation.`,
  };
}

/** Open-atmosphere caveat pinned on every LN2 pot result (D-E7-4). */
export function bathOpenAtmosphere(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_OPEN_ATMOSPHERE,
    severity: 'info',
    message:
      'LN2 pot is open to atmosphere: the vapor space is adiabatic and boil-off leaves the system — time-to-dry is a quasi-static snapshot, not a burn-time countdown.',
  };
}

/**
 * The dry-ice/IPA bath film temperature `T_f = (T_w + T_bath)/2` left the tabulated IPA liquid
 * band [~184, ~300] K on at least one submerged face — the natural-convection properties there
 * are edge-clamped extrapolations (D-E7-5). Info: the solve still reports the best estimate.
 */
export function bathIpaPropsRange(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_IPA_PROPS_RANGE,
    severity: 'info',
    message:
      'dry-ice/IPA bath: a film temperature left the tabulated IPA liquid band (~184-300 K) — the natural-convection properties there are edge-clamped extrapolations, not tabulated values.',
  };
}

/** Slurry caveat pinned on every dry-ice bath result (D-E7-5). */
export function bathSlurryUncertainty(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_SLURRY_UNCERTAINTY,
    severity: 'info',
    message:
      'dry-ice/IPA slurry: the bath temperature (default 194.7 K, the CO₂ sublimation point) is an idealization — a real crushed-dry-ice slurry sits slightly warmer and is spatially non-uniform; the tabulated properties carry that uncertainty.',
  };
}
