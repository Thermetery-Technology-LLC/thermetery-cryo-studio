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
