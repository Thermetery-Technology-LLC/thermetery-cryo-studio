// ============================================================================================
// wallFlux_test.cpp (labels cpu;plate) — module gate for the per-face wall-flux closure
// (solveWallFlux / solveFluxBisection) vs the native-owned module reference fixtures
// native/tests/fixtures/modules/wallFlux/<case>.json.
//
// GATE (design §2.3):
//   - qpp, h : ≤ 1e-9 REL (40 ln-bisections leave a ~2e-11 bracket).
//   - chf flag : EXACT (bool).
//   - factors are gwFactors libm outputs : ≤ 2e-13 REL, with the non-libm Bo/ReL/Fr within
//     factors checked BIT-EXACT (a pure IEEE op chain is exact per op — any drift is a port bug).
// Each case is run TWICE and every output re-compared (determinism).
//
// The 8 fixtures cover: baseline; ΔT ≤ 0 (qpp=0, h = lagged-flux GW coeff); runaway/chf (demanded
// flux exceeds the CHF cap, clamped, chf=true); sigma ≤ 0 (CHF cap disabled — only the 1e7 hard cap
// bounds the bracket). Each fixture's `state` object is a GungorWintertonInput MINUS qpp; the solver
// evaluates gwFactors at the lagged flux, so state.qpp is left default.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/plate/channels/correlations.hpp"
#include "cryo/plate/channels/wallFlux.hpp"
#include "golden.hpp"

using cryo::plate::GungorWintertonInput;
using cryo::plate::GWFactors;
using cryo::plate::solveWallFlux;
using cryo::plate::WallFluxInput;
using cryo::plate::WallFluxResult;
using cryo::testing::bitEqualF64;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadModuleCase;

