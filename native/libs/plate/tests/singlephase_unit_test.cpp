// ============================================================================================
// singlephase_unit_test (labels cpu;plate) — E7β native coverage of the sharpest single-phase
// transliteration surfaces, mirrored from the web unit suites (liquidTable.test / march.test /
// warnings). COOLPROP-FREE: a synthetic constant-cp LiquidPropTable makes the T↔h map exactly
// linear (FC interp exact on linear data), so every anchor is analytic.
//   * LiquidInterp — atT / hAtT / TfromH round-trip / atH (the T↔h inversion).
//   * marchSinglePhaseChannel — energy invariant ṁ·(h_out−h_in)=ΣQ; T resolved from enthalpy;
//     determinism.
//   * spBoilingOnset / spHighExitDt — byte-pinned messages (exposed-factory pattern).
// ============================================================================================
#include <cmath>
#include <string>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/channels/singlePhase/march.hpp"
#include "cryo/plate/channels/singlePhase/warnings.hpp"
#include "cryo/plate/sample.hpp"     // generateSamplePlate (couple/dispatch coverage, CoolProp-free)
#include "cryo/plate/simulate.hpp"   // simulatePlate (the full sp dispatch, synthetic fixture table)
#include "cryo/plate/stl.hpp"        // translateMesh, meshBounds (E18 2B.1 translation case)
#include "cryo/types.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// Synthetic constant-cp table (mirror of the web fixtureTable): T 290..360, cp 4180,
// h = 4180·(T−290), rho = 1000 − 0.5·(T−290), mu 1e-3, k 0.6, Tsat 372.76.
cryo::LiquidPropTable fixtureTable(double Tsat = 372.76) {
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 1e5;
  t.Tsat = Tsat;
  const int n = 8;
  const double Tlo = 290, Thi = 360;
  for (int i = 0; i < n; ++i) {
    const double Ti = Tlo + (Thi - Tlo) * i / (n - 1);
    t.T.push_back(Ti);
    t.h.push_back(4180.0 * (Ti - 290.0));
    t.rho.push_back(1000.0 - 0.5 * (Ti - 290.0));
    t.mu.push_back(1e-3);
    t.k.push_back(0.6);
    t.cp.push_back(4180.0);
  }
  return t;
}

cp::ChannelBins uniformBins(int nBins, double ds, double A, double Dh) {
  cp::ChannelBins b;
  b.nBins = nBins;
  b.ds = ds;
  b.L = nBins * ds;
  b.A.assign(static_cast<std::size_t>(nBins), A);
  b.Pw.assign(static_cast<std::size_t>(nBins), (4 * A) / Dh);
  b.Dh.assign(static_cast<std::size_t>(nBins), Dh);
  b.volume = nBins * ds * A;
  b.avgDh = Dh;
  b.branched = false;
  return b;
}

void testLiquidInterp() {
  cp::LiquidInterp interp(fixtureTable());
  for (double T : {290.0, 305.0, 325.0, 360.0}) {
    ct::check(std::abs(interp.hAtT(T) - 4180.0 * (T - 290.0)) < 1e-6, "liquidInterp: hAtT linear");
    const cp::LiquidState s = interp.atT(T);
    ct::check(s.T == T && std::abs(s.mu - 1e-3) < 1e-12 && std::abs(s.k - 0.6) < 1e-12 &&
                  std::abs(s.cp - 4180.0) < 1e-9 && std::abs(s.rho - (1000.0 - 0.5 * (T - 290.0))) < 1e-9,
              "liquidInterp: atT props");
  }
  for (double T : {292.0, 318.0, 351.0}) {
    const double h = 4180.0 * (T - 290.0);
    ct::check(std::abs(interp.TfromH(h) - T) < 1e-6, "liquidInterp: TfromH round-trip");
    ct::check(std::abs(interp.atH(h).T - T) < 1e-6, "liquidInterp: atH T");
  }
}

