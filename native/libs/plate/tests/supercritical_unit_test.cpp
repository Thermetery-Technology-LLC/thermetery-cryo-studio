// ============================================================================================
// supercritical_unit_test (labels cpu;plate) — E7ζ native coverage of the sharpest supercritical
// transliteration surfaces, mirrored from the web unit suites (propTable.test / jackson.test /
// hField.test / smoke.e2e). COOLPROP-FREE: the table build takes an injected ScPropsSource, so a
// synthetic Gaussian cp-spike fixture reproduces the sCO2 pathology (a narrow ~9× cp peak)
// deterministically.
//   * buildSupercriticalPropTable — refinement rescues a coarse base grid (≥90% cp-capture);
//     byte-deterministic node placement (twice); T/h ascending.
//   * jacksonN / jacksonNu — the three-branch table; the published-datapoint literals check
//     (CoolProp R744 values at 8 MPa, PLOS One pone.0159602 condition — h = 3.898 kW/m²K in the
//     3-4 kW/m²K experimental band); the c̄p → cp_b derivative limit.
//   * evaluateSupercriticalHField — Re dispatch (Jackson vs laminar + lowRe/reMin); the
//     CLAMP-CONSISTENCY regression (a wall far above the band evaluates at the clamped wall
//     state — h must NOT collapse toward 0, the spurious ~5000 K hot-fixed-point bug).
//   * marchSupercriticalChannel — energy invariant, Tmin/Tmax crossing bounds, determinism.
//   * simulatePlate dispatch — synthetic-table couple run fires SC_EXPERIMENTAL +
//     SC_PSEUDOCRITICAL_CROSSED with phase Supercritical + e7-sc provenance; the null-scTable
//     refusal path returns the bare E0 result with NEITHER.
//   * byte-pinned SC messages (toFixed/toExponential mirrors).
// ============================================================================================
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/supercritical/flowSplit.hpp"
#include "cryo/plate/channels/supercritical/hField.hpp"
#include "cryo/plate/channels/supercritical/jackson.hpp"
#include "cryo/plate/channels/supercritical/march.hpp"
#include "cryo/plate/channels/supercritical/scTable.hpp"
#include "cryo/plate/channels/supercritical/warnings.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// Synthetic Gaussian cp-spike source (mirror of the web spikeProps): cp = 4000 +
// 32000·exp(−(T−307.8)²/(2·0.4²)); h = ∫cp dT from 300 (fine trapezoid); smooth ρ/μ/k.
cp::ScPropsSource spikeProps() {
  const double Tpc0 = 307.8, w = 0.4, cpBase = 4000, cpPeak = 36000;
  auto cpAt = [=](double T) {
    return cpBase + (cpPeak - cpBase) * std::exp(-((T - Tpc0) * (T - Tpc0)) / (2 * w * w));
  };
  auto hAt = [=](double T) {
    const double lo = 300;
    const int N = 2000;
    double acc = 0;
    double prev = cpAt(lo);
    for (int i = 1; i <= N; i++) {
      const double t = lo + ((T - lo) * i) / N;
      const double c = cpAt(t);
      acc += 0.5 * (c + prev) * ((T - lo) / N);
      prev = c;
    }
    return acc;
  };
  cp::ScPropsSource src;
  src.Pcrit = 7.3773e6;
  src.at = [=](char output, double T) -> double {
    switch (output) {
      case 'C': return cpAt(T);
      case 'H': return hAt(T);
      case 'D': return std::max(60.0, 600.0 - 8.0 * (T - 300.0));
      case 'V': return 4e-5;
      case 'L': return 0.07;
      default: return 0.0;
    }
  };
  return src;
}

cryo::SupercriticalPropTable buildFixture(double tLo = 300, double tHi = 360, int nBase = 24) {
  const cp::ScBuildResult r = cp::buildSupercriticalPropTable(spikeProps(), "R744", tLo, tHi, 8e6, nBase);
  ct::check(r.ok, "fixture table builds",
            r.warnings.empty() ? std::string("no warning") : r.warnings[0].message);
  if (!r.ok) std::exit(1);  // an empty table would UB the interp constructor — stop here.
  return r.table;
}

