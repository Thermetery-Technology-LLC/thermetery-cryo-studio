// ============================================================================================
// correlations_test.cpp (labels cpu;plate) — module gate for the single/two-phase heat-transfer
// correlations (dittusBoelterNu, gnielinskiNu, singlePhaseNu, cooperPoolH, froudeL, gwFactors,
// gungorWinterton, kandlikarFfl, convectionNumber, kandlikar, zuberCHF) against the native-owned
// reference fixtures under native/tests/fixtures/modules/correlations/<case>.json.
//
// GATE (design §2.3):
//   - libm-derived outputs (anything through std::pow/log/log10/exp/sqrt) : ≤ 2e-13 REL.
//   - pure +−×÷√ intermediates that the fixtures expose (Bo = qpp/(G·hfg), ReL before any pow,
//     Fr/FrL) : BIT-EXACT (bitEqualF64) — a pure IEEE op chain is exact per op on both
//     compilers, so any drift there is a port bug, not libm.
//   - kandlikarFfl / KANDLIKAR_FFL values : exact.
// Each case is run TWICE and every output re-compared (determinism).
//
// The 7 fixtures have THREE shapes, dispatched by caseId:
//   - correlations-kandlikar-ffl-table : inputs{fluids:[…]} → expected{<fluid>:{ffl,fallback}}.
//   - correlations-panel-*             : one named state record → intermediates + finals.
//   - correlations-sweep-200           : expected.points[] = array of {inputs + outputs}.
// The panel and sweep points are both produced by the TS `correlationPanelPoint` builder, so the
// per-point evaluation logic is shared (evalPoint) between the two shapes.
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "cryo/plate/channels/correlations.hpp"
#include "golden.hpp"

using cryo::plate::churchillChuVerticalNu;
using cryo::plate::convectionNumber;
using cryo::plate::cooperPoolH;
using cryo::plate::dittusBoelterNu;
using cryo::plate::froudeL;
using cryo::plate::gnielinskiNu;
using cryo::plate::horizontalPlateNu;
using cryo::plate::rayleigh;
using cryo::plate::gungorWinterton;
using cryo::plate::GungorWintertonInput;
using cryo::plate::GungorWintertonResult;
using cryo::plate::GWFactors;
using cryo::plate::gwFactors;
using cryo::plate::kandlikar;
using cryo::plate::KandlikarFflResult;
using cryo::plate::kandlikarFfl;
using cryo::plate::KandlikarInput;
using cryo::plate::KandlikarResult;
using cryo::plate::singlePhaseNu;
using cryo::plate::zuberCHF;
using cryo::testing::bitEqualF64;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadModuleCase;

