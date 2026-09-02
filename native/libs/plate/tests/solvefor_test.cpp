// ============================================================================================
// solvefor_test — E5γ (D-E5-6) solve-for-power orchestrator, the ctest mirror of the web
// solveFor.test.ts battery. CoolProp-free: synthetic constant-property SatTables (the
// flooded/E1/bath test pattern) drive every closure path.
//
//  - round-trip property (solve for power → the returned result IS the forward solve at that
//    power → Tj within tolerance of the limit) on E0 (affine), E1 coupled channels (bisection)
//    and an LN2-pot nucleate-pool bath (bisection);
//  - the strong equivalence: the solveFor result minus solveForResult is IDENTICAL (T bytes,
//    scalars, warning codes) to a plain forward solve at the found power;
//  - label-ambiguity SOLVEFOR_BAD_SOURCE paths (zero / multiple matches, non-finite limit);
//  - affine exactness cross-checked against bisection forced onto the same E0 solve
//    (channels present + no SatTable ⇒ CHANNEL_TABLE_MISSING ⇒ the SAME uniform-h solve);
//  - R″-absent designated source ⇒ a PEAK base-temperature limit (v0.4 review MAJOR-1), NO
//    contactSources leakage; plus the bare-die peak-vs-mean witness;
//  - SOLVEFOR_LIMIT_UNREACHABLE (allowable power 0, converged, solves == 2).
// ============================================================================================
#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/solve_for.hpp"  // R1 remediation: kSolveForTjResolutionK (the landing band)
#include "faces.hpp"  // cryo::conduction::{GridView, LoadRect, findLoadedCells} (bare-die peak walk)
#include "golden.hpp"

namespace ct = cryo::testing;
namespace cp = cryo::plate;
namespace cc = cryo::conduction;

