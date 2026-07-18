/**
 * E7ζ — single home for the supercritical (sCO2) SimWarning codes and message factories
 * (D-E7-28/D-E7-29 — EXPERIMENTAL). The six codes are FROZEN at ζ.0 and registered in the native
 * `warnings_registry.cpp`. The supercritical orchestrator (couple.ts) and the props prep
 * (`prepareSupercriticalRun`) call these instead of constructing SimWarning literals inline.
 *
 * Honesty model:
 *  - `SC_EXPERIMENTAL` (info): ALWAYS emitted whenever a supercritical solve produces a result —
 *    there is no schema flag; the UI badges the mode EXPERIMENTAL off this code. NOT emitted on the
 *    `SC_SUBCRITICAL_PRESSURE` refusal (which produced no supercritical solve).
 *  - `SC_SUBCRITICAL_PRESSURE` (critical): the operating pressure is ≤ Pcrit — two-phase CO2 belongs
 *    to the E1 path, not here. REFUSES: returns a bare result (no e7-sc provenance, no SC_EXPERIMENTAL).
 *  - `SC_DETERIORATION_RISK` (warning): the supercritical boiling number `SBO = q″_w/(G·i_pc)`
 *    exceeded the published CO2 onset `SBO_cr = 5.126e-4` (Zhu et al. 2019) — heat-transfer
 *    deterioration is likely; it is WARNED, never modeled (the reported Jackson h ignores it).
 *  - `SC_PSEUDOCRITICAL_CROSSED` (info): the bulk temperature crossed `Tpc` along a channel — the
 *    cp spike and the strongest property variation are inside the plate.
 *  - `SC_PROPS_RANGE` (critical on build failure / info on clamp): the SupercriticalPropTable could
 *    not be built (critical → uniform-h fallback), or a march/wall lookup left the tabulated band and
 *    clamped to the nearest endpoint (info). Mirrors the SP `SP_PROPS_RANGE` two-severity pattern.
 *  - `SC_LOW_RE` (info): a channel ran Re_b < 4000 — the Jackson turbulent closure does not apply,
 *    so that channel fell back to the laminar `singlePhaseNu` WITHOUT the property-ratio factors.
 */
import type { SimWarning } from '../../../types';

/** Every warning code this path can emit — kept in exact sync with the factories below. */
export const SC_WARNING_CODES = {
  SC_EXPERIMENTAL: 'SC_EXPERIMENTAL',
  SC_SUBCRITICAL_PRESSURE: 'SC_SUBCRITICAL_PRESSURE',
  SC_DETERIORATION_RISK: 'SC_DETERIORATION_RISK',
  SC_PSEUDOCRITICAL_CROSSED: 'SC_PSEUDOCRITICAL_CROSSED',
  SC_PROPS_RANGE: 'SC_PROPS_RANGE',
  SC_LOW_RE: 'SC_LOW_RE',
} as const;

/**
 * ALWAYS emitted on any result a supercritical solve produced — the EXPERIMENTAL badge (D-E7-28).
 * The sCO2 forced-convection model (Jackson property-ratio Nusselt + a dense deterministic property
 * table) is a first-cut, correlation-class closure; the UI reads this code to flag the mode.
 */
export function scExperimental(): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_EXPERIMENTAL,
    severity: 'info',
    message:
      'Supercritical (sCO2) channel mode is EXPERIMENTAL: the Jackson property-ratio Nusselt closure ' +
      'and the dense deterministic property table are a correlation-class model of forced convection ' +
      'across the pseudo-critical line — treat the readouts as indicative, not validated.',
  };
}

/**
 * The operating pressure is at or below the critical pressure — the fluid is NOT supercritical and
 * two-phase CO2 belongs to the E1 boiling path, not here. REFUSES the supercritical solve (D-E7-25).
 */