cp::ChannelBins uniformBins(int nBins, double ds, double A, double Dh) {
  cp::ChannelBins b;
  b.nBins = nBins;
  b.ds = ds;
  b.L = nBins * ds;
  b.A.assign(static_cast<std::size_t>(nBins), A);
  b.Pw.assign(static_cast<std::size_t>(nBins), (4 * A) / Dh);
  b.Dh.assign(static_cast<std::size_t>(nBins), Dh);
  b.binOfFace.assign(1, 0);
  b.volume = nBins * ds * A;
  b.avgDh = Dh;
  b.branched = false;
  return b;
}

void testBuildRefinement() {
  // 12 base points over [300, 330] (2.7 K spacing) would MISS a 0.4 K-wide spike; the refinement
  // bisects the Tpc-containing interval until it lands on the peak (≥90% capture).
  const cp::ScBuildResult r = cp::buildSupercriticalPropTable(spikeProps(), "R744", 300, 330, 8e6, 12);
  ct::check(r.ok && r.warnings.empty(), "build: coarse grid + refinement succeeds");
  double cpMaxTab = -1;
  for (double c : r.table.cp)
    if (c > cpMaxTab) cpMaxTab = c;
  ct::check(cpMaxTab >= 0.9 * r.table.cpMax, "build: cp-capture >= 90%");
  ct::check(static_cast<int>(r.table.T.size()) > 12, "build: nodes inserted");
  ct::check(std::abs(r.table.Tpc - 307.8) < 0.1, "build: Tpc located");
  for (std::size_t i = 1; i < r.table.T.size(); ++i) {
    ct::check(r.table.T[i] > r.table.T[i - 1], "build: T ascending");
    ct::check(r.table.h[i] > r.table.h[i - 1], "build: h ascending");
  }

  // Byte-determinism: identical node arrays on a repeat build.
  const cp::ScBuildResult r2 = cp::buildSupercriticalPropTable(spikeProps(), "R744", 300, 330, 8e6, 12);
  ct::check(r2.ok && r2.table.T.size() == r.table.T.size(), "build: deterministic node count");
  bool same = r.table.T == r2.table.T && r.table.cp == r2.table.cp && r.table.h == r2.table.h;
  ct::check(same, "build: byte-deterministic repeat");

  // Empty band refuses with a critical SC_PROPS_RANGE.
  const cp::ScBuildResult bad = cp::buildSupercriticalPropTable(spikeProps(), "R744", 330, 300, 8e6);
  ct::check(!bad.ok && !bad.warnings.empty() && bad.warnings[0].code == "SC_PROPS_RANGE" &&
                bad.warnings[0].severity == cryo::WarningSeverity::Critical,
            "build: empty band -> critical SC_PROPS_RANGE");
}

void testJacksonNBranches() {
  const double Tpc = 310;
  ct::check(std::abs(cp::jacksonN(300, 305, Tpc) - 0.4) < 1e-12, "n: branch 1a (Tw <= Tpc)");
  ct::check(std::abs(cp::jacksonN(305, 310, Tpc) - 0.4) < 1e-12, "n: branch 1a boundary Tw == Tpc");
  ct::check(std::abs(cp::jacksonN(380, 390, Tpc) - 0.4) < 1e-12, "n: branch 1b (Tb >= 1.2 Tpc)");
  const double n2 = 0.4 + 0.2 * (315.0 / 310.0 - 1);
  ct::check(std::abs(cp::jacksonN(305, 315, Tpc) - n2) < 1e-12, "n: branch 2 (straddling)");
  const double n3 = 0.4 + 0.2 * (320.0 / 310.0 - 1) * (1 - 5 * (312.0 / 310.0 - 1));
  ct::check(std::abs(cp::jacksonN(312, 320, Tpc) - n3) < 1e-12, "n: branch 3 (Tpc < Tb < 1.2 Tpc)");
}

