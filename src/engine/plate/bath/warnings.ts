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
  // --- E7ε (D-E7-22/23/24 rev): loop discriminant + pressure semantics + fluid floors ---
  BATH_CONDENSER_ASSUMED: 'BATH_CONDENSER_ASSUMED',
  BATH_SUBAMBIENT_PUMPED: 'BATH_SUBAMBIENT_PUMPED',
  BATH_PRESSURIZED: 'BATH_PRESSURIZED',
  BATH_LOOP_INVALID: 'BATH_LOOP_INVALID',
  BATH_LOWPR_COOPER: 'BATH_LOWPR_COOPER',
  BATH_BELOW_FLUID_FLOOR: 'BATH_BELOW_FLUID_FLOOR',
  BATH_NEAR_FLUID_FLOOR: 'BATH_NEAR_FLUID_FLOOR',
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

/** The bath property table (the fluid's saturation / liquid table) could not be built. */
export function bathTableMissing(fluid: string): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_TABLE_MISSING,
    severity: 'critical',
    message: `bath needs a fluid property table — the ${fluid} saturation/liquid table is unavailable`,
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
 * Peak submerged-face pool flux vs Zuber (1959) CHF. 'warning' at ratio ≥ 0.7, 'critical' at
 * ratio ≥ 1.0 (the flooded threshold model with a bath-namespaced code so the message is honest).
 * `label` is the per-fluid vessel name (bath/fluids.ts: "LN2 pot" for Nitrogen, "Novec 649 bath"
 * for Novec, …) so a non-LN2 pool is not mislabeled (review physics#1). Threshold check, not a
 * dryout prediction.
 */
export function bathChfMargin(label: string, ratio: number): SimWarning {
  const severity = ratio >= 1.0 ? 'critical' : 'warning';
  return {
    code: BATH_WARNING_CODES.BATH_CHF_MARGIN,
    severity,
    message: `${label}: peak pool flux is ${(ratio * 100).toFixed(2)}% of Zuber CHF — film-boiling / dryout risk (threshold check, not a prediction)`,
  };
}

/**
 * The peak wall superheat exceeds the per-fluid nucleate-validity threshold: the Cooper nucleate
 * correlation is out of validity and E7 explicitly does NOT model film/transition boiling — the
 * reported h is a large over-extrapolation, which this warning exists to say. `label` is the
 * per-fluid vessel name and `thresholdK` the per-fluid superheat ceiling (review physics#1/#2).
 */
export function bathFilmBoilingRisk(label: string, peakSuperheatK: number, thresholdK: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_FILM_BOILING_RISK,
    severity: 'warning',
    message:
      `${label}: peak wall superheat ${peakSuperheatK.toFixed(1)} K exceeds the nucleate-boiling ` +
      `validity threshold (~${thresholdK.toFixed(0)} K) — the pool is likely in film/transition ` +
      `boiling, which E7 does not model; the reported h is an over-extrapolation.`,
  };
}

/** Open-atmosphere caveat pinned on an open nucleatePool result (D-E7-4). `label` is the per-fluid
 *  vessel name so a non-LN2 open pot is not mislabeled (review physics#1). */
export function bathOpenAtmosphere(label: string): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_OPEN_ATMOSPHERE,
    severity: 'info',
    message:
      `${label} is open to atmosphere: the vapor space is adiabatic and boil-off leaves the system — time-to-dry is a quasi-static snapshot, not a burn-time countdown.`,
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

// --- E7ε (D-E7-22/23/24 rev) — loop discriminant + pressure-semantics matrix + fluid floors -----
// All messages byte-pinned for the native mirror (bath.cpp / warnings.cpp). Do not reword.

/**
 * Closed-loop caveat (D-E7-22): the vapor loop is closed by an IDEAL condenser — condensate
 * returns saturated at pool pressure and the condenser duty equals the pool duty by definition
 * (no separate result field; the UI derives the readout). Replaces the open-atmosphere caveat and
 * suppresses time-to-dry; the boil-off numbers are reinterpreted as vapor-generation rate.
 */
export function bathCondenserAssumed(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_CONDENSER_ASSUMED,
    severity: 'info',
    message:
      'closed loop: an ideal condenser returns the vapor as saturated condensate at pool pressure — condenser duty equals pool duty by definition; the boil-off rate is the vapor-generation rate, and there is no time-to-dry (the loop does not deplete).',
  };
}

