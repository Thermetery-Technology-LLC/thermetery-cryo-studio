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
  // 7th code, added post-γ-review (D-E7-14 rev.): the BLOCKER-1 fix. See tecUnsupportedMode.
  TEC_UNSUPPORTED_MODE: 'TEC_UNSUPPORTED_MODE',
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
 * The stage moves no heat off the die: the hot-to-cold lift Th − Tc ≤ 0, so the die sits at or
 * above the plate base (D-E7-14, realized as the cooling-lift sign — D-E7-13 fixes Qc = Q_die ≥ 0,
 * so the physical "not cooling" state is Tc ≥ Th, not a literal Qc ≤ 0). F4 (γ-review math): report
 * the LIFT, not Qc — the earlier message interpolated Qc (= Q_die ≥ 0) yet claimed "≤ 0", a
 * self-contradictory diagnostic.
 */
export function tecNoCooling(label: string | undefined, lift: number): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_NO_COOLING,
    severity: 'warning',
    message: `TEC "${tag(label)}": no net cooling — the hot-to-cold lift ${lift.toFixed(2)} K ≤ 0, so the die sits at or above the plate base at this current.`,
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
 * Multi-rect (n ≥ 2) thermal runaway (F2/parity#5/contracts#4): the composed feedback matrix
 * M = I − A·diag(C) has a non-positive Gaussian pivot (⇔ ρ(A·diag C) ≥ 1). Unlike the scalar case
 * there is no single "A·C" — an off-diagonal-driven runaway can trip with EVERY diagonal gain < 1,
 * so the message reports the failing pivot and the rect index where it went non-positive (the
 * spectral-radius-relevant quantity), NOT a max-diagonal gain that would read "< 1 ≥ 1".
 */
export function tecThermalRunawayMatrix(label: string | undefined, pivot: number, index: number): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_THERMAL_RUNAWAY,
    severity: 'critical',
    message: `TEC "${tag(label)}": thermal runaway — the composed plate/TEC feedback is unstable (Gaussian pivot ${pivot.toFixed(3)} ≤ 0 at rect ${index}, so ρ(A·diag C) ≥ 1), no steady state exists (raise plate cooling, lower current, or reduce modules).`,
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

/**
 * A usable `tec` rect on a base cooling mode the TEC solve does NOT compose with yet (E1 coupled
 * channels / E7β single-phase channels / E7ζ supercritical channels / E4 flooded pool). The rect
 * is applied as its plain die power (no active pumping, no electrical Qh load), so the reported
 * die/junction temperature is NOT TEC-aware — a critical honesty signal so a configured cooler
 * cannot vanish silently (BLOCKER 1, γ-review contracts#1 / math F3 / parity#3; D-E7-14 rev.
 * post-γ-review — the 7th code, BATH_OVERFILLED set-extension precedent; single-phase joined the
 * deferred set at the β+γ integration, supercritical at the ζ integration). E0 and the E7 bath
 * compose fully (no warning there); this fires only on the deferred E1/sp/sc/E4 compositions.
 */
export function tecUnsupportedMode(label: string | undefined, mode: string): SimWarning {
  return {
    code: TEC_WARNING_CODES.TEC_UNSUPPORTED_MODE,
    severity: 'critical',
    message: `TEC "${tag(label)}": thermoelectric staging is not supported on the ${mode} cooling mode — the stage was ignored and the rect applied as a plain die load, so the reported die temperature is NOT TEC-aware (no active cooling, no electrical load).`,
  };
}
