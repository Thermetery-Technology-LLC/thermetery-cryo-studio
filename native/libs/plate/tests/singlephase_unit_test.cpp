// ============================================================================================
// singlephase_unit_test (labels cpu;plate) — E7β native coverage of the sharpest single-phase
// transliteration surfaces, mirrored from the web unit suites (liquidTable.test / march.test /
// warnings). COOLPROP-FREE: a synthetic constant-cp LiquidPropTable makes the T↔h map exactly
// linear (FC interp exact on linear data), so every anchor is analytic.
//   * LiquidInterp — atT / hAtT / TfromH round-trip / atH (the T↔h inversion).
//   * marchSinglePhaseChannel — energy invariant ṁ·(h_out−h_in)=ΣQ; T resolved from enthalpy;
//     determinism.
//   * E18 2D.2 momentum (spec 2D acceptance test 3, march identities) — a hand-computed march on a
//     2 x 2 mm square duct; friction + ports + acceleration sum to dP; signs; the zero-coefficient,
//     constant-density and long-duct limits; bin-count independence where the formulas give it.
//   * E18 2D.3 h field — a hand-computed h profile (laminar, transition, turbulent); the fully
//     developed limit is the duct module's Nu_H1 for the passed shape; the entrance raises h and
//     decays to it; continuity at Re 2300 and 4000; bin-count independence beyond the bin-edge mean.
//   * spBoilingOnset / spHighExitDt — byte-pinned messages (exposed-factory pattern).
// ============================================================================================
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/singlePhase/duct.hpp"  // DuctShape, F(x), port K (E18 2D.2)
#include "cryo/plate/channels/singlePhase/hField.hpp"  // evaluateSinglePhaseHField (E18 2D.3)
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"
#include "cryo/plate/channels/singlePhase/march.hpp"
#include "cryo/plate/channels/singlePhase/warnings.hpp"
#include "cryo/plate/cold_plate_generator.hpp"  // generateColdPlate (E18 2D.8 test e)
#include "cryo/plate/sample.hpp"     // generateSamplePlate, makeBoxMesh (couple/dispatch coverage, CoolProp-free)
#include "cryo/plate/simulate.hpp"   // simulatePlate (the full sp dispatch, synthetic fixture table)
#include "cryo/plate/stl.hpp"        // translateMesh, meshBounds (E18 2B.1 translation case)
#include "cryo/types.hpp"
#include "golden.hpp"
#include "warnings_registry.hpp"  // isRegisteredWarning (E18 2D.8 SP_PARALLEL_LEGS)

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
  bool same = r.P == r2.P && r.h == r2.h && r.T == r2.T && r.dP == r2.dP &&
              r.dpFriction == r2.dpFriction && r.dpPorts == r2.dpPorts && r.dpAccel == r2.dpAccel;
  ct::check(same, "march: byte-deterministic repeat");
}

// ---- E18 2D.2: momentum identities (spec 2D acceptance test 3) -----------------------------

// The fixture table with a constant density (995 kg/m³), for the constant-density limit.
cryo::LiquidPropTable constantRhoTable() {
  cryo::LiquidPropTable t = fixtureTable();
  for (double& r : t.rho) r = 995.0;
  return t;
}

bool relNear(double a, double b, double tol) {
  const double scale = std::max(std::abs(a), std::abs(b));
  return std::abs(a - b) <= tol * (scale > 0 ? scale : 1.0);
}

std::string num(double v) {
  char buf[64];
  std::snprintf(buf, sizeof buf, "%.17g", v);
  return buf;
}

struct SquareCase {
  int nBins{10};
  double L{0.05};
  double A{4e-6};
  double Dh{2e-3};
  double mdot{2e-3};
  double Qtotal{0};
  double inletP{2e5};
  double pFloor{1e3};
};

cp::SinglePhaseMarchResult runCase(cp::LiquidInterp& interp, const cp::ChannelBins& bins, const SquareCase& c,
                                   const cp::DuctShape* duct = nullptr) {
  cp::SinglePhaseMarchInput mi;
  mi.mdot = c.mdot;
  mi.bins = &bins;
  mi.inletP = c.inletP;
  mi.inletH = interp.hAtT(300);
  mi.Q.assign(static_cast<std::size_t>(bins.nBins), c.Qtotal / bins.nBins);
  mi.interp = &interp;
  mi.pFloor = c.pFloor;
  mi.duct = duct;
  return cp::marchSinglePhaseChannel(mi);
}

void checkPartsSum(const cp::SinglePhaseMarchResult& r, const std::string& what) {
  ct::check(!r.pressureFloored, what + ": not floored");
  const double sum = r.dpFriction + r.dpPorts + r.dpAccel;
  ct::check(relNear(sum, r.dP, 1e-9), what + ": dpFriction + dpPorts + dpAccel = dP to 1e-9",
            "sum=" + num(sum) + " dP=" + num(r.dP));
}

// One full march recomputed by hand outside the repo (status-table evidence entry, 2D.2): a 2 x 2 mm
// square duct (gamma = 1, alpha = 1, fRe_D = 56.9184), 10 bins over 50 mm, ṁ = 2 g/s
// (G = G_c = 500 kg/(m²·s), Re = 1000), inlet 300 K and 2 bar, the fixture table.
void testMarchHandCase() {
  cp::LiquidInterp interp(fixtureTable());
  const SquareCase c;
  const cp::ChannelBins bins = uniformBins(c.nBins, c.L / c.nBins, c.A, c.Dh);
  {
    const cp::SinglePhaseMarchResult r = runCase(interp, bins, c);
    ct::check(relNear(r.dpFriction, 326.591009108039, 1e-9), "hand adiabatic: dpFriction", num(r.dpFriction));
    ct::check(relNear(r.dpPorts, 188.442211055276, 1e-9), "hand adiabatic: dpPorts", num(r.dpPorts));
    ct::check(r.dpAccel == 0.0, "hand adiabatic: dpAccel exactly 0", num(r.dpAccel));
    ct::check(relNear(r.dP, 515.033220163314, 1e-9), "hand adiabatic: dP", num(r.dP));
    checkPartsSum(r, "hand adiabatic");
  }
  {
    SquareCase hc = c;
    hc.Qtotal = 100.0;
    const cp::SinglePhaseMarchResult r = runCase(interp, bins, hc);
    ct::check(relNear(r.dpFriction, 327.241525752982, 1e-9), "hand heated: dpFriction", num(r.dpFriction));
    ct::check(relNear(r.dpPorts, 189.201917767158, 1e-9), "hand heated: dpPorts", num(r.dpPorts));
    ct::check(relNear(r.dpAccel, 1.51941342376233, 1e-9), "hand heated: dpAccel", num(r.dpAccel));
    ct::check(relNear(r.dP, 517.962856943923, 1e-9), "hand heated: dP", num(r.dP));
    ct::check(relNear(r.exit.T, 311.961722488038, 1e-12), "hand heated: exit T", num(r.exit.T));
    checkPartsSum(r, "hand heated");
  }
}

