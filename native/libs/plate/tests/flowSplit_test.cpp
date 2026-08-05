// ============================================================================================
// flowSplit_test.cpp (labels cpu;plate) — module gate for the parallel-channel flow split
// (splitFlow) against native-owned reference fixtures under
// native/tests/fixtures/modules/flowSplit/<case>.json.
//
// GATE (design v3alpha-native-app.md §2.3):
//   PRIMARY — iterations EXACT (int) AND mdot ≤ 1e-9 REL; also dP/dPCommon/spread/ratio ≤ 1e-9
//   REL; converged + ledinegg EXACT (bool). Each case is run TWICE and every output re-compared
//   for determinism.
//
// The evaluator seam (evalChannel(i, ṁ) → MarchResult, splitFlow reads only .dP):
//   * Five fixtures (two-identical / three-lengths / near-blocked-floor / single-channel /
//     sample-plate-shaped) carry MARCH inputs (channelBins + qPerBin/qPerBinPerChannel). Their
//     expected dP values were produced by the REAL march (the retired TypeScript fixture
//     exporter's `marchChannel` evalFn), so the test reconstructs each channel's bins and the
//     constant-property FS interp, then calls the native `marchChannel` — a byte-for-byte mirror
//     of the TS builder's `evalFn`. This
//     reuses the already-golden-green native march (plate::march), exactly as couple wires split
//     to marchChannel.
//   * One fixture (ledinegg-nshape) carries a `shape` string instead of march inputs: ch0 dP =
//     2e5 − 1e7·ṁ + 4e8·ṁ²  (the non-monotone N-shape), ch1 dP = 8e6·ṁ (monotone linear). Its
//     mock evalChannel returns a MarchResult with ONLY .dP set (all other MarchResult fields
//     default), byte-for-byte matching the retired TypeScript fixture exporter's
//     `fakeMarchResult(dP)`.
//
// FS constants are copied verbatim from the retired TypeScript fixture exporter's flowSplit
// block (FS_BASE / FS_A0 / FS_DH0 / inletP 300000 / inletH 220000 / pFloor 50000; the interp is
// `at() => {...FS_BASE}`, i.e. the constant-property FakeInterp with tSlopePerPa = 0).
// ============================================================================================
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "cryo/plate/channels/flowSplit.hpp"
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
using cryo::plate::SplitResult;
using cryo::plate::splitFlow;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadF64Array;
using cryo::testing::loadModuleCase;

namespace {

// N4.2 flowSplit tolerance table (design §2.3, PRIMARY gate).
constexpr double MDOT_REL_TOL = 1e-9;
constexpr double DP_REL_TOL = 1e-9;      // dP / dPCommon / spread / ratio

// --- FS constants copied from the retired TypeScript fixture exporter's flowSplit block -----
constexpr double FS_A0 = 2e-5;
const double FS_DH0 = (4 * FS_A0) / 0.018;
constexpr double FS_INLET_P = 300000;
constexpr double FS_INLET_H = 220000;  // x = 0.1
constexpr double FS_PFLOOR = 50000;

// FS_BASE saturation sample (constant properties). hfg = hG − hF = 200000.
SatSample fsBaseSample() {
  SatSample s;
  s.Tbubble = 250;
  s.Tdew = 250;
  s.hF = 200000;
  s.hG = 400000;
  s.hfg = 200000;
  s.rhoF = 1200;
  s.rhoG = 10;
  s.muF = 2e-4;
  s.muG = 1e-5;
  s.kF = 0.09;
  s.kG = 0.012;
  s.cpF = 1400;
  s.cpG = 900;
  s.sigma = 0.01;
  return s;
}

// FS_INTERP: at() => ({ ...FS_BASE }) — constant-property, P-independent (== march.test.ts
// marchFakeInterp with tSlopePerPa = 0).
struct FsInterp : ISatInterp {
  SatSample base = fsBaseSample();
  SatSample at(double /*P*/) override { return base; }
  bool clampedLow() const noexcept override { return false; }
  bool clampedHigh() const noexcept override { return false; }
};

// fsUniformBins(nBins, ds, A, Dh): uniform channel geometry from the retired TypeScript fixture
// exporter. march reads nBins, ds, A[j], Dh[j]; the sOfCell/binOfCell/binOfFace typed arrays are
// unused by march.
ChannelBins fsUniformBins(int64_t nBins, double ds, double A, double Dh) {
  ChannelBins b;
  b.nBins = nBins;
  b.ds = ds;
  b.L = static_cast<double>(nBins) * ds;
  b.A.assign(static_cast<std::size_t>(nBins), A);
  b.Pw.assign(static_cast<std::size_t>(nBins), (4 * A) / Dh);
  b.Dh.assign(static_cast<std::size_t>(nBins), Dh);
  b.volume = static_cast<double>(nBins) * ds * A;
  b.avgDh = Dh;
  b.branched = false;
  return b;
}

// Minimal fake MarchResult carrying only dP (splitFlow reads nothing else) — matches
// the retired TypeScript fixture exporter fakeMarchResult(dP): all other fields default.
MarchResult fakeMarchResult(double dP) {
  MarchResult r;
  r.dP = dP;
  return r;
}

// Symmetric, zero-safe relative error: |a−b| / max(|a|,|b|), exact-zero via equality.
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
struct Trackers {
  WorstTracker mdot, dP, dPCommon, spread, ratio;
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

bool sameBits(double a, double b) { return std::memcmp(&a, &b, sizeof(double)) == 0; }
bool sameBitsVec(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (std::size_t i = 0; i < a.size(); i++)
    if (!sameBits(a[i], b[i])) return false;
  return true;
}

// The evaluator closure family holds the per-case bin set / interp by value (stable address
// across the two determinism runs). Bins + interp live for the lifetime of the closure.
struct MarchEval {
  std::vector<ChannelBins> bins;
  std::vector<double> qPerCh;  // per-channel W/bin
  std::shared_ptr<FsInterp> interp = std::make_shared<FsInterp>();

