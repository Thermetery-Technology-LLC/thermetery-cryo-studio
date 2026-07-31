// ============================================================================================
// slhx_check_cli.cpp — E10β fail-closed SLHX validation gate (see slhx_check_cli.hpp).
//
// Anchors (licensed 2014 ASHRAE Handbook—Refrigeration SI, Ch. 11, primary-verified):
//   Example 5 (p. 11.31): R-134a, 1 mm ID x 4.0 m, Lhx 1.8 m, 1.2 MPa in / 10 K subcool,
//     suction 210 kPa / 10 K superheat -> 10.5 kg/h (a FOUR-chart-read product:
//     11 x 0.95 x 0.982 x 1.018, so the anchor carries chart-read noise on top of
//     Wolf & Pate's own quoted +-10% agreement -> the 16% anchor band below).
//   Example 6 (p. 11.31): R-134a, 0.76 mm ID x 2.0 m, 1.0 MPa in / 6% quality, suction
//     239 kPa / 5 K superheat -> 3.9 kg/h (three chart reads).
//   RP-948 Appendix-I reconstruction, not these Handbook examples, settles pi11: the vapor
//     denominator reproduces all 13 R-134a predictions within about 0.8%; see wolf_pate.hpp.
//   Figure 61 (p. 11.30): phi3 runs ~0.90 at 0.5 m -> 1.0 at ~1.5 m -> ~1.05 at 2.5 m.
//
// Regression pins: the kg/h pins below were frozen from THIS repo's pinned CoolProp submodule
// (win32, dev-w64devkit-full, 2026-07-28). They are deliberately tight (0.5% relative): a pin
// trip means the property source or the evaluator arithmetic changed, either of which is a
// deliberate act that must re-freeze the pin consciously (bump comment + kickoff note).
// ============================================================================================
#include "slhx_check_cli.hpp"

#include <cmath>
#include <cstdio>
#include <exception>
#include <memory>
#include <string>
#include <vector>

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/cycle/captube.hpp"    // capTubeMassFlow, kSlhxUAPerMeter, kPi3HxLengthExponent
#include "cryo/cycle/hx.hpp"         // hxHeatFlow (the shared eps-NTU expression)
#include "cryo/cycle/wolf_pate.hpp"  // Eq.(5)/(6) cross-check evaluator
#include "cryo/props.hpp"
#endif