void testMarchIdentities() {
  cp::LiquidInterp interp(fixtureTable());
  const SquareCase c;
  const double G = c.mdot / c.A;
  const cp::ChannelBins bins = uniformBins(c.nBins, c.L / c.nBins, c.A, c.Dh);
  const cp::DuctShape shape = cp::ductShapeFromBins(bins, 0.0);
  const double Re = G * c.Dh / 1e-3;

  // Adiabatic, constant area: dP = F(L)·G²/(2ρDh) + 1.5·G²/(2ρ); no acceleration.
  {
    const cp::SinglePhaseMarchResult r = runCase(interp, bins, c);
    const double rho = interp.atH(interp.hAtT(300)).rho;
    const double FL = cp::ductApparentFrictionProduct(c.L, Re, c.Dh, shape);
    const double want = FL * G * G / (2 * rho * c.Dh) + 1.5 * G * G / (2 * rho);
    ct::check(relNear(r.dP, want, 1e-9), "identity: adiabatic constant area dP = F(L) term + 1.5 G^2/(2 rho)",
              "dP=" + num(r.dP) + " want=" + num(want));
    ct::check(relNear(r.dpFriction, FL * G * G / (2 * rho * c.Dh), 1e-9),
              "identity: adiabatic friction telescopes to F(L)");
    ct::check(r.dpAccel == 0.0, "identity: adiabatic constant area has no acceleration");
    checkPartsSum(r, "identity adiabatic");
    // Ports: exactly the two K terms at G_c = ṁ/A_c, so a zero coefficient leaves no port loss.
    const double Gc = c.mdot / shape.areaC;
    ct::check(r.dpPorts == cp::ductPortLossDP(Gc, rho, rho), "ports: = ductPortLossDP(G_c, rho_in, rho_out)");
    const double kIn = cp::kPortKEntrance * Gc * Gc / (2 * rho);
    const double kOut = cp::kPortKExit * Gc * Gc / (2 * rho);
    ct::check(std::abs(r.dpPorts - kIn - kOut) <= 1e-12 * r.dpPorts,
              "ports: no term beyond K_in q_in + K_out q_out (zero K => zero port loss)");
    ct::check(relNear(r.dpPorts, 1.5 * G * G / (2 * rho), 1e-12), "ports: constant rho gives 1.5 G_c^2/(2 rho)");
    // Taking the port part out leaves friction + acceleration exactly: the march with K = 0.
    ct::check(relNear(r.dP - r.dpPorts, r.dpFriction + r.dpAccel, 1e-9),
              "ports: dP without the port part is friction + acceleration (K = 0 limit)");
  }

  // Heated, constant area: dpAccel = G²(1/ρ_out − 1/ρ_in).
  {
    SquareCase hc = c;
    hc.Qtotal = 100.0;
    const cp::SinglePhaseMarchResult r = runCase(interp, bins, hc);
    const double rhoIn = interp.atH(interp.hAtT(300)).rho;
    const double rhoOut = interp.atH(r.exit.h).rho;
    const double want = G * G * (1 / rhoOut - 1 / rhoIn);
    ct::check(relNear(r.dpAccel, want, 1e-9), "identity: heated constant area dpAccel = G^2 (1/rho_out - 1/rho_in)",
              "dpAccel=" + num(r.dpAccel) + " want=" + num(want));
    ct::check(r.dpFriction > 0 && r.dpPorts > 0 && r.dpAccel > 0,
              "signs: heated liquid — friction, ports and acceleration all positive");
    ct::check(relNear(r.dpPorts, cp::ductPortLossDP(c.mdot / shape.areaC, rhoIn, rhoOut), 1e-15),
              "ports: inlet K at rho_in, outlet K at rho_out");
    checkPartsSum(r, "identity heated");
  }

  // Constant density, heated, constant area: no acceleration.
  {
    cp::LiquidInterp flat(constantRhoTable());
    SquareCase hc = c;
    hc.Qtotal = 100.0;
    const cp::SinglePhaseMarchResult r = runCase(flat, bins, hc);
    ct::check(std::abs(r.dpAccel) <= 1e-12 * (G * G / 995.0), "limit: constant density gives no acceleration",
              num(r.dpAccel));
    checkPartsSum(r, "constant density");
  }

  // Adiabatic area step (A1 for the first half, A2 for the second): Bernoulli,
  // dpAccel = (G_2² − G_1²)/(2ρ) — half of the old G²/ρ difference. Contraction (+) and expansion (−).
  for (const double A2 : {2e-6, 8e-6}) {
    cp::ChannelBins step = uniformBins(c.nBins, c.L / c.nBins, c.A, c.Dh);
    for (int j = c.nBins / 2; j < c.nBins; ++j) step.A[static_cast<std::size_t>(j)] = A2;
    step.volume = 0;
    for (int j = 0; j < c.nBins; ++j) step.volume += step.A[static_cast<std::size_t>(j)] * step.ds;
    const cp::SinglePhaseMarchResult r = runCase(interp, step, c);
    const double rho = interp.atH(interp.hAtT(300)).rho;
    const double G1 = c.mdot / c.A, G2 = c.mdot / A2;
    const double want = (G2 * G2 - G1 * G1) / (2 * rho);
    ct::check(relNear(r.dpAccel, want, 1e-12), "identity: adiabatic area step dpAccel is Bernoulli",
              "A2=" + num(A2) + " dpAccel=" + num(r.dpAccel) + " want=" + num(want));
    ct::check(A2 < c.A ? r.dpAccel > 0 : r.dpAccel < 0, "signs: contraction accelerates (+), expansion recovers (-)");
    // Ports reference the channel's A_c = volume / L, not a bin area.
    const cp::DuctShape s2 = cp::ductShapeFromBins(step, 0.0);
    const double Gc = c.mdot / s2.areaC;
    ct::check(relNear(r.dpPorts, 1.5 * Gc * Gc / (2 * rho), 1e-12), "ports: referenced to G_c = mdot/A_c");
    checkPartsSum(r, "area step");
  }

  // Long duct (x+ = L/(Dh Re) = 10 at Re 100): the friction gradient at the outlet is fully developed,
  // f_fd·ds·G²/(2ρDh) per bin, and the total tends to f_fd·L·G²/(2ρDh).
  {
    SquareCase lc = c;
    lc.nBins = 200;
    lc.mdot = 2e-4;  // G = 50, Re = 100
    lc.L = 2.0;
    const cp::ChannelBins lb = uniformBins(lc.nBins, lc.L / lc.nBins, lc.A, lc.Dh);
    const cp::SinglePhaseMarchResult r = runCase(interp, lb, lc);
    const double Gl = lc.mdot / lc.A;
    const double rho = interp.atH(interp.hAtT(300)).rho;
    const double fFd = cp::ductFullyDevelopedFriction(Gl * lc.Dh / 1e-3, lc.Dh, shape);
    const double perBin = fFd * lb.ds * Gl * Gl / (2 * rho * lc.Dh);
    const std::size_t m = static_cast<std::size_t>(lc.nBins);
    const double lastBin = r.P[m - 2] - r.P[m - 1];  // adiabatic, constant area: friction only
    ct::check(relNear(lastBin, perBin, 1e-5), "limit: long duct outlet friction is fully developed",
              "lastBin=" + num(lastBin) + " fd=" + num(perBin));
    const double fdTotal = fFd * lc.L * Gl * Gl / (2 * rho * lc.Dh);
    ct::check(r.dpFriction > fdTotal && relNear(r.dpFriction, fdTotal, 1e-2),
              "limit: long duct total friction above and within 1 % of fully developed");
    ct::check(relNear(fFd * (Gl * lc.Dh / 1e-3), shape.fReD, 1e-9), "limit: laminar f_fd = fRe_D/Re");
    checkPartsSum(r, "long duct");
  }

  // Bin-count independence where the formulas give it: the adiabatic constant-area dP (friction
  // telescopes, ports and acceleration are channel quantities), and the heated constant-area
  // acceleration and ports (they depend on the inlet and outlet states only).
  {
    double dPAd[3], accH[3], portH[3];
    const int ns[3] = {10, 20, 40};
    for (int k = 0; k < 3; ++k) {
      const cp::ChannelBins b = uniformBins(ns[k], c.L / ns[k], c.A, c.Dh);
      dPAd[k] = runCase(interp, b, c).dP;
      SquareCase hc = c;
      hc.Qtotal = 100.0;
      const cp::SinglePhaseMarchResult rh = runCase(interp, b, hc);
      accH[k] = rh.dpAccel;
      portH[k] = rh.dpPorts;
    }
    for (int k = 1; k < 3; ++k) {
      ct::check(relNear(dPAd[k], dPAd[0], 1e-12), "bins: adiabatic constant-area dP independent of the bin count",
                num(dPAd[0]) + " vs " + num(dPAd[k]));
      ct::check(relNear(accH[k], accH[0], 1e-9), "bins: heated acceleration independent of the bin count",
                num(accH[0]) + " vs " + num(accH[k]));
      ct::check(relNear(portH[k], portH[0], 1e-12), "bins: heated port loss independent of the bin count");
    }
  }

  // The duct pointer: null ⇒ ductShapeFromBins(bins, 0), bit for bit; a passed shape is used.
  {
    SquareCase hc = c;
    hc.Qtotal = 100.0;
    const cp::SinglePhaseMarchResult rNull = runCase(interp, bins, hc);
    const cp::SinglePhaseMarchResult rOwn = runCase(interp, bins, hc, &shape);
    ct::check(rNull.P == rOwn.P && rNull.dP == rOwn.dP && rNull.dpFriction == rOwn.dpFriction &&
                  rNull.dpPorts == rOwn.dpPorts && rNull.dpAccel == rOwn.dpAccel,
              "duct: null pointer = ductShapeFromBins(bins, 0), bit-identical");
    const cp::DuctShape longer = cp::ductShapeFromBins(bins, bins.ds);  // A_c over L + dx
    const cp::SinglePhaseMarchResult rLong = runCase(interp, bins, hc, &longer);
    // A_c = volume/(L + ds) is smaller by L/(L + ds), so the port loss rises by ((L + ds)/L)².
    const double ratio = (bins.L + bins.ds) / bins.L;
    ct::check(relNear(rLong.dpPorts, rNull.dpPorts * ratio * ratio, 1e-12),
              "duct: a passed shape sets G_c = mdot/A_c of that shape",
              num(rLong.dpPorts) + " vs " + num(rNull.dpPorts * ratio * ratio));
    const cp::SinglePhaseMarchResult rLong2 = runCase(interp, bins, hc, &longer);
    ct::check(rLong.P == rLong2.P && rLong.dP == rLong2.dP && rLong.dpFriction == rLong2.dpFriction &&
                  rLong.dpPorts == rLong2.dpPorts && rLong.dpAccel == rLong2.dpAccel,
              "duct: rerun bit-identical");
  }

  // The pressure floor also applies after the outlet port.
  {
    SquareCase fc = c;
    fc.inletP = 2e5;
    fc.pFloor = 2e5 - 400;  // friction + inlet port (~389 Pa) clear it; the outlet port does not
    const cp::SinglePhaseMarchResult r = runCase(interp, bins, fc);
    ct::check(r.pressureFloored && r.exit.P == fc.pFloor && r.dP == 400.0,
              "floor: applied after the outlet port", "exitP=" + num(r.exit.P) + " dP=" + num(r.dP));
    ct::check(r.dpFriction + r.dpPorts + r.dpAccel > r.dP, "floor: parts are as charged, above the floored dP");
  }
}

// ---- E18 2D.3: the h field (duct shape, thermal entrance, transition) ----------------------
// The fixture table has constant mu, k and cp, so Pr = 4180·1e-3/0.6 = 6.9667 and h depends on the
// bin's G, Dh and edges only, never on T: every expectation below is analytic.

constexpr double kFixK = 0.6;
constexpr double kFixMu = 1e-3;
constexpr double kFixPr = 4180.0 * 1e-3 / 0.6;