namespace {

// Constant-property TESTFLUID SatTable (mirror of the web syntheticTable fixture).
cryo::SatTable syntheticTable() {
  const int n = 16;
  cryo::SatTable s;
  s.fluid = "TESTFLUID";
  s.Pcrit = 4e6;
  s.Tcrit = 374;
  s.molarMass = 0.102;
  s.P.resize(n);
  for (int i = 0; i < n; ++i)
    s.P[i] = std::exp(std::log(5e4) + ((std::log(5e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  s.Tbubble = c(250);
  s.Tdew = c(250);
  s.hF = c(200000);
  s.hG = c(400000);
  s.rhoF = c(1200);
  s.rhoG = c(10);
  s.muF = c(2e-4);
  s.muG = c(1e-5);
  s.kF = c(0.09);
  s.kG = c(0.012);
  s.cpF = c(1400);
  s.cpG = c(900);
  s.sigma = c(0.01);
  return s;
}

// Nitrogen-like constant-property SatTable (mirror of the web/bath nitrogenTable fixture).
cryo::SatTable nitrogenTable() {
  const int n = 8;
  cryo::SatTable s;
  s.fluid = "Nitrogen";
  s.Pcrit = 3.4e6;
  s.Tcrit = 126.2;
  s.molarMass = 0.028;
  s.P.resize(n);
  for (int i = 0; i < n; ++i)
    s.P[i] = std::exp(std::log(5e4) + ((std::log(3e5) - std::log(5e4)) * i) / (n - 1));
  const auto c = [n](double v) { return std::vector<double>(static_cast<std::size_t>(n), v); };
  s.Tbubble = c(77.4);
  s.Tdew = c(77.4);
  s.hF = c(-122000);
  s.hG = c(77000);
  s.rhoF = c(807);
  s.rhoG = c(4.6);
  s.muF = c(1.6e-4);
  s.muG = c(5.5e-6);
  s.kF = c(0.145);
  s.kG = c(0.0073);
  s.cpF = c(2040);
  s.cpG = c(1120);
  s.sigma = c(0.0089);
  return s;
}

// Single-source E0 input on the sample plate (Tj(0) = Tcoolant exactly — no other loads).
cryo::PlateSimInput e0Input() {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.002;
  input.material = {"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r;
  r.x = 0.015;
  r.y = 0.01;
  r.w = 0.026;
  r.d = 0.033;
  r.power = 340;
  r.label = "die";
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

// E1 coupled-channels input (the plate-e1-sample-synthetic golden shape).
cryo::PlateSimInput e1Input() {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = {"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.04;
  r.d = 0.04;
  r.power = 200;
  r.label = "die";
  r.contactResistance = 25;
  input.load.sources.push_back(r);
  cryo::ChannelFlowSpec spec;
  spec.refrigerant = "TESTFLUID";
  spec.mdotTotal = 0.005;
  spec.inletPressure = 3e5;
  spec.inletEnthalpy = 220000;
  cryo::PortBox inlet;
  inlet.min = {0.0015, 0, 0};
  inlet.max = {0.004, 0.06, 0.008};
  cryo::PortBox outlet;
  outlet.min = {0.056, 0, 0};
  outlet.max = {0.0585, 0.06, 0.008};
  spec.inlet = inlet;
  spec.outlet = outlet;
  input.channels = spec;
  return input;
}

// LN2-pot bath input (the bath test pattern: sample plate, sealed bores as the pot).
cryo::PlateSimInput bathInput() {
  cryo::PlateSimInput input;
  input.mesh = cp::generateSamplePlate();
  input.voxelSize = 2e-3;
  input.material = {"Cu", 400};
  input.hCoolant = 0;  // unused by bath (deliberately invalid to prove it is not read)
  input.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  input.wettedMode = cryo::WettedMode::Bath;
  cryo::BathSpec bath;
  bath.family = cryo::BathFamily::NucleatePool;
  bath.fluid = "Nitrogen";
  bath.pressure = 101325;
  bath.poured.volumeM3 = 1e-6;
  cryo::PortBox seal;
  seal.min = {0.002, -1, -1};
  seal.max = {0.003, 1, 1};
  bath.seal = seal;
  input.bath = bath;
  cryo::HeatSourceRect r;
  r.x = 0.01;
  r.y = 0.01;
  r.w = 0.02;
  r.d = 0.02;
  r.power = 80;
  r.label = "die";
  r.contactResistance = 30;
  input.load.sources.push_back(r);
  return input;
}

// Flooded-pool box-mesh input (mirror of the web solveFor.test.ts flooded rigs). `power` sets the
// authored/bracket-start power; the TESTFLUID synthetic table gives a finite Zuber CHF.
cryo::PlateSimInput floodedInput(double power) {
  cryo::PlateSimInput input;
  input.mesh = cp::makeBoxMesh({0, 0, 0}, {0.02, 0.02, 0.01});
  input.voxelSize = 1e-3;
  input.material = {"copper", 390};
  input.hCoolant = 0;
  input.Tcoolant = std::numeric_limits<double>::quiet_NaN();
  input.wettedMode = cryo::WettedMode::FloodedPool;
  input.floodLevel = 0.5;
  input.floodVaporH = 40;
  cryo::FloodedPoolSpec fl;
  fl.refrigerant = "TESTFLUID";
  fl.pressure = 3e5;
  input.flooded = fl;
  cryo::HeatSourceRect r;
  r.x = 0.005;
  r.y = 0.005;
  r.w = 0.01;
  r.d = 0.01;
  r.power = power;
  r.label = "die";
  r.contactResistance = 20;
  input.load.sources.push_back(r);
  return input;
}

bool hasWarning(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
}

std::string severityOf(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return cryo::toString(w.severity);
  return "none";
}

// D-V4-1: the PEAK junction — measureJunction (and achievedJunctionTemp) constrains junctionTempPeak
// (the honest "Max junction temperature"). Mirror of the TS solveFor.test.ts junctionOf.
double junctionOf(const cryo::PlateSimResult& r, const std::string& label) {
  if (!r.contactSources.has_value()) return std::numeric_limits<double>::quiet_NaN();
  for (const cryo::ContactSourceResult& e : *r.contactSources)
    if (e.label.has_value() && *e.label == label) return e.junctionTempPeak;
  return std::numeric_limits<double>::quiet_NaN();
}

// PEAK + MEAN finite base T over a rect's loaded cells from the PUBLISHED f32 field — the exact
// walk the R″-absent measureJunction fallback performs (v0.4 gate review MAJOR-1), so peak equality
// against achievedJunctionTemp is bit-exact. Mirror of the TS basePeakMeanOf.
struct BasePeakMean {
  double peak;
  double mean;
};
BasePeakMean basePeakMeanOf(const cryo::PlateSimResult& r, const cryo::HeatSourceRect& rect) {
  cc::GridView gv{r.grid.nx, r.grid.ny, r.grid.nz, r.grid.dx, &r.solid};
  const std::vector<int64_t> cells =
      cc::findLoadedCells(gv, cc::LoadRect{rect.x, rect.y, rect.w, rect.d});
  double maxT = -std::numeric_limits<double>::infinity();
  double sum = 0;
  int64_t n = 0;
  for (int64_t cell : cells) {
    const double v = static_cast<double>(r.T[static_cast<std::size_t>(cell)]);
    if (std::isfinite(v)) {
      if (v > maxT) maxT = v;
      sum += v;
      n++;
    }
  }
  const double qnan = std::numeric_limits<double>::quiet_NaN();
  return {n > 0 ? maxT : qnan, n > 0 ? sum / static_cast<double>(n) : qnan};
}

// R2 (native-0.1.4): a recording decorator over the CPU backend — pins the probe warm-start
// THREADING contract (which conduction solves received an initialT) and its effectiveness
// (a warm probe near the landing power costs strictly fewer CG iterations, and starts at a
// strictly smaller first-boundary residual, than the cold verification replay at the landing
// power). Injected through simulatePlate's `backend` parameter, so the orchestrator under test
// is the production one.
struct RecordingBackend final : cc::ConductionBackend {
  std::unique_ptr<cc::ConductionBackend> inner =
      cc::makeConductionBackend(cc::BackendPreference::Cpu);
  struct Rec {
    bool warm{false};  ///< problem.initialT present (non-null, non-empty)
    int64_t iterations{0};
    double rr0{std::numeric_limits<double>::quiet_NaN()};  ///< residualHistory[0]
  };
  std::vector<Rec> recs;
  cc::ConductionSolution solve(const cc::ConductionProblem& p, int threadCount) override {
    cc::ConductionSolution s = inner->solve(p, threadCount);
    recs.push_back({p.initialT != nullptr && !p.initialT->empty(), s.iterations,
                    s.residualHistory.empty() ? std::numeric_limits<double>::quiet_NaN()
                                              : s.residualHistory.front()});
    return s;
  }
  const char* kind() const override { return inner->kind(); }
  const std::string& fallbackReason() const override { return inner->fallbackReason(); }
};

// The strong equivalence: minus solveForResult, `a` equals a plain forward solve `b` at the
// found power — T bytes (NaN==NaN), the finalize scalars, and the warning-code multiset.
void checkForwardEquivalence(const std::string& tag, const cryo::PlateSimResult& a,
                             const cryo::PlateSimResult& b) {
  ct::check(a.ok == b.ok, tag + ": ok equal");
  ct::check(a.T.size() == b.T.size(), tag + ": T size equal");
  bool same = true;
  for (std::size_t i = 0; i < std::min(a.T.size(), b.T.size()); ++i) {
    const float x = a.T[i], y = b.T[i];
    same = same && (x == y || (std::isnan(x) && std::isnan(y)));
  }
  ct::check(same, tag + ": T byte-identical to the forward solve at the found power");
  const auto deq = [](double x, double y) { return x == y || (std::isnan(x) && std::isnan(y)); };
  ct::check(deq(a.Tmax, b.Tmax), tag + ": Tmax equal");
  ct::check(deq(a.TbaseAvg, b.TbaseAvg), tag + ": TbaseAvg equal");
  ct::check(deq(a.Rjc, b.Rjc), tag + ": Rjc equal");
  ct::check(a.totalPower == b.totalPower, tag + ": totalPower equal");
  ct::check(a.iterations == b.iterations, tag + ": iterations equal");
  std::vector<std::pair<std::string, std::string>> wa, wb;
  for (const auto& w : a.warnings) wa.emplace_back(w.code, std::string());
  for (const auto& w : b.warnings) wb.emplace_back(w.code, std::string());
  const ct::WarningSetReport wr = ct::compareWarningSets(wb, wa);
  ct::check(wr.pass, tag + ": warning codes equal", wr.describe());
}

void testE0Affine() {
  const std::string tag = "e0-affine";
  const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
  const double TjAuth = junctionOf(fwd, "die");
  ct::check(TjAuth > 253, tag + ": authored junction leaves headroom");
  const double limit = TjAuth - 3;

  cryo::PlateSimInput input = e0Input();
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(r.ok, tag + ": ok");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.label == "die", tag + ": label echo");
  ct::check(s.method == "affine", tag + ": method affine");
  ct::check(s.converged, tag + ": converged");
  ct::check(s.solves == 3, tag + ": solves == 3 (two probes + verification)",
            "solves=" + std::to_string(s.solves));
  ct::check(s.allowablePower.has_value() && *s.allowablePower > 0 && *s.allowablePower < 340,
            tag + ": allowablePower interior");
  ct::check(s.achievedJunctionTemp.has_value() &&
                std::abs(*s.achievedJunctionTemp - limit) <= 0.05,
            tag + ": round trip |achieved - limit| <= 0.05 K",
            s.achievedJunctionTemp.has_value()
                ? "achieved=" + std::to_string(*s.achievedJunctionTemp) +
                      " limit=" + std::to_string(limit)
                : "achieved=absent");
  // Bit-equal to the α decoration on the returned solve (the objective READS the decoration).
  ct::check(s.achievedJunctionTemp.has_value() &&
                *s.achievedJunctionTemp == junctionOf(r, "die"),
            tag + ": achieved bit-equal to contactSources.junctionTemp");

  // Strong equivalence vs the plain forward solve at the found power.
  cryo::PlateSimInput at = e0Input();
  at.load.sources[0].power = *s.allowablePower;
  const cryo::PlateSimResult fwdAt = cp::simulatePlate(at, std::nullopt);
  checkForwardEquivalence(tag, r, fwdAt);

  // Presence rule: a plain forward solve carries NO solveForResult.
  ct::check(!fwd.solveForResult.has_value(), tag + ": absent solveFor => absent solveForResult");
}

void testAffineVsBisection() {
  const std::string tag = "affine-vs-bisection";
  const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
  const double limit = junctionOf(fwd, "die") - 3;

  cryo::PlateSimInput a = e0Input();
  a.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult ra = cp::simulatePlate(a, std::nullopt);

  // channels present + NO SatTable ⇒ CHANNEL_TABLE_MISSING ⇒ the SAME uniform-h E0 solve, but
  // the static classifier picks bisection — the two methods share one Tj(P).
  cryo::PlateSimInput b = e1Input();
  b.voxelSize = 0.002;
  b.load = e0Input().load;
  b.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult rb = cp::simulatePlate(b, std::nullopt);
  ct::check(hasWarning(rb, "CHANNEL_TABLE_MISSING"), tag + ": E0 fallback exercised");
  ct::check(ra.solveForResult.has_value() && ra.solveForResult->method == "affine",
            tag + ": method affine");
  ct::check(rb.solveForResult.has_value() && rb.solveForResult->method == "bisection",
            tag + ": method bisection");
  if (!ra.solveForResult.has_value() || !rb.solveForResult.has_value()) return;
  ct::check(ra.solveForResult->converged && rb.solveForResult->converged, tag + ": both converged");
  const double pA = ra.solveForResult->allowablePower.value_or(-1);
  const double pB = rb.solveForResult->allowablePower.value_or(-1);
  ct::check(std::abs(pA - pB) <= 2e-4 * pA + 2e-4, tag + ": |affine - bisection| within tolerance",
            "pA=" + std::to_string(pA) + " pB=" + std::to_string(pB));
}

void testBadSource() {
  const std::string tag = "bad-source";
  {
    cryo::PlateSimInput input = e0Input();
    input.solveFor = cryo::SolveForSpec{"nope", 260};
    const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
    ct::check(hasWarning(r, "SOLVEFOR_BAD_SOURCE"), tag + ": zero matches warns");
    ct::check(!r.solveForResult.has_value(), tag + ": zero matches => no solveForResult");
    ct::check(r.totalPower == 340, tag + ": solved at the authored power");
  }
  {
    cryo::PlateSimInput input = e0Input();
    cryo::HeatSourceRect dup;
    dup.x = 0.005;
    dup.y = 0.005;
    dup.w = 0.008;
    dup.d = 0.011;
    dup.power = 10;
    dup.label = "die";
    input.load.sources.push_back(dup);
    input.solveFor = cryo::SolveForSpec{"die", 260};
    const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
    ct::check(hasWarning(r, "SOLVEFOR_BAD_SOURCE"), tag + ": multiple matches warns");
    ct::check(!r.solveForResult.has_value(), tag + ": multiple matches => no solveForResult");
  }
  {
    cryo::PlateSimInput input = e0Input();
    input.solveFor = cryo::SolveForSpec{"die", std::numeric_limits<double>::quiet_NaN()};
    const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
    ct::check(hasWarning(r, "SOLVEFOR_BAD_SOURCE"), tag + ": non-finite limit warns");
    ct::check(!r.solveForResult.has_value(), tag + ": non-finite limit => no solveForResult");
  }
}

// γ-review NOTE-2: an over-range limit on the affine path clamps to the 1e6 W cap as a lower
// bound — the SAME semantics as the bisection bracket cap, never "converged, 1e7 W".
void testAffineOverRange() {
  const std::string tag = "affine-over-range";
  cryo::PlateSimInput input = e0Input();
  input.solveFor = cryo::SolveForSpec{"die", 1e6};
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(hasWarning(r, "SOLVEFOR_NOT_CONVERGED"), tag + ": warns lower-bound");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->method == "affine", tag + ": method affine");
  ct::check(!r.solveForResult->converged, tag + ": converged false");
  ct::check(r.solveForResult->allowablePower.has_value() &&
                *r.solveForResult->allowablePower == 1e6,
            tag + ": allowablePower == the cap exactly");
  ct::check(r.solveForResult->solves == 3, tag + ": solves == 3");
  ct::check(r.totalPower == 1e6, tag + ": the returned solve ran at the cap");
}

// γ-review NOTE-3: an authored power above the cap starts the bracket AT the cap, so the
// cap-reached NOT_CONVERGED branch reports the cap — never the authored 2e6 W.
void testAuthoredAboveCap() {
  const std::string tag = "authored-above-cap";
  cryo::PlateSimInput input = e1Input();  // channels + no table => the same E0 solve, bisection
  input.voxelSize = 0.002;
  input.load = e0Input().load;
  input.load.sources[0].power = 2e6;
  input.solveFor = cryo::SolveForSpec{"die", 2e5};
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(hasWarning(r, "CHANNEL_TABLE_MISSING"), tag + ": E0-fallback bisection route");
  ct::check(hasWarning(r, "SOLVEFOR_NOT_CONVERGED"), tag + ": warns lower-bound");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->method == "bisection", tag + ": method bisection");
  ct::check(!r.solveForResult->converged, tag + ": converged false");
  ct::check(r.solveForResult->allowablePower.has_value() &&
                *r.solveForResult->allowablePower == 1e6,
            tag + ": allowablePower == the cap (invariant holds)");
  ct::check(r.solveForResult->solves == 3, tag + ": solves == 3");
}

void testUnreachable() {
  const std::string tag = "unreachable";
  cryo::PlateSimInput input = e0Input();
  input.solveFor = cryo::SolveForSpec{"die", 200};  // below Tcoolant = 250 K
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(hasWarning(r, "SOLVEFOR_LIMIT_UNREACHABLE"), tag + ": warns");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->converged, tag + ": converged (0 is a definite answer)");
  ct::check(r.solveForResult->allowablePower.has_value() &&
                *r.solveForResult->allowablePower == 0,
            tag + ": allowablePower == 0");
  ct::check(r.solveForResult->solves == 2, tag + ": solves == 2 (zero probe + verification)");
  ct::check(r.totalPower == 0, tag + ": the returned solve ran at 0 W");
}

void testRAbsentBaseTempLimit() {
  const std::string tag = "r-absent";
  cryo::PlateSimInput base = e0Input();
  base.load.sources[0].contactResistance.reset();
  const cryo::PlateSimResult fwd = cp::simulatePlate(base, std::nullopt);
  ct::check(!fwd.contactSources.has_value(), tag + ": no R\" => no contactSources (alpha rule)");
  // v0.4 gate review MAJOR-1: the R"-absent objective is the PEAK base T over the rect's cells
  // (was the mean — the D-V4-1 bug class in the bare-base corner). Mirror of solveFor.test.ts.
  const double limit = basePeakMeanOf(fwd, base.load.sources[0]).peak - 2;

  cryo::PlateSimInput input = base;
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  ct::check(!r.contactSources.has_value(), tag + ": solveFor creates NO contactSources");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->achievedJunctionTemp.has_value() &&
                std::abs(*r.solveForResult->achievedJunctionTemp - limit) <= 0.05,
            tag + ": round trip vs the PEAK base-temperature limit");
  // Achieved is BIT-equal to the f32-field peak walk the fallback performs; the mean sits
  // strictly below it (nonuniform footprint).
  const BasePeakMean at = basePeakMeanOf(r, base.load.sources[0]);
  ct::check(r.solveForResult->achievedJunctionTemp.has_value() &&
                *r.solveForResult->achievedJunctionTemp == at.peak,
            tag + ": achieved == f32-field peak bit-exact");
  ct::check(at.mean < at.peak, tag + ": mean strictly below the achieved peak");
}

void testBareDiePeakLimit() {
  // v0.4 gate review MAJOR-1 (mirror of the web bare-die test): a plain source — no R", no slab,
  // no TEC — with a real center-to-edge gradient, designated under a "Max junction temperature"
  // limit. The achieved PEAK meets the limit; the MEAN (the quantity the pre-review fallback
  // pinned to the limit) sits strictly below it.
  const std::string tag = "bare-die-peak";
  cryo::PlateSimInput base = e0Input();
  base.load.sources[0].contactResistance.reset();
  const cryo::PlateSimResult fwd = cp::simulatePlate(base, std::nullopt);
  const BasePeakMean fwdBase = basePeakMeanOf(fwd, base.load.sources[0]);
  ct::check(fwdBase.peak > fwdBase.mean, tag + ": nonuniform footprint sanity");
  const double limit = fwdBase.peak - 4;

  cryo::PlateSimInput input = base;
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  const BasePeakMean at = basePeakMeanOf(r, base.load.sources[0]);
  ct::check(std::abs(at.peak - limit) <= 0.05, tag + ": achieved PEAK == limit");
  ct::check(r.solveForResult->achievedJunctionTemp.has_value() &&
                *r.solveForResult->achievedJunctionTemp == at.peak,
            tag + ": achievedJunctionTemp bit-equal to the field peak");
  ct::check(at.mean < limit, tag + ": mean strictly below the limit");
}

void testE1RoundTrip() {
  const std::string tag = "e1-bisection";
  const std::optional<cryo::SatTable> table = syntheticTable();
  const cryo::PlateSimResult fwd = cp::simulatePlate(e1Input(), table);
  ct::check(fwd.channels.has_value(), tag + ": forward E1 ran");
  const double TjAuth = junctionOf(fwd, "die");
  const double limit = TjAuth - 1.5;

  cryo::PlateSimInput input = e1Input();
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.ok, tag + ": ok");
  ct::check(r.channels.has_value(), tag + ": the returned solve is a REAL E1 solve");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.method == "bisection", tag + ": method bisection");
  ct::check(s.converged, tag + ": converged");
  ct::check(s.allowablePower.has_value() && *s.allowablePower > 0 && *s.allowablePower < 200,
            tag + ": allowablePower interior");
  ct::check(s.achievedJunctionTemp.has_value() &&
                *s.achievedJunctionTemp <= limit + 1e-9 &&
                std::abs(*s.achievedJunctionTemp - limit) <= 0.05,
            tag + ": round trip (feasible side, |achieved - limit| <= 0.05 K)",
            s.achievedJunctionTemp.has_value()
                ? "achieved=" + std::to_string(*s.achievedJunctionTemp) +
                      " limit=" + std::to_string(limit)
                : "achieved=absent");
  ct::check(s.achievedJunctionTemp.has_value() &&
                *s.achievedJunctionTemp == junctionOf(r, "die"),
            tag + ": achieved bit-equal to contactSources.junctionTemp");
}

void testBathRoundTrip() {
  const std::string tag = "bath-bisection";
  const std::optional<cryo::SatTable> table = nitrogenTable();
  // D-V4-8: keep the fixture in the NUCLEATE regime (40 W ⇒ peak superheat ~8 K < the 10 K Nitrogen
  // film-boiling ceiling) so the junction stays the binding constraint and the round trip holds.
  cryo::PlateSimInput base = bathInput();
  base.load.sources[0].power = 40;
  const cryo::PlateSimResult fwd = cp::simulatePlate(base, table);
  ct::check(fwd.bath.has_value(), tag + ": forward bath ran");
  const double TjAuth = junctionOf(fwd, "die");
  ct::check(TjAuth > 77.4, tag + ": authored junction above Tsat");
  const double limit = TjAuth - 0.5;

  cryo::PlateSimInput input = base;
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.ok, tag + ": ok");
  ct::check(r.bath.has_value(), tag + ": the returned solve is a REAL bath solve");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.method == "bisection", tag + ": method bisection");
  ct::check(s.converged, tag + ": converged (the zero-flux refusal at 0 W must not fail it)");
  ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "junction",
            tag + ": bindingConstraint junction");
  ct::check(s.allowablePower.has_value() && *s.allowablePower > 0 && *s.allowablePower < 80,
            tag + ": allowablePower interior");
  ct::check(s.achievedJunctionTemp.has_value() &&
                *s.achievedJunctionTemp <= limit + 1e-9 &&
                std::abs(*s.achievedJunctionTemp - limit) <= 0.05,
            tag + ": round trip (feasible side, |achieved - limit| <= 0.05 K)",
            s.achievedJunctionTemp.has_value()
                ? "achieved=" + std::to_string(*s.achievedJunctionTemp) +
                      " limit=" + std::to_string(limit)
                : "achieved=absent");
  ct::check(s.achievedJunctionTemp.has_value() &&
                *s.achievedJunctionTemp == junctionOf(r, "die"),
            tag + ": achieved bit-equal to contactSources.junctionTemp");
}