namespace {

// N4 tolerance table (design v3alpha-native-app.md §2.3): qpp/h at ≤ 1e-9 rel, gwFactors libm
// outputs at ≤ 2e-13 rel; Bo/ReL/Fr within factors bit-exact.
constexpr double QH_REL_TOL = 1e-9;
constexpr double FACTORS_REL_TOL = 2e-13;

// Symmetric, zero-safe relative error: |a−b| ≤ rel·max(|a|,|b|), with exact-zero via equality.
double relErr(double got, double expected) {
  if (got == expected) return 0.0;  // covers the exact-zero case (qpp=0 on the ΔT≤0 path)
  const double denom = std::max(std::fabs(got), std::fabs(expected));
  if (denom == 0.0) return 0.0;
  return std::fabs(got - expected) / denom;
}
struct WorstTracker {
  double worst{0.0};
  void note(double got, double expected) { worst = std::max(worst, relErr(got, expected)); }
};

std::vector<double> one(double v) { return std::vector<double>{v}; }

void checkRel(double got, double expected, double relTol, const std::string& what, WorstTracker& w) {
  w.note(got, expected);
  const double e = relErr(got, expected);
  const bool finite = std::isfinite(got) == std::isfinite(expected);
  check(finite && e <= relTol, what,
        "rel=" + std::to_string(e) + " got=" + std::to_string(got) + " expected=" + std::to_string(expected));
}

void checkBitExact(double got, double expected, const std::string& what) {
  check(bitEqualF64(one(got), one(expected)), what,
        "got=" + std::to_string(got) + " expected=" + std::to_string(expected));
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

// Per-output worst-error trackers (report only).
struct Trackers {
  WorstTracker qpp, h;                                       // ≤ 1e-9
  WorstTracker f_hL, f_Xtt, f_E, f_S;                        // libm factors, ≤ 2e-13
  double factorsBitExactWorst{0.0};                          // Bo/ReL/Fr — must stay 0
};
Trackers T;

// Build a WallFluxInput from a fixture's `inputs` block. The `state` object is a
// GungorWintertonInput MINUS qpp (fields G,x,Dh,rhoF,rhoG,muF,muG,kF,PrF,hfg,horizontal,pr,
// mGramsPerMol) — leave qpp default; the solver evaluates gwFactors at the lagged flux.
WallFluxInput readInput(const nlohmann::json& in) {
  const nlohmann::json& s = in.at("state");
  GungorWintertonInput state;
  state.G = s.at("G").get<double>();
  state.x = s.at("x").get<double>();
  state.Dh = s.at("Dh").get<double>();
  // state.qpp left at its default (0) — solveWallFlux never reads it (uses the lagged flux).
  state.rhoF = s.at("rhoF").get<double>();
  state.rhoG = s.at("rhoG").get<double>();
  state.muF = s.at("muF").get<double>();
  state.muG = s.at("muG").get<double>();
  state.kF = s.at("kF").get<double>();
  state.PrF = s.at("PrF").get<double>();
  state.hfg = s.at("hfg").get<double>();
  state.horizontal = s.at("horizontal").get<bool>();
  state.pr = s.at("pr").get<double>();
  state.mGramsPerMol = s.at("mGramsPerMol").get<double>();

  WallFluxInput inp;
  inp.Tw = in.at("Tw").get<double>();
  inp.Tf = in.at("Tf").get<double>();
  inp.state = state;
  inp.laggedQpp = in.at("laggedQpp").get<double>();
  inp.sigma = in.at("sigma").get<double>();
  return inp;
}

// Determinism: two solveWallFlux runs must produce bit-identical outputs for every field.
bool deterministic(const WallFluxInput& inp) {
  const WallFluxResult a = solveWallFlux(inp);
  const WallFluxResult b = solveWallFlux(inp);
  return sameBits(a.qpp, b.qpp) && sameBits(a.h, b.h) && a.chf == b.chf &&
         sameBits(a.factors.ReL, b.factors.ReL) && sameBits(a.factors.hL, b.factors.hL) &&
         sameBits(a.factors.Bo, b.factors.Bo) && sameBits(a.factors.Xtt, b.factors.Xtt) &&
         sameBits(a.factors.E, b.factors.E) && sameBits(a.factors.S, b.factors.S) &&
         sameBits(a.factors.Fr, b.factors.Fr);
}

void runCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("wallFlux", id);
  const nlohmann::json& e = fixture.at("expected");
  const nlohmann::json& ef = e.at("factors");

  const WallFluxInput inp = readInput(fixture.at("inputs"));
  const WallFluxResult r = solveWallFlux(inp);

  // --- qpp, h : ≤ 1e-9 rel ----------------------------------------------------------------
  checkRel(r.qpp, e.at("qpp").get<double>(), QH_REL_TOL, id + ": qpp", T.qpp);
  checkRel(r.h, e.at("h").get<double>(), QH_REL_TOL, id + ": h", T.h);

  // --- chf flag : EXACT -------------------------------------------------------------------
  const bool chfExp = e.at("chf").get<bool>();
  check(r.chf == chfExp, id + ": chf flag exact",
        std::string("got=") + (r.chf ? "true" : "false") + " expected=" + (chfExp ? "true" : "false"));

  // --- factors: non-libm Bo/ReL/Fr BIT-EXACT ----------------------------------------------
  // ReL = G·(1−xClamp)·Dh/muF with a ≥50 clamp (no pow), Bo = qpp/(G·hfg), Fr = G²/(ρ²·g·Dh) —
  // all pure +−×÷, so IEEE-exact on both compilers; any drift is a port bug.
  checkBitExact(r.factors.ReL, ef.at("ReL").get<double>(), id + ": factors.ReL bit-exact (non-libm)");
  checkBitExact(r.factors.Bo, ef.at("Bo").get<double>(), id + ": factors.Bo bit-exact (non-libm)");
  checkBitExact(r.factors.Fr, ef.at("Fr").get<double>(), id + ": factors.Fr bit-exact (non-libm)");
  T.factorsBitExactWorst = std::max(T.factorsBitExactWorst, relErr(r.factors.ReL, ef.at("ReL").get<double>()));
  T.factorsBitExactWorst = std::max(T.factorsBitExactWorst, relErr(r.factors.Bo, ef.at("Bo").get<double>()));
  T.factorsBitExactWorst = std::max(T.factorsBitExactWorst, relErr(r.factors.Fr, ef.at("Fr").get<double>()));

  // --- factors: libm-derived hL/Xtt/E/S : ≤ 2e-13 rel -------------------------------------
  checkRel(r.factors.hL, ef.at("hL").get<double>(), FACTORS_REL_TOL, id + ": factors.hL", T.f_hL);
  checkRel(r.factors.Xtt, ef.at("Xtt").get<double>(), FACTORS_REL_TOL, id + ": factors.Xtt", T.f_Xtt);
  checkRel(r.factors.E, ef.at("E").get<double>(), FACTORS_REL_TOL, id + ": factors.E", T.f_E);
  checkRel(r.factors.S, ef.at("S").get<double>(), FACTORS_REL_TOL, id + ": factors.S", T.f_S);

  // --- determinism: rerun, compare every field bit-for-bit --------------------------------
  check(deterministic(inp), id + ": determinism (identical bits on rerun)");
}

// -------------------------------------------------------------------------------------------
// Native (non-golden) assertion PINNING Q_HARD_CAP (=1e7). The fixtures cover the sigma≤0 branch,
// but none forces the 1e7 HARD cap to be the binding one — a mutation of Q_HARD_CAP would go
// unobserved. Here we disable the CHF (Zuber) cap with sigma=0 so `qHi = Q_HARD_CAP` verbatim, and
// drive a HUGE ΔT (Tw≫Tf) so the demanded flux h(q)·ΔT exceeds 1e7 for all q in the bracket →
// residual(qHi)<0 → solveFluxBisection returns {qHi, runaway=true}. The result must then have
// qpp == Q_HARD_CAP exactly (the cap value flows through unmodified) and chf==true.
void runQHardCapAssert() {
  GungorWintertonInput state;  // GW1_STATE-style property block, all finite/positive.
  state.G = 300.0;
  state.x = 0.2;
  state.Dh = 0.005;
  state.rhoF = 1295.0;
  state.rhoG = 14.4;
  state.muF = 2.67e-4;
  state.muG = 1.07e-5;
  state.kF = 0.092;
  state.PrF = 3.8;
  state.hfg = 1.986e5;
  state.horizontal = true;
  state.pr = 0.072;
  state.mGramsPerMol = 102.0;
  // state.qpp left default (0) — solveWallFlux uses the lagged flux for E/S.

  WallFluxInput inp;
  inp.Tw = 1.0e6;  // enormous wall temperature → ΔT ≫ 0 so demanded flux blows past 1e7.
  inp.Tf = 300.0;
  inp.state = state;
  inp.laggedQpp = 20000.0;  // sane lagged flux for the frozen E/S factors.
  inp.sigma = 0.0;          // ≤ 0 disables the Zuber CHF cap → qHi = Q_HARD_CAP (1e7).

  const WallFluxResult r = solveWallFlux(inp);
  // Bit-exact: the cap value passes through solveFluxBisection's runaway return unmodified.
  checkBitExact(r.qpp, cryo::plate::Q_HARD_CAP,
                "native: runaway clamps qpp to Q_HARD_CAP (1e7) when sigma=0 and ΔT huge");
  check(r.chf, "native: runaway sets chf=true when demanded flux exceeds Q_HARD_CAP",
        std::string("got chf=") + (r.chf ? "true" : "false"));
}

// -------------------------------------------------------------------------------------------
// WP5 hoist parity (mirror of wallFlux.test.ts): the E1 per-face hot loop hoists the per-bin GW
// E/S/hL bundle and hands it to solveWallFlux via WallFluxInput.factors. That MUST be a pure
// no-op — bit-identical to letting the solver recompute gwFactors itself — across the bisection
// (ΔT>0) and the ΔT≤0 short-circuit paths.
void runFactorsHoistAssert() {
  GungorWintertonInput state;  // GW1_STATE-style property block, all finite/positive.
  state.G = 300.0;
  state.x = 0.2;
  state.Dh = 0.005;
  state.rhoF = 1295.0;
  state.rhoG = 14.4;
  state.muF = 2.67e-4;
  state.muG = 1.07e-5;
  state.kF = 0.092;
  state.PrF = 3.8;
  state.hfg = 1.986e5;
  state.horizontal = true;
  state.pr = 0.072;
  state.mGramsPerMol = 102.0;

  const double laggedQpp = 20000.0;
  const double sigma = 0.0106;
  const double twTfPairs[3][2] = {{255.7, 251.3}, {250.0, 250.0}, {245.0, 250.0}};
  for (const auto& twTf : twTfPairs) {
    WallFluxInput base;
    base.Tw = twTf[0];
    base.Tf = twTf[1];
    base.state = state;
    base.laggedQpp = laggedQpp;
    base.sigma = sigma;

    // Same inputs solveWallFlux uses internally: lag = max(0, laggedQpp).
    GungorWintertonInput lagState = state;
    lagState.qpp = std::max(0.0, laggedQpp);
    WallFluxInput hoisted = base;
    hoisted.factors = cryo::plate::gwFactors(lagState);

    const WallFluxResult a = solveWallFlux(base);
    const WallFluxResult b = solveWallFlux(hoisted);
    check(sameBits(a.qpp, b.qpp) && sameBits(a.h, b.h) && a.chf == b.chf &&
              sameBits(a.factors.E, b.factors.E) && sameBits(a.factors.S, b.factors.S) &&
              sameBits(a.factors.hL, b.factors.hL),
          "WP5: caller-frozen factors == internal recompute, bit-for-bit");
  }
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("wallFlux");
    check(!ids.empty(), "wallFlux: at least one module fixture present");
    check(ids.size() == 8, "wallFlux: all 8 fixtures present",
          "found " + std::to_string(ids.size()));
    for (const std::string& id : ids) runCase(id);

    // Native (non-golden) assertion pinning the 1e7 hard cap as the binding runaway clamp.
    runQHardCapAssert();

    // WP5: caller-frozen per-bin GW factors == internal recompute (pure hoist).
    runFactorsHoistAssert();

    std::printf("[wallFlux] ran %zu module case(s)\n", ids.size());
    std::printf("[wallFlux] worst rel error (gates: qpp/h 1e-9, factors 2e-13):\n");
    std::printf("  qpp             %.3e\n", T.qpp.worst);
    std::printf("  h               %.3e\n", T.h.worst);
    std::printf("  factors.hL      %.3e\n", T.f_hL.worst);
    std::printf("  factors.Xtt     %.3e\n", T.f_Xtt.worst);
    std::printf("  factors.E       %.3e\n", T.f_E.worst);
    std::printf("  factors.S       %.3e\n", T.f_S.worst);
    std::printf("  [bit-exact Bo/ReL/Fr worst rel]  %.3e (must be 0)\n", T.factorsBitExactWorst);
  } catch (const std::exception& ex) {
    fail("wallFlux_test threw", ex.what());
  }
  return exitCode();
}