// One channel's h field: faces 3 per bin, plus one face with bin −1 (mapped to the last bin).
struct HFieldRun {
  std::vector<double> hBin;  // the h of each bin's faces (all faces of a bin agree)
  cp::SinglePhaseHFieldChannelOut out;
};

HFieldRun runHField(cp::LiquidInterp& interp, const cp::ChannelBins& bins, const cp::SinglePhaseMarchResult& march,
                    const cp::DuctShape* duct = nullptr) {
  std::vector<int32_t> faceSolidCell;
  std::vector<int16_t> binOfFace;
  for (int64_t j = 0; j < bins.nBins; ++j)
    for (int r = 0; r < 3; ++r) {
      faceSolidCell.push_back(static_cast<int32_t>(faceSolidCell.size()));
      binOfFace.push_back(static_cast<int16_t>(j));
    }
  faceSolidCell.push_back(static_cast<int32_t>(faceSolidCell.size()));
  binOfFace.push_back(-1);
  std::vector<cp::SinglePhaseFieldPack> packs;
  packs.push_back({&bins, &march, &faceSolidCell, &binOfFace, duct});
  cp::SinglePhaseHFieldOptions opts;
  opts.interp = &interp;
  cp::SinglePhaseHFieldResult res = cp::evaluateSinglePhaseHField(packs, opts);
  HFieldRun run;
  run.out = std::move(res.channels.at(0));
  bool consistent = run.out.h.size() == faceSolidCell.size() &&
                    run.out.hBinMean.size() == static_cast<std::size_t>(bins.nBins);
  for (int64_t j = 0; j < bins.nBins; ++j) {
    const std::size_t f0 = static_cast<std::size_t>(3 * j);
    const double h = f0 < run.out.h.size() ? run.out.h[f0] : 0.0;
    if (consistent)  // hBinMean is the face sum over the count, so equal to h only to rounding
      consistent = run.out.h[f0 + 1] == h && run.out.h[f0 + 2] == h &&
                   relNear(run.out.hBinMean[static_cast<std::size_t>(j)], h, 1e-15) &&
                   run.out.Tf[f0] == march.T[static_cast<std::size_t>(j)];
    run.hBin.push_back(h);
  }
  ct::check(consistent, "hField: every face of a bin carries the bin's h, hBinMean and Tf");
  ct::check(!run.out.h.empty() && run.out.h.back() == run.hBin.back(), "hField: bin -1 maps to the last bin");
  return run;
}

// A march result with the bins' G set directly (Re = G·Dh/mu), T at 300 K, for the Re sweeps.
cp::SinglePhaseMarchResult marchAtG(const cp::ChannelBins& bins, double G) {
  cp::SinglePhaseMarchResult m;
  const std::size_t n = static_cast<std::size_t>(bins.nBins);
  m.G.assign(n, G);
  m.T.assign(n, 300.0);
  m.P.assign(n, 2e5);
  m.h.assign(n, 41800.0);
  m.dTdiag.assign(n, 0.0);
  return m;
}

// Hand recomputation outside the repo (status-table evidence entry, 2D.3): the 2D.2 duct, 2 x 2 mm
// square (gamma = 1, alpha = 1, fRe_D = 56.9184, Nu_H1 = 3.610224), 10 bins of 5 mm,
// Dh = 2 mm, k = 0.6, Pr = 6.9667. Re 1000 (laminar), 3000 (transition) and 6000 (turbulent).
void testHFieldHandProfile() {
  cp::LiquidInterp interp(fixtureTable());
  const SquareCase c;
  const cp::ChannelBins bins = uniformBins(c.nBins, c.L / c.nBins, c.A, c.Dh);
  struct Row {
    double mdot;
    std::vector<double> h;
  };
  const std::vector<Row> rows = {
      {2e-3,  // G = 500, Re = 1000: the Leveque entrance term blended with Nu_H1
       {7928.91093569906, 4658.039629629067, 3907.6797878055017, 3488.785286287618, 3207.4632954694816,
        3000.070843932041, 2838.203363630998, 2706.88363610014, 2597.319527898291, 2503.944320596212}},
      {6e-3,  // G = 1500, Re = 3000: bin 0 keeps N_L (above Gnielinski(4000) = 31.655), the rest blend
       {10466.136265943567, 7526.813583212528, 6943.802292104829, 6618.113376215787, 6399.204299767309,
        6237.664585903187, 6111.443517324674, 6008.915208861268, 5923.25558818258, 5850.144523233593}},
      {1.2e-2,  // G = 3000, Re = 6000: Gnielinski(6000) = 48.602 above every bin's N_L
       std::vector<double>(10, 14580.664354551493)},
  };
  for (const Row& row : rows) {
    for (double Q : {0.0, 100.0}) {  // h does not depend on T on this table: adiabatic and heated agree
      SquareCase hc = c;
      hc.mdot = row.mdot;
      hc.Qtotal = Q;
      const cp::SinglePhaseMarchResult m = runCase(interp, bins, hc);
      const HFieldRun run = runHField(interp, bins, m);
      for (std::size_t j = 0; j < row.h.size(); ++j)
        ct::check(relNear(run.hBin[j], row.h[j], 1e-9),
                  "hField hand: mdot " + num(row.mdot) + " Q " + num(Q) + " bin " + std::to_string(j),
                  num(run.hBin[j]) + " vs " + num(row.h[j]));
    }
  }
  // Against D-E7-8: the old field gave 4.36·k/Dh = 1308 W/(m²K) in every laminar bin; the square's
  // fully developed value is lower (Nu_H1 = 3.61, 1083.07), the entrance raises it well above.
  {
    const cp::DuctShape sq = cp::ductShapeFromBins(bins, 0.0);
    ct::check(relNear(sq.nuH1 * kFixK / c.Dh, 1083.0672, 1e-9), "hField hand: square fully developed h");
  }
}

// The fully developed limit, the entrance decay and the duct pointer.
void testHFieldLimitAndEntrance() {
  cp::LiquidInterp interp(fixtureTable());
  // A long 2 x 2 mm duct at Re 10: 200 bins over 2 m, x* = L/(Dh·Re·Pr) = 14.4 at the outlet.
  const double A = 4e-6, Dh = 2e-3;
  const cp::ChannelBins bins = uniformBins(200, 0.01, A, Dh);
  const double Re = 10.0;
  const cp::SinglePhaseMarchResult m = marchAtG(bins, Re * kFixMu / Dh);
  const cp::DuctShape own = cp::ductShapeFromBins(bins, 0.0);
  // Three shapes through the pointer: the bins' own square, a 4:1 rectangle and the circle.
  const std::vector<std::pair<std::string, cp::DuctShape>> shapes = {
      {"square (own)", own},
      {"rectangle alpha 0.25", cp::ductShapeFromGamma(A, (1.25 * 1.25) / (4 * 0.25))},
      {"circle", cp::ductShapeFromGamma(A, 3.141592653589793 / 4)},
  };
  for (const auto& [name, shape] : shapes) {
    const HFieldRun run = runHField(interp, bins, m, &shape);
    const double hFd = shape.nuH1 * kFixK / Dh;
    bool above = true, decreasing = true;
    for (std::size_t j = 0; j < run.hBin.size(); ++j) {
      above = above && run.hBin[j] > hFd;
      if (j > 0) decreasing = decreasing && run.hBin[j] < run.hBin[j - 1];
    }
    ct::check(above, "hField limit " + name + ": the entrance raises h above Nu_H1·k/Dh in every bin");
    ct::check(decreasing, "hField limit " + name + ": h falls monotonically along the channel");
    ct::check(relNear(run.hBin.back(), hFd, 1e-4), "hField limit " + name + ": outlet h = Nu_H1·k/Dh to 1e-4",
              num(run.hBin.back()) + " vs " + num(hFd));
    if (name == "square (own)") {
      // By hand: inlet bin [0, 10 mm], x* = 0.0718, Nu_Lev = 4.51937, Nu = 4.78124 (1.324 Nu_H1),
      // h = 1434.372825067552; outlet bin [1.99, 2 m], x* = 14.35, Nu = 3.610267, h = 1083.0800736487574.
      ct::check(relNear(run.hBin.front(), 1434.372825067552, 1e-9), "hField limit square: inlet bin h by hand",
                num(run.hBin.front()));
      ct::check(relNear(run.hBin.back(), 1083.0800736487574, 1e-9), "hField limit square: outlet bin h by hand",
                num(run.hBin.back()));
    }
    // The field evaluates the duct module over the bin's edges [j·ds, (j+1)·ds] with the bin's Re, Dh.
    bool exact = true;
    for (std::size_t j = 0; j < run.hBin.size(); ++j) {
      const double xA = static_cast<double>(j) * bins.ds, xB = static_cast<double>(j + 1) * bins.ds;
      exact = exact && run.hBin[j] == cp::singlePhaseDuctNu(Re, kFixPr, shape, Dh, xA, xB) * kFixK / Dh;
    }
    ct::check(exact, "hField limit " + name + ": h = singlePhaseDuctNu(Re, Pr, shape, Dh, j·ds, (j+1)·ds)·k/Dh");
  }
  // The limit itself, with the Leveque term negligible (Re = 1e-9): Nu_H1 of the passed shape to 1e-12.
  {
    const cp::SinglePhaseMarchResult m0 = marchAtG(bins, 1e-9 * kFixMu / Dh);
    for (const auto& [name, shape] : shapes) {
      const HFieldRun run = runHField(interp, bins, m0, &shape);
      ct::check(relNear(run.hBin.back(), shape.nuH1 * kFixK / Dh, 1e-12),
                "hField limit " + name + ": the fully developed value is the duct module's Nu_H1");
    }
  }
  // The null pointer is ductShapeFromBins(bins, 0), bit for bit; reruns are bit-identical.
  {
    const HFieldRun rNull = runHField(interp, bins, m);
    const HFieldRun rOwn = runHField(interp, bins, m, &own);
    const HFieldRun rAgain = runHField(interp, bins, m);
    ct::check(rNull.out.h == rOwn.out.h && rNull.out.hBinMean == rOwn.out.hBinMean,
              "hField duct: null pointer = ductShapeFromBins(bins, 0), bit-identical");
    ct::check(rNull.out.h == rAgain.out.h && rNull.out.Tf == rAgain.out.Tf, "hField duct: rerun bit-identical");
    const HFieldRun rCircle = runHField(interp, bins, m, &shapes[2].second);
    ct::check(rCircle.hBin.back() > rNull.hBin.back(), "hField duct: a passed shape is used (circle above square)");
  }
}

