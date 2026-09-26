// ============================================================================================
// plate_loop_split_test.cpp (labels cpu;coupled) — module gate for the E13/P2 parallel-BRANCH
// flow split (cryo::coupled::detail::splitLoopBranches) against native-owned reference fixtures
// under native/tests/fixtures/modules/plateLoopSplit/<case>.json.
//
// COOLPROP-FREE by construction: the header under test is header-only and pulls nothing but
// cryo/plate_loop.hpp, so this binary is registered OUTSIDE the CRYO_BUILD_COOLPROP guard (the
// coupled::stage1_cancel precedent) and the split algorithm keeps a gate on a CoolProp-off build.
//
// GATE (D-E13-15 acceptance (ii)):
//   PRIMARY — iterations EXACT (int), converged/ledinegg/noHydraulics EXACT (bool), and
//   mdot/dP/dPCommon/spread/ratio ≤ 1e-9 REL against the fixture. Each case is then re-run with a
//   FRESH evaluator lambda and every output re-compared BIT-exactly (determinism).
//   three-asym-powerlaw additionally carries two analytic cross-checks that do not depend on the
//   fixture at all: exact mass (|Σṁ − ṁ| ≤ 1e-12 rel) and the power-law solution
//   (m_i/m_j)^b == a_j/a_i to 1e-4.
//
// The evaluator seam (evalBranchDP(i, ṁ) → ΔP) is a pure closure per case:
//   * "powerLaw"  ΔP_i = a_i·ṁ^b                      (coefficients[] + exponent)
//   * "nshape"    ΔP_0 = 2e5 − 1e7·ṁ + 4e8·ṁ²,  ΔP_1 = 8e6·ṁ   — the flowSplit_test.cpp N-shape
//                 mock, copied VERBATIM so the two Ledinegg gates measure the same map.
//   * "zero"      ΔP_i ≡ 0                            (the all-E0 manifold)
// Expected values were produced ONCE by this native code, reviewed against those analytic
// cross-checks, and committed; there is no generator (native/tests/fixtures/README.md).
// ============================================================================================
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "golden.hpp"
#include "plate_loop_split.hpp"

using cryo::coupled::detail::LoopBranchEvaluator;
using cryo::coupled::detail::LoopSplitResult;
using cryo::coupled::detail::splitLoopBranches;
using cryo::testing::bitEqualF64;
using cryo::testing::check;
using cryo::testing::compareF64Arrays;
using cryo::testing::exitCode;
using cryo::testing::listModuleCaseIds;
using cryo::testing::loadF64Array;
using cryo::testing::loadModuleCase;