namespace cryostudio {

#ifdef CRYO_HAVE_COOLPROP
namespace {

constexpr double kKgPerSToKgPerH = 3600.0;

bool bandCheck(const char* name, double value, double lo, double hi) {
  const bool ok = value >= lo && value <= hi;
  std::printf("[slhx] %-34s %.6f  band [%.6g, %.6g]  %s\n", name, value, lo, hi,
              ok ? "PASS" : "FAIL");
  return ok;
}

// D-E10-4 cycle-level sanity: the Domanski & Didion (1994) LLSL-HX benefit sign structure,
// recomputed with CoolProp properties (the 1994 CSD-EOS magnitudes are known not to
// transfer; only the SIGN structure is gated). Ideal-cycle COP shift, %, from adding a
// suction-line/liquid-line HX of effectiveness eps at a 45 degC / -10 degC rating point.
double ddCopShiftPct(cryo::PropsAPI& p, const std::string& fluid, double* cplOverCpv) {
  const double Tc = 318.15;   // K
  const double Te = 263.15;   // K
  const double eps = 0.3;
  const double Pc = p.PbubbleAtT(fluid, Tc);
  const double Pe = p.PdewAtT(fluid, Te);
  const double h1 = p.props("H", "P", Pe, "Q", 1, fluid);
  const double s1 = p.props("S", "P", Pe, "Q", 1, fluid);
  const double h3 = p.props("H", "P", Pc, "Q", 0, fluid);
  const double cpv = p.props("C", "P", Pe, "Q", 1, fluid);
  // ε-NTU precondition (review finding): q = ε·cp_v·ΔT treats the VAPOR side as C_min. With
  // equal mass flow on both streams that requires cp_liquid > cp_vapor at the rating states —
  // surfaced to the caller so the gate asserts it per fluid instead of assuming it.
  const double cpl = p.props("C", "P", Pc, "Q", 0, fluid);
  if (cplOverCpv != nullptr) *cplOverCpv = cpl / cpv;
  const double h2s = p.props("H", "P", Pc, "S", s1, fluid);
  const double qhx = eps * cpv * (Tc - Te);
  const double h1p = h1 + qhx;
  const double s1p = p.props("S", "P", Pe, "H", h1p, fluid);
  const double h2sp = p.props("H", "P", Pc, "S", s1p, fluid);
  const double cop0 = (h1 - h3) / (h2s - h1);
  const double cop1 = (h1 - (h3 - qhx)) / (h2sp - h1p);
  return (cop1 / cop0 - 1.0) * 100.0;
}

}  // namespace
#endif  // CRYO_HAVE_COOLPROP

int runSlhxValidationCommand(const Options& opts) {
  (void)opts;  // dedicated flag, no operands
#ifndef CRYO_HAVE_COOLPROP
  std::fprintf(stderr, "slhx-validation: requires a CoolProp-enabled build\n");
  return 2;
#else
  using cryo::cycle::WolfPateQualityInputs;
  using cryo::cycle::WolfPateSubcooledInputs;

  bool allOk = true;
  try {
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    const std::string fluid = "R134a";

    // ---- 1. Eq.(5) at Example 5 --------------------------------------------------------
    const WolfPateSubcooledInputs ex5{1.0e-3, 4.0, 1.8, 1.2e6, 210e3, 10.0, 10.0};
    const std::vector<std::string> v5 = cryo::cycle::wolfPateEq5RangeViolations(ex5);
    for (const std::string& v : v5) std::printf("[slhx]   ex5 envelope violation: %s\n", v.c_str());
    // The Handbook example omits Li and Ds. Numeric equation reconstruction is still useful,
    // but qualification must fail closed on exactly those two missing context fields.
    allOk &= bandCheck("ex5 missing-context guards", static_cast<double>(v5.size()), 2.0, 2.0);
    const double mEq5 = cryo::cycle::wolfPateEq5MassFlow(*props, fluid, ex5) * kKgPerSToKgPerH;
    // Anchor: 10.5 kg/h chart product; band = W&P's quoted +-10% compounded with the
    // four-chart-read noise (~5%) -> +-16%. Measured (pinned CoolProp): +13.9%.
    allOk &= bandCheck("eq5 @ Example 5 [kg/h]", mEq5, 10.5 * 0.84, 10.5 * 1.16);
    // Regression pin, 0.5% relative (frozen from the pinned submodule; see the header).
    constexpr double kEq5Pin = 11.959345;
    allOk &= bandCheck("eq5 pin (rel err)", std::fabs(mEq5 - kEq5Pin) / kEq5Pin, 0.0, 5e-3);

    // ---- 2. Eq.(6) at Example 6 (property-convention anchor) ---------------------------
    // RECORDED handbook quirk: Example 6's OWN Lc = 2.0 m sits 32 mm below Table 4's fitted
    // floor (2.032 m = 80 in) — ASHRAE's worked example marginally extrapolates its own
    // envelope. The applicability function must say so, plus fail closed on the Handbook's
    // omitted Li and Ds context (exactly THREE violations);
    // the flow anchor stands regardless: |∂ln ṁ/∂ln Lc| = 0.3127, so a 1.6% length
    // extrapolation moves the flow ~0.5%, deep inside the anchor band.
    const WolfPateQualityInputs ex6{0.76e-3, 2.0, 1.0e6, 239e3, 0.06, 5.0};
    const std::vector<std::string> v6 = cryo::cycle::wolfPateEq6RangeViolations(ex6);
    for (const std::string& v : v6) std::printf("[slhx]   ex6 envelope violation: %s\n", v.c_str());
    allOk &= bandCheck("ex6 marginal-Lc + context guards", static_cast<double>(v6.size()), 3.0,
                       3.0);
    const double mEq6 = cryo::cycle::wolfPateEq6MassFlow(*props, fluid, ex6) * kKgPerSToKgPerH;
    allOk &= bandCheck("eq6 @ Example 6 [kg/h]", mEq6, 3.9 * 0.84, 3.9 * 1.16);
    constexpr double kEq6Pin = 4.101353;
    allOk &= bandCheck("eq6 pin (rel err)", std::fabs(mEq6 - kEq6Pin) / kEq6Pin, 0.0, 5e-3);

    // ---- 3. Figure-61 shape: the pi3 exponent vs the chart -----------------------------
    // In-band ratio phi3(2540)/phi3(508): the chart band read gives ~1.05/0.90 = 1.167 (this
    // read) to ~1.04/0.92 = 1.13 (the alpha-record read) — the exponent must land inside the
    // union +- read noise. And phi3(1800)/phi3(1524) vs Example 5's applied 1.018.
    const double rBand = std::pow(2540.0 / 508.0, cryo::cycle::kPi3HxLengthExponent);
    allOk &= bandCheck("fig61 in-band ratio", rBand, 1.09, 1.20);
    const double rEx5 = std::pow(1800.0 / 1524.0, cryo::cycle::kPi3HxLengthExponent);
    allOk &= bandCheck("fig61 ex5/reference ratio", rEx5, 0.99, 1.04);

    // ---- 4. The shipped eps-NTU chain at the Example-5 configuration -------------------
    // Component-level: fixed Example-5 states, mdot = the adiabatic tube flow (the chain is
    // self-contained — no cycle solve, so the check is deterministic and rig-free).
    const double TsatC = props->TbubbleAtP(fluid, ex5.Pcapin);
    const double T3 = TsatC - ex5.dTsc;
    const double TevapOut = props->TdewAtP(fluid, ex5.Psuctin) + ex5.dTsh;
    const double rho3 = props->props("D", "P", ex5.Pcapin, "T", T3, fluid);
    const double mAd =
        cryo::cycle::capTubeMassFlow(ex5.Dc, ex5.Lc, 0.0, rho3, ex5.Pcapin, ex5.Psuctin, ex5.dTsc);
    // RECORDED, not gated: the adiabatic base correlation's absolute level at this L/D=4000
    // configuration (household-fridge geometry) is far below the chart product — the base
    // correlation is explicitly out of E10 scope ("any change to the adiabatic base
    // correlation"); the absolute validation lives in sub-checks 1-2 via Eq.(5)/(6).
    std::printf("[slhx] (recorded) adiabatic base @ ex5: %.3f kg/h vs chart-adiabatic ~10.3\n",
                mAd * kKgPerSToKgPerH);
    // cp_v at the suction-side inlet state — the exact D-E10-1 evaluation state
    // (superheated: P = Pe at the evaporator-outlet temperature).
    const double cpv = props->props("C", "P", ex5.Psuctin, "T", TevapOut, fluid);
    const double q = cryo::cycle::hxHeatFlow(cryo::cycle::kSlhxUAPerMeter * ex5.Lhx, mAd * cpv,
                                             T3 - TevapOut);
    // Wiring sanity only (sign follows the ~38 K Example-5 drive by construction) — the
    // substantive UA′ gate is the chart-basis effectiveness below.
    allOk &= bandCheck("eps-chain duty q [W] > 0", q > 0 ? 1.0 : 0.0, 1.0, 1.0);
    // ε at the ADIABATIC-base mass flow saturates (NTU ≈ 4.5 — recorded, diagnostic only;
    // an ε ∈ (0,1) band here would be algebraically vacuous for the eps-NTU form).
    std::printf("[slhx] (recorded) eps@mAd %.4f, suction lift %.2f K, NTU %.3f\n",
                q / (mAd * cpv * (T3 - TevapOut)), q / (mAd * cpv),
                cryo::cycle::kSlhxUAPerMeter * ex5.Lhx / (mAd * cpv));
    // THE UA′ GATE (β amendment B1): the effectiveness-anchor claim is ε ≈ 0.66 at the
    // Example-5 configuration AT THE CHART MASS FLOW (10.5 kg/h — the soldered-domestic-SLHX
    // literature band). NTU ≈ 1.08 there, where ε is genuinely sensitive to UA′ (×2 UA′ →
    // ε ≈ 0.88, ÷2 → ε ≈ 0.42 — both trip the band), so this check actually pins the
    // shipped constant, unlike the saturated mAd basis above.
    const double mChart = 10.5 / kKgPerSToKgPerH;
    const double ntuChart = cryo::cycle::kSlhxUAPerMeter * ex5.Lhx / (mChart * cpv);
    const double epsChart = 1.0 - std::exp(-ntuChart);
    allOk &= bandCheck("eps @ chart mdot (UA' anchor)", epsChart, 0.55, 0.75);
    constexpr double kEpsChartPin = 0.661309;
    allOk &= bandCheck("eps chart pin (rel err)", std::fabs(epsChart - kEpsChartPin) / kEpsChartPin,
                       0.0, 5e-3);
    const double h3 = props->props("H", "P", ex5.Pcapin, "T", T3, fluid);
    const double h3p = h3 - q / mAd;
    const double rho3p = props->props("D", "P", ex5.Pcapin, "H", h3p, fluid);
    const double scEff = TsatC - props->props("T", "P", ex5.Pcapin, "H", h3p, fluid);
    allOk &= bandCheck("eps-chain boosted subcool [K]", scEff, ex5.dTsc, 100.0);
    // A2: the correlation-facing subcool stays the DESIGN value — the duty reaches the tube
    // through rho3 only. The flow ratio must therefore be a small forward boost, bounded well
    // below the chart's whole-band swing (the retired pi3=1 anchor injected 1.788x here).
    // lengthHX arg deliberately 0.0: capTubeMassFlow ignores it entirely — the HX effect
    // arrives through rho3p (passing ex5.Lhx here would only mislead readers).
    const double mHx = cryo::cycle::capTubeMassFlow(ex5.Dc, ex5.Lc, 0.0, rho3p, ex5.Pcapin,
                                                    ex5.Psuctin, ex5.dTsc);
    const double ratio = mHx / mAd;
    allOk &= bandCheck("eps-chain flow ratio hx/ad", ratio, 1.0, 1.10);
    constexpr double kRatioPin = 1.034245;
    allOk &= bandCheck("eps-chain ratio pin (rel err)", std::fabs(ratio - kRatioPin) / kRatioPin,
                       0.0, 5e-3);

    // ---- 5. Applicability self-check: missing/out-of-envelope context is flagged --------
    // The repo's golden cap-tube geometry (2.5 mm bore, 2.0 m) sits OUTSIDE the Wolf & Pate
    // fit (Dc and Lc both out) — the evaluator must say so, or the cross-check would let
    // callers validate against an extrapolated regression (the exact retired-pi3 failure).
    const WolfPateSubcooledInputs golden{2.5e-3, 2.0, 0.75, 1.2e6, 210e3, 10.0, 10.0};
    const std::vector<std::string> vg = cryo::cycle::wolfPateEq5RangeViolations(golden);
    for (const std::string& v : vg) std::printf("[slhx]   golden-geometry violation: %s\n", v.c_str());
    allOk &= bandCheck("golden geometry + context flagged", static_cast<double>(vg.size()), 4.0,
                       4.0);

    // Synthetic in-range context proves the new fields can qualify an otherwise in-range
    // input. The out-of-range variant pins both guards: RP-948 varied Li only to 0.6096 m
    // and Ds only to 8.1026 mm; neither may be extrapolated merely because it dropped out of
    // the fitted exponent set.
    WolfPateSubcooledInputs qualified = ex5;
    qualified.Li = 0.3048;
    qualified.Ds = 6.35e-3;
    const std::vector<std::string> vQualified =
        cryo::cycle::wolfPateEq5RangeViolations(qualified);
    allOk &= bandCheck("qualified geometry accepted", static_cast<double>(vQualified.size()),
                       0.0, 0.0);
    qualified.Li = 3.40;
    qualified.Ds = 10.0e-3;
    const std::vector<std::string> vApplicability =
        cryo::cycle::wolfPateEq5RangeViolations(qualified);
    allOk &= bandCheck("Li/Ds extrapolation refused", static_cast<double>(vApplicability.size()),
                       2.0, 2.0);

    // ---- 6. Domanski & Didion sign structure (CoolProp recompute) ----------------------
    // Canonical gainers/losers at the 45 degC / -10 degC rating point, eps = 0.3. R-23 and
    // R-744 are deliberately NOT sign-gated: their curated roles are cascade/ULT stages whose
    // rating points sit near-critical here, where the sign is configuration-dependent.
    // Sign bands exclude 0 by a 0.05% margin (measured margins are ≥ 2%) so an exact-zero
    // shift cannot pass both directions, and each fluid asserts the vapor-side-C_min
    // precondition (cpl/cpv > 1) the indicator's q = ε·cp_v·ΔT form rests on.
    const char* gainers[] = {"R134a", "R600a", "R404A", "R507A", "R1234ze(E)", "R290"};
    const char* losers[] = {"R717", "R32"};
    for (const char* f : gainers) {
      double cplRatio = 0;
      const double d = ddCopShiftPct(*props, f, &cplRatio);
      char name[64];
      std::snprintf(name, sizeof(name), "D&D dCOP%% %s (gainer)", f);
      allOk &= bandCheck(name, d, 0.05, 25.0);
      std::snprintf(name, sizeof(name), "D&D Cmin=vapor %s (cpl/cpv)", f);
      allOk &= bandCheck(name, cplRatio, 1.0, 60.0);
    }
    for (const char* f : losers) {
      double cplRatio = 0;
      const double d = ddCopShiftPct(*props, f, &cplRatio);
      char name[64];
      std::snprintf(name, sizeof(name), "D&D dCOP%% %s (loser)", f);
      allOk &= bandCheck(name, d, -25.0, -0.05);
      std::snprintf(name, sizeof(name), "D&D Cmin=vapor %s (cpl/cpv)", f);
      allOk &= bandCheck(name, cplRatio, 1.0, 60.0);
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "[slhx] FAIL-CLOSED: property/evaluator exception: %s\n", e.what());
    allOk = false;
  }

  std::printf("SLHX VALIDATION: %s\n", allOk ? "ALL CHECKS PASSED" : "FAILED");
  return allOk ? 0 : 1;
#endif  // CRYO_HAVE_COOLPROP
}

}  // namespace cryostudio