// R1/C4 (native-0.2.0): the flooded junction-bound (ARMED) tail — probe budget, resolution-band
// landing, cold-probe threading, and the strong-equivalence contract on the flooded path. This
// rig ABSORBED the former testFloodedTjBinding (identical fixture: floodedInput(30), limit
// Tj(30) − 1 — the adversarial review flagged the duplication); its D-V4-8 assertions (binding
// 'junction', CHF did not bind) live on below.
//   * BUDGET == 7 (exact; adversarial review — "<= 9" admitted the exit-alone regression): the
//     guarded Illinois + the Tj-resolution exit cut the pre-C4 midpoint tail (17 solves on this
//     rig, the closed-form count) to 7. Any policy drift moves this integer.
//   * LANDING: feasible side (achieved ≤ limit) and STRICTLY inside the resolution band — the
//     Tj-exit guarantees limit − Tj(lo) < kSolveForTjResolutionK because limit < hiTj and
//     hiTj − loTj < the band; a width() exit lands tighter. (Realized: limit − 0.012 K.)
//   * COLD PROBES (adversarial review — the pool-cold rigs only covered the DISARMED CHF rig):
//     the ARMED path must not warm-start either; every forward call's FIRST conduction solve is
//     the cold bootstrap, so cold records == solves (the testPoolProbesStayCold invariant).
//   * STRONG EQUIVALENCE: the returned artifact byte-equals a plain forward solve at the found
//     power — the R2 cold-replay contract, asserted on the flooded path too.
void testFloodedValueInformedTail() {
  const std::string tag = "flooded-value-tail";
  const std::optional<cryo::SatTable> table = syntheticTable();
  const cryo::PlateSimResult fwd = cp::simulatePlate(floodedInput(30), table);  // 30 W: below CHF
  const double limit = junctionOf(fwd, "die") - 1;

  cryo::PlateSimInput input = floodedInput(30);
  input.solveFor = cryo::SolveForSpec{"die", limit};
  RecordingBackend rec;
  const cryo::PlateSimResult r = cp::simulatePlate(input, table, &rec);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "junction",
            tag + ": bindingConstraint junction");
  ct::check(severityOf(r, "FLOODED_CHF_MARGIN") != "critical", tag + ": CHF did not bind");
  ct::check(s.solves == 7, tag + ": probe budget (solves == 7; 17 pre-C4)",
            "solves=" + std::to_string(s.solves));
  ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp <= limit + 1e-9 &&
                *s.achievedJunctionTemp >= limit - cp::kSolveForTjResolutionK,
            tag + ": feasible-side landing inside the resolution band",
            s.achievedJunctionTemp.has_value()
                ? "achieved=" + std::to_string(*s.achievedJunctionTemp) +
                      " limit=" + std::to_string(limit)
                : "achieved=absent");
  // ARMED path stays cold: one cold bootstrap per forward call (flooded's internal ladder passes
  // its own prevT from the second solve of a call on — only the FIRST record of a call is cold).
  int cold = 0;
  for (const auto& rr : rec.recs)
    if (!rr.warm) cold++;
  ct::check(cold == s.solves, tag + ": ARMED probes stay cold (cold records == solves)",
            "cold=" + std::to_string(cold) + " solves=" + std::to_string(s.solves));
  // The strong equivalence on the flooded path: the returned solve IS the plain forward solve at
  // the found power (cold probes + cold replay ⇒ byte-identity, the checkForwardEquivalence gate).
  cryo::PlateSimInput at = floodedInput(*s.allowablePower);
  const cryo::PlateSimResult fwdAt = cp::simulatePlate(at, table);
  checkForwardEquivalence(tag, r, fwdAt);
}

