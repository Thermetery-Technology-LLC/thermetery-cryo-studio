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
#include "cryo/types.hpp"
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;

namespace {

// Synthetic constant-cp table (mirror of the web fixtureTable): T 290..360, cp 4180,
// h = 4180·(T−290), rho = 1000 − 0.5·(T−290), mu 1e-3, k 0.6, Tsat 372.76.
cryo::LiquidPropTable fixtureTable() {
  cryo::LiquidPropTable t;
  t.fluid = "Water";
  t.pressure = 1e5;
  t.Tsat = 372.76;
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
}

}  // namespace

int main() {
  testLiquidInterp();
  testMarch();
  testWarningsBytePinned();
  return ct::exitCode();
}