// Continuity across the transition band and the fixed-bin monotonicity in Re.
void testHFieldTransition() {
  cp::LiquidInterp interp(fixtureTable());
  const SquareCase c;
  const cp::ChannelBins bins = uniformBins(c.nBins, c.L / c.nBins, c.A, c.Dh);
  auto hAtRe = [&](double Re) { return runHField(interp, bins, marchAtG(bins, Re * kFixMu / c.Dh)).hBin; };
  for (double ReEdge : {2300.0, 4000.0}) {
    const double eps = 1e-10;
    const std::vector<double> lo = hAtRe(ReEdge * (1 - eps));
    const std::vector<double> at = hAtRe(ReEdge);
    const std::vector<double> hi = hAtRe(ReEdge * (1 + eps));
    bool cont = true;
    for (std::size_t j = 0; j < at.size(); ++j)
      cont = cont && relNear(lo[j], at[j], 1e-9) && relNear(hi[j], at[j], 1e-9);
    ct::check(cont, "hField transition: h continuous to 1e-9 at Re " + num(ReEdge) + " in every bin");
  }
  // Nondecreasing in Re over 2000-5000 in each fixed bin (the bin reading recorded in 2D.1).
  std::vector<double> prev = hAtRe(2000.0);
  bool mono = true;
  for (double Re = 2010.0; Re <= 5000.0; Re += 10.0) {
    const std::vector<double> cur = hAtRe(Re);
    for (std::size_t j = 0; j < cur.size(); ++j) mono = mono && cur[j] >= prev[j];
    prev = cur;
  }
  ct::check(mono, "hField transition: h nondecreasing in Re over 2000-5000 in every bin");
  // Inside the band the entrance bin keeps the laminar entrance value where it is above Gnielinski.
  const std::vector<double> mid = hAtRe(3000.0);
  const double nL0 = cp::ductLaminarNu(2300.0, kFixPr, cp::ductShapeFromBins(bins, 0.0), c.Dh, 0.0, bins.ds);
  ct::check(relNear(mid[0], nL0 * kFixK / c.Dh, 1e-12), "hField transition: inlet bin keeps N_L above Gnielinski(4000)");
}

