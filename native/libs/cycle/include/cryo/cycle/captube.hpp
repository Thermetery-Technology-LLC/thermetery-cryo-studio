// ============================================================================================
// cryo/cycle/captube.hpp — capillary-tube mass-flow model.
//
// This file is again a 1:1 transliteration of src/engine/cycle/captube.ts. The OPTIONAL
// lengthHX (suction-line heat exchange) parameter is a native-only extension — the open-core
// web engine has no such field — and capTubeMassFlow itself still ignores it: as of E10α the
// SLHX physics is MODELED by the ε-NTU closure in loopModel.cpp (evalCycleCore), whose state
// changes reach this correlation through its existing subcooling and rho3 inputs. Absent (or
// zero) stays byte-identical to the adiabatic model below, which is why carrying the term
// needs no engine-version bump. See "Suction-line heat exchange" below for the model and the
// retired-π3 decision record.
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
// Suction-line heat exchange (native-only, MODELED as of E10α)
// --------------------------------------------------------------------------------------------
// A capillary tube soldered to the suction line is non-adiabatic: the cold suction gas
// subcools the liquid feed, which pushes the flash front downstream and RAISES the mass flow
// the tube passes for a given (Pc, Pe). Since E10α this is modeled with a counterflow ε-NTU
// closure evaluated inside evalCycleCore (loopModel.cpp; D-E10-1..3):
//
//   q_hx = ε · ṁ · cp_v · (T3 − T_evapOut),  ε = 1 − exp(−NTU),
//   NTU  = kSlhxUAPerMeter · L_hx / (ṁ · cp_v)
//
// with kSlhxUAPerMeter (below) the single tunable, PROVISIONAL pending β calibration against
// ASHRAE Handbook Example 5 (D-E10-4). Two α amendments, recorded at the α gate:
//
//   SIGNED duty (amends D-E10-1's max(0,·) clamp). A soldered contact conducts both ways:
//   when the suction gas leaves the evaporator HOTTER than the subcooled condensate the
//   transfer reverses (q_hx < 0 — gas de-superheats, tube inlet loses subcool). Physically
//   real, and numerically required: the clamp put a derivative kink exactly where the
//   counterflow equilibrium self-regulates to (drive → 0), and the square solver cannot
//   converge on a corner.
//
//   CORRELATION-FACING subcool (amends D-E10-2). q_hx is applied to BOTH streams — suction h1
//   rises (the compressor sees the heated state) and tube-inlet h3/h4 fall (capacity gains the
//   duty; ρ3 tracks the real state) — but the base model's empirical (1 + 0.1·ΔT_sc) lever
//   stays CONDENSER-referenced. Feeding it the HX-boosted subcool both double-leverages a
//   ±25%-class adiabatic-rating term and flips the sign of ∂(m_tube − m_comp)/∂superheat,
//   which the square solver's bisection fallback cannot tolerate. This function itself never
//   reads lengthHX.
//
// Known α regime limits: (a) on strongly forward-driven rigs a long L_hx pulls the
// evaporator-outlet superheat to its 0.5 K floor (the HX pre-heats so much the evaporator no
// longer dries the flow); the solve then fail-honestly refuses with NEGATIVE_SUPERHEAT_LIMIT —
// the flooded-evaporator-exit regime is deferred (β/γ). (b) The mirror case is unguarded:
// deep REVERSE transfer has no explicit floor keeping the cooled suction state above the dew
// line (a wet compressor inlet would surface only as the sensible-heat approximation drifting,
// not as a refusal); a T1 >= Tdew(P1) floor or a dedicated wet-suction warning is β/γ work,
// symmetric to (a). Results with lengthHX > 0 carry the CAPTUBE_HX_APPROX info warning.
//
// Historical decision record — why the earlier π3 = 1 multiplier was retired
// --------------------------------------------------------------------------------------------
// An earlier revision instead modeled the effect with a flow multiplier taken from the
// Wolf & Pate capillary-tube/suction-line-heat-exchanger dimensionless correlation. That
// source is PRIMARY-VERIFIED against the licensed 2014 ASHRAE Handbook—Refrigeration (SI),
// Ch. 11 "Refrigerant Control Devices", p. 11.31:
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
// Decision of record (interim, now superseded): the multiplier was made exactly inert
// (removed) while lengthHX stayed plumbed end-to-end, pending an effectiveness-model rebuild.
// E10α delivered that rebuild — the ε-NTU closure documented above, which dissolves all three
// findings: it is naturally anchored (ε → 0 as L_hx → 0, no level to invent), models BOTH
// streams (compressor-inlet superheat rises, as the real device does), and is bounded by
// thermodynamics (ε < 1) instead of a regression's extrapolation. β validates it against
// Handbook Examples 5/6 and the Figure 58–61 charts (D-E10-4).
// ============================================================================================
#pragma once

namespace cryo::cycle {

/// Exponent on π3 = L_hx/D_c in ASHRAE Handbook—Refrigeration (2014) Ch. 11 Eq. (5).
/// Retained, primary-verified, purely as a historical/reference constant: the E10α ε-NTU model
/// (see the header) does not use it, and neither does capTubeMassFlow. A component test still
/// pins its value.
inline constexpr double kPi3HxLengthExponent = 0.07751;

/// UA′ of the soldered cap-tube/suction-line contact, W/(K·m of heat-exchange length).
/// PROVISIONAL engineering estimate — β calibrates it against ASHRAE Handbook Example 5 per
/// D-E10-4; α gates direction/inertness only, never this magnitude.
inline constexpr double kSlhxUAPerMeter = 1.5;

double capTubeMassFlow(double diameter,  // m
                       double length,    // m
                       double lengthHX,  // m; modeled in evalCycleCore (ε-NTU) — ignored here
                       double rho3,      // kg/m³ at condenser outlet
                       double Pc,        // Pa
                       double Pe,        // Pa
                       double subcoolK   // K
);

}  // namespace cryo::cycle