void testMarch() {
  cp::LiquidInterp interp(fixtureTable());
  const cp::ChannelBins bins = uniformBins(20, 0.005, 2e-5, (4 * 2e-5) / 0.018);
  cp::SinglePhaseMarchInput mi;
  mi.mdot = 0.01;
  mi.bins = &bins;
  mi.inletP = 300000;
  mi.inletH = interp.hAtT(300);
  mi.Q.assign(20, 10.0);
  mi.interp = &interp;
  mi.pFloor = 150000;

  const cp::SinglePhaseMarchResult r = cp::marchSinglePhaseChannel(mi);
  const double sumQ = 20 * 10.0;
  ct::check(std::abs(mi.mdot * (r.exit.h - mi.inletH) - sumQ) / sumQ < 1e-12,
            "march: energy invariant ṁ·Δh = ΣQ");
  for (int j = 0; j < 20; ++j)
    ct::check(std::abs(r.T[static_cast<std::size_t>(j)] - (290 + r.h[static_cast<std::size_t>(j)] / 4180)) < 1e-6,
              "march: T = T(h) (constant cp)");
  ct::check(std::abs(r.exit.T - (300 + 20000.0 / 4180.0)) < 1e-6, "march: exit T");

  // Determinism.
  const cp::SinglePhaseMarchResult r2 = cp::marchSinglePhaseChannel(mi);
  bool same = r.P == r2.P && r.h == r2.h && r.T == r2.T && r.dP == r2.dP;
  ct::check(same, "march: byte-deterministic repeat");
}

// Sample-plate single-phase input (mirror of the web couple.test / smoke.e2e setup): CoolProp-free
// because the LiquidPropTable is the synthetic fixture and simulatePlate/couple never link CoolProp.
// inletTemperature = 300 K; inletEnthalpy = the fixture's h(300 K) = 4180·10 = 41800 J/kg.
cryo::PlateSimInput buildSpInput(double power, double mdot, double Tcoolant) {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = Tcoolant;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "Water";
  spec.mdotTotal = mdot;
  spec.inletPressure = 200000;
  spec.inletEnthalpy = 4180.0 * (300.0 - 290.0);
  spec.phase = cryo::ChannelPhase::SinglePhase;
  spec.inletTemperature = 300.0;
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

// parity#5: the ported sticky clamp flags actually FIRE on an out-of-band query (the web unit-tests
// this; the native suite previously did not).
void testLiquidInterpClamp() {
  {
    cp::LiquidInterp interp(fixtureTable());
    const cp::LiquidState hi = interp.atT(400.0);  // above the 360 K top
    ct::check(interp.clampedHigh(), "clamp: high flag set above the band");
    ct::check(std::abs(hi.rho - (1000.0 - 0.5 * (360.0 - 290.0))) < 1e-9, "clamp: high value = top endpoint");
  }
  {
    cp::LiquidInterp interp(fixtureTable());
    interp.atT(200.0);  // below the 290 K bottom
    ct::check(interp.clampedLow(), "clamp: low flag set below the band");
  }
  {
    cp::LiquidInterp interp(fixtureTable());
    interp.atT(305.0);  // in band
    ct::check(!interp.clampedLow() && !interp.clampedHigh(), "clamp: in-band query sets no flag");
  }
}

// parity#1: the SP_BOILING_ONSET / SP_HIGH_EXIT_DT couple predicates fire end-to-end natively (the
// unit test previously only checked the message factories). Low fixture Tsat (305 K) so the wall
// crosses it and the exit ΔT passes half the small subcooling; the boiling closure is never reached.
void testCoupleHotBlock() {
  const cryo::PlateSimInput input = buildSpInput(400.0, 0.004, 300.0);
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, fixtureTable(305.0));
  ct::check(r.ok, "hot block: solve ok");
  bool boil = false, hot = false;
  for (const cryo::SimWarning& w : r.warnings) {
    if (w.code == "SP_BOILING_ONSET") boil = true;
    if (w.code == "SP_HIGH_EXIT_DT") hot = true;
    ct::check(w.code != "DRYOUT_RISK" && w.code != "LEDINEGG_RISK", "hot block: no two-phase code");
  }
  ct::check(boil, "hot block: SP_BOILING_ONSET fired (couple predicate)");
  ct::check(hot, "hot block: SP_HIGH_EXIT_DT fired (couple predicate)");
  ct::check(r.channels.has_value() && r.channels->phase.has_value() &&
                *r.channels->phase == cryo::ChannelPhase::SinglePhase,
            "hot block: phase singlePhase");
}