// Bin-count independence: the Leveque part of a bin-mean Nu is a bin-edge average of x^(-1/3), so
// over a fixed span it telescopes, (x_b^(2/3) − x_a^(2/3)) summed; only the n = 5 blend with Nu_H1
// is nonlinear. Backing the Leveque part out of h (Nu_Lev = (Nu^5 − Nu_H1^5)^(1/5)) and averaging
// it over each coarse bin's span gives the coarse bin's value whatever the refinement.
void testHFieldBinCount() {
  cp::LiquidInterp interp(fixtureTable());
  const SquareCase c;
  const double Re = 1000.0;
  const cp::DuctShape shape = cp::ductShapeFromBins(uniformBins(10, c.L / 10, c.A, c.Dh), 0.0);
  auto levOf = [&](int n) {
    const cp::ChannelBins bins = uniformBins(n, c.L / n, c.A, c.Dh);
    const HFieldRun run = runHField(interp, bins, marchAtG(bins, Re * kFixMu / c.Dh));
    std::vector<double> lev;
    for (double h : run.hBin) {
      const double nu = h * c.Dh / kFixK;
      lev.push_back(std::pow(std::pow(nu, 5) - std::pow(shape.nuH1, 5), 0.2));
    }
    return std::make_pair(run.hBin, lev);
  };
  const auto [h10, lev10] = levOf(10);
  for (int refine : {2, 4, 8}) {
    const auto [hN, levN] = levOf(10 * refine);
    bool tele = true, bracket = true;
    for (std::size_t j = 0; j < lev10.size(); ++j) {
      double sum = 0.0, hMin = hN[j * refine], hMax = hN[j * refine];
      for (int r = 0; r < refine; ++r) {
        sum += levN[j * static_cast<std::size_t>(refine) + static_cast<std::size_t>(r)];
        hMin = std::min(hMin, hN[j * refine + r]);
        hMax = std::max(hMax, hN[j * refine + r]);
      }
      tele = tele && relNear(sum / refine, lev10[j], 1e-10);
      bracket = bracket && h10[j] > hMin && h10[j] < hMax;
    }
    ct::check(tele, "hField bins: the Leveque part averages to the coarse bin's value, refinement " +
                        std::to_string(refine));
    ct::check(bracket, "hField bins: each coarse bin's h lies inside its sub-bins' h, refinement " +
                           std::to_string(refine));
  }
  // Fully developed tail (the long duct at Re 10): the outlet h agrees between 100 and 200 bins to 1e-4.
  {
    const cp::ChannelBins b100 = uniformBins(100, 0.02, c.A, c.Dh), b200 = uniformBins(200, 0.01, c.A, c.Dh);
    const double G = 10.0 * kFixMu / c.Dh;
    const double h100 = runHField(interp, b100, marchAtG(b100, G)).hBin.back();
    const double h200 = runHField(interp, b200, marchAtG(b200, G)).hBin.back();
    ct::check(relNear(h100, h200, 1e-4), "hField bins: fully developed outlet h independent of bin count",
              num(h100) + " vs " + num(h200));
  }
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

// ---- E18 2D.8 ([F] ruling 44): the section between the ports, the leg count, the channel flux --
// Voxel channels built cell by cell at dx = 1 mm (the geodesic input the Uniform couple builds),
// and plates whose cavities are those cells, meshed face by face, for the couple-level checks.

struct VoxelPlate {
  int nx{0}, ny{0}, nz{0};
  double dx{1e-3};
  std::vector<uint8_t> vac;  // 1 = void (coolant), 0 = solid
  VoxelPlate(int x, int y, int z) : nx(x), ny(y), nz(z), vac(static_cast<std::size_t>(x * y * z), 0) {}
  int lin(int i, int j, int k) const { return i + nx * (j + ny * k); }
  bool isVoid(int i, int j, int k) const {
    return i >= 0 && i < nx && j >= 0 && j < ny && k >= 0 && k < nz &&
           vac[static_cast<std::size_t>(lin(i, j, k))] != 0;
  }
  // Half-open box of cells [i0, i1) x [j0, j1) x [k0, k1).
  void carve(int i0, int i1, int j0, int j1, int k0, int k1) {
    for (int k = k0; k < k1; ++k)
      for (int j = j0; j < j1; ++j)
        for (int i = i0; i < i1; ++i) vac[static_cast<std::size_t>(lin(i, j, k))] = 1;
  }
};

// The geodesic input of the void cells with y in [j0, j1) (one channel), its inlet region the
// cells with x in [xLo, xLo + inDepth) and its outlet region x in [xHi - outDepth, xHi). Faces:
// every void cell's face to a solid neighbour, as the couple collects them.
cp::ChannelGeodesicInput voxelChannel(const VoxelPlate& p, int j0, int j1, int xLo, int xHi,
                                      int inDepth, int outDepth) {
  cp::ChannelGeodesicInput gi;
  gi.nx = p.nx;
  gi.ny = p.ny;
  gi.nz = p.nz;
  gi.dx = p.dx;
  const int nb[6][3] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
  for (int k = 0; k < p.nz; ++k)
    for (int j = j0; j < j1; ++j)
      for (int i = 0; i < p.nx; ++i) {
        if (!p.isVoid(i, j, k)) continue;
        const int c = p.lin(i, j, k);
        gi.cells.push_back(c);
        if (i >= xLo && i < xLo + inDepth) gi.inletCells.push_back(c);
        if (i >= xHi - outDepth && i < xHi) gi.outletCells.push_back(c);
        for (const auto& d : nb)
          if (!p.isVoid(i + d[0], j + d[1], k + d[2])) {
            gi.faceSolidCell.push_back(p.lin(i + d[0], j + d[1], k + d[2]));
            gi.faceVoidCell.push_back(c);
          }
      }
  std::sort(gi.cells.begin(), gi.cells.end());  // the couple's linear-scan order
  return gi;
}

// The plate as a closed triangle mesh: the outer box (outward) and every cavity face (normal into
// the cavity), the mkplate.py construction of the F1 reviewers' manifold and separate plates.
cryo::TriangleMesh voxelPlateMesh(const VoxelPlate& p) {
  cryo::TriangleMesh m = cp::makeBoxMesh({0, 0, 0}, {p.nx * p.dx, p.ny * p.dx, p.nz * p.dx});
  auto put = [&](const std::array<std::array<int, 3>, 4>& q) {
    // Quad (q0, q3, q2, q1) as two triangles, the order mkplate.py writes.
    const int order[6] = {0, 3, 2, 0, 2, 1};
    for (int o : order)
      for (int d = 0; d < 3; ++d) m.positions.push_back(static_cast<float>(q[static_cast<std::size_t>(o)][static_cast<std::size_t>(d)] * p.dx));
  };
  for (int z = 0; z < p.nz; ++z)
    for (int y = 0; y < p.ny; ++y)
      for (int x = 0; x < p.nx; ++x) {
        if (!p.isVoid(x, y, z)) continue;
        if (!p.isVoid(x - 1, y, z)) put({{{x, y, z}, {x, y, z + 1}, {x, y + 1, z + 1}, {x, y + 1, z}}});
        if (!p.isVoid(x + 1, y, z)) put({{{x + 1, y, z}, {x + 1, y + 1, z}, {x + 1, y + 1, z + 1}, {x + 1, y, z + 1}}});
        if (!p.isVoid(x, y - 1, z)) put({{{x, y, z}, {x + 1, y, z}, {x + 1, y, z + 1}, {x, y, z + 1}}});
        if (!p.isVoid(x, y + 1, z)) put({{{x, y + 1, z}, {x, y + 1, z + 1}, {x + 1, y + 1, z + 1}, {x + 1, y + 1, z}}});
        if (!p.isVoid(x, y, z - 1)) put({{{x, y, z}, {x, y + 1, z}, {x + 1, y + 1, z}, {x + 1, y, z}}});
        if (!p.isVoid(x, y, z + 1)) put({{{x, y, z + 1}, {x + 1, y, z + 1}, {x + 1, y + 1, z + 1}, {x, y + 1, z + 1}}});
      }
  return m;
}

// The F1 reviewers' plates (heat-transfer/scripts/mkplate.py): 60 x 40 x 8 mm, four 4 x 4 mm bores
// at y 5, 13, 21, 29 mm (4 mm fins), z 2 to 6 mm; with headers they run x 6 to 54 mm between two
// 4 mm headers (x 2 to 6 and 54 to 58 mm), without them each bore runs x 2 to 58 mm.
VoxelPlate reviewersPlate(bool headers) {
  VoxelPlate p(60, 40, 8);
  for (int y0 : {5, 13, 21, 29}) p.carve(headers ? 6 : 2, headers ? 54 : 58, y0, y0 + 4, 2, 6);
  if (headers) {
    p.carve(2, 6, 5, 33, 2, 6);
    p.carve(54, 58, 5, 33, 2, 6);
  }
  return p;
}

struct VoxelMarch {
  cp::ChannelBins bins;
  cp::DuctSection section;
  cp::DuctShape shape;
  cp::SinglePhaseMarchResult march;
  std::vector<double> hBin;  // hBinMean of the field at the channel flux
};

// geodesic -> section -> shape (extraLength dx, as the couple) -> march at the channel flux ->
// h field at the channel flux, at inlet 300 K and 2 bar.
VoxelMarch runVoxel(const cp::ChannelGeodesicInput& gi, cp::LiquidInterp& interp, double mdot, double Qtotal) {
  VoxelMarch v;
  v.bins = cp::channelGeodesic(gi);
  v.section = cp::ductSectionFromVoxels(gi, v.bins);
  v.shape = cp::ductShapeFromSection(v.bins, gi.dx, v.section);
  cp::SinglePhaseMarchInput mi;
  mi.mdot = mdot;
  mi.bins = &v.bins;
  mi.inletP = 2e5;
  mi.inletH = interp.hAtT(300);
  mi.Q.assign(static_cast<std::size_t>(v.bins.nBins), Qtotal / static_cast<double>(v.bins.nBins));
  mi.interp = &interp;
  mi.pFloor = 1e3;
  mi.duct = &v.shape;
  mi.channelFlux = true;
  v.march = cp::marchSinglePhaseChannel(mi);
  std::vector<cp::SinglePhaseFieldPack> packs(1);
  packs[0].bins = &v.bins;
  packs[0].march = &v.march;
  packs[0].faceSolidCell = &gi.faceSolidCell;
  packs[0].binOfFace = &v.bins.binOfFace;
  packs[0].duct = &v.shape;
  packs[0].channelG = mdot / v.shape.areaC;
  cp::SinglePhaseHFieldOptions opts;
  opts.interp = &interp;
  v.hBin = cp::evaluateSinglePhaseHField(packs, opts).channels.at(0).hBinMean;
  return v;
}

// Tests (a) and (b): one straight 4 x 4 mm bore (x 2 to 58 mm) with inlet and outlet regions 1,
// 2, 3 and 5 layers deep, adiabatic, at constant density. Before 2D.8 each extra port layer
// shortened L while V stayed, so A_c = V/(L + dx) grew, and bin 0's extra layers lowered G_0.
void testPortDepthInvariance() {
  const double kTrue = 16e-6;  // the 4 x 4 mm section
  const double mdot = 2e-3;    // G_c = 125 kg/(m^2 s), Re 500
  cp::LiquidInterp interp(constantRhoTable());
  VoxelPlate p(60, 8, 8);
  p.carve(2, 58, 2, 6, 2, 6);
  std::vector<VoxelMarch> runs;
  for (int depth : {1, 2, 3, 5}) {
    const std::string tag = "port depth " + std::to_string(depth) + ": ";
    const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 58, depth, depth);
    VoxelMarch v = runVoxel(gi, interp, mdot, 0.0);
    ct::check(v.section.measured && v.section.legs == 1.0, tag + "a measured section of one leg");
    ct::check(relNear(v.section.areaC, kTrue, 1e-9) && v.shape.areaC == v.section.areaC,
              tag + "A_c is the true section to 1e-9", num(v.shape.areaC));
    ct::check(relNear(v.shape.alpha, 1.0, 1e-9), tag + "alpha = 1 (a square)", num(v.shape.alpha));
    const double Gc = mdot / v.shape.areaC;
    const double dyn = Gc * Gc / (2 * 995.0);
    bool flux = true, falls = true;
    for (std::size_t j = 0; j < v.march.G.size(); ++j) flux = flux && v.march.G[j] == Gc;
    for (std::size_t j = 0; j + 1 < v.march.P.size(); ++j) falls = falls && v.march.P[j + 1] < v.march.P[j];
    falls = falls && v.march.exit.P < v.march.P.back();
    ct::check(flux, tag + "every bin's flux is G_c");
    ct::check(falls, tag + "the pressure falls monotonically along the bins");
    ct::check(std::abs(v.march.dpAccel) <= 1e-9 * dyn, tag + "adiabatic acceleration 0 to 1e-9 of the dynamic head",
              num(v.march.dpAccel));
    const double portsTrue = 1.5 * (mdot / kTrue) * (mdot / kTrue) / (2 * 995.0);
    ct::check(relNear(v.march.dpPorts, portsTrue, 1e-9), tag + "ports = 1.5 G_c^2/(2 rho) with the true section",
              num(v.march.dpPorts) + " vs " + num(portsTrue));
    checkPartsSum(v.march, tag + "parts");
    runs.push_back(std::move(v));
  }
  // Every depth gives the same shape and port loss. Friction and h at equal distance from the port
  // edge (bin j covers [j ds, (j+1) ds] from the inlet region's last layer; ds = L/nBins = dx up
  // to rounding) agree to 1e-9: bins 2 to n-3 of the shortest channel hold the same section,
  // perimeter and edges, so only the rounding of ds separates them. Bins 0, 1, n-2 and n-1 differ
  // by construction: the bore's end caps lie in the port layers, enter the binned perimeter of the
  // end bins and, by the 3-bin smoothing, of their neighbours.
  const std::size_t nMin = runs.back().march.P.size();
  for (std::size_t r = 1; r < runs.size(); ++r) {
    const std::string tag = "port depth run " + std::to_string(r) + " vs depth 1: ";
    ct::check(runs[r].shape.alpha == runs[0].shape.alpha && runs[r].shape.fReD == runs[0].shape.fReD &&
                  runs[r].shape.nuH1 == runs[0].shape.nuH1,
              tag + "the same shape, bit for bit");
    ct::check(relNear(runs[r].march.dpPorts, runs[0].march.dpPorts, 1e-12), tag + "the same port loss");
    bool fric = true, hSame = true;
    for (std::size_t j = 2; j + 3 <= nMin; ++j) {
      const double fa = runs[0].march.P[j] - runs[0].march.P[j + 1];
      const double fb = runs[r].march.P[j] - runs[r].march.P[j + 1];
      fric = fric && relNear(fa, fb, 1e-9);
      hSame = hSame && relNear(runs[0].hBin[j], runs[r].hBin[j], 1e-9);
    }
    ct::check(fric, tag + "friction per bin agrees at equal distance from the port edge");
    ct::check(hSame, tag + "h per bin agrees at equal distance from the port edge");
  }
  // Heated, the channel-flux acceleration is G_c^2 (1/rho_out - 1/rho_in) (the fixture's rho
  // falls with T); the bin sum telescopes to it up to rounding.
  {
    cp::LiquidInterp heated(fixtureTable());
    const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 58, 2, 2);
    const VoxelMarch v = runVoxel(gi, heated, mdot, 50.0);
    const double Gc = mdot / v.shape.areaC;
    const double want = Gc * Gc * (1 / heated.atH(v.march.exit.h).rho - 1 / heated.atH(heated.hAtT(300)).rho);
    ct::check(want > 0 && relNear(v.march.dpAccel, want, 1e-9),
              "heated bore: acceleration = G_c^2 (1/rho_out - 1/rho_in)", num(v.march.dpAccel) + " vs " + num(want));
  }
}