// D-V4-8: flooded CHF-binding — an absurdly high junction limit lets Zuber CHF (chfRatio ≥ 1) bind
// first ⇒ bindingConstraint 'chf', a far smaller power, junction honestly below the limit.
void testFloodedChfBinding() {
  const std::string tag = "flooded-chf-binding";
  const std::optional<cryo::SatTable> table = syntheticTable();
  const double limit = 1250;  // Tsat = 250 K + 1000 K headroom: the junction cannot bind here
  cryo::PlateSimInput input = floodedInput(100);
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "chf",
            tag + ": bindingConstraint chf");
  ct::check(s.allowablePower.has_value() && *s.allowablePower > 0, tag + ": allowablePower positive");
  ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp < limit &&
                (limit - *s.achievedJunctionTemp) > 100,
            tag + ": junction comfortably below the limit (not faked to L)");
  // A higher power the junction alone would permit BURNS OUT (FLOODED_CHF_MARGIN critical).
  cryo::PlateSimInput hotter = floodedInput(*s.allowablePower * 1.3);
  const cryo::PlateSimResult hot = cp::simulatePlate(hotter, table);
  ct::check(severityOf(hot, "FLOODED_CHF_MARGIN") == "critical", tag + ": hotter power burns out");
  ct::check(junctionOf(hot, "die") < limit, tag + ": junction alone would still allow it");
  // CHF-resolution exit pin (2026-08-17, both engines; was the R1/C4 freeze pin solves == 17):
  // the pure-midpoint sequence on [0, 100] now terminates when the bracket's chfRatio span drops
  // inside kSolveForChfResolutionRel — realized after 8 tail probes on this rig, so
  // t0 + th(100 W, over) + 8 + the verification = 11 (17 pre-exit — the exit is the drop's
  // one cause; the probe POLICY is still midpoint, pinned by the mixed rig below). A drop means
  // the Illinois/Tj-exit policy leaked onto a burnout-signal bracket (or the band widened); a
  // rise means the exit regressed toward the width() grind.
  ct::check(s.solves == 11, tag + ": CHF-bound tail exits on the resolution band (solves == 11)",
            "solves=" + std::to_string(s.solves));
  // The landing's own chfRatio sits INSIDE the band below the crossing: over(hi) ⇒ ratio(hi) ≥ 1
  // and the exit ⇒ ratio(hi) − ratio(lo) < band, so ratio(landing) ∈ (1 − band, 1) — the "same
  // operating point within the closure's margin resolution" invariant, read from the SAME stash
  // the verdicts used (r.solveForFloodedChf).
  ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->evaluable &&
                r.solveForFloodedChf->ratio < 1.0 &&
                r.solveForFloodedChf->ratio > 1.0 - cp::kSolveForChfResolutionRel,
            tag + ": landing chfRatio inside (1 - band, 1)",
            r.solveForFloodedChf.has_value()
                ? "ratio=" + std::to_string(r.solveForFloodedChf->ratio)
                : "ratio=absent");

  // R1 remediation — the MIXED-BRACKET exclusion pin (adversarial review: deleting the
  // hiProbe.over exclusions from nextProbe/tjResolved passed the whole suite, because this rig's
  // 1250 K limit keeps every hi endpoint's Tj far BELOW the limit and the sign guards mask the
  // deletion). A limit BETWEEN the CHF landing's Tj and Tj(100 W) makes the very first bracket
  // endpoint over ∧ Tj > Tlimit — the mixed case the exclusions exist for. With them, Tj is
  // ignored on `over` endpoints and the search runs the IDENTICAL pure-midpoint sequence as the
  // 1250 K rig (same probes, bit-equal landing, same count, 'chf' — and the CHF-resolution exit,
  // being Tj-blind by construction, fires at the identical probe). Without them, the secant arms
  // on the wrong signal and/or the Tj-resolution exit fires near the CHF boundary — sequence,
  // count, and (via classify) even the binding can move. Realized: solves 11, landing bit-equal.
  {
    const cryo::PlateSimResult fwd100 = cp::simulatePlate(floodedInput(100), table);
    const double Lmixed = 0.5 * (*s.achievedJunctionTemp + junctionOf(fwd100, "die"));
    cryo::PlateSimInput mixed = floodedInput(100);
    mixed.solveFor = cryo::SolveForSpec{"die", Lmixed};
    const cryo::PlateSimResult rm = cp::simulatePlate(mixed, table);
    ct::check(rm.solveForResult.has_value() && rm.solveForResult->converged,
              tag + ": mixed-bracket rig converged");
    if (rm.solveForResult.has_value()) {
      ct::check(rm.solveForResult->bindingConstraint.has_value() &&
                    *rm.solveForResult->bindingConstraint == "chf",
                tag + ": mixed-bracket binding stays chf (over-exclusion holds)",
                rm.solveForResult->bindingConstraint.value_or("(none)"));
      ct::check(rm.solveForResult->solves == 11,
                tag + ": mixed-bracket sequence identical (solves == 11)",
                "solves=" + std::to_string(rm.solveForResult->solves));
      ct::check(rm.solveForResult->allowablePower.has_value() &&
                    *rm.solveForResult->allowablePower == *s.allowablePower,
                tag + ": mixed-bracket landing BIT-EQUAL to the pure-CHF rig's");
    }
  }
}