namespace {

// Module tolerance from the N4 tolerance table (design v3alpha-native-app.md §2.3): every
// libm-derived correlation output is gated at ≤ 2e-13 relative. Non-libm intermediates are
// bit-checked separately (see BIT_EXACT flag on the anchor descriptors below).
constexpr double REL_TOL = 2e-13;

// -------------------------------------------------------------------------------------------
// Relative-error gate for a single scalar. Mirrors the TS expectRel(|got/expected−1| ≤ rel)
// but symmetric and zero-safe: |a−b| ≤ rel·max(|a|,|b|), with exact-zero handled by equality.
// -------------------------------------------------------------------------------------------
double relErr(double got, double expected) {
  if (got == expected) return 0.0;  // covers the exact-zero case (Bo=0, cooperFinal=0, …)
  const double denom = std::max(std::fabs(got), std::fabs(expected));
  if (denom == 0.0) return 0.0;
  return std::fabs(got - expected) / denom;
}

// Track the worst relative error observed per logical function so the final report can name it.
struct WorstTracker {
  double worst{0.0};
  void note(double got, double expected) { worst = std::max(worst, relErr(got, expected)); }
};

// One scalar in a one-element vector, for bitEqualF64's NaN-canonical bit-identity check.
std::vector<double> one(double v) { return std::vector<double>{v}; }

// A relative-tolerance scalar gate that also records the worst error into a tracker.
void checkRel(double got, double expected, const std::string& what, WorstTracker& w) {
  w.note(got, expected);
  const double e = relErr(got, expected);
  const bool finite = std::isfinite(got) == std::isfinite(expected);
  check(finite && e <= REL_TOL, what,
        "rel=" + std::to_string(e) + " got=" + std::to_string(got) + " expected=" + std::to_string(expected));
}

// A BIT-EXACT scalar gate (for the pure +−×÷√ intermediates: Bo, ReL-before-pow, Fr/FrL).
void checkBitExact(double got, double expected, const std::string& what) {
  check(bitEqualF64(one(got), one(expected)), what,
        "got=" + std::to_string(got) + " expected=" + std::to_string(expected));
}

// -------------------------------------------------------------------------------------------
// The fixed GW1 property block the TS builder embeds in every panel / sweep point
// (the retired TypeScript fixture exporter's GW1_STATE). Only G, x, Dh, qpp, pr, and horizontal
// vary per point.
// -------------------------------------------------------------------------------------------
struct PointInputs {
  double Dh, G, x, qpp, rhoF, rhoG, muF, muG, kF, PrF, hfg, pr, mGramsPerMol;
  bool horizontal;
};

// Everything the TS correlationPanelPoint() computes for one input record. Field names mirror
// the fixture keys 1:1.
struct PointOutputs {
  // gwFactors intermediates
  double ReL, hL, Bo, Xtt, E, S, Fr;
  // Kandlikar-side + single-phase + Zuber intermediates
  double Co, FrL, dbNu, gnNu, spNu2300, spNu4000, zuber;
  // finals
  double gwFinal, cooperFinal, kandFinal, kandConvective, kandNucleate;
};

// 1:1 reimplementation of the retired TypeScript fixture exporter's correlationPanelPoint():
// call each correlation with
// exactly the argument the TS builder passed (note dbNu uses factors.ReL, gnNu uses 1e4, the
// spNu anchors use 2300/4000, zuber uses sigma=0.0106, kandlikar uses ffl=1.63).
PointOutputs evalPoint(const PointInputs& in) {
  GungorWintertonInput gwFull;
  gwFull.G = in.G;
  gwFull.x = in.x;
  gwFull.Dh = in.Dh;
  gwFull.qpp = in.qpp;
  gwFull.rhoF = in.rhoF;
  gwFull.rhoG = in.rhoG;
  gwFull.muF = in.muF;
  gwFull.muG = in.muG;
  gwFull.kF = in.kF;
  gwFull.PrF = in.PrF;
  gwFull.hfg = in.hfg;
  gwFull.horizontal = in.horizontal;
  gwFull.pr = in.pr;
  gwFull.mGramsPerMol = in.mGramsPerMol;

  const GWFactors factors = gwFactors(gwFull);
  const GungorWintertonResult gw = gungorWinterton(gwFull);
  const double cooper = cooperPoolH(in.pr, in.mGramsPerMol, in.qpp);
  const double Co = convectionNumber(in.x, in.rhoG, in.rhoF);
  const double Bo = factors.Bo;
  const double FrL = froudeL(in.G, in.rhoF, in.Dh);
  KandlikarInput ki;
  ki.Co = Co;
  ki.Bo = Bo;
  ki.FrL = FrL;
  ki.hL = factors.hL;
  ki.ffl = 1.63;
  ki.horizontal = in.horizontal;
  const KandlikarResult kandRes = kandlikar(ki);
  const double dbNu = dittusBoelterNu(factors.ReL, in.PrF);
  const double gnNu = gnielinskiNu(1e4, in.PrF);
  const double spNu2300 = singlePhaseNu(2300, in.PrF);
  const double spNu4000 = singlePhaseNu(4000, in.PrF);
  const double zuber = zuberCHF(in.rhoF, in.rhoG, in.hfg, 0.0106);

  PointOutputs o;
  o.ReL = factors.ReL;
  o.hL = factors.hL;
  o.Bo = Bo;
  o.Xtt = factors.Xtt;
  o.E = factors.E;
  o.S = factors.S;
  o.Fr = factors.Fr;
  o.Co = Co;
  o.FrL = FrL;
  o.dbNu = dbNu;
  o.gnNu = gnNu;
  o.spNu2300 = spNu2300;
  o.spNu4000 = spNu4000;
  o.zuber = zuber;
  o.gwFinal = gw.h;
  o.cooperFinal = cooper;
  o.kandFinal = kandRes.h;
  o.kandConvective = kandRes.convective;
  o.kandNucleate = kandRes.nucleate;
  return o;
}

// The retired TypeScript fixture exporter's fixed GW1_STATE properties. Applied to sweep points,
// which carry only the varying fields.
PointInputs gw1Base() {
  PointInputs p;
  p.Dh = 0.005;
  p.G = 300;
  p.x = 0.2;
  p.qpp = 20000;
  p.rhoF = 1295;
  p.rhoG = 14.4;
  p.muF = 2.67e-4;
  p.muG = 1.07e-5;
  p.kF = 0.092;
  p.PrF = 3.8;
  p.hfg = 1.986e5;
  p.pr = 0.072;
  p.mGramsPerMol = 102;
  p.horizontal = true;
  return p;
}
// -------------------------------------------------------------------------------------------
// Determinism: two evalPoint runs must produce bit-identical outputs for every field.
// -------------------------------------------------------------------------------------------
bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool deterministicPoint(const PointInputs& in) {
  const PointOutputs a = evalPoint(in);
  const PointOutputs b = evalPoint(in);
  return sameBits(a.ReL, b.ReL) && sameBits(a.hL, b.hL) && sameBits(a.Bo, b.Bo) &&
         sameBits(a.Xtt, b.Xtt) && sameBits(a.E, b.E) && sameBits(a.S, b.S) && sameBits(a.Fr, b.Fr) &&
         sameBits(a.Co, b.Co) && sameBits(a.FrL, b.FrL) && sameBits(a.dbNu, b.dbNu) &&
         sameBits(a.gnNu, b.gnNu) && sameBits(a.spNu2300, b.spNu2300) &&
         sameBits(a.spNu4000, b.spNu4000) && sameBits(a.zuber, b.zuber) &&
         sameBits(a.gwFinal, b.gwFinal) && sameBits(a.cooperFinal, b.cooperFinal) &&
         sameBits(a.kandFinal, b.kandFinal) && sameBits(a.kandConvective, b.kandConvective) &&
         sameBits(a.kandNucleate, b.kandNucleate);
}

// -------------------------------------------------------------------------------------------
// Per-function worst-error trackers (report only). One per logical correlation the fixtures
// exercise; the BIT-EXACT intermediates (Bo, ReL, Fr) are checked separately and must be 0.
// -------------------------------------------------------------------------------------------
struct Trackers {
  WorstTracker dittusBoelterNu, gnielinskiNu, singlePhaseNu, cooperPoolH, gwFactors_hL, gwFactors_Xtt,
      gwFactors_E, gwFactors_S, gungorWinterton, convectionNumber, kandlikar, zuberCHF;
  double bitExactWorst{0.0};  // must stay 0 — records any drift in Bo/ReL/Fr (report only).
};
Trackers T;

// -------------------------------------------------------------------------------------------
// Panel fixtures: a single named state record + full intermediates + finals.
// -------------------------------------------------------------------------------------------
PointInputs readState(const nlohmann::json& s) {
  PointInputs p;
  p.Dh = s.at("Dh").get<double>();
  p.G = s.at("G").get<double>();
  p.x = s.at("x").get<double>();
  p.qpp = s.at("qpp").get<double>();
  p.rhoF = s.at("rhoF").get<double>();
  p.rhoG = s.at("rhoG").get<double>();
  p.muF = s.at("muF").get<double>();
  p.muG = s.at("muG").get<double>();
  p.kF = s.at("kF").get<double>();
  p.PrF = s.at("PrF").get<double>();
  p.hfg = s.at("hfg").get<double>();
  p.pr = s.at("pr").get<double>();
  p.mGramsPerMol = s.at("mGramsPerMol").get<double>();
  p.horizontal = s.at("horizontal").get<bool>();
  return p;
}

void runPanelCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("correlations", id);
  const nlohmann::json& e = fixture.at("expected");
  const nlohmann::json& im = e.at("intermediates");