void testJacksonPublishedDatapoint() {
  // CoolProp (R744) literals at 8.0 MPa, T_b=306 K, T_w=312 K (straddling Tpc=307.8223 K),
  // G=200 kg/m²s, D=1 mm. The exact-Nu check below is the load-bearing content. The h magnitude is
  // an ORDER-OF-MAGNITUDE sanity, NOT a validation (review physics#4): the cited PLOS One
  // pone.0159602 (Yang) is a COOLING gas-cooler study whose heated-wall n-branch does not apply, and
  // its tube diameters are 0.7/1.4/2.16 mm (D=1 mm here is a representative in-range value, not
  // matched). Mirrors jackson.test.ts.
  cp::JacksonInput inp;
  inp.Re_b = (200.0 * 0.001) / 4.644923e-5;
  inp.mu_b = 4.644923e-5;
  inp.k_b = 0.077929;
  inp.cp_b = 10209.6876;
  inp.h_b = 303859.0405;
  inp.T_b = 306;
  inp.rho_b = 620.548;
  inp.rho_w = 291.4592;
  inp.h_w = 396706.5905;
  inp.T_w = 312;
  inp.Tpc = 307.8223;
  const cp::JacksonResult r = cp::jacksonNu(inp);
  ct::check(std::abs(r.cpbar - (396706.5905 - 303859.0405) / 6.0) < 1e-3, "jackson: cpbar");
  ct::check(std::abs(r.Prbar - 9.2235) < 1e-3, "jackson: Prbar");
  ct::check(std::abs(r.n - 0.402714) < 1e-5, "jackson: n");
  ct::check(std::abs(r.Nu - 50.0145) < 0.01, "jackson: Nu vs hand computation");
  const double h = (r.Nu * inp.k_b) / 0.001;
  ct::check(std::abs(h / 1e3 - 3.898) < 0.01, "jackson: h = 3.898 kW/m2K");
  // Order-of-magnitude plausibility band for turbulent near-critical sCO2 (NOT a matched-datapoint
  // tolerance — the cited PLOS work is an unmatched cooling condition). Mirrors jackson.test.ts.
  ct::check(h > 2000 && h < 8000, "jackson: physically plausible O(few kW/m2K)");

  // c̄p derivative limit: wall == bulk collapses the property ratios to 1.
  cp::JacksonInput lim;
  lim.Re_b = 1e5;
  lim.mu_b = 4e-5;
  lim.k_b = 0.06;
  lim.cp_b = 8000;
  lim.h_b = 3e5;
  lim.T_b = 306;
  lim.rho_b = 500;
  lim.rho_w = 500;
  lim.h_w = 3e5;
  lim.T_w = 306;
  lim.Tpc = 307.82;
  const cp::JacksonResult rl = cp::jacksonNu(lim);
  ct::check(std::abs(rl.cpbar - 8000) < 1e-6, "jackson: cpbar limit = cp_b");
  const double Pr = (8000.0 * 4e-5) / 0.06;
  const double expected = 0.0183 * std::pow(1e5, 0.82) * std::pow(Pr, 0.5);
  ct::check(std::abs(rl.Nu - expected) < 1e-6, "jackson: limit Nu = 0.0183 Re^0.82 Pr^0.5");
}

// One-bin, one-face pack at a prescribed bulk state and wall temperature (hField.test.ts twin).
struct OnePack {
  cp::ChannelBins bins;
  cp::SupercriticalMarchResult march;
  std::vector<int32_t> faceSolidCell;
  std::vector<int16_t> binOfFace;
  std::vector<double> wallT;
};

OnePack onePack(cp::SupercriticalInterp& interp, double G, double Dh, double Tb, double Tw) {
  OnePack p;
  p.bins = uniformBins(1, 0.01, 1e-6, Dh);
  const double hb = interp.hAtT(Tb);
  p.march.P = {8e6};
  p.march.h = {hb};
  p.march.T = {Tb};
  p.march.G = {G};
  p.march.dTdiag = {0};
  p.march.exit = {8e6, hb, Tb};
  p.march.Tmin = Tb;
  p.march.Tmax = Tb;
  p.faceSolidCell = {0};
  p.binOfFace = {0};
  p.wallT = {Tw};
  return p;
}

cp::SupercriticalHFieldResult evalOne(cp::SupercriticalInterp& interp, double Tpc, OnePack& p) {
  std::vector<cp::SupercriticalFieldPack> packs(1);
  packs[0].bins = &p.bins;
  packs[0].march = &p.march;
  packs[0].faceSolidCell = &p.faceSolidCell;
  packs[0].binOfFace = &p.binOfFace;
  packs[0].wallT = &p.wallT;
  cp::SupercriticalHFieldOptions opts;
  opts.interp = &interp;
  opts.Tpc = Tpc;
  return cp::evaluateSupercriticalHField(packs, opts);
}