// E12 (D-E12-7): THE COMPOSITION-INVARIANT PIN. A jet-enabled CHF-bound solve-for must inherit the
// effective ceiling with ZERO change to solve_for.cpp — no second constant, no new branch, no edit
// to the exit. The invariant that buys this is the one committed in docs/PLAN-v2.md Amendment
// 2026-08-17: the resolution constant is expressed RELATIVE to the CHF denominator (a chfRatio
// band), and the exit consumes the SAME stashed chfRatio that measureBurnout decides `over` from.
// Under a jet that stash is already the EFFECTIVE-CHF ratio, so verdict and exit rescale together.
//
// This is verified BY TEST, never by edit — three realized claims:
//   (1) allowable power RISES (the ceiling really moved, and in the right direction);
//   (2) the binding constraint STAYS 'chf' (the jet raised the CHF bound, it did not hand the
//       binding over to the junction limit — which would silently change what the number means);
//   (3) the landing's own stashed chfRatio sits in (1 - kSolveForChfResolutionRel, 1) — the SAME
//       band the jet-absent rig lands in, now measured against the EFFECTIVE ceiling. That is the
//       exit doing its job on a denominator it has never heard of.
void testFloodedJetChfInheritance() {
  const std::string tag = "flooded-jet-chf-inheritance";
  const std::optional<cryo::SatTable> table = syntheticTable();
  const double limit = 1250;  // as in testFloodedChfBinding: the junction cannot bind

  const auto topFaceRig = []() {
    cryo::PlateSimInput in = floodedInput(100);
    in.mesh = cp::makeBoxMesh({0, 0, 0}, {0.06, 0.06, 0.002});
    in.floodLevel = 1.0;
    in.load.sources[0].x = 0.025;
    in.load.sources[0].y = 0.025;
    return in;
  };

  cryo::PlateSimInput base = topFaceRig();
  base.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult rBase = cp::simulatePlate(base, table);
  ct::check(rBase.solveForResult.has_value() && rBase.solveForResult->converged,
            tag + ": jet-absent rig converged");
  if (!rBase.solveForResult.has_value()) return;
  const double pBase = rBase.solveForResult->allowablePower.value_or(0.0);

  // Cover the whole +z surface and use the labeled override to isolate controller inheritance
  // from correlation geometry (which jet_chf_test and jet_seam_test pin independently).
  cryo::PlateSimInput jetIn = topFaceRig();
  jetIn.solveFor = cryo::SolveForSpec{"die", limit};
  cryo::FloodedJetSpec jet;
  jet.jets = 16;
  jet.nozzleDiameter = 1e-3;
  jet.nozzleVelocity = 1.0;
  jet.pitch = 5e-3;
  jet.standoff = 4e-3;
  jet.target = cryo::FloodedJetTarget{0.0, 0.0, 0.06, 0.06};
  jet.chfMultiplier = 2.0;
  jetIn.flooded->jet = jet;
  const cryo::PlateSimResult r = cp::simulatePlate(jetIn, table);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged,
            tag + ": jet-enabled rig converged");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  const double pJet = s.allowablePower.value_or(0.0);

  // (2) binding stays 'chf'.
  ct::check(s.bindingConstraint.has_value() && *s.bindingConstraint == "chf",
            tag + ": bindingConstraint stays 'chf' under a jet",
            s.bindingConstraint.value_or("(none)"));
  // (1) allowable power rises. Realized band, not a bare `>`: the crossing moves as
  // M^(1/slope) with the measured dln(ratio)/dln(P) slope near unity, so M = 2 buys
  // roughly 1.7-2.2x. A band this tight fails if the multiplier is silently 1, if it is applied
  // twice, or if the cap leaked in.
  ct::check(pJet > 1.6 * pBase && pJet < 2.3 * pBase,
            tag + ": allowable power rises under the 2x jet ceiling",
            "base=" + std::to_string(pBase) + " jet=" + std::to_string(pJet));
  // The junction is still honestly below the limit — the rise is a CHF story, not a Tj story.
  ct::check(s.achievedJunctionTemp.has_value() && *s.achievedJunctionTemp < limit,
            tag + ": junction still below the limit");
  // (3) THE INHERITANCE PIN: the landing sits in the SAME resolution band, against the effective
  // ceiling, read from the SAME stash the verdicts used.
  ct::check(r.solveForFloodedChf.has_value() && r.solveForFloodedChf->evaluable &&
                r.solveForFloodedChf->ratio < 1.0 &&
                r.solveForFloodedChf->ratio > 1.0 - cp::kSolveForChfResolutionRel,
            tag + ": landing chfRatio inside (1 - band, 1) against the EFFECTIVE ceiling",
            r.solveForFloodedChf.has_value()
                ? "ratio=" + std::to_string(r.solveForFloodedChf->ratio)
                : "ratio=absent");
  // The stash reports WHY the ceiling moved, so a reader is never left guessing.
  ct::check(r.solveForFloodedChf->jetApplied && r.solveForFloodedChf->jetMultiplier == 2.0,
            tag + ": the stash carries the applied multiplier 2.0",
            std::to_string(r.solveForFloodedChf->jetMultiplier));

  // A DROPPED jet credit must leave the whole search bit-identical to the jet-absent rig — the
  // drop semantics reaching all the way through the controller.
  cryo::PlateSimInput deadIn = topFaceRig();
  deadIn.solveFor = cryo::SolveForSpec{"die", limit};
  cryo::FloodedJetSpec dead = jet;
  dead.chfMultiplier.reset();
  dead.standoff = 30e-3;  // the Katto & Kunihiro pool-boiling gate
  deadIn.flooded->jet = dead;
  const cryo::PlateSimResult rDead = cp::simulatePlate(deadIn, table);
  ct::check(rDead.solveForResult.has_value() &&
                rDead.solveForResult->allowablePower.has_value() &&
                *rDead.solveForResult->allowablePower == pBase,
            tag + ": a dropped credit lands BIT-EQUAL to the jet-absent rig",
            std::to_string(rDead.solveForResult.has_value()
                               ? rDead.solveForResult->allowablePower.value_or(-1)
                               : -1));
  ct::check(rDead.solveForResult.has_value() &&
                rDead.solveForResult->solves == rBase.solveForResult->solves,
            tag + ": a dropped credit runs the IDENTICAL probe sequence",
            std::to_string(rDead.solveForResult.has_value() ? rDead.solveForResult->solves : -1));
}