// Test (c), unit part: four square bores joined by headers are one channel of four legs with the
// square's shape; the same bores apart are four channels of one leg each. Before 2D.8 the manifold
// read A_c = V/(L + dx) = 71.1 mm^2 with one leg's Dh, alpha 0.064 (a flat duct).
// Test (d): a wide slot is one leg and keeps its flat-duct values.
void testLegCount() {
  const double sqF = cp::ductRectFReD(1.0), sqNu = cp::ductRectNuH1(1.0);
  {
    const VoxelPlate p = reviewersPlate(true);
    const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 58, 2, 2);
    const cp::ChannelBins bins = cp::channelGeodesic(gi);
    const cp::DuctSection sec = cp::ductSectionFromVoxels(gi, bins);
    const cp::DuctShape s = cp::ductShapeFromSection(bins, gi.dx, sec);
    ct::check(!bins.branched, "manifold: not flagged branched (the case 2D.8 answers)");
    ct::check(sec.measured && sec.legs == 4.0 && s.legs == 4.0, "manifold: N = 4", num(sec.legs));
    ct::check(relNear(s.areaC, 64e-6, 1e-9), "manifold: A_c = the four bores' 64 mm^2", num(s.areaC));
    ct::check(relNear(s.alpha, 1.0, 1e-9) && relNear(s.fReD, sqF, 1e-9) && relNear(s.nuH1, sqNu, 1e-9),
              "manifold: one leg's shape, the square's alpha, fRe_D and Nu_H1",
              "alpha " + num(s.alpha) + " fReD " + num(s.fReD) + " nuH1 " + num(s.nuH1));
  }
  {
    const VoxelPlate p = reviewersPlate(false);
    for (int y0 : {5, 13, 21, 29}) {
      const cp::ChannelGeodesicInput gi = voxelChannel(p, y0, y0 + 4, 2, 58, 2, 2);
      const cp::ChannelBins bins = cp::channelGeodesic(gi);
      const cp::DuctShape s = cp::ductShapeFromSection(bins, gi.dx, cp::ductSectionFromVoxels(gi, bins));
      ct::check(s.legs == 1.0 && relNear(s.areaC, 16e-6, 1e-9) && relNear(s.alpha, 1.0, 1e-9),
                "separate bore y0 " + std::to_string(y0) + ": one leg, 16 mm^2, the square");
    }
  }
  // Slots 20 mm wide, 2 mm and 1 mm high: alpha 0.1 and 0.05, one leg, at port depths 2 and 5.
  for (int h : {2, 1}) {
    for (int depth : {2, 5}) {
      VoxelPlate p(60, 24, 6);
      p.carve(2, 58, 2, 22, 2, 2 + h);
      const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 58, depth, depth);
      const cp::ChannelBins bins = cp::channelGeodesic(gi);
      const cp::DuctShape s = cp::ductShapeFromSection(bins, gi.dx, cp::ductSectionFromVoxels(gi, bins));
      const double a = h / 20.0;
      const std::string tag = "slot 20 x " + std::to_string(h) + " mm, port depth " + std::to_string(depth) + ": ";
      ct::check(s.legs == 1.0, tag + "one leg", num(s.legs));
      ct::check(relNear(s.areaC, 20e-6 * h, 1e-9), tag + "A_c is the true section", num(s.areaC));
      ct::check(relNear(s.alpha, a, 1e-9) && relNear(s.fReD, cp::ductRectFReD(a), 1e-9) &&
                    relNear(s.nuH1, cp::ductRectNuH1(a), 1e-9),
                tag + "the flat duct's alpha, fRe_D and Nu_H1", "alpha " + num(s.alpha));
    }
  }
  // A channel too short for three stations between its ports keeps spec 2D's V/(L + dx).
  {
    VoxelPlate p(10, 8, 8);
    p.carve(2, 7, 2, 6, 2, 6);  // 5 layers: 2 inlet, 1 between, 2 outlet
    const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 7, 2, 2);
    const cp::ChannelBins bins = cp::channelGeodesic(gi);
    const cp::DuctSection sec = cp::ductSectionFromVoxels(gi, bins);
    const cp::DuctShape s = cp::ductShapeFromSection(bins, gi.dx, sec);
    const cp::DuctShape old = cp::ductShapeFromBins(bins, gi.dx);
    ct::check(!sec.measured && sec.stations < cp::kDuctMinStations, "short channel: no measured section",
              std::to_string(sec.stations));
    ct::check(s.areaC == old.areaC && s.alpha == old.alpha && s.legs == 1.0,
              "short channel: spec 2D's V/(L + dx) and one leg");
  }
}

cryo::PlateSimInput voxelPlateInput(const VoxelPlate& p, double mdot, double power) {
  cryo::PlateSimInput input = buildSpInput(power, mdot, 300.0);
  input.mesh = voxelPlateMesh(p);
  input.voxelSize = p.dx;
  input.channels->inlet = cryo::PortBox{{0.002, 0.0, 0.0}, {0.004, 0.04, 0.008}};
  input.channels->outlet = cryo::PortBox{{0.056, 0.0, 0.0}, {0.058, 0.04, 0.008}};
  input.load.sources.at(0) = cryo::HeatSourceRect{};
  input.load.sources.at(0).x = 0.015;
  input.load.sources.at(0).y = 0.005;
  input.load.sources.at(0).w = 0.03;
  input.load.sources.at(0).d = 0.03;
  input.load.sources.at(0).power = power;
  input.load.sources.at(0).label = "die";
  return input;
}

int countCode(const cryo::PlateSimResult& r, const std::string& code) {
  int n = 0;
  for (const cryo::SimWarning& w : r.warnings) n += w.code == code ? 1 : 0;
  return n;
}

// Test (c), couple part: the headered manifold runs as one channel with SP_PARALLEL_LEGS naming
// N = 4 and the per-leg port loss of a separate bore; the separate bores carry no such warning.
// Test (g), its part that can run: Adaptive refuses the manifold (its CAD section has four
// contours), so no Adaptive result carries a multi-leg shape.
void testCoupleManifold() {
  const double power = 1e-6;  // adiabatic to 1e-9 K: equal densities, so the port losses compare
  const cryo::PlateSimResult man =
      cp::simulatePlate(voxelPlateInput(reviewersPlate(true), 0.002, power), std::nullopt, nullptr, {}, fixtureTable());
  const cryo::PlateSimResult sep =
      cp::simulatePlate(voxelPlateInput(reviewersPlate(false), 0.002, power), std::nullopt, nullptr, {}, fixtureTable());
  ct::check(man.channels.has_value() && man.channels->channels.size() == 1, "manifold couple: one channel");
  ct::check(sep.channels.has_value() && sep.channels->channels.size() == 4, "separate couple: four channels");
  if (!man.channels || !sep.channels || man.channels->channels.size() != 1 || sep.channels->channels.size() != 4) return;
  ct::check(countCode(man, "SP_PARALLEL_LEGS") == 1 && countCode(man, "CHANNEL_TOPOLOGY_BRANCHED") == 0,
            "manifold couple: one SP_PARALLEL_LEGS, not branched");
  for (const cryo::SimWarning& w : man.warnings)
    if (w.code == "SP_PARALLEL_LEGS") {
      ct::check(w.severity == cryo::WarningSeverity::Info, "SP_PARALLEL_LEGS: info");
      ct::check(cryo::isRegisteredWarning(w.code, w.severity), "SP_PARALLEL_LEGS/info is registered");
      ct::check(w.message == cp::spParallelLegs(0, 4).message &&
                    w.message ==
                        "Single-phase channel 0: its section between the ports holds 4 parallel legs. They "
                        "are treated as 4 equal ducts with an equal flow split, and the header losses are "
                        "not modelled.",
                "SP_PARALLEL_LEGS: names N = 4, the equal split and the header losses", w.message);
    }
  ct::check(countCode(sep, "SP_PARALLEL_LEGS") == 0, "separate couple: no SP_PARALLEL_LEGS");
  const cryo::ChannelResult& m = man.channels->channels[0];
  const cryo::ChannelResult& s = sep.channels->channels[0];
  ct::check(m.dPParts.has_value() && s.dPParts.has_value(), "manifold and bore carry their split");
  if (m.dPParts && s.dPParts) {
    // The same per-leg flux: 2 g/s over 64 mm^2 against the bore's share over 16 mm^2.
    const double perLeg = (m.mdot / 64e-6) / (s.mdot / 16e-6);
    ct::check(relNear(m.dPParts->ports / s.dPParts->ports, perLeg * perLeg, 1e-9),
              "manifold couple: the port loss of one bore at the same per-leg flux",
              num(m.dPParts->ports) + " vs " + num(s.dPParts->ports));
  }
  cryo::PlateSimInput ad = voxelPlateInput(reviewersPlate(true), 0.002, 20.0);
  cryo::DiscretizationSpec spec;
  spec.mode = cryo::DiscretizationMode::Adaptive;
  spec.adaptive = cryo::AdaptiveDiscretizationPolicy{};
  ad.discretization = spec;
  const cryo::PlateSimResult adr = cp::simulatePlate(ad, std::nullopt, nullptr, {}, fixtureTable());
  bool refused = false;
  for (const cryo::SimWarning& w : adr.warnings)
    refused = refused || (w.code == "E16_ADAPTIVE_UNAVAILABLE" &&
                          w.message == "Curved channel forks or contains multiple section contours.");
  ct::check(!adr.channels.has_value() && refused, "adaptive manifold: refused for its multiple section contours");
}

