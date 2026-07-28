// ============================================================================================
// cryo/cycle/captube.hpp — capillary-tube mass-flow model.
//
// This file is again a 1:1 transliteration of src/engine/cycle/captube.ts. The OPTIONAL
// lengthHX (suction-line heat exchange) parameter is a native-only extension — the open-core
// web engine has no such field — and it is currently INERT: capTubeMassFlow ignores it
// entirely. Absent or present, at any value, results are byte-identical to the adiabatic
// model below, which is why carrying this parameter lands without an engine-version bump.
// See "Suction-line heat exchange" below for why the term was retired and what replaces it.
//
// Adiabatic capillary-tube mass-flow model — APPROXIMATE.
//
// Orifice-type power law with an L/D friction correction and a subcooling
// enhancement term, in the spirit of published generalized cap-tube rating
// correlations (Wolf & Pate, ACRC TR-53 / ASHRAE Handbook—Refrigeration,
// "Capillary tubes" rating charts, which correlate m_dot against
// sqrt(rho·ΔP), L/D to a negative fractional power, and inlet subcooling):
//
//   m_dot = Cd · A · sqrt(rho3 · (Pc − Pe)) · (L/D)^(−0.48) · (1 + 0.1·ΔT_sc)
//
// with Cd = 0.7, A the tube bore area, rho3 the condenser-outlet liquid
// density and ΔT_sc the inlet subcooling in K. Typical accuracy of this class
// of correlation is ±25%; results carry a CAPTUBE_APPROX info warning and the
// solver treats suction superheat as an unknown bounded to [SH_MIN, SH_MAX],
// closing the loop with the residual m_dot_tube − m_dot_compressor.
//
// Suction-line heat exchange (native-only, plumbed, NOT YET MODELED)
// --------------------------------------------------------------------------------------------
// A capillary tube soldered to the suction line is non-adiabatic: the cold suction gas
// subcools the liquid feed, which pushes the flash front downstream and RAISES the mass flow
// the tube passes for a given (Pc, Pe). An earlier revision modeled this with a multiplier
// taken from the Wolf & Pate capillary-tube/suction-line-heat-exchanger dimensionless
// correlation. That source is now PRIMARY-VERIFIED against the licensed 2014 ASHRAE
// Handbook—Refrigeration (SI), Ch. 11 "Refrigerant Control Devices", p. 11.31:
//
//   Eq. (5), the subcooled-inlet regression:
//     π9 = 0.07602 · π1^−0.4583 · π3^0.07751 · π5^0.7342 · π6^−0.1204
//                  · π7^0.03774 · π8^−0.04085 · π11^0.1768
//   Table 4: π3 = L_hx / D_c, "Geometry effect".
//   Validity: D_c 0.66–1.1 mm, L_c 2032–4572 mm, L_hx 508–2540 mm, ΔT_sc 1–17 K
//   (suction inlet ΔT_sh 3–22 K).
//   Eq. (6), the quality-inlet regression, has NO L_hx term at all.
//
// An adversarial review plus this primary-source check found the previous π3 = 1-anchored
// multiplier invalid, for three confirmed reasons:
//
//   1. Non-identifiability. In a multiplicative log-linear fit, the LEVEL of one extracted
//      group is not identified — it is absorbed into the 0.07602 lead coefficient; only
//      ratios carry information, and the whole fitted band spans just 1.133x. ASHRAE's own
//      rating method (Figs. 58–61) anchors at a reference configuration D_c = 0.86 mm,
//      L_c = 3300 mm, L_hx = 1524 mm, with the heat-exchange-length factor φ3 spanning only
//      ~0.92–1.04; Handbook Example 5 applies ×1.018 at L_hx = 1.8 m on a 1 mm bore, where the
//      π3 = 1 anchor gave ×1.788.
//   2. One-sided physics. The term modeled only the liquid-side flow boost; the suction-side
//      penalty (superheated suction → lower density → less compressor flow) had no
//      representation, and the solver's superheat closure responded by driving superheat
//      DOWN — the opposite of the real device.
//   3. Solver breakage. On the repo's own golden cap-tube case the solve stops converging
//      (ok=false, NO_CONVERGENCE) beyond ~3 cm of heat-exchange length, because the superheat
//      unknown's whole admissible band buys at most ~+20% of compressor flow.
//
// Decision of record: make the physics factor exactly inert (remove it) pending a future
// effectiveness-model rebuild, while keeping lengthHX plumbed end-to-end. The planned rebuild
// computes q_hx = ε · m_dot · cp_v · (T3 − T_evap,out), applied to BOTH streams (suction
// enthalpy up via the existing suction heat-gain node; cap-tube inlet subcooling up, which the
// base model's existing sqrt(rho3) and subcooling terms already convert to flow) — naturally
// anchored (ε → 0 as L_hx → 0), validated against Handbook Examples 5/6 and the Figure 58
// charts.
//
// Results with lengthHX > 0 carry the CAPTUBE_HX_UNMODELED info warning.
// ============================================================================================
#pragma once

namespace cryo::cycle {

/// Exponent on π3 = L_hx/D_c in ASHRAE Handbook—Refrigeration (2014) Ch. 11 Eq. (5).
/// Retained, primary-verified, for the future effectiveness-model rebuild; NOT currently
/// applied by capTubeMassFlow (see the header comment above). A component test pins its value.
inline constexpr double kPi3HxLengthExponent = 0.07751;

double capTubeMassFlow(double diameter,  // m
                       double length,    // m
                       double lengthHX,  // m; recorded but not yet modeled — inert
                       double rho3,      // kg/m³ at condenser outlet
                       double Pc,        // Pa
                       double Pe,        // Pa
                       double subcoolK   // K
);

}  // namespace cryo::cycle