  const PointInputs in = readState(fixture.at("inputs"));
  const PointOutputs o = evalPoint(in);

  // --- BIT-EXACT non-libm intermediates (pure +−×÷√): Bo, ReL, Fr, FrL --------------------
  // ReL = G·(1−xClamp)·Dh/muF with a ≥50 clamp — no pow, so IEEE-exact. Fr = G²/(ρ²·g·Dh).
  // Bo = qpp/(G·hfg). All three must match to the last bit on both compilers.
  checkBitExact(o.ReL, im.at("ReL").get<double>(), id + ": ReL bit-exact (non-libm)");
  checkBitExact(o.Bo, im.at("Bo").get<double>(), id + ": Bo bit-exact (non-libm)");
  checkBitExact(o.Fr, im.at("Fr").get<double>(), id + ": Fr bit-exact (non-libm)");
  checkBitExact(o.FrL, im.at("FrL").get<double>(), id + ": FrL bit-exact (non-libm)");
  T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.ReL, im.at("ReL").get<double>()));
  T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.Bo, im.at("Bo").get<double>()));
  T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.Fr, im.at("Fr").get<double>()));

  // --- libm-derived intermediates (≤ 2e-13 rel) -------------------------------------------
  checkRel(o.hL, im.at("hL").get<double>(), id + ": hL", T.gwFactors_hL);
  checkRel(o.Xtt, im.at("Xtt").get<double>(), id + ": Xtt", T.gwFactors_Xtt);
  checkRel(o.E, im.at("E").get<double>(), id + ": E", T.gwFactors_E);
  checkRel(o.S, im.at("S").get<double>(), id + ": S", T.gwFactors_S);
  checkRel(o.Co, im.at("Co").get<double>(), id + ": Co", T.convectionNumber);
  checkRel(o.dbNu, im.at("dbNu").get<double>(), id + ": dbNu", T.dittusBoelterNu);
  checkRel(o.gnNu, im.at("gnNu").get<double>(), id + ": gnNu", T.gnielinskiNu);
  checkRel(o.spNu2300, im.at("spNu2300").get<double>(), id + ": spNu2300", T.singlePhaseNu);
  checkRel(o.spNu4000, im.at("spNu4000").get<double>(), id + ": spNu4000", T.singlePhaseNu);
  checkRel(o.zuber, im.at("zuber").get<double>(), id + ": zuber", T.zuberCHF);

  // --- finals (≤ 2e-13 rel) ---------------------------------------------------------------
  checkRel(o.gwFinal, e.at("gwFinal").get<double>(), id + ": gwFinal", T.gungorWinterton);
  checkRel(o.cooperFinal, e.at("cooperFinal").get<double>(), id + ": cooperFinal", T.cooperPoolH);
  checkRel(o.kandFinal, e.at("kandFinal").get<double>(), id + ": kandFinal", T.kandlikar);
  checkRel(o.kandConvective, e.at("kandConvective").get<double>(), id + ": kandConvective", T.kandlikar);
  checkRel(o.kandNucleate, e.at("kandNucleate").get<double>(), id + ": kandNucleate", T.kandlikar);

  check(deterministicPoint(in), id + ": determinism (identical bits on rerun)");
}

