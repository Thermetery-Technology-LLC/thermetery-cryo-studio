// ============================================================================================
// cryo/cycle/wolf_pate.hpp — Wolf & Pate (2002) generalized capillary-tube/suction-line
// heat-exchanger mass-flow correlation, Eqs. (5) and (6). NATIVE-ONLY (E10γ cross-check
// instrument; no web twin — the open-core exception in CLAUDE.md continues).
//
// ROLE: cross-check and validation ONLY. This correlation is NEVER the flow model — the cycle
// solver's cap-tube flow stays capTubeMassFlow (adiabatic base) + the E10α ε-NTU closure in
// evalCycleCore (see captube.hpp). The E10 review retired exactly the idea of composing a
// fitted flow regression into the solver (the π3 = 1 findings); what survives here is the
// PRIMARY-SOURCE instrument the fail-closed β validation gate (cryostudio
// --check-slhx-validation) measures the shipped model against, and the delivered form of the
// γ "full Eq. (5) cross-check mode" item (PR #18's origin idea).
//
// Provenance (licensed copies on file; Handbook primary-verified 2026-07-28, RP-948 final
// report primary-verified 2026-07-30):
//   2014 ASHRAE Handbook—Refrigeration (SI), Ch. 11 "Refrigerant Control Devices",
//   pp. 11.30–11.31: Table 4 (dimensionless parameters), Eq. (5) (subcooled inlet),
//   Eq. (6) (quality inlet), Examples 5 and 6. Underlying data: Wolf & Pate (2002),
//   ASHRAE RP-948, fit on R-134a, R-22, R-410A, and R-600a; quoted agreement ±10%
//   ("Excellent agreement (10%) ... in nearly all cases").
//
//   Eq. (5):  π9 = 0.07602 · π1^−0.4583 · π3^0.07751 · π5^0.7342 · π6^−0.1204
//                          · π7^0.03774 · π8^−0.04085 · π11^0.1768
//   Eq. (6):  π9 = 0.01960 · π1^−0.3127 · π5^1.059 · π6^−0.3662 · π7^4.759 · π8^−0.04965
//             (quality inlet; π7 = 1 − x; NO heat-exchange-length term — Fig. 62/63 text:
//             without recondensation there is no vaporization delay to lengthen)
//
//   π-groups (Table 4; all properties at the SATURATION state at the capillary-tube inlet
//   temperature — liquid subscript f, vapor subscript g, capillary-side subscript c):
//     π1 = Lc/Dc      π3 = Lhx/Dc      π5 = Pcapin·Dc²/(μfc²·νfc)   π6 = Psuctin·Dc²/(μfc²·νfc)
//     π7 = ΔTsc·Cpfc·Dc²/(μfc²·νfc²)   π8 = ΔTsh·Cpfc·Dc²/(μfc²·νfc²)   π9 = ṁ/(Dc·μfc)
//     π11 = (μfc − μgc)/μgc  — SEE THE DISAMBIGUATION RECORD BELOW.
//
// π11 denominator — direct RP-948 reconstruction settles the publication defect:
//   The liquid-denominator form, π11 = (μfc − μgc)/μfc, is repeated in RP-948 Table 5.1
//   (p. 79), Eq. (11.1)'s definitions (p. 183), Appendix H Eq. (H.31) (p. 444), and the
//   later Handbook Table 4. It is nevertheless not the form used to generate the report's
//   own results. Reconstructing all 13 R-134a Appendix-I Eq. (11.1) predictions from the
//   Appendix-A raw inputs and Appendix-F property tables gives:
//     - μgc denominator: every reported prediction reproduced within about 0.8%
//       (rounding/interpolation scale);
//     - printed μfc denominator: predictions about 39.3% low across all 13 runs.
//   Decision of record (E10γ): implement μgc. This is direct original-source computation
//   evidence, not an analogy or Example-5 conjecture. The Handbook Example anchors remain
//   regression checks, not the basis for choosing the denominator.
//
// Source applicability envelope (Handbook Table 4 plus RP-948 facility geometry;
// wolfPateEq5/6RangeViolations below): Dc 0.66–1.1 mm, Lc 2032–4572 mm, Lhx 508–2540 mm,
// ΔTsc 1–17 K, ΔTsh 3–22 K, x 0.02–0.10, adiabatic entrance Li 152.4–609.6 mm, and suction
// line ID Ds 4.9276–8.1026 mm. Li and Ds did not survive the fitted equations as significant
// regressors, but they were varied only inside those ranges. RP-948's comparison with Dirik
// et al.'s roughly 3.40 m entrance data materially overpredicts flow and attributes the miss
// to flashing before the heat-exchange section; statistical insignificance inside the rig
// envelope is not permission to extrapolate. Every caller MUST supply Li and Ds, consult the
// violations function, and treat any missing/out-of-envelope context as unqualified. Fluid
// basis is R-134a/R-22/R-410A/R-600a; the functions do not (cannot) range-check the fluid —
// callers compare other fluids at their own risk, and the validation gate anchors on R-134a.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/props.hpp"

namespace cryo::cycle {

/// Eq. (5) inputs — subcooled capillary-tube inlet. SI: m, Pa, K.
struct WolfPateSubcooledInputs {
  double Dc;       ///< capillary tube inside diameter, m
  double Lc;       ///< capillary tube length, m
  double Lhx;      ///< heat-exchange (soldered contact) length, m
  double Pcapin;   ///< capillary tube inlet pressure, Pa
  double Psuctin;  ///< suction line inlet pressure, Pa
  double dTsc;     ///< capillary tube inlet subcooling, K
  double dTsh;     ///< suction line inlet superheat, K
  std::optional<double> Li{};  ///< adiabatic entrance length before soldered contact, m
  std::optional<double> Ds{};  ///< suction line inside diameter, m
};

/// Eq. (6) inputs — quality (two-phase) capillary-tube inlet. No Lhx term exists.
struct WolfPateQualityInputs {
  double Dc;       ///< capillary tube inside diameter, m
  double Lc;       ///< capillary tube length, m
  double Pcapin;   ///< capillary tube inlet pressure, Pa
  double Psuctin;  ///< suction line inlet pressure, Pa
  double x;        ///< inlet quality, decimal
  double dTsh;     ///< suction line inlet superheat, K
  std::optional<double> Li{};  ///< adiabatic entrance length before soldered contact, m
  std::optional<double> Ds{};  ///< suction line inside diameter, m
};

/// Source-applicability check for Eq. (5). Empty ⇒ every required input is supplied and lies
/// inside the fitted/study ranges; else one human-readable violation per missing/out-of-range
/// input (diagnostic strings, never parity-gated).
std::vector<std::string> wolfPateEq5RangeViolations(const WolfPateSubcooledInputs& in);

/// Source-applicability check for Eq. (6) (no Lhx range — the equation has no Lhx term).
std::vector<std::string> wolfPateEq6RangeViolations(const WolfPateQualityInputs& in);

/// Eq. (5) mass flow, kg/s. Pure evaluation — does NOT consult the envelope; callers gate on
/// wolfPateEq5RangeViolations. Properties at saturation at Tin = Tbubble(Pcapin) − dTsc.
double wolfPateEq5MassFlow(cryo::PropsAPI& props, const std::string& fluid,
                           const WolfPateSubcooledInputs& in);

/// Eq. (6) mass flow, kg/s. Properties at saturation at Tin = Tbubble(Pcapin).
double wolfPateEq6MassFlow(cryo::PropsAPI& props, const std::string& fluid,
                           const WolfPateQualityInputs& in);

}  // namespace cryo::cycle
