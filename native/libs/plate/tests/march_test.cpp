// ============================================================================================
// march_test.cpp (labels cpu;plate) — module gate for the single-channel forward two-phase
// march (marchChannel) against native-owned reference fixtures under
// native/tests/fixtures/modules/march/<case>.json.
//
// GATE (design v3alpha-native-app.md §2.3):
//   - profiles P/h/x/Tf/G : ≤ 1e-11 REL
//   - exit fields (P,h,quality,superheat) : ≤ 1e-11 REL; quality null ⇒ nullopt (EXACT)
//   - dP : ≤ 1e-10 REL
//   - charge : ≤ 1e-11 REL
//   - pressureFloored : EXACT (bool)
// Each case is run TWICE and every output re-compared (determinism).
//
// The 6 fixtures cover: energy-invariant/linear base; all-liquid adiabatic (subcooled 5K);
// two-phase P-dependent Tsat glide (tSlopePerPa=1e-4); vapor adiabatic; pressure-floor clamp
// (absurdly tight channel ⇒ pressureFloored=true); superheated exit (quality null + superheat).
//
// The fixtures inject a FAKE interp, NOT a real SatInterp — replicated below byte-for-byte from
// src/engine/plate/channels/march.test.ts `fakeInterp` (the retired TypeScript fixture
// exporter's `marchFakeInterp`):
//   at(P) = { ...base, Tbubble: T, Tdew: T }, T = 250 + tSlopePerPa*(P − pRef), pRef = 300000;
//   clampedLow/High = false. `base` is the fixture's satSample (hfg carried verbatim).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"
#include "cryo/plate/channels/march.hpp"
#include "cryo/plate/channels/satTable.hpp"
#include "golden.hpp"

using cryo::plate::ChannelBins;
using cryo::plate::ISatInterp;
using cryo::plate::marchChannel;
using cryo::plate::MarchInput;
using cryo::plate::MarchResult;
using cryo::plate::SatSample;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadF64Array;
using cryo::testing::loadModuleCase;

namespace {

// N4 tolerance table (design v3alpha-native-app.md §2.3).
constexpr double PROFILE_REL_TOL = 1e-11;  // P/h/x/Tf/G
constexpr double EXIT_REL_TOL = 1e-11;     // exit.P/h/quality/superheat
constexpr double DP_REL_TOL = 1e-10;       // dP
constexpr double CHARGE_REL_TOL = 1e-11;   // charge

// The fixtures' fake saturation interpolator — a byte-for-byte copy of march.test.ts fakeInterp
// (constant properties + optionally P-dependent saturation T). pRef fixed at 300000.
struct FakeInterp : ISatInterp {
  SatSample base;
  double tSlopePerPa;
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

// Symmetric, zero-safe relative error: |a−b| / max(|a|,|b|), with exact-zero via equality.
double relErr(double got, double expected) {
  if (got == expected) return 0.0;
  const double denom = std::max(std::fabs(got), std::fabs(expected));
  if (denom == 0.0) return 0.0;
  return std::fabs(got - expected) / denom;
}
struct WorstTracker {
  double worst{0.0};
  void note(double got, double expected) { worst = std::max(worst, relErr(got, expected)); }
};

// Per-output worst-error trackers (report only).
struct Trackers {
  WorstTracker P, h, x, Tf, G;                        // profiles ≤ 1e-11
  WorstTracker exitP, exitH, exitQuality, superheat;  // exit ≤ 1e-11
  WorstTracker dP;                                     // ≤ 1e-10
  WorstTracker charge;                                // ≤ 1e-11
};
Trackers T;

void checkRel(double got, double expected, double relTol, const std::string& what, WorstTracker& w) {
  w.note(got, expected);
  const double e = relErr(got, expected);
  const bool finite = std::isfinite(got) == std::isfinite(expected);
  check(finite && e <= relTol, what,
        "rel=" + std::to_string(e) + " got=" + std::to_string(got) +
            " expected=" + std::to_string(expected));
}

void checkArrayRel(const std::vector<double>& got, const std::vector<double>& expected,
                   double relTol, const std::string& what, WorstTracker& w) {
  if (got.size() != expected.size()) {
    fail(what, "size mismatch got=" + std::to_string(got.size()) +
                   " expected=" + std::to_string(expected.size()));
    return;
  }
  for (std::size_t i = 0; i < got.size(); i++) {
    checkRel(got[i], expected[i], relTol, what + "[" + std::to_string(i) + "]", w);
  }
}

// Reconstruct ChannelBins from the serialized fixture bins block (serializeMarchInputForFixture:
// nBins/ds/L/A[]/Pw[]/Dh[]/volume/avgDh/branched — the sOfCell/binOfCell/binOfFace typed arrays
// are NOT serialized and march never reads them, so they stay empty). marchChannel consumes
// nBins, ds, A[j] (G=mdot/A_j and charge/acceleration) and Dh[j] (per-bin LineSpec).
ChannelBins readBins(const nlohmann::json& b) {
  ChannelBins bins;
  bins.nBins = b.at("nBins").get<int64_t>();
  bins.ds = b.at("ds").get<double>();
  bins.L = b.at("L").get<double>();
  bins.A = loadF64Array(b.at("A"));
  bins.Pw = loadF64Array(b.at("Pw"));
  bins.Dh = loadF64Array(b.at("Dh"));
  bins.volume = b.at("volume").get<double>();
  bins.avgDh = b.at("avgDh").get<double>();
  bins.branched = b.at("branched").get<bool>();
  return bins;
}

// Build the FakeInterp's constant-property base sample from the fixture's satSample block.
SatSample readSatSample(const nlohmann::json& s) {
  SatSample sample;
  sample.Tbubble = s.at("Tbubble").get<double>();
  sample.Tdew = s.at("Tdew").get<double>();
  sample.hF = s.at("hF").get<double>();
  sample.hG = s.at("hG").get<double>();
  sample.rhoF = s.at("rhoF").get<double>();
  sample.rhoG = s.at("rhoG").get<double>();
  sample.muF = s.at("muF").get<double>();
  sample.muG = s.at("muG").get<double>();
  sample.kF = s.at("kF").get<double>();
  sample.kG = s.at("kG").get<double>();
  sample.cpF = s.at("cpF").get<double>();
  sample.cpG = s.at("cpG").get<double>();
  sample.sigma = s.at("sigma").get<double>();
  sample.hfg = s.at("hfg").get<double>();
  return sample;
}

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }

bool sameBitsVec(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); i++)
    if (!sameBits(a[i], b[i])) return false;
  return true;
}

