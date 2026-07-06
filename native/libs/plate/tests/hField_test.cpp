// ============================================================================================
// hField_test.cpp (labels cpu;plate) — SELF-CONSISTENCY + sanity gate for the per-face
// film-coefficient / fluid-temperature field (evaluateHField). N4.2.
//
// hField has NO per-module golden directory: its PARITY gate is the couple trajectory (couple
// exercises evaluateHField end-to-end against the real R134a saturation table). This test instead
// verifies evaluateHField's ORCHESTRATION — that the module dispatches to and blends the underlying
// correlations/wallFlux functions exactly as the TS does — by recomputing each expected value by
// calling THE SAME underlying functions directly (liquidH/vaporH via singlePhaseNu, solveWallFlux,
// kandlikar, the dryout accounting). The correlations themselves have their own module gates
// (plate::correlations, plate::wallFlux); this test never re-checks their internal formulas.
//
// Fixtures are built by hand over a synthetic ChannelBins + a constant-property fake ISatInterp
// (same fake pattern as march_test.cpp), so we control x/P/G/Tf per bin directly. Coverage:
//   1. single-phase pack (x outside [X_ONSET,X_DRYOUT]): h == direct singlePhaseNu*k/Dh (≤1e-13);
//   2. two-phase boiling WITH TwFace: h == solveWallFlux(...).h recomputed per face; Tf == Tsat;
//   3. boiling WITHOUT TwFace (bootstrap): degenerates to the direct lagged-flux coefficient;
//   4. dryout accounting: flag/onsetS/exitOnly/marginK (chf ⇒ 0);
//   5. flags: correlationRangeHit (GW envelope) + kandlikarFallback (unknown fluid).
// Every assertion recomputes the expected via the same functions evaluateHField calls. The whole
// evaluation is run TWICE and every output re-compared bit-for-bit (determinism).
// ============================================================================================
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/hField.hpp"
#include "cryo/plate/channels/march.hpp"
#include "cryo/plate/channels/satTable.hpp"
#include "cryo/plate/channels/wallFlux.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using cryo::BoilingCorrelation;
using cryo::plate::ChannelBins;
using cryo::plate::ChannelFieldPack;
using cryo::plate::convectionNumber;
using cryo::plate::dittusBoelterNu;
using cryo::plate::evaluateHField;
using cryo::plate::froudeL;
using cryo::plate::GW_DH_MIN;
using cryo::plate::GW_G_MAX;
using cryo::plate::GW_G_MIN;
using cryo::plate::HFieldChannelOut;
using cryo::plate::HFieldOptions;
using cryo::plate::HFieldResult;
using cryo::plate::ISatInterp;
using cryo::plate::kandlikar;
using cryo::plate::kandlikarFfl;
using cryo::plate::KandlikarInput;
using cryo::plate::MarchResult;
using cryo::plate::SatSample;
using cryo::plate::singlePhaseNu;
using cryo::plate::solveWallFlux;
using cryo::plate::WallFluxInput;
using cryo::plate::WallFluxResult;
using cryo::plate::X_DRYOUT;
using cryo::plate::X_EXIT_WARN;
using cryo::plate::X_ONSET;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// --- fake interp (byte-for-byte the march_test.cpp pattern) ---------------------------------
// Constant-property base sample, optionally P-dependent saturation T (pRef=300000).
struct FakeInterp : ISatInterp {
  SatSample base;
  double tSlopePerPa = 0;
  double pRef = 300000;
  SatSample at(double P) override {
    SatSample s = base;
    double T = 250 + tSlopePerPa * (P - pRef);
    s.Tbubble = T;
    s.Tdew = T;
    return s;
  }
  bool clampedLow() const noexcept override { return false; }
  bool clampedHigh() const noexcept override { return false; }
};

// A physically-plausible R134a-like constant-property base sample.
SatSample baseSample() {
  SatSample s;
  s.Tbubble = 250;
  s.Tdew = 250;
  s.hF = 2.0e5;
  s.hG = 4.0e5;
  s.rhoF = 1200;
  s.rhoG = 15;
  s.muF = 2.0e-4;
  s.muG = 1.1e-5;
  s.kF = 0.08;
  s.kG = 0.013;
  s.cpF = 1350;
  s.cpG = 900;
  s.sigma = 0.008;
  s.hfg = s.hG - s.hF;  // 2.0e5
  return s;
}