void testHFieldDispatchAndClampRegression() {
  const cryo::SupercriticalPropTable t = buildFixture();  // band [300, 360]
  cp::SupercriticalInterp interp(t);

  // mu = 4e-5 ⇒ Re = G·Dh/mu: G=400, Dh=1e-3 ⇒ 10000 (turbulent); G=100 ⇒ 2500 (laminar).
  OnePack turbP = onePack(interp, 400, 1e-3, 306, 312);
  const cp::SupercriticalHFieldResult turb = evalOne(interp, t.Tpc, turbP);
  ct::check(!turb.lowRe && turb.channels[0].h[0] > 0, "hField: turbulent Jackson path");

  OnePack lamP = onePack(interp, 100, 1e-3, 306, 312);
  const cp::SupercriticalHFieldResult lam = evalOne(interp, t.Tpc, lamP);
  ct::check(lam.lowRe, "hField: lowRe flag");
  ct::check(std::abs(lam.reMin - 2500) < 1.0, "hField: reMin");
  ct::check(lam.channels[0].h[0] < turb.channels[0].h[0], "hField: laminar h below turbulent");

  // CLAMP-CONSISTENCY regression: wall at 2000 K (far above the band) must EQUAL the band-top
  // (360 K) evaluation — with the raw-T_w bug c̄p = h-span/1694 → ~0 collapses h (the spurious
  // hot fixed point). Sticky clamp flag must fire.
  OnePack refP = onePack(interp, 400, 1e-3, 306, 360);
  const double hRef = evalOne(interp, t.Tpc, refP).channels[0].h[0];
  OnePack hotP = onePack(interp, 400, 1e-3, 306, 2000);
  const double hHot = evalOne(interp, t.Tpc, hotP).channels[0].h[0];
  ct::check(hRef > 0 && hHot == hRef, "hField: clamp-consistent wall state (no c̄p collapse)");
  ct::check(interp.clampedHigh(), "hField: sticky clamp flag fired");
}

void testMarch() {
  const cryo::SupercriticalPropTable t = buildFixture();
  cp::SupercriticalInterp interp(t);
  const cp::ChannelBins bins = uniformBins(20, 0.005, 2e-5, (4 * 2e-5) / 0.018);
  cp::SupercriticalMarchInput mi;
  mi.mdot = 0.004;
  mi.bins = &bins;
  mi.inletP = 8e6;
  mi.inletH = interp.hAtT(305);
  mi.Q.assign(20, 10.0);  // 200 W total ⇒ Δh = 50 kJ/kg ⇒ crosses the 307.8 K spike
  mi.interp = &interp;
  mi.pFloor = 4e6;

  const cp::SupercriticalMarchResult r = cp::marchSupercriticalChannel(mi);
  const double sumQ = 20 * 10.0;
  ct::check(std::abs(mi.mdot * (r.exit.h - mi.inletH) - sumQ) / sumQ < 1e-12,
            "march: energy invariant ṁ·Δh = ΣQ");
  // Tmin ≈ the inlet 305 K (C¹ round-trip through the spike-neighbouring Hermite carries ~mK
  // error); Tmax past the 307.8 K spike (Δh = 50 kJ/kg from h(305) lands ≈ 309.5 K).
  ct::check(r.Tmin <= 305.0 + 0.01 && r.Tmax > t.Tpc, "march: Tmin/Tmax straddle Tpc (crossing)",
            "Tmin=" + std::to_string(r.Tmin) + " Tmax=" + std::to_string(r.Tmax));
  ct::check(r.dP >= 0 && std::isfinite(r.dPacc), "march: finite ΔP + acceleration share");

  const cp::SupercriticalMarchResult r2 = cp::marchSupercriticalChannel(mi);
  bool same = r.P == r2.P && r.h == r2.h && r.T == r2.T && r.dP == r2.dP && r.dPacc == r2.dPacc;
  ct::check(same, "march: byte-deterministic repeat");
}

// Sample-plate supercritical input (mirror of the web smoke.e2e setup) over the SYNTHETIC spike
// table — CoolProp-free; simulatePlate/couple never link CoolProp.
cryo::PlateSimInput buildScInput(double power, double mdot) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = 305;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "R744";
  spec.mdotTotal = mdot;
  spec.inletPressure = 8e6;
  spec.inletEnthalpy = 0;  // resolved below off the fixture's h(305)
  spec.phase = cryo::ChannelPhase::Supercritical;
  spec.inletTemperature = 305.0;
  cryo::PortBox inlet;
  inlet.min = {0.0015, 0.0, 0.0};
  inlet.max = {0.004, 0.06, 0.008};
  cryo::PortBox outlet;
  outlet.min = {0.056, 0.0, 0.0};
  outlet.max = {0.0585, 0.06, 0.008};
  spec.inlet = inlet;
  spec.outlet = outlet;
  input.channels = spec;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = power;
  r.label = "die";
  input.load.sources.push_back(r);
  return input;
}

