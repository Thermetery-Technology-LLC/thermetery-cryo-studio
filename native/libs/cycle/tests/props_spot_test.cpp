// ============================================================================================
// props_spot_test — proves the libs/cycle pure modules COMPOSE with cryo_props (CoolProp).
//
// The golden case cycle-single-r134a-seg8-suction has a suction line split into 8 identical
// segments. The TS decoration march (report.ts::decorateLines → lineSegments.ts::marchLine)
// walks those segments calling lineLoss.singlePhaseDP at each, and records the total as
// lineDrops.suction (~22079.15 Pa) and the per-boundary profile.
//
// This test REPLAYS that exact vapor-role single-phase march using OUR ported singlePhaseDP and
// R134a properties from makeCoolPropBackend(), reproducing lineDrops.suction. Because the golden
// was produced by the same CoolProp 6.6.0 (version-locked submodule), the agreement should be
// ~1e-9-class. The reference numbers are LOADED from the golden ledger via the cryo_test_support
// loaders (no hard-coded magic constants); the march inputs are taken from report.ts:
//
//   inlet.P   = Pe                                        (loop.Pe)
//   inlet.h   = core.hEvapOut                             (loop boundary[0].h)
//   inlet.rho = rhoEo = D(Pe, T=TevapOut)  [segment 0 verbatim]  (== loop boundary[0].rho)
//   inlet.mu  = V(Pe, T=TevapOut)          [segment 0 verbatim]
//   mdot      = mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot  (report.ts:87-92 — needMdot0
//               is TRUE for a segmented suction line, so the march uses the ΔP=0 pass-1
//               compressor flow, NOT the converged massFlow). This composes OUR compressorFlow.
//   segments  = 8 × {length 0.75, innerDiameter 0.01, bendCount 1}  (loaded from the case)
//   pFloor    = SUCTION_P1_FLOOR (0.6) · Pe
//   heatGain  = none ⇒ h constant across the march (adiabatic suction)
//
// Segments ≥ 1 re-evaluate rho = D(P_i, H=h) and mu = V(P_i, H=h) at the local (P_i, h), exactly
// as marchLine's vapor path does.
// ============================================================================================
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "cryo/cycle/compressor.hpp"
#include "cryo/cycle/lineLoss.hpp"
#include "cryo/props.hpp"
#include "cryo/types.hpp"
#include "cycle_test_util.hpp"
#include "golden.hpp"

using cryo::CompressorParams;
using cryo::LineSpec;
using cryo::cycle::compressorFlow;
using cryo::cycle::singlePhaseDP;
using nlohmann::json;

namespace {

// SUCTION_P1_FLOOR — loopModel.ts:36 (local to loopModel; not a cycle-constants export). The
// suction-flange pressure floor as a fraction of the inlet Pe.
constexpr double SUCTION_P1_FLOOR = 0.6;

constexpr const char* kCaseId = "cycle-single-r134a-seg8-suction";

}  // namespace