// -------------------------------------------------------------------------------------------
// Sweep fixture: expected.points[] each carrying its varying inputs + a subset of outputs.
// -------------------------------------------------------------------------------------------
void runSweepCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("correlations", id);
  const nlohmann::json& points = fixture.at("expected").at("points");
  check(!points.empty(), id + ": sweep has points");

  size_t nDeterministic = 0;
  for (const auto& pt : points) {
    PointInputs in = gw1Base();
    in.G = pt.at("G").get<double>();
    in.x = pt.at("x").get<double>();
    in.Dh = pt.at("Dh").get<double>();
    in.qpp = pt.at("qpp").get<double>();
    in.pr = pt.at("pr").get<double>();
    in.horizontal = pt.at("horizontal").get<int>() != 0;

    const PointOutputs o = evalPoint(in);
    const std::string tag = id + " n=" + std::to_string(pt.at("n").get<int>());

    // BIT-EXACT non-libm: ReL, Bo, Fr.
    checkBitExact(o.ReL, pt.at("ReL").get<double>(), tag + ": ReL bit-exact (non-libm)");
    checkBitExact(o.Bo, pt.at("Bo").get<double>(), tag + ": Bo bit-exact (non-libm)");
    checkBitExact(o.Fr, pt.at("Fr").get<double>(), tag + ": Fr bit-exact (non-libm)");
    T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.ReL, pt.at("ReL").get<double>()));
    T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.Bo, pt.at("Bo").get<double>()));
    T.bitExactWorst = std::max(T.bitExactWorst, relErr(o.Fr, pt.at("Fr").get<double>()));

    // libm-derived: Xtt, E, S, Co, gwFinal, cooperFinal, kandFinal.
    checkRel(o.Xtt, pt.at("Xtt").get<double>(), tag + ": Xtt", T.gwFactors_Xtt);
    checkRel(o.E, pt.at("E").get<double>(), tag + ": E", T.gwFactors_E);
    checkRel(o.S, pt.at("S").get<double>(), tag + ": S", T.gwFactors_S);
    checkRel(o.Co, pt.at("Co").get<double>(), tag + ": Co", T.convectionNumber);
    checkRel(o.gwFinal, pt.at("gwFinal").get<double>(), tag + ": gwFinal", T.gungorWinterton);
    checkRel(o.cooperFinal, pt.at("cooperFinal").get<double>(), tag + ": cooperFinal", T.cooperPoolH);
    checkRel(o.kandFinal, pt.at("kandFinal").get<double>(), tag + ": kandFinal", T.kandlikar);

    if (deterministicPoint(in)) ++nDeterministic;
  }
  check(nDeterministic == points.size(), id + ": determinism over all sweep points",
        std::to_string(nDeterministic) + "/" + std::to_string(points.size()) + " reproduced identically");
}