namespace {

// D-E13-15 acceptance (ii) tolerance table.
constexpr double kRelTol = 1e-9;       // mdot / dP / dPCommon / spread / ratio
constexpr double kMassRelTol = 1e-12;  // |Σṁ − ṁ_total|
constexpr double kPowerLawTol = 1e-4;  // the (m_i/m_j)^b == a_j/a_i analytic cross-check

// The expected case-id set of modules/plateLoopSplit (acceptance (ii) pins the COUNT).
constexpr std::size_t kCaseCount = 4;

std::string f17(double v) {
  char buf[40];
  std::snprintf(buf, sizeof(buf), "%.17g", v);
  return std::string(buf);
}

std::string joinF17(const std::vector<double>& v) {
  std::string s = "[";
  for (std::size_t i = 0; i < v.size(); i++) {
    if (i != 0) s += ", ";
    s += f17(v[i]);
  }
  return s + "]";
}

// Build the case's branch evaluator. A FRESH closure per call — the determinism rerun must not
// share a single captured state with the first run.
LoopBranchEvaluator makeEvaluator(const nlohmann::json& in) {
  const std::string kind = in.contains("kind") ? in.at("kind").get<std::string>() : "powerLaw";
  if (kind == "nshape") {
    // flowSplit_test.cpp:231-237 makeLedineggEval, verbatim: ch0 = 2e5 − 1e7·m + 4e8·m²;
    // ch1 = 8e6·m.
    return [](int i, double m) -> std::optional<double> {
      return (i == 0) ? (2e5 - 1e7 * m + 4e8 * m * m) : (8e6 * m);
    };
  }
  if (kind == "zero") {
    return [](int, double) -> std::optional<double> { return 0.0; };
  }
  const std::vector<double> a = loadF64Array(in.at("coefficients"));
  const double b = in.at("exponent").get<double>();
  return [a, b](int i, double m) -> std::optional<double> {
    return a[static_cast<std::size_t>(i)] * std::pow(m, b);
  };
}

int branchCount(const nlohmann::json& in) {
  if (in.contains("branches")) return in.at("branches").get<int>();
  return static_cast<int>(in.at("coefficients").size());
}

cryo::PlateLoopSplitOptions optionsOf(const nlohmann::json& in) {
  cryo::PlateLoopSplitOptions o;
  if (in.contains("spreadTol")) o.spreadTol = in.at("spreadTol").get<double>();
  if (in.contains("maxIterations")) o.maxIterations = in.at("maxIterations").get<int>();
  return o;
}

void checkArray(const std::string& what, const std::vector<double>& expected,
                const std::vector<double>& actual) {
  if (expected.size() != actual.size()) {
    check(false, what + ": size", "expected=" + std::to_string(expected.size()) +
                                      " got=" + std::to_string(actual.size()));
    return;
  }
  const cryo::testing::ArrayCompareReport rep = compareF64Arrays(expected, actual, kRelTol);
  check(rep.pass, what, rep.describe() + " actual=" + joinF17(actual));
}

void checkRel(const std::string& what, double expected, double actual) {
  check(cryo::testing::approxEqual(actual, expected, kRelTol), what,
        "expected=" + f17(expected) + " got=" + f17(actual));
}

void runCase(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("plateLoopSplit", id);
  const nlohmann::json& in = fixture.at("inputs");
  const nlohmann::json& e = fixture.at("expected");

  const double mdotTotal = in.at("mdotTotal").get<double>();
  const int n = branchCount(in);
  const cryo::PlateLoopSplitOptions opts = optionsOf(in);

  const LoopSplitResult r = splitLoopBranches(mdotTotal, n, makeEvaluator(in), opts);

  // Realized-value diagnostic: the line the fixture rows were transcribed from.
  std::printf("[plate-loop-split] %s mdot=%s dP=%s dPCommon=%s spread=%s ratio=%s "
              "iterations=%d converged=%d ledinegg=%d noHydraulics=%d\n",
              id.c_str(), joinF17(r.mdot).c_str(), joinF17(r.dP).c_str(), f17(r.dPCommon).c_str(),
              f17(r.spread).c_str(), f17(r.ratio).c_str(), r.iterations,
              r.converged ? 1 : 0, r.ledinegg ? 1 : 0, r.noHydraulics ? 1 : 0);

  // --- ints / bools : EXACT ---------------------------------------------------------------
  const int itExp = e.at("iterations").get<int>();
  check(r.iterations == itExp, id + ": iterations exact",
        "expected=" + std::to_string(itExp) + " got=" + std::to_string(r.iterations));
  check(r.converged == e.at("converged").get<bool>(), id + ": converged exact", "");
  check(r.ledinegg == e.at("ledinegg").get<bool>(), id + ": ledinegg exact", "");
  check(r.noHydraulics == e.at("noHydraulics").get<bool>(), id + ": noHydraulics exact", "");
  check(!r.aborted, id + ": not aborted", "");

  // --- doubles : ≤ 1e-9 rel ----------------------------------------------------------------
  checkArray(id + ": mdot", loadF64Array(e.at("mdot")), r.mdot);
  checkArray(id + ": dP", loadF64Array(e.at("dP")), r.dP);
  checkRel(id + ": dPCommon", e.at("dPCommon").get<double>(), r.dPCommon);
  checkRel(id + ": spread", e.at("spread").get<double>(), r.spread);
  checkRel(id + ": ratio", e.at("ratio").get<double>(), r.ratio);

  // --- exact mass (fixture-independent) ----------------------------------------------------
  double sum = 0;
  for (std::size_t i = 0; i < r.mdot.size(); i++) sum += r.mdot[i];
  check(std::fabs(sum - mdotTotal) <= kMassRelTol * mdotTotal, id + ": exact mass",
        "Sum=" + f17(sum) + " total=" + f17(mdotTotal));

  // --- determinism : a FRESH evaluator lambda reproduces every byte ------------------------
  const LoopSplitResult r2 = splitLoopBranches(mdotTotal, n, makeEvaluator(in), opts);
  check(bitEqualF64(r.mdot, r2.mdot), id + ": rerun mdot bit-identical", "");
  check(bitEqualF64(r.dP, r2.dP), id + ": rerun dP bit-identical", "");
  check(r.dPCommon == r2.dPCommon && r.spread == r2.spread && r.ratio == r2.ratio,
        id + ": rerun scalars bit-identical", "");
  check(r.iterations == r2.iterations && r.converged == r2.converged &&
            r.ledinegg == r2.ledinegg && r.noHydraulics == r2.noHydraulics &&
            r.aborted == r2.aborted,
        id + ": rerun discrete identical", "");
}

// three-asym-powerlaw carries the analytic solution of the converged split: equal ΔP means
// a_i·m_i^b == a_j·m_j^b, i.e. (m_i/m_j)^b == a_j/a_i. This gate does not read the fixture.
void checkPowerLawSolution(const std::string& id) {
  const nlohmann::json fixture = loadModuleCase("plateLoopSplit", id);
  const nlohmann::json& in = fixture.at("inputs");
  const std::vector<double> a = loadF64Array(in.at("coefficients"));
  const double b = in.at("exponent").get<double>();
  const LoopSplitResult r = splitLoopBranches(in.at("mdotTotal").get<double>(),
                                              static_cast<int>(a.size()), makeEvaluator(in),
                                              optionsOf(in));
  for (std::size_t i = 0; i < a.size(); i++) {
    for (std::size_t j = 0; j < a.size(); j++) {
      if (i == j) continue;
      const double lhs = std::pow(r.mdot[i] / r.mdot[j], b);
      const double rhs = a[j] / a[i];
      check(std::fabs(lhs - rhs) <= kPowerLawTol, id + ": power-law solution " +
                                                      std::to_string(i) + "/" + std::to_string(j),
            "(m_i/m_j)^b=" + f17(lhs) + " a_j/a_i=" + f17(rhs));
    }
  }
}

}  // namespace

int main() {
  const std::vector<std::string> ids = listModuleCaseIds("plateLoopSplit");
  check(ids.size() == kCaseCount, "plateLoopSplit: case count",
        "expected=" + std::to_string(kCaseCount) + " got=" + std::to_string(ids.size()));
  for (const std::string& id : ids) runCase(id);
  checkPowerLawSolution("plateloopsplit-three-asym-powerlaw");
  return exitCode();
}
