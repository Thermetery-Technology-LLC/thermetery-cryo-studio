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
 *  - JET_CHF_* (E12): the jet-impingement effective-CHF two-class envelope —
 *    DROPPED withdraws the credit (warning), TRANSFER/CAPPED/FLOORED/OVERRIDE
 *    are advisories on an APPLIED credit (info). Registry rows and the
 *    emission rules are documented at the factories at the bottom of this file.
 */
import type { SimWarning } from '../../types';
import { JET_CHF_MULTIPLIER_CAP } from '../channels/jetChf';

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
  FLOODED_CHARGE_INSUFFICIENT: 'FLOODED_CHARGE_INSUFFICIENT',
  FLOODED_OVERCHARGED: 'FLOODED_OVERCHARGED',
  FLOODED_VOLUME_MISMATCH: 'FLOODED_VOLUME_MISMATCH',
  FLOODED_LEVEL_NOT_CONVERGED: 'FLOODED_LEVEL_NOT_CONVERGED',
  // E12 jet-impingement effective CHF (D-E12-5/6) — the two-class envelope semantics.
  JET_CHF_DROPPED: 'JET_CHF_DROPPED',
  JET_CHF_TRANSFER: 'JET_CHF_TRANSFER',
  JET_CHF_CAPPED: 'JET_CHF_CAPPED',
  JET_CHF_FLOORED: 'JET_CHF_FLOORED',
  JET_CHF_OVERRIDE: 'JET_CHF_OVERRIDE',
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
 * Peak submerged-face pool flux vs the EFFECTIVE CHF ceiling. 'warning' at
 * ratio >= 0.7, 'critical' at ratio >= 1.0 (severity picked from the ratio).
 *
 * E12 review B-1/C-1: the DENOMINATOR is the effective ceiling, so the sentence
 * has to name it. `jetApplied` false ⇒ the message is BYTE-IDENTICAL to the
 * pre-E12 one ("% of Zuber CHF"), which is what keeps every jet-absent golden
 * and every jet-absent SHA-matrix leg frozen. `jetApplied` true ⇒ it names the
 * jet-informed ceiling and quotes `multiplier` — because on a capped jet run
 * the old sentence understated the fraction of the PLAIN pool limit by the full
 * multiplier (92.22 % printed where the rig sat at 276.7 % of Zuber).
 */
export function floodedChfMargin(
  ratio: number,
  jetApplied: boolean,
  multiplier: number,
): SimWarning {
  const severity = ratio >= 1.0 ? 'critical' : 'warning';
  // PLAIN-ZUBER ARM: BYTE-FROZEN. Do not reword, do not reformat, do not "unify"
  // with the arm below — 9 committed jet-absent goldens carry it verbatim.
  //
  // E12ε F4 — THE ARM IS CHOSEN BY THE EFFECTIVE STATE, not by "was a jet
  // authored". `jetApplied` is necessary but not sufficient: a FLOORED credit is
  // applied at multiplier exactly 1.0, and at M = 1.00 the effective ceiling
  // inside the footprint IS the plain Zuber ceiling. The old condition printed
  // "of the jet-informed CHF ceiling (up to 1.00x Zuber inside the footprint)"
  // for it — dressing the plain pool limit as a jet result and quoting a
  // multiplier that bought nothing. Nothing is hidden: JET_CHF_FLOORED still
  // fires and still names the sub-unity value that was asked for.
  if (!jetApplied || !(multiplier > 1))
    return {
      code: FLOODED_WARNING_CODES.FLOODED_CHF_MARGIN,
      severity,
      message: `peak pool flux is ${(ratio * 100).toFixed(2)}% of Zuber CHF — fin-tip dryout risk (threshold check, not a prediction)`,
    };
  // JET ARM: the denominator is the effective ceiling, so it is named and the
  // multiplier is quoted. "up to ... inside the footprint" because the ceiling
  // is FACE-LOCAL — faces outside the footprint keep their plain Zuber ceiling,
  // and the ratio is a max over all of them.
  return {
    code: FLOODED_WARNING_CODES.FLOODED_CHF_MARGIN,
    severity,
    message:
      `peak pool flux is ${(ratio * 100).toFixed(2)}% of the jet-informed CHF ceiling ` +
      `(up to ${multiplier.toFixed(2)}x Zuber inside the footprint) — fin-tip dryout risk ` +
      `(threshold check, not a prediction)`,
  };
}

