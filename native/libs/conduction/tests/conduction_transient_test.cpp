// ============================================================================================
// conduction_transient_test.cpp (labels cpu;golden) — E9/α mass-term primitive gates (D-E9-3).
//
// Four gates:
//
//  A. SINGLE-CELL closed form: one BE step on a 1×1×1 cell must equal the closed-form update
//     T¹ = (ΣhA·Tf + Q + mC·T⁰) / (ΣhA + mC), mC = ρcp·dx³/dt — derived from the assembly
//     (deg = 0 for one cell so no G term), the exact backward-Euler update of the lumped
//     capacitance ODE ρcp·V·dT/dt = Q + hA·(Tf − T). Mirror of the fdm.test.ts web twin.
//
//  B. ABSENT-FIELD BIT IDENTITY: a steady problem solved with default-constructed transient
//     fields, with explicit absent-equivalents (0/0/empty), and with every PARTIAL opt-in must
//     produce bit-identical T (+ identical iterations/residual) — the guard skips the term
//     entirely, never adds 0.0. The full trio must CHANGE the result (the guard fires).
//
//  C. THREAD-COUNT DETERMINISM with the mass term active (D-N5 must survive E9): T and
//     residual bit-identical at threadCount 1 vs 8.
//
//  D. NATIVE REFERENCE FIXTURE under native/tests/fixtures/modules/fdm/* — rebuild the
//     ConductionProblem from the embedded inputs, solve, and tolerance-gate |ΔT|∞ ≤ 1e-9 K
//     against the frozen expected field. ok/excluded* compare exactly;
//     iterations/residual are report-only.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/conduction.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
namespace ct = cryo::testing;

namespace {

/// The steady slab the absent-field gates run on (mirror of the fdm.test.ts steadySlabProblem).
ConductionProblem steadySlab() {
  ConductionProblem p;
  p.nx = 8;
  p.ny = 6;
  p.nz = 4;
  p.dx = 1e-3;
  p.k = 390;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(8 * 6 * 4), 1);
  p.tolerance = 1e-8;
  for (int64_t j = 0; j < 6; j++) {
    for (int64_t i = 0; i < 8; i++) {
      p.robin.push_back({i + 8 * j + 8 * 6 * 3, 3000.0, 250.0});
      p.neumann.push_back({i + 8 * j, 40.0 / 48.0});
    }
  }
  return p;
}

}  // namespace