// parity#2: Rjc references the coolant INLET T, not Tcoolant. Distinct Tcoolant (280) ≠ inlet (300)
// so a regression (dropping the finalizeResult TfluidRef arg) is visible; the golden coincides
// Tcoolant==Tin and cannot catch it. Rjc = (TbaseAvg − TfluidRef)/totalPower is inverted for TfluidRef.
void testRjcInletReference() {
  const cryo::PlateSimInput input = buildSpInput(200.0, 0.005, 280.0);
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, fixtureTable());
  ct::check(r.ok, "Rjc-ref: solve ok");
  const double impliedTfluidRef = r.TbaseAvg - r.Rjc * r.totalPower;
  ct::check(std::abs(impliedTfluidRef - 300.0) < 1e-3, "Rjc-ref: references inlet T (300), not Tcoolant",
            "impliedTfluidRef=" + std::to_string(impliedTfluidRef));
  ct::check(std::abs(impliedTfluidRef - 280.0) > 10.0, "Rjc-ref: NOT Tcoolant (280)");
}

// contracts#3: an EXECUTING native SP_PROPS_RANGE test (was by-inspection). phase=singlePhase + no
// LiquidPropTable ⇒ the dispatch emits exactly one critical SP_PROPS_RANGE and degrades to E0.
void testSpPropsRangeEmission() {
  const cryo::PlateSimInput input = buildSpInput(200.0, 0.005, 300.0);
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, std::nullopt);
  ct::check(r.ok, "sp-props-range: E0 fallback ok");
  int n = 0;
  cryo::WarningSeverity sev = cryo::WarningSeverity::Info;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "SP_PROPS_RANGE") {
      ++n;
      sev = w.severity;
    }
  ct::check(n == 1, "sp-props-range: emitted exactly once");
  ct::check(sev == cryo::WarningSeverity::Critical, "sp-props-range: critical (build-failure form)");
  ct::check(!r.channels.has_value(), "sp-props-range: no single-phase channels result (E0)");
}

// physics#1 twin: a large duty pushes the bulk enthalpy past the fixture top ⇒ a march lookup clamps
// and the orchestrator emits ONE SP_PROPS_RANGE (info, the clamp form — distinct from the critical
// build-failure form above).
void testCoupleClampEmission() {
  const cryo::PlateSimInput input = buildSpInput(1500.0, 0.004, 300.0);
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, fixtureTable());
  ct::check(r.ok, "clamp-emit: solve ok");
  int n = 0;
  cryo::WarningSeverity sev = cryo::WarningSeverity::Critical;
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == "SP_PROPS_RANGE") {
      ++n;
      sev = w.severity;
    }
  ct::check(n == 1, "clamp-emit: SP_PROPS_RANGE emitted once");
  ct::check(sev == cryo::WarningSeverity::Info, "clamp-emit: info (clamp) form");
}

void testWarningsBytePinned() {
  const cryo::SimWarning boil = cp::spBoilingOnset(380.5, 372.76);
  ct::check(boil.code == "SP_BOILING_ONSET", "spBoilingOnset: code");
  ct::check(boil.severity == cryo::WarningSeverity::Warning, "spBoilingOnset: severity");
  ct::check(boil.message ==
                "Single-phase waterblock: peak wall temperature 380.50 K crossed the saturation "
                "temperature Tsat = 372.76 K at the operating pressure — the coolant is boiling here "
                "and the single-phase model under-predicts h; the block is being run past its "
                "single-phase regime.",
            "spBoilingOnset: byte-pinned message");

  const cryo::SimWarning hot = cp::spHighExitDt(40.0, 72.76);
  ct::check(hot.code == "SP_HIGH_EXIT_DT", "spHighExitDt: code");
  ct::check(hot.severity == cryo::WarningSeverity::Info, "spHighExitDt: severity");
  ct::check(hot.message ==
                "Single-phase waterblock: coolant temperature rise ΔT = 40.00 K is a large fraction "
                "of the available subcooling (72.76 K to Tsat) — property variation across the "
                "channel is significant and the exit is approaching the boiling regime.",
            "spHighExitDt: byte-pinned message");

  const cryo::SimWarning clamp = cp::spPropsRangeClamp("Water");
  ct::check(clamp.code == "SP_PROPS_RANGE", "spPropsRangeClamp: code (shares SP_PROPS_RANGE)");
  ct::check(clamp.severity == cryo::WarningSeverity::Info, "spPropsRangeClamp: severity (info)");
  ct::check(clamp.message ==
                "Single-phase waterblock: a liquid-property lookup for Water fell outside the "
                "tabulated band and was clamped to the nearest endpoint — Re/Pr/h near the affected "
                "bin(s) may be inaccurate.",
            "spPropsRangeClamp: byte-pinned message");
}

