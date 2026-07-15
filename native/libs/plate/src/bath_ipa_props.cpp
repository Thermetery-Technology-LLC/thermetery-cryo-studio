// ============================================================================================
// bath_ipa_props.cpp — isopropanol (IPA / 2-propanol, CAS 67-63-0) subcooled-liquid property
// table. 1:1 twin of src/engine/plate/bath/ipaProps.ts — byte-identical node arrays and the same
// linear-in-T interpolation with edge clamping (D-E7-5/D-E7-6).
//
// BAND [184 K, 300 K]: 184 K is the IPA freezing floor (a dry-ice/IPA slurry at the 194.7 K CO₂
// sublimation point is a valid subcooled liquid). T_f outside ⇒ BATH_IPA_PROPS_RANGE (emitted by
// the caller) + edge-clamped lookup. Points are denser near the operating range (184–250 K).
//
// PROVENANCE (D-E5-3 materials-table discipline; AccuracyClass 'correlation30'):
//  - ρ, cp, k: NIST Chemistry WebBook / NIST-TRC Web Thermo Tables anchors (ρ(298.15 K)=781.9
//    kg/m³; cp(298 K)≈2.66 kJ/kg·K; k(298 K)≈0.135 W/m·K; NIST-TRC lists liquid k over
//    190–450 K). Off-anchor points follow the standard DIPPR-801 temperature-correlation FORMS
//    for 2-propanol (density DIPPR-105; k/cp near-linear), evaluated across the band and rounded.
//  - μ: Yaws' Handbook / DIPPR-801 VFT liquid-viscosity form anchored to μ(298 K)=2.05 mPa·s and
//    μ(273 K)≈4.6 mPa·s; the deeply-subcooled tail (< ~250 K) is a VFT extrapolation below the
//    dense experimental range — the DOMINANT uncertainty (Ra ∝ 1/ν²), why the family carries
//    BATH_SLURRY_UNCERTAINTY and the correlation30 caveat.
//  - β: computed self-consistently from the ρ table (β = −(1/ρ)·dρ/dT by finite difference).
//
// Determinism: a static table + fixed-shape interpolation. No chrono/rand.
// ============================================================================================
#include "bath_ipa_props.hpp"

#include <array>

namespace cryo::plate {

namespace {

constexpr int N = 8;
// Node arrays — BYTE-IDENTICAL to bath/ipaProps.ts (IPA_T / IPA_RHO / IPA_MU / IPA_K / IPA_CP /
// IPA_BETA). Ascending in T; band = [T[0], T[N-1]] = [184, 300].
constexpr std::array<double, N> IPA_T = {184, 195, 210, 230, 250, 270, 290, 300};
constexpr std::array<double, N> IPA_RHO = {881.5, 872.8, 860.6, 844.0, 826.8, 809.0, 790.3, 780.6};
constexpr std::array<double, N> IPA_MU = {0.34, 0.16, 0.06, 0.022, 0.0095, 0.0047, 0.0026, 0.00195};
constexpr std::array<double, N> IPA_K = {0.171, 0.168, 0.164, 0.158, 0.152, 0.145, 0.138, 0.134};
constexpr std::array<double, N> IPA_CP = {1830, 1880, 1960, 2080, 2210, 2360, 2560, 2670};
constexpr std::array<double, N> IPA_BETA = {0.000897, 0.000921, 0.000956, 0.001001,
                                            0.001058, 0.001128, 0.001198, 0.001243};

/// Linear-in-T interpolation with edge clamping (T ≤ band-min ⇒ first; T ≥ band-max ⇒ last).
/// Forward-scan bracket search (fixed table size) — 1:1 with the web interp().
double interp(double T, const std::array<double, N>& col) {
  if (T <= IPA_T[0]) return col[0];
  if (T >= IPA_T[N - 1]) return col[N - 1];
  int i = 0;
  while (i < N - 1 && !(T < IPA_T[i + 1])) i++;
  const double frac = (T - IPA_T[i]) / (IPA_T[i + 1] - IPA_T[i]);
  return col[i] + frac * (col[i + 1] - col[i]);
}

}  // namespace

BathLiquidState ipaLiquidStateAt(double T) {
  BathLiquidState s;
  s.rho = interp(T, IPA_RHO);
  s.mu = interp(T, IPA_MU);
  s.k = interp(T, IPA_K);
  s.cp = interp(T, IPA_CP);
  s.beta = interp(T, IPA_BETA);
  return s;
}

bool ipaInBand(double T) { return T >= IPA_BAND_MIN && T <= IPA_BAND_MAX; }

BathLiquidProps ipaLiquidProps() {
  BathLiquidProps p;
  p.at = [](double T) { return ipaLiquidStateAt(T); };
  p.inBand = [](double T) { return ipaInBand(T); };
  return p;
}

}  // namespace cryo::plate