/**
 * Sub-ambient open pot (D-E7-24 rev): P below the open-atmosphere band ⇒ a SEALED pumped pot,
 * boil-off leaving via the vacuum pump. The pressure is a quasi-static boundary — pump capacity
 * is NOT modeled.
 */
export function bathSubambientPumped(pressurePa: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_SUBAMBIENT_PUMPED,
    severity: 'info',
    message:
      `sub-ambient pot (${(pressurePa / 1000).toFixed(2)} kPa): a sealed, pump-evacuated pool — ` +
      `boil-off leaves through the vacuum pump. The pressure is a quasi-static boundary; pump ` +
      `capacity is not modeled.`,
  };
}

/** Pressurized pot (D-E7-24 rev): P above the open-atmosphere band (a sealed/blanketed vessel). */
export function bathPressurized(pressurePa: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_PRESSURIZED,
    severity: 'info',
    message:
      `pressurized pot (${(pressurePa / 1000).toFixed(2)} kPa): a sealed vessel above atmospheric ` +
      `pressure — the saturation state follows the elevated pressure.`,
  };
}

/**
 * Closed loop requested on a naturalConvection (slurry) bath (D-E7-22): a slurry bath has no
 * vapor loop to close. Critical — the run refuses rather than silently ignoring the discriminant.
 */
export function bathLoopInvalid(): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_LOOP_INVALID,
    severity: 'critical',
    message:
      'bath: a closed loop is only valid for a nucleate-pool (boiling) bath — a natural-convection slurry bath has no vapor loop to close; the bath is not solved.',
  };
}

/**
 * Reduced pressure below the Cooper (1984) fitted floor (D-E7-24 rev): the boiling coefficient is
 * an extrapolation below the correlation's database. The state stays EXPRESSIBLE (a deep-pumped
 * pot / a sub-ambient water bath) but the headline boiling number is caveated, not silently shown.
 */
export function bathLowPrCooper(pr: number, floor: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_LOWPR_COOPER,
    severity: 'warning',
    message:
      `nucleate pool: reduced pressure pr = ${pr.toExponential(2)} is below the Cooper correlation ` +
      `floor (${floor.toExponential(2)}) — the boiling coefficient is an extrapolation below the ` +
      `fitted database and is reported as such.`,
  };
}

/**
 * Pressure below the per-fluid floor (D-E7-24 rev): the liquid would freeze / the tabulated data
 * ends. Critical — the pool solve refuses rather than emitting a generic props error.
 */
export function bathBelowFluidFloor(fluid: string, pressurePa: number, floorPa: number): SimWarning {
  return {
    code: BATH_WARNING_CODES.BATH_BELOW_FLUID_FLOOR,
    severity: 'critical',
    message:
      `bath: pressure ${(pressurePa / 1000).toFixed(3)} kPa is below the ${fluid} floor ` +
      `(${(floorPa / 1000).toFixed(3)} kPa — freezing / end of tabulated data); the bath is not solved.`,
  };
}

/**
 * Pressure within a narrow margin above the per-fluid floor (D-E7-24 rev): an honest signal that
 * a pumped pot is approaching solidification / the data edge. Info — the solve still runs.
 * `usesTable` branches the clause (review physics#3): a CoolProp fluid's floor IS its triple point
 * (freezing is right); a TABLE fluid's floor is the cited-band low (Novec 649 freezes ~165 K, far
 * below any in-band state), so "near freezing" is physically wrong — only the data-edge clause holds.
 */
export function bathNearFluidFloor(
  fluid: string,
  pressurePa: number,
  floorPa: number,
  usesTable: boolean,
): SimWarning {
  const edge = usesTable
    ? 'the low end of the tabulated band'
    : 'freezing / the edge of the tabulated data';
  return {
    code: BATH_WARNING_CODES.BATH_NEAR_FLUID_FLOOR,
    severity: 'info',
    message:
      `bath: pressure ${(pressurePa / 1000).toFixed(3)} kPa is close to the ${fluid} floor ` +
      `(${(floorPa / 1000).toFixed(3)} kPa) — the pool is near ${edge}.`,
  };
}