// Test (e): the generated serpentine (validation/designs/plate-generated-serpentine.design.json is
// the default serpentine spec at 0.5 mm), adiabatic: A_c within 1 % of 16 mm^2 (read back from the
// port loss at the fixture's constant-temperature density) and an acceleration near 0. Before
// 2D.8: A_c 17.34 mm^2 and an acceleration of 0.75 of a dynamic head.
void testGeneratedSerpentine() {
  const cp::GeneratedColdPlate g = cp::generateColdPlate(cp::defaultColdPlateSpec(cp::ColdPlatePattern::Serpentine));
  ct::check(g.ok(), "generated serpentine: generated");
  cryo::PlateSimInput input = buildSpInput(1e-6, 0.02, 300.0);
  input.mesh = g.mesh;
  input.voxelSize = 0.0005;
  input.channels->inlet = g.inlet;
  input.channels->outlet = g.outlet;
  input.load.sources.at(0).x = 0.03;
  input.load.sources.at(0).y = 0.02;
  input.load.sources.at(0).w = 0.02;
  input.load.sources.at(0).d = 0.02;
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, nullptr, {}, fixtureTable());
  ct::check(r.channels.has_value() && r.channels->channels.size() == 1, "generated serpentine: one channel");
  if (!r.channels || r.channels->channels.size() != 1) return;
  ct::check(countCode(r, "SP_PARALLEL_LEGS") == 0 && countCode(r, "CHANNEL_TOPOLOGY_BRANCHED") == 0,
            "generated serpentine: one leg, not branched");
  const cryo::ChannelResult& c = r.channels->channels[0];
  ct::check(c.dPParts.has_value(), "generated serpentine: split present");
  if (!c.dPParts) return;
  const double rho = 1000.0 - 0.5 * (300.0 - 290.0);  // the fixture at the 300 K inlet
  const double Gc = std::sqrt(c.dPParts->ports * 2 * rho / 1.5);
  const double areaC = c.mdot / Gc;
  ct::check(relNear(areaC, 16e-6, 0.01), "generated serpentine: A_c within 1 % of 16 mm^2", num(areaC));
  ct::check(std::abs(c.dPParts->acceleration) <= 1e-6 * Gc * Gc / (2 * rho),
            "generated serpentine: adiabatic acceleration near 0", num(c.dPParts->acceleration));
  bool falls = true;
  for (std::size_t j = 0; j + 1 < c.P.size(); ++j) falls = falls && c.P[j + 1] < c.P[j];
  ct::check(falls, "generated serpentine: the pressure falls monotonically along the bins");
}

// ---- E18 2D.8 amendment ([F], 2026-11-24): the walls of the inlet port region -----------------
// Every inlet-port cell is a geodesic seed at s = 0, so its walls lie in bin 0. Before the
// amendment they took bin 0's entrance-mean h, the highest in the channel, and a deeper inlet box
// lowered the peak. They now take h = Nu_dev k / Dh_c (SinglePhaseFieldPack::inletPortFace).

// The couple's flag: 1 where the face's void cell is an inlet-port cell.
std::vector<uint8_t> inletPortFlag(const cp::ChannelGeodesicInput& gi) {
  std::vector<int32_t> in(gi.inletCells.begin(), gi.inletCells.end());
  std::sort(in.begin(), in.end());
  std::vector<uint8_t> flag(gi.faceVoidCell.size(), 0);
  for (std::size_t f = 0; f < flag.size(); ++f)
    flag[f] = std::binary_search(in.begin(), in.end(), gi.faceVoidCell[f]) ? 1 : 0;
  return flag;
}

cp::SinglePhaseHFieldChannelOut voxelField(const cp::ChannelGeodesicInput& gi, const VoxelMarch& v,
                                           cp::LiquidInterp& interp, double mdot,
                                           const std::vector<uint8_t>* flag) {
  std::vector<cp::SinglePhaseFieldPack> packs(1);
  packs[0].bins = &v.bins;
  packs[0].march = &v.march;
  packs[0].faceSolidCell = &gi.faceSolidCell;
  packs[0].binOfFace = &v.bins.binOfFace;
  packs[0].duct = &v.shape;
  packs[0].channelG = mdot / v.shape.areaC;
  packs[0].inletPortFace = flag;
  cp::SinglePhaseHFieldOptions opts;
  opts.interp = &interp;
  return cp::evaluateSinglePhaseHField(packs, opts).channels.at(0);
}

// Test (i): the 4 x 4 mm bore of test (a), heated (50 W, fixture table), inlet box 1, 2, 3 and 5
// layers deep, outlet box 2 layers. Every inlet-port face has the developed h to 1e-12, its Tf is
// bin 0's; every other face at a given distance from the port edge has the same h at every depth
// to 1e-9 (test (a)'s tolerance: the bins 2 to n - 3 of the shortest channel hold the same
// section, perimeter and edges up to the rounding of ds; the fixture's mu, k and cp do not
// depend on T, so the heating moves no h).
// Test (iv), unit part: a pack without the flag (and one with an all-zero flag) gives the field
// of e0c9745 bit for bit, recomputed here by its formula: h = Nu(G_c, bin Dh, bin edges) k / Dh.
void testInletPortWalls() {
  const double mdot = 2e-3;
  cp::LiquidInterp interp(fixtureTable());
  VoxelPlate p(60, 8, 8);
  p.carve(2, 58, 2, 6, 2, 6);
  struct Key {
    int dist, j, k, dir;
    bool operator<(const Key& o) const {
      return std::tie(dist, j, k, dir) < std::tie(o.dist, o.j, o.k, o.dir);
    }
  };
  std::vector<std::map<Key, double>> outside;
  std::vector<std::size_t> portFaces;
  // The mechanism of test (ii)'s residual ([F] amendment 2): per added inlet layer the channel's
  // wall conductance changes by about (h_dev - h(L)) P dx, the last interior slice (x = 55 mm,
  // next to the outlet box) leaving the entrance profile and one slice joining the port region.
  // Measured (Linux aarch64; h depends on geometry only, the fixture's properties are constant):
  // the sum of face h falls by 13684, 12536 and 11827 W/m2K per layer against 12168, 12295 and
  // 11695 predicted (12 %, 2 % and 1 %; the first step also moves the end-cap bins 0, 1 and their
  // smoothing, which test (a) excludes), about 0.8 % of the sum (1.624e6 at one layer), with
  // h_dev = 541.5 against about 1300 at x = 55 mm. The total conductance falls, but the peak of
  // test (ii) falls too: it sits at x = 43.5 to 44.5 mm, and there the side-wall h rises by about
  // 0.8 % per layer (1298.3, 1308.6, 1319.1, 1341.3 at 1, 2, 3, 5 layers), because the entrance
  // profile starts one layer further downstream. The shift of the profile toward the hot spot
  // outweighs the small loss of total conductance.
  std::vector<double> sumH, hDevs;
  std::vector<std::map<int, double>> sliceH;  // side-wall h summed per interior x slice
  for (int depth : {1, 2, 3, 5}) {
    const std::string tag = "inlet box " + std::to_string(depth) + " layers: ";
    const cp::ChannelGeodesicInput gi = voxelChannel(p, 0, p.ny, 2, 58, depth, 2);
    const VoxelMarch v = runVoxel(gi, interp, mdot, 50.0);
    const std::vector<uint8_t> flag = inletPortFlag(gi);
    const cp::SinglePhaseHFieldChannelOut f = voxelField(gi, v, interp, mdot, &flag);

    // The developed value, from the definition: Dh_c the median of bins.Dh, Re = G_c Dh_c / mu,
    // bin 0's properties.
    std::vector<double> dh(v.bins.Dh);
    std::sort(dh.begin(), dh.end());
    const double dhC = dh.size() % 2 ? dh[dh.size() / 2] : 0.5 * (dh[dh.size() / 2 - 1] + dh[dh.size() / 2]);
    const cp::LiquidState st = interp.atT(v.march.T[0]);
    const double Gc = mdot / v.shape.areaC;
    const double hDev =
        cp::singlePhaseDuctNuDeveloped(Gc * dhC / st.mu, st.cp * st.mu / st.k, v.shape) * st.k / dhC;
    std::size_t nPort = 0;
    bool devOk = true, tfOk = true, bin0 = true;
    std::map<Key, double> out;
    std::map<int, double> slices;
    const int nb = static_cast<int>(v.bins.nBins);
    for (std::size_t q = 0; q < flag.size(); ++q) {
      const int bin = v.bins.binOfFace[q];
      if (flag[q]) {
        ++nPort;
        devOk = devOk && relNear(f.h[q], hDev, 1e-12);
        tfOk = tfOk && f.Tf[q] == v.march.T[0];
        bin0 = bin0 && bin == 0;
        continue;
      }
      const int c = gi.faceVoidCell[q];
      const int ci = c % p.nx, cj = (c / p.nx) % p.ny, ck = c / (p.nx * p.ny);
      if (bin >= 2 && bin <= nb - 3) out[Key{ci - (2 + depth), cj, ck, gi.faceSolidCell[q] - c}] = f.h[q];
      if (ci <= 55 && std::abs(gi.faceSolidCell[q] - c) != 1) slices[ci] += f.h[q];
    }
    // The inlet box holds depth layers of 16 cells: 4 x 4 per layer side walls ... count them.
    const std::size_t want = static_cast<std::size_t>(16 * depth + 16);  // 16 side faces per layer + the end cap
    ct::check(nPort == want, tag + "the flagged faces are the inlet box's walls", std::to_string(nPort));
    ct::check(bin0, tag + "every inlet-port face lies in bin 0");
    ct::check(devOk, tag + "every inlet-port face has the developed h to 1e-12", num(hDev));
    ct::check(tfOk, tag + "their Tf is bin 0's");
    ct::check(hDev < f.hBinMean[2], tag + "the developed h lies below the entrance bins'",
              num(hDev) + " vs " + num(f.hBinMean[2]));
    outside.push_back(std::move(out));
    double sh = 0.0;
    for (const double hq : f.h) sh += hq;
    sumH.push_back(sh);
    hDevs.push_back(hDev);
    sliceH.push_back(std::move(slices));
    portFaces.push_back(nPort);

    // Test (iv): no flag, and an all-zero flag, give the field of before, bit for bit.
    const cp::SinglePhaseHFieldChannelOut f0 = voxelField(gi, v, interp, mdot, nullptr);
    const std::vector<uint8_t> zeros(flag.size(), 0);
    const cp::SinglePhaseHFieldChannelOut fz = voxelField(gi, v, interp, mdot, &zeros);
    bool formula = true;
    for (std::size_t q = 0; q < f0.h.size(); ++q) {
      const std::size_t j = static_cast<std::size_t>(v.bins.binOfFace[q]);
      const cp::LiquidState sj = interp.atT(v.march.T[j]);
      const double Dh = v.bins.Dh[j];
      const double Nu = cp::singlePhaseDuctNu(Gc * Dh / sj.mu, sj.cp * sj.mu / sj.k, v.shape, Dh,
                                              static_cast<double>(j) * v.bins.ds,
                                              static_cast<double>(j + 1) * v.bins.ds);
      formula = formula && f0.h[q] == Nu * sj.k / Dh && f0.Tf[q] == v.march.T[j];
    }
    ct::check(formula, tag + "a pack without the flag gives the field of before, bit for bit");
    ct::check(fz.h == f0.h && fz.Tf == f0.Tf && fz.hBinMean == f0.hBinMean,
              tag + "an all-zero flag gives the unflagged field, bit for bit");
    bool sameOutside = true;
    for (std::size_t q = 0; q < flag.size(); ++q)
      sameOutside = sameOutside && (flag[q] || f.h[q] == f0.h[q]);
    ct::check(sameOutside, tag + "the flag moves only the inlet-port faces");
  }
  {
    const int depths[4] = {1, 2, 3, 5};
    std::string line = "[singlephase] bore sum of face h per added inlet layer (measured / predicted):";
    for (std::size_t r = 1; r < sumH.size(); ++r) {
      const int added = depths[r] - depths[r - 1];
      double predicted = 0.0;  // the removed slices x = 55, 54, ... at the shallower depth
      for (int x = 55; x > 55 - added; --x) predicted += 16.0 * hDevs[r - 1] - sliceH[r - 1].at(x);
      line += " " + std::to_string(depths[r - 1]) + "->" + std::to_string(depths[r]) + ": " +
              num((sumH[r] - sumH[r - 1]) / added) + " / " + num(predicted / added);
    }
    for (std::size_t r = 1; r < sumH.size(); ++r) {
      const int added = depths[r] - depths[r - 1];
      double predicted = 0.0;
      for (int x = 55; x > 55 - added; --x) predicted += 16.0 * hDevs[r - 1] - sliceH[r - 1].at(x);
      ct::check(predicted < 0.0 && relNear(sumH[r] - sumH[r - 1], predicted, 0.15),
                "the sum of face h changes by (h_dev - h(L)) P dx per added inlet layer, to 15 %",
                num(sumH[r] - sumH[r - 1]) + " vs " + num(predicted));
      ct::check(sliceH[r].at(44) > sliceH[r - 1].at(44),
                "the side-wall h at x = 44 mm (the heated bore's peak) rises as the port edge moves downstream");
    }
    line += "; sum of face h";
    for (std::size_t r = 0; r < sumH.size(); ++r) line += " " + num(sumH[r]);
    line += "; h_dev " + num(hDevs[0]) + "; side-wall h at x = 44 mm";
    for (std::size_t r = 0; r < sliceH.size(); ++r) line += " " + num(sliceH[r].at(44) / 16.0);
    std::printf("%s\n", line.c_str());
  }
  for (std::size_t r = 1; r < outside.size(); ++r) {
    std::size_t compared = 0;
    bool same = true;
    for (const auto& [key, h] : outside[r]) {
      const auto it = outside[0].find(key);
      if (it == outside[0].end()) continue;
      ++compared;
      same = same && relNear(h, it->second, 1e-9);
    }
    ct::check(compared > 100 && same,
              "inlet box run " + std::to_string(r) + " vs 1 layer: the same h at equal distance from the port edge",
              std::to_string(compared) + " faces compared");
  }
}