// -------------------------------------------------------------------------------------------
// Ffl table fixture: inputs{fluids:[…]} → expected{<fluid>:{ffl,fallback}} (exact).
// -------------------------------------------------------------------------------------------
void runFflTableCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("correlations", id);
  const nlohmann::json& e = fixture.at("expected");
  const nlohmann::json& fluids = fixture.at("inputs").at("fluids");
  check(!fluids.empty(), id + ": ffl table has fluids");

  for (const auto& fj : fluids) {
    const std::string fluid = fj.get<std::string>();
    const KandlikarFflResult got = kandlikarFfl(fluid);
    const nlohmann::json& want = e.at(fluid);
    const double fflExp = want.at("ffl").get<double>();
    const bool fbExp = want.at("fallback").get<bool>();
    // Ffl table values are EXACT (bit-identical literals) — gate bit-exact, not tolerance.
    checkBitExact(got.ffl, fflExp, id + ": " + fluid + " ffl exact");
    check(got.fallback == fbExp, id + ": " + fluid + " fallback flag",
          std::string("got=") + (got.fallback ? "true" : "false"));
  }

  // Determinism: rerun every lookup, compare bits + flag.
  bool det = true;
  for (const auto& fj : fluids) {
    const std::string fluid = fj.get<std::string>();
    const KandlikarFflResult a = kandlikarFfl(fluid);
    const KandlikarFflResult b = kandlikarFfl(fluid);
    det = det && sameBits(a.ffl, b.ffl) && a.fallback == b.fallback;
  }
  check(det, id + ": determinism (identical lookups on rerun)");
}

void runCase(const std::string& id) {
  if (id == "correlations-kandlikar-ffl-table") {
    runFflTableCase(id);
  } else if (id == "correlations-sweep-200") {
    runSweepCase(id);
  } else {
    // correlations-panel-*
    runPanelCase(id);
  }
}