export function scSubcriticalPressure(pressure: number, Pcrit: number): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_SUBCRITICAL_PRESSURE,
    severity: 'critical',
    message:
      `Supercritical channels require an operating pressure above the critical pressure ` +
      `(P = ${(pressure / 1e6).toFixed(4)} MPa ≤ Pcrit = ${(Pcrit / 1e6).toFixed(4)} MPa) — the fluid is ` +
      `not supercritical here; two-phase CO2 belongs to the E1 boiling channel path. No supercritical solve.`,
  };
}

/**
 * The supercritical boiling number crossed the published CO2 onset — heat-transfer deterioration is
 * likely (a gas-like low-conductivity layer near the wall). WARNED, never modeled (D-E7-28); the
 * reported Jackson h is the non-deteriorated estimate. `SBO = q″_w/(G·i_pc)`, `SBO_cr = 5.126e-4`
 * for CO2 (Zhu, Xu, Sun et al., Int. J. Thermal Sciences 136 (2019) 254-266).
 */
export function scDeteriorationRisk(sbo: number, sboCrit: number): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_DETERIORATION_RISK,
    severity: 'warning',
    message:
      `Supercritical (sCO2): peak supercritical boiling number SBO = ${sbo.toExponential(3)} exceeded the ` +
      `published CO2 deterioration onset SBO_cr = ${sboCrit.toExponential(3)} (Zhu et al. 2019) — heat-transfer ` +
      `deterioration is likely and the reported Jackson h over-predicts it. Deterioration is WARNED, not modeled.`,
  };
}

/**
 * The bulk fluid temperature crossed the pseudo-critical temperature somewhere along a channel — the
 * cp spike and the strongest ρ/μ/k variation are inside the plate (D-E7-28, info).
 */
export function scPseudocriticalCrossed(Tpc: number): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_PSEUDOCRITICAL_CROSSED,
    severity: 'info',
    message:
      `Supercritical (sCO2): the bulk temperature crossed the pseudo-critical temperature ` +
      `Tpc = ${Tpc.toFixed(2)} K along a channel — the cp peak and the violent property variation are ` +
      `inside the plate; the Jackson property-ratio correction is doing the heavy lifting there.`,
  };
}

/**
 * The SupercriticalPropTable could not be built over the requested band at the operating pressure —
 * the supercritical march has no property source, so the solve falls back to the uniform-h (E0) path
 * (the E1/sp table-missing fallback discipline). Critical (D-E7-26).
 */
export function scPropsRange(fluid: string, message: string): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_PROPS_RANGE,
    severity: 'critical',
    message:
      `Supercritical property table for ${fluid} could not be built ` +
      `(${message}) — fell back to the uniform-h solve.`,
  };
}

/**
 * A property lookup during the supercritical march or wall closure fell outside the tabulated band
 * and was clamped to the nearest endpoint (the sticky interpolator clamp flags) — ρ/μ/k/cp near the
 * affected bin(s) hold the endpoint value, so Re/Pr/Nu there may be inaccurate. Info (mirrors the
 * SP `spPropsRangeClamp` honesty flag; shares the `SC_PROPS_RANGE` code at INFO severity).
 */
export function scPropsRangeClamp(fluid: string): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_PROPS_RANGE,
    severity: 'info',
    message:
      `Supercritical (sCO2): a property lookup for ${fluid} fell outside the tabulated band and was ` +
      `clamped to the nearest endpoint — Re/Pr/Nu near the affected bin(s) may be inaccurate.`,
  };
}

/**
 * A channel ran below the turbulent threshold (Re_b < 4000) — the Jackson turbulent property-ratio
 * correlation does not apply, so that channel fell back to the laminar `singlePhaseNu` WITHOUT the
 * (ρ_w/ρ_b)/(c̄p/cp_b) property-ratio factors (D-E7-27, info).
 */
export function scLowRe(reMin: number): SimWarning {
  return {
    code: SC_WARNING_CODES.SC_LOW_RE,
    severity: 'info',
    message:
      `Supercritical (sCO2): a channel ran Re_b = ${reMin.toFixed(0)} < 4000 — the Jackson turbulent ` +
      `property-ratio closure does not apply there; that channel used the laminar Nu without property-ratio ` +
      `factors. The reported h is a laminar estimate.`,
  };
}