// Determinism: two marchChannel runs must produce bit-identical outputs for every field.
// The interp is stateless per-call, but each run gets a fresh FakeInterp instance to mirror the
// fixture-construction lifetime exactly.
bool deterministic(const MarchInput& inpA, const MarchInput& inpB) {
  const MarchResult a = marchChannel(inpA);
  const MarchResult b = marchChannel(inpB);
  const bool qEq =
      a.exit.quality.has_value() == b.exit.quality.has_value() &&
      (!a.exit.quality.has_value() || sameBits(*a.exit.quality, *b.exit.quality));
  return sameBitsVec(a.P, b.P) && sameBitsVec(a.h, b.h) && sameBitsVec(a.x, b.x) &&
         sameBitsVec(a.Tf, b.Tf) && sameBitsVec(a.G, b.G) && sameBits(a.exit.P, b.exit.P) &&
         sameBits(a.exit.h, b.exit.h) && qEq && sameBits(a.exit.superheat, b.exit.superheat) &&
         sameBits(a.dP, b.dP) && sameBits(a.charge, b.charge) &&
         a.pressureFloored == b.pressureFloored;
}

void runCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("march", id);
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  // Reconstruct inputs. The satSample + tSlopePerPa drive the FakeInterp; the interp is a
  // separate long-lived object the MarchInput borrows (matches header ISatInterp* semantics).
  ChannelBins bins = readBins(in.at("bins"));
  FakeInterp interp;
  interp.base = readSatSample(in.at("satSample"));
  interp.tSlopePerPa = in.at("tSlopePerPa").get<double>();

  MarchInput inp;
  inp.mdot = in.at("mdot").get<double>();
  inp.bins = &bins;
  inp.inletP = in.at("inletP").get<double>();
  inp.inletH = in.at("inletH").get<double>();
  inp.Q = loadF64Array(in.at("Q"));
  inp.interp = &interp;
  inp.pFloor = in.at("pFloor").get<double>();

  const MarchResult r = marchChannel(inp);

  // --- profiles P/h/x/Tf/G : ≤ 1e-11 rel --------------------------------------------------
  checkArrayRel(r.P, loadF64Array(e.at("P")), PROFILE_REL_TOL, id + ": P", T.P);
  checkArrayRel(r.h, loadF64Array(e.at("h")), PROFILE_REL_TOL, id + ": h", T.h);
  checkArrayRel(r.x, loadF64Array(e.at("x")), PROFILE_REL_TOL, id + ": x", T.x);
  checkArrayRel(r.Tf, loadF64Array(e.at("Tf")), PROFILE_REL_TOL, id + ": Tf", T.Tf);
  checkArrayRel(r.G, loadF64Array(e.at("G")), PROFILE_REL_TOL, id + ": G", T.G);

  // --- exit fields : ≤ 1e-11 rel; quality null ⇒ nullopt (exact) --------------------------
  const nlohmann::json& ex = e.at("exit");
  checkRel(r.exit.P, ex.at("P").get<double>(), EXIT_REL_TOL, id + ": exit.P", T.exitP);
  checkRel(r.exit.h, ex.at("h").get<double>(), EXIT_REL_TOL, id + ": exit.h", T.exitH);
  const bool qNullExp = ex.at("quality").is_null();
  check(r.exit.quality.has_value() != qNullExp, id + ": exit.quality null-ness exact",
        std::string("got ") + (r.exit.quality.has_value() ? "value" : "null") + " expected " +
            (qNullExp ? "null" : "value"));
  if (!qNullExp && r.exit.quality.has_value()) {
    checkRel(*r.exit.quality, ex.at("quality").get<double>(), EXIT_REL_TOL,
             id + ": exit.quality", T.exitQuality);
  }
  checkRel(r.exit.superheat, ex.at("superheat").get<double>(), EXIT_REL_TOL,
           id + ": exit.superheat", T.superheat);

  // --- dP : ≤ 1e-10 rel -------------------------------------------------------------------
  checkRel(r.dP, e.at("dP").get<double>(), DP_REL_TOL, id + ": dP", T.dP);

  // --- charge : ≤ 1e-11 rel ---------------------------------------------------------------
  checkRel(r.charge, e.at("charge").get<double>(), CHARGE_REL_TOL, id + ": charge", T.charge);

  // --- pressureFloored : EXACT bool -------------------------------------------------------
  const bool pfExp = e.at("pressureFloored").get<bool>();
  check(r.pressureFloored == pfExp, id + ": pressureFloored exact",
        std::string("got=") + (r.pressureFloored ? "true" : "false") + " expected=" +
            (pfExp ? "true" : "false"));

  // --- determinism: rerun, compare every field bit-for-bit --------------------------------
  // Second run rebuilds a fresh FakeInterp + bins (same lifetime shape as the fixture path).
  ChannelBins bins2 = readBins(in.at("bins"));
  FakeInterp interp2;
  interp2.base = readSatSample(in.at("satSample"));
  interp2.tSlopePerPa = in.at("tSlopePerPa").get<double>();
  MarchInput inp2 = inp;
  inp2.bins = &bins2;
  inp2.interp = &interp2;
  check(deterministic(inp, inp2), id + ": determinism (identical bits on rerun)");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("march");
    check(!ids.empty(), "march: at least one module fixture present");
    check(ids.size() == 6, "march: all 6 fixtures present", "found " + std::to_string(ids.size()));
    for (const std::string& id : ids) runCase(id);

    std::printf("[march] ran %zu module case(s)\n", ids.size());
    std::printf("[march] worst rel error (gates: profiles/exit/charge 1e-11, dP 1e-10):\n");
    std::printf("  P            %.3e\n", T.P.worst);
    std::printf("  h            %.3e\n", T.h.worst);
    std::printf("  x            %.3e\n", T.x.worst);
    std::printf("  Tf           %.3e\n", T.Tf.worst);
    std::printf("  G            %.3e\n", T.G.worst);
    std::printf("  exit.P       %.3e\n", T.exitP.worst);
    std::printf("  exit.h       %.3e\n", T.exitH.worst);
    std::printf("  exit.quality %.3e\n", T.exitQuality.worst);
    std::printf("  superheat    %.3e\n", T.superheat.worst);
    std::printf("  dP           %.3e\n", T.dP.worst);
    std::printf("  charge       %.3e\n", T.charge.worst);
  } catch (const std::exception& ex) {
    fail("march_test threw", ex.what());
  }
  return exitCode();
}