// -------------------------------------------------------------------------------------------
// Native (non-golden) branch assertions. The panel/sweep fixtures only exercise singlePhaseNu at
// its two BLEND ENDPOINTS (Re=2300, Re=4000) and never construct an input whose x/pr lands on a
// clamp boundary, so the three early-return / clamp branches below are otherwise untested — an
// adversarial mutation of them (dropping the Re<2300 laminar return, the Re>4000 turbulent return,
// or the X_MIN quality/pr clamps) would slip past the goldens. Each expected value is computed HERE
// from the documented rule (design §2.3 / correlations.cpp), not read from a fixture, and every
// pair below is BIT-IDENTICAL by construction (same literal or same op-chain on the same clamped
// argument) — so we gate bit-exact, which is strictly tighter than the requested ≤1e-13.
void runNativeBranchAsserts() {
  const double Pr = 3.8;  // representative liquid Prandtl (matches GW1_STATE PrF)

  // (a) Pure-laminar early return: singlePhaseNu(Re<2300) == LAMINAR_NU (4.36) exactly.
  //     Re=1000 is strictly below 2300, so the `if (Re < 2300) return LAMINAR_NU;` branch fires
  //     and the returned value is the LAMINAR_NU literal itself — bit-identical.
  checkBitExact(singlePhaseNu(1000.0, Pr), cryo::plate::LAMINAR_NU,
                "native: singlePhaseNu(1000,Pr)==LAMINAR_NU (pure-laminar Re<2300 early return)");

  // (b) Pure-turbulent early return: singlePhaseNu(Re>4000) == gnielinskiNu(Re,Pr) exactly.
  //     Re=1e4 is strictly above 4000, so `if (Re > 4000) return gnielinskiNu(Re, Pr);` fires and
  //     returns gnielinskiNu called with the identical (Re,Pr) — bit-identical, no blend arithmetic.
  checkBitExact(singlePhaseNu(1.0e4, Pr), gnielinskiNu(1.0e4, Pr),
                "native: singlePhaseNu(1e4,Pr)==gnielinskiNu(1e4,Pr) (pure-turbulent Re>4000 early return)");

  // (c) Quality clamp in convectionNumber: x is clamped into [X_MIN, 1-X_MIN] = [1e-6, 1-1e-6].
  //     X_MIN is internal, so we prove the clamp by equality of a below-boundary x vs the boundary
  //     x: both clamp to the SAME clamped quality, then run the identical op-chain → bit-identical.
  //     rhoG/rhoF are sane R134a-ish vapor/liquid densities (kg/m³).
  const double rhoG = 14.4;
  const double rhoF = 1295.0;
  checkBitExact(convectionNumber(1e-7, rhoG, rhoF), convectionNumber(1e-6, rhoG, rhoF),
                "native: convectionNumber x clamped below to X_MIN (1e-7 == 1e-6)");
  checkBitExact(convectionNumber(1 - 1e-7, rhoG, rhoF), convectionNumber(1 - 1e-6, rhoG, rhoF),
                "native: convectionNumber x clamped above to 1-X_MIN (1-1e-7 == 1-1e-6)");

  // (d) pr clamp in cooperPoolH: READ correlations.cpp confirms cooperPoolH DOES clamp pr into
  //     [X_MIN, 1-X_MIN] = [1e-6, 1-1e-6] (the `prC = pr<X_MIN ? X_MIN : pr>1-X_MIN ? 1-X_MIN : pr`
  //     ternary), identical bounds to the quality clamp. Same proof-by-equality: below-boundary pr
  //     vs boundary pr both clamp to the same prC → bit-identical h. M in g/mol, q in W/m².
  const double M = 102.0;      // R134a molar mass, g/mol (Cooper convention)
  const double q = 20000.0;    // sane wall flux, W/m²
  checkBitExact(cooperPoolH(1e-7, M, q), cooperPoolH(1e-6, M, q),
                "native: cooperPoolH pr clamped below to X_MIN (1e-7 == 1e-6)");
  checkBitExact(cooperPoolH(1 - 1e-7, M, q), cooperPoolH(1 - 1e-6, M, q),
                "native: cooperPoolH pr clamped above to 1-X_MIN (1-1e-7 == 1-1e-6)");

  // (e) E7α natural-convection branches (D-E7-6 / review parity F1). The three nat-convection
  //     correlations added in E7α are NOT hit by the panel/sweep fixtures nor the dryice golden
  //     (whose Ra keeps it in the 0.54 up-branch, dir 5), so the 0.27 (dir-4 hot-face-down) and
  //     0.15 (Ra>1e7 up) branches, the churchill-chu conduction floor, the rayleigh guards, and
  //     the horizontalPlateNu conduction floor were otherwise native-dark. These mirror the web
  //     unit values in bath/engine.test.ts:106-126 and are bit-identical by construction (same
  //     literal/op-chain the correlation runs internally).
  //   churchill-chu conduction floor at Ra=0: Nu = 0.825².
  checkBitExact(churchillChuVerticalNu(0.0, 10.0), 0.825 * 0.825,
                "native: churchillChuVerticalNu(0,Pr)==0.825² (Ra≤0 conduction floor)");
  //   McAdams hot-face-up: 0.54·Ra^¼ (Ra≤1e7) and the 0.15·Ra^⅓ switch (Ra>1e7).
  checkBitExact(horizontalPlateNu(1.0e6, true), 0.54 * std::pow(1.0e6, 1.0 / 4.0),
                "native: horizontalPlateNu(1e6,up)==0.54·Ra^¼ (up 0.54 branch)");
  checkBitExact(horizontalPlateNu(1.0e8, true), 0.15 * std::pow(1.0e8, 1.0 / 3.0),
                "native: horizontalPlateNu(1e8,up)==0.15·Ra^⅓ (up Ra>1e7 branch)");
  //   McAdams hot-face-down (dir 4): the single 0.27·Ra^¼ branch.
  checkBitExact(horizontalPlateNu(1.0e6, false), 0.27 * std::pow(1.0e6, 1.0 / 4.0),
                "native: horizontalPlateNu(1e6,down)==0.27·Ra^¼ (down dir-4 branch)");
  //   Conduction floor (rev. 2026-07-16 post-α-review, physics#2): a low-Ra face floors Nu at 1.
  checkBitExact(horizontalPlateNu(1.0, true), 1.0,
                "native: horizontalPlateNu(1,up)==1 (conduction floor binds)");
  checkBitExact(horizontalPlateNu(1.0, false), 1.0,
                "native: horizontalPlateNu(1,down)==1 (conduction floor binds)");
  //   Rayleigh value + the no-buoyant-drive guard (dT≤0 ⇒ 0).
  checkBitExact(rayleigh(1e-3, 20.0, 0.05, 10.0, 1e-6),
                (9.81 * 1e-3 * 20.0 * 0.05 * 0.05 * 0.05 * 10.0) / (1e-6 * 1e-6),
                "native: rayleigh = g·β·ΔT·Lc³·Pr/ν²");
  checkBitExact(rayleigh(1e-3, -5.0, 0.05, 10.0, 1e-6), 0.0,
                "native: rayleigh(dT<0)==0 (no buoyant drive)");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("correlations");
    check(!ids.empty(), "correlations: at least one module fixture present");
    for (const std::string& id : ids) runCase(id);

    // Native (non-golden) assertions pinning the singlePhaseNu early returns and the
    // quality/pr X_MIN clamps that the fixtures do not otherwise exercise.
    runNativeBranchAsserts();

    std::printf("[correlations] ran %zu module case(s)\n", ids.size());
    std::printf("[correlations] worst rel error per function (gate 2e-13):\n");
    std::printf("  dittusBoelterNu   %.3e\n", T.dittusBoelterNu.worst);
    std::printf("  gnielinskiNu      %.3e\n", T.gnielinskiNu.worst);
    std::printf("  singlePhaseNu     %.3e\n", T.singlePhaseNu.worst);
    std::printf("  cooperPoolH       %.3e\n", T.cooperPoolH.worst);
    std::printf("  gwFactors.hL      %.3e\n", T.gwFactors_hL.worst);
    std::printf("  gwFactors.Xtt     %.3e\n", T.gwFactors_Xtt.worst);
    std::printf("  gwFactors.E       %.3e\n", T.gwFactors_E.worst);
    std::printf("  gwFactors.S       %.3e\n", T.gwFactors_S.worst);
    std::printf("  gungorWinterton   %.3e\n", T.gungorWinterton.worst);
    std::printf("  convectionNumber  %.3e\n", T.convectionNumber.worst);
    std::printf("  kandlikar         %.3e\n", T.kandlikar.worst);
    std::printf("  zuberCHF          %.3e\n", T.zuberCHF.worst);
    std::printf("  [bit-exact Bo/ReL/Fr worst rel]  %.3e (must be 0)\n", T.bitExactWorst);
  } catch (const std::exception& ex) {
    fail("correlations_test threw", ex.what());
  }
  return exitCode();
}