// D-V4-8: σ unavailable ⇒ SOLVEFOR_BURNOUT_UNBOUNDED + a Tj-only 'junction' binding (not silent).
void testFloodedSigmaUnavailable() {
  const std::string tag = "flooded-sigma-unavailable";
  cryo::SatTable noSigma = syntheticTable();
  std::fill(noSigma.sigma.begin(), noSigma.sigma.end(),
            std::numeric_limits<double>::quiet_NaN());  // Zuber CHF → non-finite
  const std::optional<cryo::SatTable> table = noSigma;
  const cryo::PlateSimResult fwd = cp::simulatePlate(floodedInput(100), table);
  const double limit = junctionOf(fwd, "die") - 1;
  cryo::PlateSimInput input = floodedInput(100);
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  ct::check(hasWarning(r, "SOLVEFOR_BURNOUT_UNBOUNDED"), tag + ": warns burnout unbounded");
  ct::check(r.solveForResult->bindingConstraint.has_value() &&
                *r.solveForResult->bindingConstraint == "junction",
            tag + ": Tj-only fallback binding is junction");
  ct::check(r.solveForResult->achievedJunctionTemp.has_value() &&
                std::abs(*r.solveForResult->achievedJunctionTemp - limit) <= 0.1,
            tag + ": achieved ~ limit (Tj-only)");
  // R1 remediation (A5 disposition): the σ-unavailable degeneracy DELIBERATELY ARMS the C4 tail —
  // measureBurnout returns {over:false, evaluable:false}, so with the burnout bound unevaluable
  // Tj is the only signal and the search is Tj-only by declaration; it is value-informed, NOT
  // part of the byte-frozen set (simulate.cpp's enumeration). Pin the armed count so the
  // disposition is test-visible: 8 solves (vs 17 for the frozen midpoint tail on this bracket).
  ct::check(r.solveForResult->solves == 8,
            tag + ": sigma-unavailable path is ARMED (solves == 8, not the frozen 17)",
            "solves=" + std::to_string(r.solveForResult->solves));
}

