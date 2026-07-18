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
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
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

bool hasWarning(const cryo::PlateSimResult& r, const char* code) {
  for (const cryo::SimWarning& w : r.warnings)
    if (w.code == code) return true;
  return false;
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
  const cryo::PlateSimResult fwd = cp::simulatePlate(bathInput(), table);
  ct::check(fwd.bath.has_value(), tag + ": forward bath ran");
  const double TjAuth = junctionOf(fwd, "die");
  ct::check(TjAuth > 77.4, tag + ": authored junction above Tsat");
  const double limit = TjAuth - 0.5;

  cryo::PlateSimInput input = bathInput();
  input.solveFor = cryo::SolveForSpec{"die", limit};
  const cryo::PlateSimResult r = cp::simulatePlate(input, table);
  ct::check(r.ok, tag + ": ok");
  ct::check(r.bath.has_value(), tag + ": the returned solve is a REAL bath solve");
  ct::check(r.solveForResult.has_value(), tag + ": solveForResult present");
  if (!r.solveForResult.has_value()) return;
  const cryo::SolveForResult& s = *r.solveForResult;
  ct::check(s.method == "bisection", tag + ": method bisection");
  ct::check(s.converged, tag + ": converged (the zero-flux refusal at 0 W must not fail it)");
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

}  // namespace

int main() {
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
  return ct::exitCode();
}