int main() {
  try {
    // ---- Gate A: single-cell BE step vs the closed form -------------------------------------
    {
      ConductionProblem p;
      p.nx = 1;
      p.ny = 1;
      p.nz = 1;
      p.dx = 1e-3;
      p.k = 390;
      p.solid = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1});
      p.robin.push_back({0, 1000.0, 300.0});
      p.neumann.push_back({0, 2.0});
      p.tolerance = 1e-12;
      p.rhoCp = 3449600.0;  // 8960 · 385 — the copper preset product (D-E9-6)
      p.dt = 0.01;
      p.prevT = std::make_shared<const std::vector<double>>(std::vector<double>{350.0});
      const ConductionSolution s = solveConduction(p, 1);
      ct::check(s.ok, "A: single-cell BE step converges", s.error);
      const double hA = 1000.0 * 1e-3 * 1e-3;
      const double mC = (3449600.0 * 1e-3 * 1e-3 * 1e-3) / 0.01;
      const double closedForm = (hA * 300.0 + 2.0 + mC * 350.0) / (hA + mC);
      ct::check(std::fabs(s.T[0] - closedForm) / closedForm < 1e-12,
                "A: single-cell BE step == closed form (rel < 1e-12)",
                "native=" + std::to_string(s.T[0]) + " closed=" + std::to_string(closedForm));
      // L-stability sanity: the step lands between T⁰ and the Q-shifted steady point.
      const double steady = 300.0 + 2.0 / hA;
      ct::check(s.T[0] > std::min(350.0, steady) - 1e-9 &&
                    s.T[0] < std::max(350.0, steady) + 1e-9,
                "A: BE step cannot overshoot the steady point");
    }

    // ---- Gate B: absent-field bit identity + the guard actually firing ----------------------
    {
      const ConductionSolution bare = solveConduction(steadySlab(), 1);
      ct::check(bare.ok, "B: steady slab converges", bare.error);

      ConductionProblem zeroed = steadySlab();
      zeroed.rhoCp = 0.0;
      zeroed.dt = 0.0;
      zeroed.prevT.reset();  // absent form 1: NULL
      const ConductionSolution z = solveConduction(zeroed, 1);
      ct::check(ct::bitEqualF64(bare.T, z.T), "B: explicit absent-equivalents ⇒ T bit-identical");
      ct::check(z.iterations == bare.iterations && z.residual == bare.residual,
                "B: iterations/residual identical with absent-equivalents");

      // The shared big fields define ABSENT as null OR a pointer to an empty vector, and the
      // assembly guards test `ptr && !ptr->empty()` for exactly that reason: a producer that
      // wraps a possibly-empty buffer must land on the same code path a null does. Both
      // directions, on both fields, against the same steady baseline.
      ConductionProblem emptyPtrs = steadySlab();
      emptyPtrs.rhoCp = 3449600.0;
      emptyPtrs.dt = 0.05;
      emptyPtrs.prevT = std::make_shared<const std::vector<double>>();     // absent form 2
      emptyPtrs.initialT = std::make_shared<const std::vector<double>>();  // absent form 2
      const ConductionSolution ep = solveConduction(emptyPtrs, 1);
      ct::check(ct::bitEqualF64(bare.T, ep.T),
                "B: pointer-to-EMPTY prevT/initialT ≡ NULL ⇒ T bit-identical");
      ct::check(ep.iterations == bare.iterations && ep.residual == bare.residual,
                "B: iterations/residual identical with pointer-to-empty fields");

      ConductionProblem noPrevT = steadySlab();
      noPrevT.rhoCp = 3449600.0;
      noPrevT.dt = 0.05;
      const ConductionSolution np = solveConduction(noPrevT, 1);
      ct::check(ct::bitEqualF64(bare.T, np.T),
                "B: partial opt-in (rhoCp+dt, no prevT) ⇒ bit-identical steady");

      ConductionProblem noDt = steadySlab();
      noDt.rhoCp = 3449600.0;
      noDt.prevT =
          std::make_shared<const std::vector<double>>(static_cast<size_t>(8 * 6 * 4), 300.0);
      const ConductionSolution nd = solveConduction(noDt, 1);
      ct::check(ct::bitEqualF64(bare.T, nd.T),
                "B: partial opt-in (rhoCp+prevT, no dt) ⇒ bit-identical steady");

      ConductionProblem full = steadySlab();
      full.rhoCp = 3449600.0;
      full.dt = 0.05;
      full.prevT =
          std::make_shared<const std::vector<double>>(static_cast<size_t>(8 * 6 * 4), 300.0);
      const ConductionSolution f = solveConduction(full, 1);
      ct::check(f.ok, "B: transient slab converges", f.error);
      ct::check(!ct::bitEqualF64(bare.T, f.T), "B: the full trio CHANGES the result (guard fires)");

      // ---- Gate C: thread-count determinism with the mass term active (D-N5 survives E9) ----
      const ConductionSolution f8 = solveConduction(full, 8);
      ct::check(ct::bitEqualF64(f.T, f8.T), "C: transient T bit-identical at threads 1 vs 8");
      ct::check(f.iterations == f8.iterations && f.residual == f8.residual,
                "C: transient iterations/residual identical across thread counts");
    }

    // ---- Gate D: native reference fixture under native/tests/fixtures/modules/fdm/* --------
    const std::vector<std::string> ids = ct::listModuleCaseIds("fdm");
    ct::check(!ids.empty(), "D: fdm module has at least one golden case");
    for (const std::string& id : ids) {
      const nlohmann::json c = ct::loadModuleCase("fdm", id);
      const nlohmann::json& in = c.at("inputs");

      ConductionProblem p;
      p.nx = in.at("nx").get<int64_t>();
      p.ny = in.at("ny").get<int64_t>();
      p.nz = in.at("nz").get<int64_t>();
      p.dx = in.at("dx").get<double>();
      p.k = in.at("k").get<double>();
      p.solid = std::make_shared<const std::vector<uint8_t>>(ct::loadU8Array(in.at("solid")));
      for (const auto& f : in.at("robin")) {
        p.robin.push_back(
            {f.at("cell").get<int64_t>(), f.at("h").get<double>(), f.at("Tf").get<double>()});
      }
      for (const auto& s : in.at("neumann")) {
        p.neumann.push_back({s.at("cell").get<int64_t>(), s.at("Q").get<double>()});
      }
      p.tolerance = in.at("tolerance").get<double>();
      p.maxIterations = in.at("maxIterations").get<int64_t>();
      p.rhoCp = in.at("rhoCp").get<double>();
      p.dt = in.at("dt").get<double>();
      p.prevT = std::make_shared<const std::vector<double>>(ct::loadF64Array(in.at("prevT")));

      const ConductionSolution s1 = solveConduction(p, 1);
      const nlohmann::json& exp = c.at("expected");
      ct::check(s1.ok == exp.at("ok").get<bool>(), id + ": ok matches fixture");
      const std::vector<double> Texp = ct::loadF64Array(exp.at("T"));
      const ct::ArrayCompareReport rep = ct::compareF64Arrays(Texp, s1.T, 0.0, 1e-9);
      ct::check(rep.pass, id + ": |dT|inf <= 1e-9 K vs web fixture (NaN==NaN voids)",
                rep.describe());
      ct::check(s1.excludedSolidCells == exp.at("excludedSolidCells").get<int64_t>(),
                id + ": excludedSolidCells exact");
      ct::check(s1.excludedPower == exp.at("excludedPower").get<double>(),
                id + ": excludedPower exact");
      std::printf(
          "[e9-golden] %s: worst |dT| = %.3e K (index %zu); iterations native=%lld "
          "fixture=%lld (report-only); residual native=%.6e fixture=%.6e\n",
          id.c_str(), rep.worstAbsErr, rep.worstIndex, static_cast<long long>(s1.iterations),
          static_cast<long long>(exp.at("iterations").get<int64_t>()), s1.residual,
          exp.at("residual").get<double>());

      // Determinism doctrine: the same fixture re-solved (and at another thread count) is
      // bit-identical.
      const ConductionSolution s8 = solveConduction(p, 8);
      ct::check(ct::bitEqualF64(s1.T, s8.T), id + ": T bit-identical at threads 1 vs 8");
      ct::check(s1.iterations == s8.iterations && s1.residual == s8.residual,
                id + ": iterations/residual identical across thread counts");
    }
  } catch (const std::exception& ex) {
    ct::fail("conduction_transient_test threw", ex.what());
  }
  return ct::exitCode();
}