void testCoupleDispatchAndBadges() {
  const cryo::SupercriticalPropTable t = buildFixture(300, 400, 32);
  cryo::PlateSimInput input = buildScInput(300.0, 0.004);
  cp::SupercriticalInterp tmp(t);
  input.channels->inletEnthalpy = tmp.hAtT(305.0);  // the prep's inlet resolution

  const cryo::PlateSimResult r =
      cp::simulatePlate(input, std::nullopt, nullptr, {}, std::nullopt, t);
  ct::check(r.ok, "couple: solve ok");
  ct::check(r.channels.has_value() && r.channels->phase.has_value() &&
                *r.channels->phase == cryo::ChannelPhase::Supercritical,
            "couple: phase supercritical");
  bool exp = false, crossed = false, deterioration = false;
  for (const cryo::SimWarning& w : r.warnings) {
    if (w.code == "SC_EXPERIMENTAL") exp = true;
    if (w.code == "SC_PSEUDOCRITICAL_CROSSED") crossed = true;
    if (w.code == "SC_DETERIORATION_RISK") deterioration = true;
    ct::check(w.code != "DRYOUT_RISK" && w.code != "LEDINEGG_RISK", "couple: no two-phase code");
  }
  ct::check(exp, "couple: SC_EXPERIMENTAL always on the solved path");
  ct::check(crossed, "couple: SC_PSEUDOCRITICAL_CROSSED fired (305 K inlet heats past 307.8)");
  // The ζ.3 deterioration-risk unit fixture (native side): q″/G on this case sits far above the
  // Zhu SBO onset (crossing a 60 mm plate is intrinsically deterioration-regime), so the honesty
  // warning MUST fire. (The web side asserts the same on the real-CoolProp smoke.)
  ct::check(deterioration, "couple: SC_DETERIORATION_RISK fired (the deterioration-risk fixture)");
  ct::check(r.provenance.has_value() && r.provenance->engineVersion == std::string(cryo::E7_SC_ENGINE_VERSION),
            "couple: e7-sc provenance present-IFF-solved");
  ct::check(r.channels->mixedExitTemperature.has_value() &&
                *r.channels->mixedExitTemperature > 305.0,
            "couple: mixed exit T present + heated");
}

void testRefusalBareResult() {
  // The prep refuses P <= Pcrit and passes a null scTable; the dispatch falls through to the bare
  // E0 result with NEITHER e7-sc provenance NOR SC_EXPERIMENTAL (the worker attaches the refusal
  // warning itself — mirrored here).
  cryo::PlateSimInput input = buildScInput(200.0, 0.004);
  input.channels->inletPressure = 6e6;  // < Pcrit
  const cryo::PlateSimResult r =
      cp::simulatePlate(input, std::nullopt, nullptr, {}, std::nullopt, std::nullopt);
  ct::check(r.ok, "refusal: bare solve ok");
  ct::check(!r.channels.has_value() || !r.channels->phase.has_value() ||
                *r.channels->phase != cryo::ChannelPhase::Supercritical,
            "refusal: no supercritical channels result");
  bool exp = false;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "SC_EXPERIMENTAL") exp = true;
  ct::check(!exp, "refusal: NO SC_EXPERIMENTAL");
  ct::check(!r.provenance.has_value() ||
                r.provenance->engineVersion != std::string(cryo::E7_SC_ENGINE_VERSION),
            "refusal: no e7-sc provenance");
  // The refusal warning itself (worker-attached) is byte-pinned below in testWarningsBytePinned.
}