int main() {
  // ---- Load the golden ledger (cryo_test_support loaders; $CRYO_VALIDATION_DIR) ----
  json expected;
  json caseDoc;
  try {
    expected = cryo::testing::loadSystemExpected(kCaseId);
    caseDoc = cryo::testing::loadSystemCase(kCaseId);
  } catch (const std::exception& e) {
    std::printf("props_spot_test: cannot load golden %s: %s\n", kCaseId, e.what());
    return 2;
  }

  const json& loop = expected.at("result").at("loops").at(0);
  const double Pe = loop.at("Pe").get<double>();
  const double Pc = loop.at("Pc").get<double>();
  const double TevapOut = loop.at("TevapOut").get<double>();
  const double goldLineDropsSuction = loop.at("lineDrops").at("suction").get<double>();
  const json& profile = loop.at("lineDrops").at("profiles").at("suction");
  const double h = profile.at(0).at("h").get<double>();          // core.hEvapOut (constant)
  const double goldRhoInlet = profile.at(0).at("rho").get<double>();  // boundary[0].rho

  // ---- Load the 8 suction segments from the case input ----
  const json& segs =
      caseDoc.at("input").at("loops").at(0).at("lines").at("suction").at("segments");
  std::vector<LineSpec> specs;
  for (const auto& s : segs) {
    LineSpec spec;
    spec.length = s.at("length").get<double>();
    spec.innerDiameter = s.at("innerDiameter").get<double>();
    spec.bendCount = s.at("bendCount").get<double>();
    specs.push_back(spec);
  }
  const int n = static_cast<int>(specs.size());
  cyctest::exact(static_cast<double>(n), 8.0, "suction line has 8 segments");

  const json& loopIn = caseDoc.at("input").at("loops").at(0);
  auto props = cryo::makeCoolPropBackend();
  const std::string fluid = loopIn.at("refrigerant").get<std::string>();

  // Suction is single-phase vapor here (superheat ≈ 5.30 K > SAT_EPS_K = 0.05), so the inlet
  // ρ/μ are keyed on T at TevapOut, matching report.ts's non-saturated branch.
  const double rhoInlet = props->props("D", "P", Pe, "T", TevapOut, fluid);  // == rhoEo
  const double muInlet = props->props("V", "P", Pe, "T", TevapOut, fluid);

  // Sanity: our inlet density matches the golden boundary[0].rho to ~1e-9 (same CoolProp).
  const double rhoInletRel = std::fabs(rhoInlet - goldRhoInlet) / goldRhoInlet;
  std::printf("  inlet rho: got=%.17g golden=%.17g relErr=%.3e\n", rhoInlet, goldRhoInlet,
              rhoInletRel);
  cyctest::lessThan(rhoInletRel, 1e-9, "inlet rho matches golden boundary[0].rho");

  // mdot⁰ drives the decoration march (report.ts:87-92): needMdot0 is true because the suction
  // line is segmented, so mdot0 = compressorFlow(comp, Pe, Pc, rhoEo).mdot — NOT the converged
  // massFlow. This composes OUR compressorFlow with cryo_props (rhoEo from CoolProp above).
  const json& c = loopIn.at("compressor");
  CompressorParams comp;
  comp.displacement = c.at("displacement").get<double>();
  comp.speed = c.at("speed").get<double>();
  comp.etaVolumetric = c.at("etaVolumetric").get<double>();
  if (c.contains("etaVolSlope")) comp.etaVolSlope = c.at("etaVolSlope").get<double>();
  const double mdot = compressorFlow(comp, Pe, Pc, rhoInlet).mdot;

  // ---- Replay the vapor-role single-phase march (marchLine, suction role) ----
  const double pFloor = SUCTION_P1_FLOOR * Pe;  // role === 'suction' ⇒ floor at 0.6·Pe

  double P = Pe;
  double dPtotal = 0;
  for (int i = 0; i < n; i++) {
    // Segment 0 uses the caller inlet ρ/μ verbatim; segments ≥ 1 re-evaluate at (P_i, h).
    const double rho = i == 0 ? rhoInlet : props->props("D", "P", P, "H", h, fluid);
    const double mu = i == 0 ? muInlet : props->props("V", "P", P, "H", h, fluid);
    const double dPi = singlePhaseDP(mdot, specs[static_cast<std::size_t>(i)], rho, mu);
    dPtotal += dPi;
    // suction marches downstream: P = max(P − dPi, pFloor). h constant (no heat gain).
    P = std::max(P - dPi, pFloor);
  }

  const double relErr = std::fabs(dPtotal - goldLineDropsSuction) / goldLineDropsSuction;
  std::printf("  lineDrops.suction: got=%.17g golden=%.17g  relErr=%.3e\n", dPtotal,
              goldLineDropsSuction, relErr);
  std::printf("  marched P1 (flange) = %.17g  (golden P1 = %.17g)\n", P,
              loop.at("P1").get<double>());

  // Gate: within 0.1% (validation/golden tolerance for lineDrops). Expected ~1e-9-class.
  cyctest::lessThan(relErr, 1e-3, "lineDrops.suction reproduced within 0.1%");

  return cyctest::summary("props_spot_test");
}
