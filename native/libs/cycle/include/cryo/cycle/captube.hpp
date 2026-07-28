// ============================================================================================
// cryo/cycle/captube.hpp — capillary-tube mass-flow model.
//
// NOTE: this file is NO LONGER a 1:1 transliteration of src/engine/cycle/captube.ts. The
// adiabatic base model below still mirrors the web engine expression-for-expression; the
// OPTIONAL suction-line heat-exchange term (lengthHX) is a native-only extension that the
// open-core web engine deliberately does not implement. See the "Open-core split" note in
// CLAUDE.md. The term is inert when lengthHX is absent/zero, so every web-authored design
// still evaluates byte-identically on both engines.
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
// Suction-line heat exchange (native-only, optional)
// --------------------------------------------------
// A capillary tube soldered to the suction line is non-adiabatic: the cold suction gas
// subcools the liquid feed, which pushes the flash front downstream and RAISES the mass flow
// the tube passes for a given (Pc, Pe). The multiplier applied here is the heat-exchange
// geometry group taken from the Wolf & Pate capillary-tube/suction-line-heat-exchanger
// dimensionless correlation:
//
//   ASHRAE Handbook—Refrigeration (2014, SI), Ch. 11 "Refrigerant Control Devices",
//   p. 11.31 — Table 4 (Capillary-Tube/Suction-Line Heat Exchanger Dimensionless
//   Parameters) and Eq. (5), the subcooled-inlet regression:
//
//     π9 = 0.07602 · π1^−0.4583 · π3^0.07751 · π5^0.7342 · π6^−0.1204
//                  · π7^0.03774 · π8^−0.04085 · π11^0.1768
//
//   where π3 = L_hx / D_c ("Geometry effect") is the heat-exchange length group and
//   kPi3HxLengthExponent below is its exponent, 0.07751.
//
// This grafts ONE dimensionless group onto the adiabatic base model — it is NOT the full
// Wolf & Pate correlation, which also carries entrance-length, suction-geometry, pressure
// and property groups. Treat it as a first-order capacity trend, not a rating tool.
//
// Correlation validity ranges quoted with Table 4 (outside them the term is an
// extrapolation): D_c 0.66–1.1 mm, L_c 2032–4572 mm, L_hx 508–2540 mm, ΔT_sc 1–17 K.
//
// CALIBRATION CAVEAT — read before trusting the magnitude.
// The factor is anchored at π3 = 1, i.e. L_hx equal to ONE bore diameter (~1 mm). That anchor
// is ~400x below the correlation's own lower bound of L_hx = 508 mm, so it is far outside the
// fitted domain. The consequence is a large step at switch-on rather than a smooth trend:
// for a 1.3 mm tube the multiplier is 1.00 at L_hx = 0 but already ~1.59 at L_hx = 0.5 m and
// ~1.70 at 1.25 m, whereas across the whole VALID L_hx band (508–2540 mm) it only spans
// 1.61–1.90 — a 1.18x spread. In other words the term's shape inside the fitted range is
// mild; nearly all of the apparent effect comes from extrapolating down to the π3 = 1 anchor.
// Published capacity gains for capillary-tube/suction-line heat exchangers are typically well
// below the ~60% step implied here, so treat the ABSOLUTE magnitude as unvalidated. Anchoring
// instead against a reference length inside the fitted band — (L_hx/L_hx_ref)^k — would keep
// the same ASHRAE sensitivity without the out-of-domain jump. Left as-is pending measured
// data; see the CAPTUBE_APPROX warning the results already carry.
//
// π3 is clamped to [1, L/D]: heat-exchange length cannot exceed the tube itself, and a zero
// or absent lengthHX yields π3 = 1, whose 0.07751 power is exactly 1.0 — so the multiplier
// is bit-for-bit inert (x * 1.0 == x for every finite double) and adiabatic results are
// unchanged. That inertness is what lets this land without an engine-version bump.
// ============================================================================================
#pragma once

namespace cryo::cycle {

/// Exponent on π3 = L_hx/D_c in ASHRAE Handbook—Refrigeration (2014) Ch. 11 Eq. (5).
/// See the header comment above for the full equation and its validity ranges.
inline constexpr double kPi3HxLengthExponent = 0.07751;

double capTubeMassFlow(double diameter,  // m
                       double length,    // m
                       double lengthHX,  // m; suction-line heat-exchange length, 0 = adiabatic
                       double rho3,      // kg/m³ at condenser outlet
                       double Pc,        // Pa
                       double Pe,        // Pa
                       double subcoolK   // K
);

}  // namespace cryo::cycle