/**
 * E4/P3 M2 level-from-charge: the evaporator's share of the commanded charge
 * cannot even cover the vapor fill of the free volume
 * (commandedKg − externalInventoryKg − V_total·ρ_g ≤ 0). The level pins to 0
 * and the solve CONTINUES — the P2 degenerate paths take over.
 */
export function floodedChargeInsufficient(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_CHARGE_INSUFFICIENT,
    severity: 'critical',
    message:
      'commanded charge leaves no liquid in the evaporator (external inventory exceeds the commanded total) — flood level 0',
  };
}

/**
 * E4/P3 M2 level-from-charge: even a full liquid column (L = 1) cannot hold
 * the evaporator's share of the commanded charge. The level pins to 1 and the
 * solve continues; the surplus liquid is NOT modeled.
 */
export function floodedOvercharged(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_OVERCHARGED,
    severity: 'warning',
    message:
      'commanded charge exceeds the evaporator free volume — flood level 1 (liquid backing up the suction line is not modeled)',
  };
}

/**
 * E4/P3 M2 level-from-charge: the bbox-minus-solid z-profile volume disagrees
 * with the cycle-side volumes.evaporator by more than 25%. NOTE: currently a
 * factory-only pin — PlateSimInput/FloodedPoolSpec carry no cycle-side
 * evaporator volume to compare against, so the runtime NEVER emits this
 * (compute-and-warn deferred until the input grows such a field).
 */
export function floodedVolumeMismatch(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_VOLUME_MISMATCH,
    severity: 'info',
    message:
      'evaporator z-profile volume differs from the cycle volumes.evaporator by more than 25% — level accuracy degraded',
  };
}

/**
 * E4/P3 M2 level-from-charge: the quasi-static outer loop (level → P2 flooded
 * solve → duty → void → level) hit its iteration cap. The reported level is
 * the best iterate (smallest Δlevel), not a converged solution.
 */
export function floodedLevelNotConverged(iterations: number, deltaLevel: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.FLOODED_LEVEL_NOT_CONVERGED,
    severity: 'warning',
    message:
      'flooded pool: level-from-charge loop did not converge after ' +
      iterations +
      ' iterations (Δlevel ' +
      deltaLevel.toExponential(2) +
      ') — reporting the best-iterate level.',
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

// --- E12 jet-impingement effective CHF (D-E12-5/6). Emitted once per accepted solve, exactly
// where cooperRange is (so the charge loop's keep-the-accepted-iterate rule applies unchanged),
// and never on the vapor-only path where no CHF check runs at all.
//
// The severities are the REGISTRY rows the native warnings_registry.cpp pins:
//   JET_CHF_DROPPED  'warning' — a requested feature did not apply;
//   JET_CHF_TRANSFER 'info'    — the COOPER_RANGE precedent for "outside the fitted envelope";
//   JET_CHF_CAPPED / JET_CHF_FLOORED / JET_CHF_OVERRIDE 'info' — advisories on an APPLIED credit.
//   FLOORED is the cap's mirror (review A-4): the sub-unity clamp is load-bearing over more of
//   the declared envelope than the cap is, and gets the same disclosure row.
// The MESSAGES are deliberately plain ASCII and byte-identical to the native factories
// (cryo::plate::jetChf{Dropped,Transfer,Capped,Override}, plate/src/flooded.cpp): the parity
// lane compares warning messages verbatim. Do not reword. --------------------------------------

/**
 * HARD-DROP class: the requested jet credit was WITHDRAWN and the ceiling is the plain Zuber
 * value everywhere. `reason` is the JetChfReason spelling (channels/jetChf.ts).
 */
export function jetChfDropped(reason: string): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_DROPPED,
    severity: 'warning',
    message:
      `jet CHF: no jet credit applied (${reason}) - the effective ceiling stays at the Zuber ` +
      `value everywhere.`,
  };
}