// Build a synthetic ChannelBins with uniform Dh and a straight bin-of-face map (face f -> bin f).
ChannelBins makeBins(int64_t nBins, double ds, double Dh) {
  ChannelBins b;
  b.nBins = nBins;
  b.ds = ds;
  b.L = ds * static_cast<double>(nBins);
  b.Dh.assign(static_cast<std::size_t>(nBins), Dh);
  b.binOfFace.resize(static_cast<std::size_t>(nBins));
  for (int64_t j = 0; j < nBins; ++j) b.binOfFace[static_cast<std::size_t>(j)] = static_cast<int16_t>(j);
  return b;
}

// Build a MarchResult whose per-bin x/P/G/Tf are supplied; exit.P set to the last bin pressure.
MarchResult makeMarch(const std::vector<double>& x, const std::vector<double>& P,
                      const std::vector<double>& G, const std::vector<double>& Tf) {
  MarchResult m;
  m.x = x;
  m.P = P;
  m.G = G;
  m.Tf = Tf;
  m.h.assign(x.size(), 0.0);  // unused by hField
  m.exit.P = P.back();
  m.exit.h = 0;
  return m;
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool sameBitsVec(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); i++)
    if (!sameBits(a[i], b[i])) return false;
  return true;
}

// Exact-or-≤1e-13-relative equality (bit-equal short-circuits the exact-recompute paths).
void checkClose(double got, double expected, const std::string& what) {
  if (sameBits(got, expected)) return;
  const double denom = std::max(std::fabs(got), std::fabs(expected));
  const double rel = denom == 0.0 ? 0.0 : std::fabs(got - expected) / denom;
  check(rel <= 1e-13, what,
        "rel=" + std::to_string(rel) + " got=" + std::to_string(got) +
            " expected=" + std::to_string(expected));
}

// Direct recompute of the single-phase liquid/vapor coefficient (mirror of hField's file-locals).
double liquidHDirect(double G, double Dh, const SatSample& s) {
  const double Re = (G * Dh) / s.muF;
  const double Pr = (s.cpF * s.muF) / s.kF;
  return (singlePhaseNu(Re, Pr) * s.kF) / Dh;
}
double vaporHDirect(double G, double Dh, const SatSample& s) {
  const double Re = (G * Dh) / s.muG;
  const double Pr = (s.cpG * s.muG) / s.kG;
  return (singlePhaseNu(Re, Pr) * s.kG) / Dh;
}

// Direct recompute of the GW boiling coefficient via solveWallFlux (same wiring as boilH).
double boilHDirect(double xq, double G, double Dh, const SatSample& s, double P, double dT,
                   double qppLag, double Pcrit, double molarG) {
  const double pr = P / Pcrit;
  WallFluxInput in;
  in.Tw = std::isfinite(dT) ? dT : 0;
  in.Tf = 0;
  in.state.G = G;
  in.state.x = xq;
  in.state.Dh = Dh;
  in.state.rhoF = s.rhoF;
  in.state.rhoG = s.rhoG;
  in.state.muF = s.muF;
  in.state.muG = s.muG;
  in.state.kF = s.kF;
  in.state.PrF = (s.cpF * s.muF) / s.kF;
  in.state.hfg = s.hfg;
  in.state.pr = pr;
  in.state.mGramsPerMol = molarG;
  in.state.horizontal = true;
  in.laggedQpp = qppLag;
  in.sigma = s.sigma;
  return solveWallFlux(in).h;
}

// A pack holds owned backing arrays so its view pointers stay valid for the whole run.
struct PackFixture {
  ChannelBins bins;
  MarchResult march;
  std::vector<int32_t> faceSolidCell;
  std::vector<double> twFace;  // empty ⇒ absent
};

// Wire a ChannelFieldPack from a PackFixture (+ per-bin lagged flux).
ChannelFieldPack wire(const PackFixture& fx, const std::vector<double>& qppBin) {
  ChannelFieldPack pk;
  pk.bins = &fx.bins;
  pk.march = &fx.march;
  pk.faceSolidCell = &fx.faceSolidCell;
  pk.binOfFace = &fx.bins.binOfFace;
  pk.qppBin = qppBin;
  if (!fx.twFace.empty()) {
    pk.TwFace = fx.twFace.data();
    pk.TwFaceLen = fx.twFace.size();
  }
  return pk;
}