  MarchResult operator()(int i, double mdot) const {
    const ChannelBins& b = bins[static_cast<std::size_t>(i)];
    MarchInput inp;
    inp.mdot = mdot;
    inp.bins = &b;
    inp.inletP = FS_INLET_P;
    inp.inletH = FS_INLET_H;
    inp.Q.assign(static_cast<std::size_t>(b.nBins), qPerCh[static_cast<std::size_t>(i)]);
    inp.interp = interp.get();
    inp.pFloor = FS_PFLOOR;
    return marchChannel(inp);
  }
};

// Build the per-case march evaluator from the fixture's channelBins + qPerBin[/PerChannel] and
// the case-specific channel geometry (A/Dh), mirroring the retired TypeScript fixture exporter's
// buildFlowSplitCases.
// A[i] == meanAreas[i] for every case; Dh is FS_DH0 except the near-blocked ch1 (FS_DH0/3).
std::function<MarchResult(int, double)> makeMarchEval(const std::string& id,
                                                      const nlohmann::json& in,
                                                      const std::vector<double>& meanAreas) {
  const std::vector<int32_t> nBinsList = cryo::testing::loadI32Array(in.at("channelBins"));
  const int n = static_cast<int>(nBinsList.size());

  // Per-channel Q, W/bin.
  std::vector<double> qPerCh(static_cast<std::size_t>(n));
  if (in.contains("qPerBinPerChannel")) {
    const std::vector<double> q = loadF64Array(in.at("qPerBinPerChannel"));
    for (int i = 0; i < n; i++) qPerCh[static_cast<std::size_t>(i)] = q[static_cast<std::size_t>(i)];
  } else {
    const double q = in.at("qPerBin").get<double>();
    for (int i = 0; i < n; i++) qPerCh[static_cast<std::size_t>(i)] = q;
  }

  // Bin length ds: 0.005 m for cases 1/2/4/5; 0.001 m for the sample-plate-shaped case
  // (the retired TypeScript fixture exporter: fsUniformBins(56, 0.001, ...) vs fsUniformBins(..., 0.005, ...)).
  const double ds = (id == "flowsplit-sample-plate-shaped") ? 0.001 : 0.005;

  MarchEval ev;
  ev.qPerCh = qPerCh;
  for (int i = 0; i < n; i++) {
    const double A = meanAreas[static_cast<std::size_t>(i)];  // A[i] == meanAreas[i] (builder)
    // Near-blocked case: ch0 uses FS_DH0, ch1 uses FS_DH0/3 (fsUniformBins(..., FS_A0/6,
    // FS_DH0/3)). Every other channel in every case uses FS_DH0.
    double Dh = FS_DH0;
    if (id == "flowsplit-near-blocked-floor" && i == 1) Dh = FS_DH0 / 3;
    ev.bins.push_back(fsUniformBins(nBinsList[static_cast<std::size_t>(i)], ds, A, Dh));
  }
  return ev;
}
// The Ledinegg mock: ch0 = 2e5 − 1e7·m + 4e8·m²; ch1 = 8e6·m. Only .dP is set.
std::function<MarchResult(int, double)> makeLedineggEval() {
  return [](int i, double m) -> MarchResult {
    const double dP = (i == 0) ? (2e5 - 1e7 * m + 4e8 * m * m) : (8e6 * m);
    return fakeMarchResult(dP);
  };
}

void runCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("flowSplit", id);
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  const double mdotTotal = in.at("mdotTotal").get<double>();
  const std::vector<double> meanAreas = loadF64Array(in.at("meanAreas"));

