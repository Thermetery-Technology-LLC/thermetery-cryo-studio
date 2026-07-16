/**
 * E7γ — single home for the TEC (Peltier) stage SimWarning codes and message factories (the same
 * pattern as ../bath/warnings.ts and ../flooded/warnings.ts: the solver constructs these instead
 * of inlining SimWarning literals).
 *
 * The message strings are PINNED: the native transliteration lane (tec.cpp / warnings.cpp)
 * byte-copies them 1:1 and warning-parity gates compare the code multiset (messages are never
 * gated, but keeping them verbatim keeps the two engines honest). Do not reword.
 *
 * The full code SET is FROZEN at γ.0 (D-E7-14); every code is registered with its severities in
 * native/libs/core/src/warnings_registry.cpp.
 */
import type { SimWarning } from '../../types';

/** Every warning code the TEC stage can emit — kept in exact sync with the native registry. */
export const TEC_WARNING_CODES = {
  TEC_OVERCURRENT: 'TEC_OVERCURRENT',
  TEC_DELTA_T_EXCEEDED: 'TEC_DELTA_T_EXCEEDED',
  TEC_NO_COOLING: 'TEC_NO_COOLING',
  TEC_THERMAL_RUNAWAY: 'TEC_THERMAL_RUNAWAY',
  TEC_DATASHEET_INCONSISTENT: 'TEC_DATASHEET_INCONSISTENT',
  TEC_NOT_CONVERGED: 'TEC_NOT_CONVERGED',
} as const;

function tag(label: string | undefined): string {
  return label ?? 'unnamed';
}

/** Drive current exceeds the datasheet Imax — the module is over-driven (D-E7-14). */
export function tecOvercurrent(label: string | undefined, current: number, iMax: number): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_OVERCURRENT,
    severity: 'warning',
    message: `TEC "${tag(label)}": drive current ${current.toFixed(2)} A exceeds the datasheet Imax ${iMax.toFixed(2)} A — the module is over-driven.`,
  };
}

/**
 * The hot-to-cold lift Th − Tc has reached the datasheet ΔTmax: at ΔTmax the ideal module pumps
 * no net heat. Critical once the lift meets/exceeds ΔTmax, warning when it is within 10% below
 * (D-E7-14 "warning/critical by margin").
 */
export function tecDeltaTExceeded(
  label: string | undefined,
  deltaT: number,
  dtMax: number,
  exceeded: boolean,
): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_DELTA_T_EXCEEDED,
    severity: exceeded ? 'critical' : 'warning',
    message: `TEC "${tag(label)}": hot-to-cold lift ${deltaT.toFixed(2)} K ${
      exceeded ? 'meets or exceeds' : 'is near'
    } the datasheet ΔTmax ${dtMax.toFixed(2)} K — net cooling collapses at ΔTmax.`,
  };
}

/**
 * The stage moves no heat off the die (Qc ≤ 0): at this current and lift the Peltier term no
 * longer overcomes Joule self-heating + conduction, so the "cooler" heats the die — the classic
 * over-driven Peltier failure (D-E7-14).
 */
export function tecNoCooling(label: string | undefined, Qc: number): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_NO_COOLING,
    severity: 'warning',
    message: `TEC "${tag(label)}": cold-side heat Qc ${Qc.toFixed(2)} W ≤ 0 — the stage is not cooling the die at this current/lift.`,
  };
}

/**
 * The composed plate↔TEC feedback has A·C ≥ 1 (`1 − A·C ≤ 0`): the stage cannot reach steady
 * state — hotter base ⇒ more Qh dumped ⇒ hotter base, without bound. This is a PHYSICAL
 * divergence (D-E7-20), not an iteration cap: reported critical and NOT mislabeled
 * TEC_NOT_CONVERGED.
 */
export function tecThermalRunaway(label: string | undefined, ac: number): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_THERMAL_RUNAWAY,
    severity: 'critical',
    message: `TEC "${tag(label)}": thermal runaway — the plate/TEC feedback gain A·C ${ac.toFixed(3)} ≥ 1, so no steady state exists (raise plate cooling, lower current, or reduce modules).`,
  };
}

/**
 * The datasheet maxima are mutually inconsistent (D-E7-12): the ideal max cooling implied by the
 * derived (α, R) disagrees with the quoted qMax beyond tolerance — usually a mistyped maximum.
 * Info only; the derivation still proceeds from ΔTmax/Imax/Vmax.
 */
export function tecDatasheetInconsistent(
  label: string | undefined,
  qMaxDatasheet: number,
  qMaxImplied: number,
): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_DATASHEET_INCONSISTENT,
    severity: 'info',
    message: `TEC "${tag(label)}": datasheet qMax ${qMaxDatasheet.toFixed(2)} W disagrees with the ${qMaxImplied.toFixed(2)} W implied by ΔTmax/Imax/Vmax — check the maxima.`,
  };
}

/**
 * The datasheet maxima are unusable for the ideal derivation (non-physical: a non-positive
 * maximum, or thRef ≤ ΔTmax which drives R/K negative). The rect is applied as a plain load and
 * this info fires — same code as the qMax cross-check (both are "the datasheet numbers are off").
 */
export function tecDatasheetUnusable(label: string | undefined): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_DATASHEET_INCONSISTENT,
    severity: 'info',
    message: `TEC "${tag(label)}": datasheet maxima are unusable (need positive Qmax/ΔTmax/Imax/Vmax and thRef > ΔTmax) — applied as a plain load.`,
  };
}

/**
 * The base-mode outer loop (E1/flooded/bath) hit its evaluation cap while the folded TEC load
 * update was still moving (D-E7-14). Distinct from TEC_THERMAL_RUNAWAY: here the fixed point
 * exists but was not reached within the cap; the result is the best iterate.
 */
export function tecNotConverged(label: string | undefined): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_NOT_CONVERGED,
    severity: 'warning',
    message: `TEC "${tag(label)}": the base-mode outer loop did not converge with the TEC load folded in — the result is the best iterate.`,
  };
}