void testWarningsBytePinned() {
  ct::check(cp::scLowRe(3500.0).message ==
                "Supercritical (sCO2): a channel ran Re_b = 3500 < 4000 — the Jackson turbulent "
                "property-ratio closure does not apply there; that channel used the laminar Nu "
                "without property-ratio factors. The reported h is a laminar estimate.",
            "warnings: scLowRe byte-pinned");
  ct::check(cp::scSubcriticalPressure(6e6, 7377298.373446752).message ==
                "Supercritical channels require an operating pressure above the critical pressure "
                "(P = 6.0000 MPa ≤ Pcrit = 7.3773 MPa) — the fluid is not supercritical here; "
                "two-phase CO2 belongs to the E1 boiling channel path. No supercritical solve.",
            "warnings: scSubcriticalPressure byte-pinned");
  ct::check(cp::scDeteriorationRisk(1.234e-3, 5.126e-4).message ==
                "Supercritical (sCO2): peak supercritical boiling number SBO = 1.234e-3 exceeded "
                "the published CO2 deterioration onset SBO_cr = 5.126e-4 (Zhu et al. 2019) — "
                "heat-transfer deterioration is likely and the reported Jackson h over-predicts "
                "it. Deterioration is WARNED, not modeled.",
            "warnings: scDeteriorationRisk byte-pinned (toExponential(3))");
  ct::check(cp::scPseudocriticalCrossed(307.8223).message ==
                "Supercritical (sCO2): the bulk temperature crossed the pseudo-critical "
                "temperature Tpc = 307.82 K along a channel — the cp peak and the violent "
                "property variation are inside the plate; the Jackson property-ratio correction "
                "is doing the heavy lifting there.",
            "warnings: scPseudocriticalCrossed byte-pinned");
}

// review contracts#5: the sc golden uses the symmetric sample plate (5 equal bores), so its
// mdotRelTol gate exercises no flow-split DISCRIMINATION — the SPECIALIZED native
// splitFlowSupercritical copy's unequal-bore behavior rides on the shared-arithmetic argument
// alone. This cheap fixture pins that discrimination directly on the sc copy: unequal bores must
// receive unequal ṁ that equalizes the common ΔP, and equal bores ⇒ equal ṁ. Synthetic channel
// model ΔP = ṁ²/A (monotone in ṁ; area-proportional init is NOT the solution, so the redistribution
// loop actually runs): equal-ΔP ⇒ ṁ_i ∝ √A_i.
void testFlowSplitAsymmetricDiscrimination() {
  auto model = [](const std::vector<double>& A) {
    return [A](int i, double m) {
      cp::SupercriticalMarchResult r;
      r.dP = (m * m) / A[static_cast<std::size_t>(i)];  // ΔP = ṁ²/A
      r.pressureFloored = false;
      return r;
    };
  };
  // Asymmetric bores A = [1, 4], total ṁ = 3 ⇒ solution ṁ ∝ √A = [1, 2] (equalizes ΔP = 1).
  const std::vector<double> A = {1.0, 4.0};
  const cp::SupercriticalSplitResult s = cp::splitFlowSupercritical(3.0, A, model(A), {});
  ct::check(s.converged, "flowSplit(asym sc): converges");
  ct::check(s.mdot[1] > s.mdot[0], "flowSplit(asym sc): the larger bore draws MORE ṁ (discrimination)");
  ct::check(std::abs(s.mdot[0] - 1.0) < 1e-2 && std::abs(s.mdot[1] - 2.0) < 1e-2,
            "flowSplit(asym sc): ṁ ∝ √A per the ΔP=ṁ²/A model");
  const double dp0 = (s.mdot[0] * s.mdot[0]) / A[0];
  const double dp1 = (s.mdot[1] * s.mdot[1]) / A[1];
  ct::check(std::abs(dp0 - dp1) / std::max(dp0, 1.0) < 2e-3,
            "flowSplit(asym sc): the common ΔP is equalized across unequal bores");
  ct::check(s.ratio > 1.5, "flowSplit(asym sc): ratio reflects the ~2× ṁ spread (not the symmetric 1)");
  // Symmetric control (the golden's regime): equal bores ⇒ equal ṁ, ratio 1.
  const std::vector<double> Asym = {2.0, 2.0, 2.0};
  const cp::SupercriticalSplitResult ss = cp::splitFlowSupercritical(6.0, Asym, model(Asym), {});
  ct::check(std::abs(ss.mdot[0] - 2.0) < 1e-9 && std::abs(ss.mdot[1] - 2.0) < 1e-9 &&
                std::abs(ss.mdot[2] - 2.0) < 1e-9,
            "flowSplit(sym sc): equal bores ⇒ equal ṁ (the golden's trivially-satisfied regime)");
}

}  // namespace

int main() {
  testBuildRefinement();
  testJacksonNBranches();
  testJacksonPublishedDatapoint();
  testHFieldDispatchAndClampRegression();
  testMarch();
  testFlowSplitAsymmetricDiscrimination();
  testCoupleDispatchAndBadges();
  testRefusalBareResult();
  testWarningsBytePinned();
  return ct::exitCode();
}