// D-V4-8: nucleatePool bath film boiling — a high junction limit lets the per-fluid superheat ceiling
// (Nitrogen 10 K, BATH_FILM_BOILING_RISK) bind first ⇒ bindingConstraint 'filmBoiling'.
void testBathFilmBoiling() {
  const std::string tag = "bath-film-boiling";
  const std::optional<cryo::SatTable> table = nitrogenTable();
  cryo::PlateSimInput input = bathInput();  // 80 W authored (past the 10 K ceiling)
  input.solveFor = cryo::SolveForSpec{"die", 400};  // Tsat 77.4 K + huge headroom
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->bindingConstraint.has_value() &&
                *r.solveForResult->bindingConstraint == "filmBoiling",
            tag + ": bindingConstraint filmBoiling");
  ct::check(r.solveForResult->achievedJunctionTemp.has_value() &&
                *r.solveForResult->achievedJunctionTemp < 400,
            tag + ": junction below the limit");
  ct::check(r.bath.has_value() && r.bath->peakWallSuperheat.has_value() &&
                *r.bath->peakWallSuperheat <= 10 + 1e-6,
            tag + ": peak superheat at/just below the 10 K ceiling (feasible side)");
  cryo::PlateSimInput hotter = bathInput();
  hotter.load.sources[0].power = *r.solveForResult->allowablePower * 1.4;
  const cryo::PlateSimResult hot = cp::simulatePlate(hotter, table);
  ct::check(hasWarning(hot, "BATH_FILM_BOILING_RISK"), tag + ": hotter power crosses the ceiling");
  ct::check(junctionOf(hot, "die") < 400, tag + ": junction alone would still allow it");
}

// D-V4-8: non-pool solve-for (E0 affine, E1 bisection) carries NO bindingConstraint (presence rule).
void testNonPoolNoBinding() {
  const std::string tag = "non-pool-no-binding";
  const cryo::PlateSimResult e0fwd = cp::simulatePlate(e0Input(), std::nullopt);
  cryo::PlateSimInput e0 = e0Input();
  e0.solveFor = cryo::SolveForSpec{"die", junctionOf(e0fwd, "die") - 3};
  const cryo::PlateSimResult r0 = cp::simulatePlate(e0, std::nullopt);
  ct::check(r0.solveForResult.has_value() && !r0.solveForResult->bindingConstraint.has_value(),
            tag + ": E0 affine carries no bindingConstraint");

  const std::optional<cryo::SatTable> table = syntheticTable();
  const cryo::PlateSimResult e1fwd = cp::simulatePlate(e1Input(), table);
  cryo::PlateSimInput e1 = e1Input();
  e1.solveFor = cryo::SolveForSpec{"die", junctionOf(e1fwd, "die") - 1.5};
  const cryo::PlateSimResult r1 = cp::simulatePlate(e1, table);
  ct::check(r1.solveForResult.has_value() && !r1.solveForResult->bindingConstraint.has_value(),
            tag + ": E1 bisection carries no bindingConstraint");
}

}  // namespace

// R2 (native-0.1.4): the E0 probe warm-start pin, on the bisection-forced E0 rig (channels
// present + no SatTable ⇒ CHANNEL_TABLE_MISSING ⇒ every forward call is ONE uniform-h E0
// conduction solve, so backend records map 1:1 onto controller solves). Pins:
//   * THREADING: solve #1 (the P = 0 probe) is COLD; every intermediate probe is WARM; the
//     LAST solve (the verification replay) is COLD — the strong-equivalence contract's
//     load-bearing half, asserted at the backend seam rather than inferred from bytes;
//   * EFFECTIVENESS: the last warm probe (bracketed within width() of the landing power)
//     costs strictly fewer CG iterations than the cold replay at the landing power, and its
//     first-boundary residual (rr0) is strictly smaller — the "rr0 frozen across probes"
//     profiling fingerprint is dead at the plate level.
void testE0WarmStartThreading() {
  const std::string tag = "e0-warmstart";
  const cryo::PlateSimResult fwd = cp::simulatePlate(e0Input(), std::nullopt);
  const double limit = junctionOf(fwd, "die") - 3;

  cryo::PlateSimInput input = e1Input();  // channels + no table => the same E0 solve, bisection
  input.voxelSize = 0.002;
  input.load = e0Input().load;
  input.solveFor = cryo::SolveForSpec{"die", limit};
  RecordingBackend rec;
  const cryo::PlateSimResult r = cp::simulatePlate(input, std::nullopt, &rec);
  ct::check(hasWarning(r, "CHANNEL_TABLE_MISSING"), tag + ": E0-fallback bisection route");
  ct::check(r.solveForResult.has_value() && r.solveForResult->converged, tag + ": converged");
  if (!r.solveForResult.has_value()) return;
  ct::check(r.solveForResult->method == "bisection", tag + ": method bisection");
  ct::check(static_cast<int>(rec.recs.size()) == r.solveForResult->solves,
            tag + ": one conduction solve per controller solve",
            std::to_string(rec.recs.size()) + " vs solves=" +
                std::to_string(r.solveForResult->solves));
  ct::check(rec.recs.size() >= 4, tag + ": enough probes to exercise the warm chain",
            std::to_string(rec.recs.size()));
  if (rec.recs.size() < 4) return;
  ct::check(!rec.recs.front().warm, tag + ": probe #1 (P = 0) is cold");
  ct::check(!rec.recs.back().warm, tag + ": the verification replay is COLD (equivalence)");
  bool middleWarm = true;
  for (std::size_t i = 1; i + 1 < rec.recs.size(); ++i) middleWarm = middleWarm && rec.recs[i].warm;
  ct::check(middleWarm, tag + ": every intermediate probe is warm-started");
  const RecordingBackend::Rec& lastProbe = rec.recs[rec.recs.size() - 2];
  const RecordingBackend::Rec& coldReplay = rec.recs.back();
  ct::check(lastProbe.iterations < coldReplay.iterations,
            tag + ": warm probe iterations < cold replay iterations",
            std::to_string(lastProbe.iterations) + " vs " +
                std::to_string(coldReplay.iterations));
  ct::check(lastProbe.rr0 < coldReplay.rr0, tag + ": warm probe rr0 < cold replay rr0",
            std::to_string(lastProbe.rr0) + " vs " + std::to_string(coldReplay.rr0));
}

