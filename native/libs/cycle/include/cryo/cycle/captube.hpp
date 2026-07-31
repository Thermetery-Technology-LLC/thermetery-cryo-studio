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
// with kSlhxUAPerMeter (below) the single tunable — EFFECTIVENESS-ANCHORED per β amendment B1
// (see "β calibration outcome" further down: flow-side identification from Example 5 is
// ill-posed; RP-948 source access has unblocked the bench-data γ lane, but a held-out
// recalibration has not yet qualified a replacement value). Two α
// amendments, recorded at the α gate:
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
// Known regime limits, as dispositioned at the β/γ gates (2026-07-28):
//   (a) FLOODBACK (stands, honest refusal): on strongly forward-driven rigs a long L_hx pulls
//       the evaporator-outlet superheat to its 0.5 K floor (the HX pre-heats so much the
//       evaporator no longer dries the flow); the solve fail-honestly refuses with
//       NEGATIVE_SUPERHEAT_LIMIT. The flooded-evaporator-exit regime stays out of E10 —
//       cycle_flooded_test Part C gates the refusal; the β sweep (cycle_slhx_sweep_test)
//       showed the boundary is an NTU boundary, not a geometric one (fluids with strong
//       suction-density feedback — R717 first among them — reach it at 5× less NTU than the
//       R134a class, which is the D&D penalty structure showing up as solver behavior).
//   (b) WET SUCTION (closed at γ): with the sensible closure T1 is a CONVEX COMBINATION of
//       TevapOut and T3pre = TbubbleC − subcool (T1 = (1−ε)·TevapOut + ε·T3pre), so reverse
//       transfer can only pull the suction gas toward the condensate temperature — crossing
//       the dew line requires the pathological corner subcool > lift (condensate below the
//       suction dew point). That analysis closes the generic worry; the corner (and any
//       cp-path nonlinearity at extreme states) is caught by detection, not a floor (a
//       state-conditional clamp is exactly the A1 derivative kink): loopModel.cpp checks
//       h1 < hdew(P1) after reverse transfer and the result carries SUCTION_WET_VAPOR.
// Results with lengthHX > 0 carry the CAPTUBE_HX_APPROX info warning.
//
// β calibration outcome (D-E10-4 as amended B1, 2026-07-28)
// --------------------------------------------------------------------------------------------
// UA′ (kSlhxUAPerMeter below) CANNOT be identified from ASHRAE Example 5's mass flow through
// this closure: A2 deliberately decoupled the correlation's empirical subcool lever, so the
// model's flow-side response to L_hx is the ρ3 route alone (measured ×1.034 at the Example-5
// configuration — the same order as the chart's φ3(1.8 m) = 1.018, while the A2-REJECTED
// composition would have injected ×2.11, the retired-π3 pathology). Inverting ~2%-level
// chart-read data for UA′ is ill-posed; UA′ therefore stays an effectiveness-anchored
// engineering constant (ε ≈ 0.66 at the Example-5 configuration at the chart mass flow —
// the soldered-domestic-SLHX literature band), and the fail-closed validation moved to the
// primary source itself: cryostudio --check-slhx-validation recomputes Wolf & Pate Eq. (5)/(6)
// (wolf_pate.hpp — including the direct RP-948 π11 reconstruction) against Handbook Examples
// 5/6 and the Figure-61 shape, and pins this closure's ε-chain at the Example-5 configuration.
// The adiabatic base correlation's absolute level at the Example-5 geometry (L/D = 4000:
// 2.51 kg/h vs ~10.3 kg/h chart-adiabatic-equivalent, i.e. the 10.5 product net of its
// φ3 = 1.018) is RECORDED and out of E10 scope by the kickoff's exclusion ("any change to
// the adiabatic base correlation").
//
// γ two-phase-inlet disposition (D-E10-8, closes D-E10-7's open question)
// --------------------------------------------------------------------------------------------
// The drive stays CONDENSER-REFERENCED (T3pre = TbubbleC − subcool) for flashed tube inlets
// too. Quantified: a liquid-line drop of 40 kPa shifts the true saturation temperature by
// ~1.2–1.3 K (R134a at 1.2–1.4 MPa) ≈ 3.5% of a ~36 K drive — second-order against a
// correlation-grade UA′, while a state-conditional drive switch would put a derivative kink
// at the flash boundary (the A1 lesson). LIQUID_LINE_FLASH continues to carry the honesty
// (A4); a true two-phase-inlet ε model remains a separate, unimplemented research item and is
// not implied by the subcooled-forward calibration harness.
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
/// Retained, primary-verified, as a reference constant: the ε-NTU model does not use it, and
/// neither does capTubeMassFlow — but the E10γ cross-check evaluator (wolf_pate.cpp) carries
/// the full Eq. (5) independently, and the β validation gate checks THIS constant against the
/// Figure-61 chart band. A component test additionally pins its value.
inline constexpr double kPi3HxLengthExponent = 0.07751;

/// UA′ of the soldered cap-tube/suction-line contact, W/(K·m of heat-exchange length).
/// EFFECTIVENESS-ANCHORED engineering constant (β amendment B1): flow-side identification
/// from Example 5 is ill-posed under A2, so the value is justified by the ε it implies at the
/// Example-5 configuration (≈0.66 at the chart mass flow — the soldered-domestic-SLHX band)
/// and gate-pinned by --check-slhx-validation. RP-948 source access unblocked the bench-data
/// γ lane on 2026-07-30; 1.5 remains shipped until a candidate passes the declared fit/holdout
/// procedure in docs/validation/rp948-slhx-calibration.md.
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