  std::function<MarchResult(int, double)> evalChannel;
  if (in.contains("shape")) {
    evalChannel = makeLedineggEval();
  } else {
    evalChannel = makeMarchEval(id, in, meanAreas);
  }

  const SplitResult r = splitFlow(mdotTotal, meanAreas, evalChannel);

  // --- iterations : EXACT (int) -----------------------------------------------------------
  const int itExp = e.at("iterations").get<int>();
  check(r.iterations == itExp, id + ": iterations exact",
        "got=" + std::to_string(r.iterations) + " expected=" + std::to_string(itExp));

  // --- mdot : ≤ 1e-9 rel ------------------------------------------------------------------
  checkArrayRel(r.mdot, loadF64Array(e.at("mdot")), MDOT_REL_TOL, id + ": mdot", T.mdot);

  // --- dP : ≤ 1e-9 rel --------------------------------------------------------------------
  checkArrayRel(r.dP, loadF64Array(e.at("dP")), DP_REL_TOL, id + ": dP", T.dP);

  // --- dPCommon / spread / ratio : ≤ 1e-9 rel ---------------------------------------------
  checkRel(r.dPCommon, e.at("dPCommon").get<double>(), DP_REL_TOL, id + ": dPCommon", T.dPCommon);
  checkRel(r.spread, e.at("spread").get<double>(), DP_REL_TOL, id + ": spread", T.spread);
  checkRel(r.ratio, e.at("ratio").get<double>(), DP_REL_TOL, id + ": ratio", T.ratio);

  // --- converged / ledinegg : EXACT (bool) ------------------------------------------------
  const bool convExp = e.at("converged").get<bool>();
  check(r.converged == convExp, id + ": converged exact",
        std::string("got=") + (r.converged ? "true" : "false") + " expected=" +
            (convExp ? "true" : "false"));
  const bool ledExp = e.at("ledinegg").get<bool>();
  check(r.ledinegg == ledExp, id + ": ledinegg exact",
        std::string("got=") + (r.ledinegg ? "true" : "false") + " expected=" +
            (ledExp ? "true" : "false"));

  // --- determinism: rerun with a fresh evaluator, compare every output bit-for-bit -------
  std::function<MarchResult(int, double)> evalChannel2;
  if (in.contains("shape")) {
    evalChannel2 = makeLedineggEval();
  } else {
    evalChannel2 = makeMarchEval(id, in, meanAreas);
  }
  const SplitResult r2 = splitFlow(mdotTotal, meanAreas, evalChannel2);
  const bool det = sameBitsVec(r.mdot, r2.mdot) && sameBitsVec(r.dP, r2.dP) &&
                   sameBits(r.dPCommon, r2.dPCommon) && sameBits(r.spread, r2.spread) &&
                   sameBits(r.ratio, r2.ratio) && r.iterations == r2.iterations &&
                   r.converged == r2.converged && r.ledinegg == r2.ledinegg;
  check(det, id + ": determinism (identical bits on rerun)");
}

}  // namespace

int main() {
  try {
    const std::vector<std::string> ids = listModuleCaseIds("flowSplit");
    check(!ids.empty(), "flowSplit: at least one module fixture present");
    check(ids.size() == 6, "flowSplit: all 6 fixtures present",
          "found " + std::to_string(ids.size()));
    for (const std::string& id : ids) runCase(id);

    std::printf("[flowSplit] ran %zu module case(s)\n", ids.size());
    std::printf("[flowSplit] worst rel error (gate 1e-9):\n");
    std::printf("  mdot     %.3e\n", T.mdot.worst);
    std::printf("  dP       %.3e\n", T.dP.worst);
    std::printf("  dPCommon %.3e\n", T.dPCommon.worst);
    std::printf("  spread   %.3e\n", T.spread.worst);
    std::printf("  ratio    %.3e\n", T.ratio.worst);
  } catch (const std::exception& ex) {
    fail("flowSplit_test threw", ex.what());
  }
  return exitCode();
}