/**
 * E12ε F2 — THE TRANSFER DISCLOSURE IS TWO CLAIMS, NOT ONE.
 *
 * TRANSFER-WARN class, STANDING/DIRECTIONAL arm. The confined→unconfined configuration transfer
 * fires on every applied correlation credit and has NO magnitude anywhere in the literature or in
 * this model: [P2] §2.1 gives only a direction ("confined jets typically give the highest CHF
 * values"). The old single row listed it beside the numeric-envelope reasons and closed with
 * "+/-30-50% uncertainty" — a FITTED-DATABASE figure (MAE 16.66 %, RMSE 22.02 % over 320 points)
 * that quantifies nothing about confinement. Lending it that band is exactly what the banner's
 * A-1 section says the model must not do, so this row states the direction and quotes no number.
 * Native twin: cryo::plate::jetChfConfigurationTransfer (plate/src/flooded.cpp). Byte-identical.
 */
export function jetChfConfigurationTransfer(): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_TRANSFER,
    severity: 'info',
    message:
      `jet CHF: the correlation is fitted on CONFINED jets and this product is an unconfined ` +
      `submerged jet (configurationTransfer) - an UNQUANTIFIED bias, OPTIMISTIC for a ceiling; ` +
      `no numeric range is claimed.`,
  };
}

/**
 * TRANSFER-WARN class, QUANTIFIED arm: the credit IS applied, but the evaluation sits outside the
 * fitted DATABASE, so the jet-informed ceiling carries the ±30–50 % correlation-transfer
 * uncertainty. NEVER silenceable — for this product's pool pressures the density-ratio term
 * always fires.
 *
 * `reasons` is the numeric-envelope reason list ONLY. 'configurationTransfer' has its own row
 * (jetChfConfigurationTransfer) and must never be folded back in here: the band says nothing
 * about it. When it is the only transfer reason, this row is not emitted at all.
 */
export function jetChfTransfer(reasons: string): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_TRANSFER,
    severity: 'info',
    message:
      `jet CHF: correlation transfer outside the fitted database (${reasons}) - the jet-informed ` +
      `ceiling carries +/-30-50% uncertainty.`,
  };
}

/** The 3.0 cap bound on the CORRELATION path: the reported ceiling is THE CAP, not the
 *  correlation value (`raw`). */
export function jetChfCapped(raw: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_CAPPED,
    severity: 'info',
    message:
      `jet CHF: multiplier clamped to the ${JET_CHF_MULTIPLIER_CAP.toFixed(2)}x cap (correlation ` +
      `gave ${raw.toFixed(2)}x) - the ceiling claim is the cap, not the correlation value.`,
  };
}

/** The 3.0 cap bound on the OVERRIDE path (review C-3): a distinct sentence, because the old one
 *  said "correlation gave 7.00x" about a number the user authored and the correlation never
 *  produced. `authored` is the user's own pre-clamp chfMultiplier. */
export function jetChfOverrideCapped(authored: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_CAPPED,
    severity: 'info',
    message:
      `jet CHF: explicit chfMultiplier override ${authored.toFixed(2)}x clamped to the ` +
      `${JET_CHF_MULTIPLIER_CAP.toFixed(2)}x cap - the ceiling claim is the cap, not the ` +
      `authored value.`,
  };
}

/** The sub-unity FLOOR bound on the CORRELATION path (review A-4): Eq. (9) asked for less than
 *  1.0 and the ceiling was held at the plain Zuber value inside the footprint. `raw` is that
 *  sub-unity value — the exact mirror of jetChfCapped's disclosure. */
export function jetChfFloored(raw: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_FLOORED,
    severity: 'info',
    message:
      `jet CHF: multiplier floored to 1.00x (correlation gave ${raw.toFixed(2)}x, below 1) - a ` +
      `jet never lowers the ceiling, so the claim is the plain Zuber value.`,
  };
}

/** The sub-unity FLOOR bound on the OVERRIDE path — same split as jetChfOverrideCapped. */
export function jetChfOverrideFloored(authored: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_FLOORED,
    severity: 'info',
    message:
      `jet CHF: explicit chfMultiplier override ${authored.toFixed(2)}x floored to 1.00x - a jet ` +
      `never lowers the ceiling, so the claim is the plain Zuber value.`,
  };
}

/** The labeled chfMultiplier escape hatch is in force (the correlation was not evaluated).
 *  `authored` is the user's own value, NOT the clamped one (review C-3). */
export function jetChfOverride(authored: number): SimWarning {
  return {
    code: FLOODED_WARNING_CODES.JET_CHF_OVERRIDE,
    severity: 'info',
    message:
      `jet CHF: explicit chfMultiplier override ${authored.toFixed(2)}x in force - the ` +
      `correlation was not evaluated.`,
  };
}