constexpr double PCRIT = 4.06e6;   // R134a-ish critical pressure, Pa
constexpr double MOLAR_G = 102.03;  // R134a g/mol

}  // namespace

int main() {
  const SatSample base = baseSample();

  // ============================================================================================
  // Case 1 — single-phase pack (all x outside [X_ONSET, X_DRYOUT]): subcooled (x<0) and
  // superheat (x≥1) faces. h must equal the direct singlePhaseNu*k/Dh coefficient exactly.
  // ============================================================================================
  {
    FakeInterp interp;
    interp.base = base;
    PackFixture fx;
    const double Dh = 3e-3, ds = 0.01;
    // 4 bins: two subcooled (x<0), two superheated (x≥1). None boiling.
    const std::vector<double> x{-0.2, -0.05, 1.0, 1.3};
    const std::vector<double> P{300000, 300000, 300000, 300000};
    const std::vector<double> G{800, 800, 800, 800};
    const std::vector<double> Tf{248, 249, 251, 252};
    fx.bins = makeBins(4, ds, Dh);
    fx.march = makeMarch(x, P, G, Tf);
    fx.faceSolidCell = {0, 1, 2, 3};
    ChannelFieldPack pk = wire(fx, std::vector<double>(4, 0.0));

    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = PCRIT;
    opts.molarMassGPerMol = MOLAR_G;
    opts.fluid = "R134a";
    opts.correlation = BoilingCorrelation::GungorWinterton;
    const HFieldResult r = evaluateHField({pk}, opts);
    check(r.channels.size() == 1, "case1: one channel");
    const HFieldChannelOut& c = r.channels[0];
    for (std::size_t f = 0; f < 4; ++f) {
      const SatSample s = interp.at(P[f]);
      const double exp = x[f] < 0 ? liquidHDirect(G[f], Dh, s) : vaporHDirect(G[f], Dh, s);
      checkClose(c.h[f], exp, "case1: h[" + std::to_string(f) + "] == single-phase direct");
      checkClose(c.Tf[f], Tf[f], "case1: Tf[" + std::to_string(f) + "] == march Tf");
    }
    // hBinMean: one face per bin ⇒ equals that face's h.
    for (std::size_t j = 0; j < 4; ++j)
      checkClose(c.hBinMean[j], c.h[j], "case1: hBinMean[" + std::to_string(j) + "]");
    check(!c.chf, "case1: no chf");
    check(!r.correlationRangeHit, "case1: no GW-envelope hit (no boiling faces)");
    check(!r.kandlikarFallback, "case1: no Kandlikar fallback (GW mode)");
    // The superheated bins (x=1.0, 1.3) both exceed X_DRYOUT (0.95), so the honest threshold
    // model flags dryout with onsetS at the first such bin (bin 2) — this is exactly the TS.
    check(c.dryout.flag, "case1: dryout flagged (superheat bins cross X_DRYOUT)");
    check(c.dryout.onsetS.has_value(), "case1: onsetS present (first x≥X_DRYOUT bin)");
    if (c.dryout.onsetS.has_value())
      checkClose(*c.dryout.onsetS, (2 + 0.5) * ds, "case1: onsetS == bin 2 mid");
  }

  // ============================================================================================
  // Case 2 — two-phase boiling pack WITH a TwFace wall field. Each face's h must equal
  // solveWallFlux(...).h recomputed directly for that face's state; Tf == local Tsat.
  // ============================================================================================
  {
    FakeInterp interp;
    interp.base = base;
    PackFixture fx;
    const double Dh = 3e-3, ds = 0.01;
    const std::vector<double> x{0.2, 0.4, 0.6, 0.8};  // all in (X_ONSET, X_DRYOUT)
    const std::vector<double> P{300000, 300000, 300000, 300000};
    const std::vector<double> G{800, 800, 800, 800};
    const std::vector<double> Tf{250, 250, 250, 250};
    fx.bins = makeBins(4, ds, Dh);
    fx.march = makeMarch(x, P, G, Tf);
    fx.faceSolidCell = {0, 1, 2, 3};
    fx.twFace = {258, 260, 262, 264};  // superheated wall ⇒ positive ΔT
    const std::vector<double> qpp{4.0e4, 5.0e4, 6.0e4, 7.0e4};
    ChannelFieldPack pk = wire(fx, qpp);

    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = PCRIT;
    opts.molarMassGPerMol = MOLAR_G;
    opts.fluid = "R134a";
    opts.correlation = BoilingCorrelation::GungorWinterton;
    const HFieldResult r = evaluateHField({pk}, opts);
    const HFieldChannelOut& c = r.channels[0];
    for (std::size_t f = 0; f < 4; ++f) {
      const SatSample s = interp.at(P[f]);
      const double TfBin = Tf[f];
      const double dT = fx.twFace[f] - TfBin;
      const double exp = boilHDirect(x[f], G[f], Dh, s, P[f], dT, qpp[f], PCRIT, MOLAR_G);
      checkClose(c.h[f], exp, "case2: h[" + std::to_string(f) + "] == solveWallFlux direct");
      checkClose(c.Tf[f], TfBin, "case2: Tf[" + std::to_string(f) + "] == local Tsat");
    }
    check(!c.chf, "case2: no chf at these fluxes");
    // G=800, Dh=3e-3 are inside the GW envelope [50,4000]/≥2e-3 ⇒ no range hit.
    check(!r.correlationRangeHit, "case2: inside GW envelope");
  }

  // ============================================================================================
  // Case 3 — boiling pack WITHOUT TwFace (bootstrap). With opts.Twall == null the ΔT is NaN,
  // so solveWallFlux degenerates to the direct lagged-flux coefficient (dT≤0 path). h must
  // equal that recomputed exactly. Also exercise opts.Twall provided (full-grid lookup).
  // ============================================================================================
  {
    FakeInterp interp;
    interp.base = base;
    PackFixture fx;
    const double Dh = 3e-3, ds = 0.01;
    const std::vector<double> x{0.3, 0.5, 0.7};
    const std::vector<double> P{300000, 300000, 300000};
    const std::vector<double> G{800, 800, 800};
    const std::vector<double> Tf{250, 250, 250};
    fx.bins = makeBins(3, ds, Dh);
    fx.march = makeMarch(x, P, G, Tf);
    fx.faceSolidCell = {0, 1, 2};
    // No twFace.
    const std::vector<double> qpp{4.0e4, 5.0e4, 6.0e4};
    ChannelFieldPack pk = wire(fx, qpp);

    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = PCRIT;
    opts.molarMassGPerMol = MOLAR_G;
    opts.fluid = "R134a";
    opts.correlation = BoilingCorrelation::GungorWinterton;
    opts.Twall = nullptr;  // bootstrap
    const HFieldResult r = evaluateHField({pk}, opts);
    const HFieldChannelOut& c = r.channels[0];
    for (std::size_t f = 0; f < 3; ++f) {
      const SatSample s = interp.at(P[f]);
      const double nan = std::numeric_limits<double>::quiet_NaN();
      const double dT = nan - Tf[f];  // NaN
      const double exp = boilHDirect(x[f], G[f], Dh, s, P[f], dT, qpp[f], PCRIT, MOLAR_G);
      checkClose(c.h[f], exp, "case3: h[" + std::to_string(f) + "] == bootstrap lagged-flux coeff");
    }
    // Twall provided: full-grid lookup by faceSolidCell. Give faces distinct solid cells + Tw grid.
    PackFixture fx2 = fx;
    fx2.faceSolidCell = {5, 2, 8};
    std::vector<double> twGrid(16, 0.0);
    twGrid[5] = 259;
    twGrid[2] = 261;
    twGrid[8] = 263;
    ChannelFieldPack pk2 = wire(fx2, qpp);
    HFieldOptions opts2 = opts;
    opts2.Twall = twGrid.data();
    opts2.TwallLen = twGrid.size();
    const HFieldResult r2 = evaluateHField({pk2}, opts2);
    const HFieldChannelOut& c2 = r2.channels[0];
    for (std::size_t f = 0; f < 3; ++f) {
      const SatSample s = interp.at(P[f]);
      const double dT = twGrid[static_cast<std::size_t>(fx2.faceSolidCell[f])] - Tf[f];
      const double exp = boilHDirect(x[f], G[f], Dh, s, P[f], dT, qpp[f], PCRIT, MOLAR_G);
      checkClose(c2.h[f], exp, "case3b: h[" + std::to_string(f) + "] == full-grid Twall closure");
    }
  }

  // ============================================================================================
  // Case 4 — dryout accounting.
  //   (a) exit quality crosses X_DRYOUT in an INTERIOR bin ⇒ flag set, onsetS at that bin-mid s,
  //       marginK = (X_DRYOUT − x_max)·hfg/cpG (negative here since x_max>X_DRYOUT).
  //   (b) only the exit bin crosses X_EXIT_WARN (but not X_DRYOUT) ⇒ exitOnly.
  //   (c) chf ⇒ marginK forced to 0.
  // ============================================================================================
  {
    FakeInterp interp;
    interp.base = base;
    // (a) interior dryout: bin 2 (of 4) reaches x=0.97 ≥ X_DRYOUT, bin 3 = 0.99.
    PackFixture fx;
    const double Dh = 3e-3, ds = 0.01;
    const std::vector<double> x{0.5, 0.8, 0.97, 0.99};
    const std::vector<double> P{300000, 300000, 300000, 300000};
    const std::vector<double> G{800, 800, 800, 800};
    const std::vector<double> Tf{250, 250, 250, 250};
    fx.bins = makeBins(4, ds, Dh);
    fx.march = makeMarch(x, P, G, Tf);
    fx.faceSolidCell = {0, 1, 2, 3};
    fx.twFace = {258, 258, 258, 258};
    ChannelFieldPack pk = wire(fx, std::vector<double>(4, 4.0e4));

    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = PCRIT;
    opts.molarMassGPerMol = MOLAR_G;
    opts.fluid = "R134a";
    opts.correlation = BoilingCorrelation::GungorWinterton;
    const HFieldResult r = evaluateHField({pk}, opts);
    const HFieldChannelOut& c = r.channels[0];
    check(c.dryout.flag, "case4a: dryout.flag set (interior crossing)");
    check(!c.dryout.exitOnly, "case4a: not exitOnly (interior)");
    check(c.dryout.onsetS.has_value(), "case4a: onsetS present");
    if (c.dryout.onsetS.has_value())
      checkClose(*c.dryout.onsetS, (2 + 0.5) * ds, "case4a: onsetS == first x≥X_DRYOUT bin-mid");
    // marginK: x_max = 0.99, exit sample at exit.P.
    {
      const SatSample sExit = interp.at(P.back());
      double xMax = -std::numeric_limits<double>::infinity();
      for (double xv : x)
        if (xv > xMax) xMax = xv;
      const double expMargin = ((X_DRYOUT - xMax) * sExit.hfg) / sExit.cpG;
      checkClose(c.dryout.marginK, expMargin, "case4a: marginK");
      check(expMargin < 0, "case4a: marginK negative (x_max above X_DRYOUT)");
    }

    // (b) exitOnly: only the LAST bin crosses X_EXIT_WARN (0.9), none reach X_DRYOUT.
    FakeInterp interpB;
    interpB.base = base;
    PackFixture fxb;
    const std::vector<double> xb{0.5, 0.7, 0.8, 0.92};  // last ≥ X_EXIT_WARN, < X_DRYOUT
    fxb.bins = makeBins(4, ds, Dh);
    fxb.march = makeMarch(xb, P, G, Tf);
    fxb.faceSolidCell = {0, 1, 2, 3};
    fxb.twFace = {258, 258, 258, 258};
    ChannelFieldPack pkb = wire(fxb, std::vector<double>(4, 4.0e4));
    HFieldOptions optsB = opts;
    optsB.interp = &interpB;
    const HFieldResult rb = evaluateHField({pkb}, optsB);
    const HFieldChannelOut& cb = rb.channels[0];
    check(cb.dryout.flag, "case4b: flag set (exit crossing)");
    check(cb.dryout.exitOnly, "case4b: exitOnly set");
    check(!cb.dryout.onsetS.has_value(), "case4b: onsetS null (no X_DRYOUT crossing)");

    // (c) chf forces marginK to 0. Drive chf by a huge ΔT + tiny sigma-capped bracket so the
    // demanded flux exceeds the CHF cap. Use a single boiling bin with an enormous wall superheat.
    FakeInterp interpC;
    interpC.base = base;
    PackFixture fxc;
    const std::vector<double> xc{0.5};
    const std::vector<double> Pc{300000};
    const std::vector<double> Gc{800};
    const std::vector<double> Tfc{250};
    fxc.bins = makeBins(1, ds, Dh);
    fxc.march = makeMarch(xc, Pc, Gc, Tfc);
    fxc.faceSolidCell = {0};
    fxc.twFace = {5000};  // absurd superheat ⇒ demanded flux blows past the CHF cap
    ChannelFieldPack pkc = wire(fxc, std::vector<double>(1, 4.0e4));
    HFieldOptions optsC = opts;
    optsC.interp = &interpC;
    const HFieldResult rc = evaluateHField({pkc}, optsC);
    const HFieldChannelOut& cc = rc.channels[0];
    check(cc.chf, "case4c: chf hit at absurd superheat");
    check(cc.dryout.flag, "case4c: dryout.flag set via chf");
    checkClose(cc.dryout.marginK, 0.0, "case4c: marginK forced to 0 under chf");
    check(!cc.dryout.exitOnly, "case4c: exitOnly false under chf");
  }

  // ============================================================================================
  // Case 5 — flags.
  //   (a) correlationRangeHit: a boiling face outside the GW envelope (G<GW_G_MIN here).
  //   (b) kandlikarFallback: correlation=kandlikar with an unknown fluid.
  // ============================================================================================
  {
    // (a) Boiling face with G below GW_G_MIN.
    FakeInterp interp;
    interp.base = base;
    PackFixture fx;
    const double Dh = 3e-3, ds = 0.01;
    const std::vector<double> x{0.5};
    const std::vector<double> P{300000};
    const std::vector<double> G{40};  // < GW_G_MIN (50)
    const std::vector<double> Tf{250};
    fx.bins = makeBins(1, ds, Dh);
    fx.march = makeMarch(x, P, G, Tf);
    fx.faceSolidCell = {0};
    fx.twFace = {255};
    ChannelFieldPack pk = wire(fx, std::vector<double>(1, 3.0e4));
    HFieldOptions opts;
    opts.interp = &interp;
    opts.Pcrit = PCRIT;
    opts.molarMassGPerMol = MOLAR_G;
    opts.fluid = "R134a";
    opts.correlation = BoilingCorrelation::GungorWinterton;
    const HFieldResult r = evaluateHField({pk}, opts);
    check(G[0] < GW_G_MIN, "case5a: G below GW_G_MIN (guard sanity)");
    check(r.correlationRangeHit, "case5a: correlationRangeHit set (G<GW_G_MIN boiling face)");

    // A single-phase-only pack (x<0) must NOT set the flag even if G is out of envelope.
    FakeInterp interpSP;
    interpSP.base = base;
    PackFixture fxsp;
    const std::vector<double> xsp{-0.1};
    fxsp.bins = makeBins(1, ds, Dh);
    fxsp.march = makeMarch(xsp, P, G, Tf);
    fxsp.faceSolidCell = {0};
    ChannelFieldPack pksp = wire(fxsp, std::vector<double>(1, 0.0));
    HFieldOptions optsSP = opts;
    optsSP.interp = &interpSP;
    const HFieldResult rsp = evaluateHField({pksp}, optsSP);
    check(!rsp.correlationRangeHit, "case5a: single-phase face never flags GW envelope");

    // (b) Kandlikar mode + unknown fluid ⇒ kandlikarFallback.
    FakeInterp interpK;
    interpK.base = base;
    PackFixture fxk;
    const std::vector<double> xk{0.5};
    fxk.bins = makeBins(1, ds, Dh);
    fxk.march = makeMarch(xk, P, std::vector<double>{800}, Tf);
    fxk.faceSolidCell = {0};
    fxk.twFace = {258};
    ChannelFieldPack pkk = wire(fxk, std::vector<double>(1, 4.0e4));
    HFieldOptions optsK = opts;
    optsK.interp = &interpK;
    optsK.correlation = BoilingCorrelation::Kandlikar;
    optsK.fluid = "NOT_A_REAL_FLUID";
    const HFieldResult rk = evaluateHField({pkk}, optsK);
    check(kandlikarFfl(optsK.fluid).fallback, "case5b: unknown fluid ⇒ Ffl fallback (guard sanity)");
    check(rk.kandlikarFallback, "case5b: kandlikarFallback set");
    // And in Kandlikar mode the boiling h must equal the direct kandlikar(...) recompute.
    {
      const SatSample s = interpK.at(P[0]);
      const double Gk = 800, qppLag = 4.0e4;
      const double ReL = std::max((Gk * (1 - xk[0]) * Dh) / s.muF, 50.0);
      const double PrF = (s.cpF * s.muF) / s.kF;
      const double hL = (dittusBoelterNu(ReL, PrF) * s.kF) / Dh;
      KandlikarInput kin;
      kin.Co = convectionNumber(xk[0], s.rhoG, s.rhoF);
      kin.Bo = std::max(0.0, qppLag) / (Gk * s.hfg);
      kin.FrL = froudeL(Gk, s.rhoF, Dh);
      kin.hL = hL;
      kin.ffl = kandlikarFfl(optsK.fluid).ffl;
      kin.horizontal = true;
      const double exp = kandlikar(kin).h;
      checkClose(rk.channels[0].h[0], exp, "case5b: Kandlikar h == direct kandlikar recompute");
    }
    // Known fluid ⇒ no fallback.
    FakeInterp interpK2;
    interpK2.base = base;
    PackFixture fxk2 = fxk;
    ChannelFieldPack pkk2 = wire(fxk2, std::vector<double>(1, 4.0e4));
    HFieldOptions optsK2 = optsK;
    optsK2.interp = &interpK2;
    optsK2.fluid = "R134a";
    const HFieldResult rk2 = evaluateHField({pkk2}, optsK2);
    check(!rk2.kandlikarFallback, "case5b: known fluid ⇒ no Kandlikar fallback");
  }

  // ============================================================================================
  // Determinism — rerun a representative multi-pack evaluation and compare every output field
  // bit-for-bit. Fresh interp instances mirror the fixture-construction lifetime.
  // ============================================================================================
  {
    auto build = [&](FakeInterp& interp, PackFixture& fx) -> ChannelFieldPack {
      interp.base = base;
      const double Dh = 3e-3, ds = 0.01;
      const std::vector<double> x{-0.1, 0.03, 0.5, 0.97, 1.2};
      const std::vector<double> P(5, 300000);
      const std::vector<double> G(5, 800);
      const std::vector<double> Tf(5, 250);
      fx.bins = makeBins(5, ds, Dh);
      fx.march = makeMarch(x, P, G, Tf);
      fx.faceSolidCell = {0, 1, 2, 3, 4};
      fx.twFace = {258, 258, 258, 258, 258};
      return wire(fx, std::vector<double>(5, 5.0e4));
    };
    FakeInterp iA;
    PackFixture fxA;
    ChannelFieldPack pkA = build(iA, fxA);
    HFieldOptions optsA;
    optsA.interp = &iA;
    optsA.Pcrit = PCRIT;
    optsA.molarMassGPerMol = MOLAR_G;
    optsA.fluid = "R134a";
    optsA.correlation = BoilingCorrelation::GungorWinterton;
    const HFieldResult a = evaluateHField({pkA}, optsA);

    FakeInterp iB;
    PackFixture fxB;
    ChannelFieldPack pkB = build(iB, fxB);
    HFieldOptions optsB = optsA;
    optsB.interp = &iB;
    const HFieldResult b = evaluateHField({pkB}, optsB);

    bool det = a.channels.size() == b.channels.size() &&
               a.correlationRangeHit == b.correlationRangeHit &&
               a.kandlikarFallback == b.kandlikarFallback;
    for (std::size_t k = 0; det && k < a.channels.size(); ++k) {
      const HFieldChannelOut& ca = a.channels[k];
      const HFieldChannelOut& cb = b.channels[k];
      det = det && sameBitsVec(ca.h, cb.h) && sameBitsVec(ca.Tf, cb.Tf) &&
            sameBitsVec(ca.hBinMean, cb.hBinMean) && ca.chf == cb.chf &&
            ca.dryout.flag == cb.dryout.flag && ca.dryout.exitOnly == cb.dryout.exitOnly &&
            ca.dryout.onsetS.has_value() == cb.dryout.onsetS.has_value() &&
            (!ca.dryout.onsetS.has_value() || sameBits(*ca.dryout.onsetS, *cb.dryout.onsetS)) &&
            sameBits(ca.dryout.marginK, cb.dryout.marginK);
    }
    check(det, "determinism: identical bits on rerun");
  }

  std::printf("[hField] self-consistency + sanity checks complete\n");
  return exitCode();
}