// E18 2B.1, spec 2B acceptance test 2: the Uniform solve is invariant to translating the mesh when
// the plate-local ports stay the same. Every dimension is a multiple of 2^-10 m and the voxel is
// 2^-11 m, so the translated f32 vertices are exact and both grids rasterize the same cells. Before
// the frame fix the translated run read the ports against the raw mesh minimum, matched nothing and
// fell back to uniform h.
void testTranslationInvariance() {
  const double u = 1.0 / 1024.0;
  cryo::PlateSimInput base = buildSpInput(200.0, 0.01, 300.0);
  base.mesh = cp::generateWaterblockMesh(64 * u, 20 * u, 8 * u, 4 * u, 2 * u, 62 * u, 2 * u, 6 * u);
  base.voxelSize = u / 2;
  cryo::PortBox inlet;
  inlet.min = {1 * u, 0, 0};
  inlet.max = {4 * u, 20 * u, 8 * u};
  cryo::PortBox outlet;
  outlet.min = {60 * u, 0, 0};
  outlet.max = {63 * u, 20 * u, 8 * u};
  base.channels->inlet = inlet;
  base.channels->outlet = outlet;
  base.load.sources[0].x = 24 * u;
  base.load.sources[0].y = 4 * u;
  base.load.sources[0].w = 16 * u;
  base.load.sources[0].d = 12 * u;

  cryo::PlateSimInput moved = base;
  moved.mesh = cp::translateMesh(base.mesh, 1.0 / 16.0, 1.0 / 32.0, 1.0 / 64.0);
  const cp::MeshBounds mb = cp::meshBounds(moved.mesh);
  ct::check(mb.min[0] == 1.0 / 16.0 && mb.min[1] == 1.0 / 32.0 && mb.min[2] == 1.0 / 64.0,
            "translation: translated mesh minimum is exact");

  const cryo::PlateSimResult r0 = cp::simulatePlate(base, std::nullopt, nullptr, {}, fixtureTable());
  const cryo::PlateSimResult r1 = cp::simulatePlate(moved, std::nullopt, nullptr, {}, fixtureTable());
  for (const cryo::PlateSimResult* r : {&r0, &r1}) {
    std::string codes;
    bool portCode = false;
    for (const cryo::SimWarning& w : r->warnings) {
      codes += w.code + " ";
      if (w.code.rfind("CHANNEL_PORT_", 0) == 0 || w.code == "CHANNEL_NONE_FED") portCode = true;
    }
    ct::check(r->ok && r->channels.has_value() && !portCode,
              std::string("translation: ") + (r == &r0 ? "origin" : "translated") +
                  " run feeds the channel (no CHANNEL_PORT_* / CHANNEL_NONE_FED)",
              codes);
  }
  if (!r0.channels || !r1.channels) return;
  const double relT = std::abs(r1.Tmax - r0.Tmax) / std::abs(r0.Tmax);
  const double relP = std::abs(r1.channels->totalDP - r0.channels->totalDP) / std::abs(r0.channels->totalDP);
  ct::check(r0.channels->totalDP > 0, "translation: total pressure drop is positive");
  ct::check(relT < 1e-9, "translation: Tmax invariant to 1e-9 relative",
            "Tmax0=" + std::to_string(r0.Tmax) + " Tmax1=" + std::to_string(r1.Tmax));
  ct::check(relP < 1e-9, "translation: total pressure drop invariant to 1e-9 relative",
            "dP0=" + std::to_string(r0.channels->totalDP) + " dP1=" + std::to_string(r1.channels->totalDP));
}

}  // namespace

int main() {
  testLiquidInterp();
  testLiquidInterpClamp();
  testMarch();
  testCoupleHotBlock();
  testRjcInletReference();
  testSpPropsRangeEmission();
  testCoupleClampEmission();
  testWarningsBytePinned();
  testTranslationInvariance();  // E18 2B.1, spec 2B test 2
  return ct::exitCode();
}
