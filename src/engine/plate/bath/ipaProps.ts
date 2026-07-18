/**
 * E7α.3 — isopropanol (IPA / 2-propanol, CAS 67-63-0) SUBCOOLED-LIQUID property table for the
 * dry-ice bath natural-convection closure (D-E7-5/D-E7-6). CoolProp has NO isopropanol, so the
 * bath carries a hardcoded, provenance-cited table keyed on the FILM temperature
 * `T_f = (T_w + T_bath)/2` (NOT the bath temperature — the buoyant layer spans wall→bulk, and
 * the μ error dominates Ra ∝ 1/ν²; review physics#4).
 *
 * BAND [184 K, 300 K] (D-E7-5): 184 K is the IPA freezing floor (a dry-ice/IPA slurry at the
 * 194.7 K CO₂ sublimation point is a valid subcooled liquid; below the floor the table would
 * extrapolate into the solid). `T_f` outside the band ⇒ `BATH_IPA_PROPS_RANGE` (info, emitted by
 * the caller) and edge-clamped lookup. Points are denser near the operating range (184–250 K).
 *
 * PROVENANCE (D-E5-3 materials-table discipline; AccuracyClass 'correlation30'):
 *  - ρ, cp, k: NIST Chemistry WebBook / NIST-TRC Web Thermo Tables anchor points
 *    (ρ(298.15 K)=781.9 kg/m³; cp(298 K)≈2.66 kJ/kg·K; k(298 K)≈0.135 W/m·K; NIST-TRC lists
 *    liquid k over 190–450 K). Off-anchor points follow the standard DIPPR-801 temperature
 *    correlation FORMS for 2-propanol (density DIPPR-105; k linear; cp near-linear), evaluated
 *    across the band and rounded.
 *  - μ: Yaws' Handbook / DIPPR-801 VFT (Vogel–Fulcher–Tammann) liquid-viscosity form for
 *    2-propanol, anchored to μ(298 K)=2.05 mPa·s and μ(273 K)≈4.6 mPa·s; the deeply-subcooled
 *    tail (< ~250 K) is a VFT extrapolation below the dense experimental range — it is the
 *    DOMINANT uncertainty (Ra ∝ 1/ν²) and is why the family carries BATH_SLURRY_UNCERTAINTY and
 *    the correlation30 caveat.
 *  - β: volumetric thermal expansion, computed self-consistently from the ρ table
 *    (β = −(1/ρ)·dρ/dT by finite difference), so ρ and β cannot disagree.
 *
 * PURE / deterministic: a static table + linear-in-T interpolation with edge clamping. No
 * CoolProp, no Date.now / Math.random. The native twin (bath_ipa_props.{hpp,cpp}) is byte-pinned
 * to these arrays and the same interpolation arithmetic (1:1 mirror).
 */
import type { BathLiquidProps, BathLiquidState } from './closures';

/** Tabulated film temperatures, K (ascending; band = [first, last]). */
export const IPA_T = [184, 195, 210, 230, 250, 270, 290, 300];
/** Liquid density ρ, kg/m³ (NIST-TRC anchor + DIPPR-105 form). */
export const IPA_RHO = [881.5, 872.8, 860.6, 844.0, 826.8, 809.0, 790.3, 780.6];
/** Liquid dynamic viscosity μ, Pa·s (Yaws/DIPPR VFT form; low-T tail extrapolated). */
export const IPA_MU = [0.34, 0.16, 0.06, 0.022, 0.0095, 0.0047, 0.0026, 0.00195];
/** Liquid thermal conductivity k, W/(m·K) (NIST-TRC, linear DIPPR form). */
export const IPA_K = [0.171, 0.168, 0.164, 0.158, 0.152, 0.145, 0.138, 0.134];
/** Liquid specific heat cp, J/(kg·K) (NIST-TRC anchor + near-linear DIPPR form). */
export const IPA_CP = [1830, 1880, 1960, 2080, 2210, 2360, 2560, 2670];
/** Volumetric thermal expansion β, 1/K (from the ρ table: β = −(1/ρ)·dρ/dT). */
export const IPA_BETA = [0.000897, 0.000921, 0.000956, 0.001001, 0.001058, 0.001128, 0.001198, 0.001243];

/** IPA liquid band, K (freezing floor .. table top). Film-T outside ⇒ BATH_IPA_PROPS_RANGE. */
export const IPA_BAND_MIN = IPA_T[0];
export const IPA_BAND_MAX = IPA_T[IPA_T.length - 1];

/**
 * Linear-in-T interpolation of one column with EDGE CLAMPING (T ≤ band-min ⇒ first value; T ≥
 * band-max ⇒ last value). The bracket search is a forward scan (fixed table size, order-
 * independent) so the arithmetic is 1:1-transliterable and byte-identical to the native twin.
 */
function interp(T: number, col: number[]): number {
  const n = IPA_T.length;
  if (T <= IPA_T[0]) return col[0];
  if (T >= IPA_T[n - 1]) return col[n - 1];
  let i = 0;
  while (i < n - 1 && !(T < IPA_T[i + 1])) i++;
  const frac = (T - IPA_T[i]) / (IPA_T[i + 1] - IPA_T[i]);
  return col[i] + frac * (col[i + 1] - col[i]);
}

/** True iff the film temperature is inside the tabulated band (no extrapolation). */
export function ipaInBand(T: number): boolean {
  return T >= IPA_BAND_MIN && T <= IPA_BAND_MAX;
}

/** The IPA liquid-property source (singleton) the naturalConvection closure consumes. */
export const IPA_LIQUID_PROPS: BathLiquidProps = {
  at(T: number): BathLiquidState {
    return {
      rho: interp(T, IPA_RHO),
      mu: interp(T, IPA_MU),
      k: interp(T, IPA_K),
      cp: interp(T, IPA_CP),
      beta: interp(T, IPA_BETA),
    };
  },
  inBand: ipaInBand,
};