// R2 (native-0.1.4): the input.warmStart -> flooded consumption seam, pinned per FORWARD CALL
// (flooded's own Picard chain passes initialT internally from the second ladder solve on, so
// "any warm record" cannot distinguish the hand-off — the FIRST record of a call can):
//   * a COLD flooded forward's first conduction solve is the uniform-flux bootstrap with an
//     EMPTY initialT (the pre-v0.7 path, byte-frozen);
//   * a WARM-STARTED forward's first conduction solve carries initialT (prevT = *warmT) AND
//     the run issues one FEWER conduction solve (sampling replaces the bootstrap EVALUATION —
//     flooded.cpp's "evals legitimately starts at 0").
// NOTE the plate-local CONTROLLER deliberately never hands pool-mode probes a warm start
// (simulate.cpp's warmStartProbes scoping — a warm Picard probe moves a CHF-bound landing past
// the 5e-4 cross-engine gate), so this test drives the consumption seam DIRECTLY with a manual
// warmStart, exactly as the coupled module (the seam's production caller) does. The controller
// side for non-pool probes is pinned by testE0WarmStartThreading.
void testFloodedWarmStartThreading() {
  const std::string tag = "flooded-warmstart";
  const std::optional<cryo::SatTable> table = syntheticTable();
  RecordingBackend recCold;
  const cryo::PlateSimResult fwd = cp::simulatePlate(floodedInput(50), table, &recCold);
  ct::check(fwd.ok, tag + ": cold forward ok");
  ct::check(!recCold.recs.empty() && !recCold.recs.front().warm,
            tag + ": cold forward's FIRST conduction solve has no initialT (bootstrap)");

  cryo::PlateSimInput warmIn = floodedInput(50);
  warmIn.warmStart = cryo::PlateWarmStart{std::vector<double>(fwd.T.begin(), fwd.T.end())};
  RecordingBackend recWarm;
  const cryo::PlateSimResult warm = cp::simulatePlate(warmIn, table, &recWarm);
  ct::check(warm.ok, tag + ": warm forward ok");
  ct::check(!recWarm.recs.empty() && recWarm.recs.front().warm,
            tag + ": warm forward's FIRST conduction solve consumed the warm start");
  ct::check(recWarm.recs.size() < recCold.recs.size(),
            tag + ": warm start replaces the bootstrap evaluation (fewer conduction solves)",
            std::to_string(recWarm.recs.size()) + " vs " + std::to_string(recCold.recs.size()));
  ct::check(recWarm.recs.front().rr0 < recCold.recs.front().rr0,
            tag + ": warm first-solve rr0 < cold bootstrap rr0",
            std::to_string(recWarm.recs.front().rr0) + " vs " +
                std::to_string(recCold.recs.front().rr0));
}

// R2 remediation (adversarial review): the POOL-COLD scoping pin — always built, CoolProp-free
// (the only prior guard was one CoolProp-conditional golden with ~2x margin, and bath-kind
// pool solve-for had no guard at all). The seam invariant it rides: on the cold-probe path
// BOTH pool families start every forward call with a COLD conduction solve (the bootstrap —
// flooded.cpp evalG(nullptr) / bath.cpp evalG with empty prevT) and every later solve of that
// call is internally warm (ladder prevT, polish from the accepted field). So the number of
// COLD records equals the number of forward calls (one slack allowed for the bath zero-flux
// refusal, which can decline to solve at 0 W). Flipping simulate.cpp's warmStartProbes to true
// removes the cold bootstrap from every probe after the first (flooded: sampling REPLACES the
// bootstrap evaluation and the first ladder solve arrives warm), collapsing the cold count to
// ~2 — un-scoping the pool paths is now a deliberate, test-visible act.
void testPoolProbesStayCold() {
  const std::string tag = "pool-cold";
  {  // flooded, CHF-binding — the family the scoping measurement came from.
    const std::optional<cryo::SatTable> table = syntheticTable();
    cryo::PlateSimInput input = floodedInput(100);
    input.solveFor = cryo::SolveForSpec{"die", 1250};  // junction cannot bind: CHF does
    RecordingBackend rec;
    const cryo::PlateSimResult r = cp::simulatePlate(input, table, &rec);
    ct::check(r.solveForResult.has_value() && r.solveForResult->converged,
              tag + ": flooded chf solve-for converged");
    if (!r.solveForResult.has_value()) return;
    const int solves = r.solveForResult->solves;
    int cold = 0;
    for (const auto& rr : rec.recs)
      if (!rr.warm) cold++;
    ct::check(solves >= 4, tag + ": flooded chain long enough to expose a flip",
              "solves=" + std::to_string(solves));
    ct::check(!rec.recs.empty() && !rec.recs.front().warm, tag + ": flooded first solve cold");
    ct::check(cold == solves,
              tag + ": every flooded forward call starts with a COLD bootstrap (probes stay cold)",
              "cold=" + std::to_string(cold) + " solves=" + std::to_string(solves) +
                  " records=" + std::to_string(rec.recs.size()));
  }
  {  // bath (nucleate pool, film-boiling family) — previously ungated entirely.
    const std::optional<cryo::SatTable> table = nitrogenTable();
    cryo::PlateSimInput base = bathInput();
    base.load.sources[0].power = 40;  // nucleate regime (the bath round-trip rig)
    const cryo::PlateSimResult fwd = cp::simulatePlate(base, table);
    const double limit = junctionOf(fwd, "die") - 0.5;
    cryo::PlateSimInput input = base;
    input.solveFor = cryo::SolveForSpec{"die", limit};
    RecordingBackend rec;
    const cryo::PlateSimResult r = cp::simulatePlate(input, table, &rec);
    ct::check(r.solveForResult.has_value() && r.solveForResult->converged,
              tag + ": bath solve-for converged");
    if (!r.solveForResult.has_value()) return;
    const int solves = r.solveForResult->solves;
    int cold = 0;
    for (const auto& rr : rec.recs)
      if (!rr.warm) cold++;
    ct::check(solves >= 4, tag + ": bath chain long enough to expose a flip",
              "solves=" + std::to_string(solves));
    ct::check(!rec.recs.empty() && !rec.recs.front().warm, tag + ": bath first solve cold");
    ct::check(cold >= solves - 1 && cold <= solves,
              tag + ": every bath forward call starts COLD (one slack for the 0 W refusal)",
              "cold=" + std::to_string(cold) + " solves=" + std::to_string(solves) +
                  " records=" + std::to_string(rec.recs.size()));
  }
}

int main() {
  testE0WarmStartThreading();
  testFloodedWarmStartThreading();
  testPoolProbesStayCold();
  testE0Affine();
  testAffineVsBisection();
  testBadSource();
  testAffineOverRange();
  testAuthoredAboveCap();
  testUnreachable();
  testRAbsentBaseTempLimit();
  testBareDiePeakLimit();  // v0.4 gate review MAJOR-1
  testE1RoundTrip();
  testBathRoundTrip();
  // D-V4-8 pool-boiling feasibility.
  testFloodedValueInformedTail();  // R1/C4 (absorbed testFloodedTjBinding — same fixture)
  testFloodedChfBinding();
  testFloodedJetChfInheritance();  // E12 (D-E12-7) composition invariant
  testFloodedSigmaUnavailable();
  testBathFilmBoiling();
  testNonPoolNoBinding();
  return ct::exitCode();
}