// A heated plate around the bore of test (i) (60 x 8 x 8 mm, copper), its inlet box `depth`
// layers deep from x = 2 mm, outlet box x 56 to 58 mm, 20 W over x 4 to 54 mm on the bottom face.
cryo::PlateSimInput boreInput(int depth, double mdot, double power) {
  VoxelPlate p(60, 8, 8);
  p.carve(2, 58, 2, 6, 2, 6);
  cryo::PlateSimInput input = buildSpInput(power, mdot, 300.0);
  input.mesh = voxelPlateMesh(p);
  input.voxelSize = p.dx;
  input.channels->inlet = cryo::PortBox{{0.002, 0.0, 0.0}, {0.002 + 0.001 * depth, 0.008, 0.008}};
  input.channels->outlet = cryo::PortBox{{0.056, 0.0, 0.0}, {0.058, 0.008, 0.008}};
  input.load.sources.at(0) = cryo::HeatSourceRect{};
  input.load.sources.at(0).x = 0.004;
  input.load.sources.at(0).y = 0.0;
  input.load.sources.at(0).w = 0.05;
  input.load.sources.at(0).d = 0.008;
  input.load.sources.at(0).power = power;
  input.load.sources.at(0).label = "die";
  return input;
}

// Test (ii), restated by [F] amendment 2 as a bound: through simulatePlate, the peak temperature of
// the heated bore moves by less than 0.004 of its rise above the inlet per inlet layer added (1, 2,
// 3, 5 layers). Measured on Linux aarch64 (Tmax 315.663 K at one layer, a rise of 15.66 K, bound
// about 0.063 K per layer): with the developed h on the port-region walls the peak still FALLS, by
// 0.0285, 0.0289 and 0.0261 K per layer (at most 0.0018 of the rise; the bound is about twice
// that). On e0c9745 (bin 0's entrance h on those walls) it fell by 0.284, 0.268 and 0.250 K per
// layer, four times the bound, so this check fails there. The residual's mechanism is measured in
// testInletPortWalls: the entrance origin stays at the port edge, so the profile moves one layer
// toward the peak per layer added and the h under the peak rises about 0.8 % per layer.
void testInletPortPeak() {
  const double Tin = boreInput(1, 0.002, 20.0).Tcoolant;
  std::vector<double> tmax;
  std::string line = "[singlephase] bore Tmax by inlet layers (at x):";
  for (int depth : {1, 2, 3, 5}) {
    const cryo::PlateSimResult r =
        cp::simulatePlate(boreInput(depth, 0.002, 20.0), std::nullopt, nullptr, {}, fixtureTable());
    ct::check(r.channels.has_value() && r.channels->channels.size() == 1, "heated bore: one channel");
    tmax.push_back(r.Tmax);
    line += " " + std::to_string(depth) + ": " + num(r.Tmax) + " (" + num(r.TmaxLocation[0]) + ")";
  }
  std::printf("%s\n", line.c_str());
  const int layers[4] = {1, 2, 3, 5};
  for (std::size_t i = 1; i < tmax.size(); ++i) {
    const double perLayer = (tmax[i] - tmax[i - 1]) / (layers[i] - layers[i - 1]);
    const double bound = 4e-3 * (tmax[i - 1] - Tin);
    ct::check(std::abs(perLayer) < bound, "heated bore: the peak moves by less than 0.004 of its rise per inlet layer",
              std::to_string(layers[i - 1]) + " -> " + std::to_string(layers[i]) + " layers: " + num(perLayer) +
                  " K per layer, bound " + num(bound) + " K");
  }
}

}  // namespace

int main() {
  testLiquidInterp();
  testLiquidInterpClamp();
  testMarch();
  testMarchHandCase();    // E18 2D.2, spec 2D test 3 (hand-computed march)
  testMarchIdentities();  // E18 2D.2, spec 2D test 3 (march identities)
  testHFieldHandProfile();       // E18 2D.3, hand-computed h profile
  testHFieldLimitAndEntrance();  // E18 2D.3, fully developed limit, entrance decay, duct pointer
  testHFieldTransition();        // E18 2D.3, continuity across 2300 and 4000, fixed-bin monotone
  testHFieldBinCount();          // E18 2D.3, bin-count independence beyond the bin-edge average
  testCoupleHotBlock();
  testRjcInletReference();
  testSpPropsRangeEmission();
  testCoupleClampEmission();
  testWarningsBytePinned();
  testTranslationInvariance();  // E18 2B.1, spec 2B test 2
  testPortDepthInvariance();    // E18 2D.8, tests (a) and (b)
  testLegCount();               // E18 2D.8, tests (c) unit part and (d)
  testCoupleManifold();         // E18 2D.8, test (c) couple part and test (g) Adaptive refusal
  testGeneratedSerpentine();    // E18 2D.8, test (e)
  testInletPortWalls();         // E18 2D.8 amendment, tests (i) and (iv) unit part
  testInletPortPeak();          // E18 2D.8 amendment, test (ii)
  return ct::exitCode();
}
