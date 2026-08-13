// ============================================================================================
// cycle_solver_utils_test — unit tests for solverUtils.cpp (clamp, solveLinear, solveBounded).
//
// These tests exercise the native damped-Newton / coordinate-bisection contract on small
// analytically known problems, including recovery, hard residual-evaluation budgets, and
// coupled projection. They pin deterministic behavior without depending on another engine.
// ============================================================================================
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "cryo/cycle/constants.hpp"
#include "cryo/cycle/solverUtils.hpp"
#include "cycle_test_util.hpp"

using cryo::cycle::BoundedProblem;
using cryo::cycle::clamp;
using cryo::cycle::solveBounded;
using cryo::cycle::solveLinear;
using cryo::cycle::SolveOptions;
using cryo::cycle::SolveOutcome;

int main() {
  // The projected-probe and hard-budget semantics below intentionally change cycle numerics.
  cyctest::check(cryo::cycle::CYCLE_ENGINE_VERSION == "cycle-2.2.1",
                 "cycle solver semantic version records projected-probe/budget change");

  // ---- clamp(v, lo, hi) = v < lo ? lo : v > hi ? hi : v ----
  cyctest::exact(clamp(5.0, 0.0, 10.0), 5.0, "clamp inside");
  cyctest::exact(clamp(-1.0, 0.0, 10.0), 0.0, "clamp below → lo");
  cyctest::exact(clamp(20.0, 0.0, 10.0), 10.0, "clamp above → hi");
  cyctest::exact(clamp(0.0, 0.0, 10.0), 0.0, "clamp at lo boundary");
  cyctest::exact(clamp(10.0, 0.0, 10.0), 10.0, "clamp at hi boundary");

  // ---- solveLinear(A, b, n): Gaussian elimination w/ partial pivoting ----

  // 2×2: [[2,1],[1,3]]·x = [5,10] → x = [1,3].
  {
    const std::optional<std::vector<double>> x =
        solveLinear({{2.0, 1.0}, {1.0, 3.0}}, {5.0, 10.0}, 2);
    cyctest::check(x.has_value(), "solveLinear 2x2 has a solution");
    if (x) {
      cyctest::closeTo((*x)[0], 1.0, 12, "solveLinear 2x2 x0");
      cyctest::closeTo((*x)[1], 3.0, 12, "solveLinear 2x2 x1");
    }
  }

  // 3×3 requiring a pivot swap (first pivot is 0): rows chosen so partial pivoting kicks in.
  // [[0,2,1],[1,0,0],[0,1,1]]·x = [3,4,2] → x = [4,1,1].
  {
    const std::optional<std::vector<double>> x =
        solveLinear({{0.0, 2.0, 1.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 1.0}}, {3.0, 4.0, 2.0}, 3);
    cyctest::check(x.has_value(), "solveLinear 3x3 (pivot) has a solution");
    if (x) {
      cyctest::closeTo((*x)[0], 4.0, 11, "solveLinear 3x3 x0");
      cyctest::closeTo((*x)[1], 1.0, 11, "solveLinear 3x3 x1");
      cyctest::closeTo((*x)[2], 1.0, 11, "solveLinear 3x3 x2");
    }
  }

  // Singular matrix ⇒ null (pivot magnitude < 1e-14). [[1,2],[2,4]] is rank 1.
  {
    const std::optional<std::vector<double>> x = solveLinear({{1.0, 2.0}, {2.0, 4.0}}, {3.0, 6.0}, 2);
    cyctest::check(!x.has_value(), "solveLinear singular → null");
  }

  // ---- solveBounded: damped Newton + coordinate-bisection ----

  // (a) n=1 scalar root: f(x) = x² − 2, root √2 ∈ [0, 2]. Newton with FD Jacobian converges.
  {
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {2.0};
    p.fdStep = {1e-6};
    p.residuals = [](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      return std::vector<double>{x[0] * x[0] - 2.0};
    };
    SolveOptions opts;
    opts.maxIterations = 150;
    opts.tol = 1e-7;
    const SolveOutcome out = solveBounded(p, {1.0}, opts);
    cyctest::check(out.converged, "solveBounded x^2-2 converged");
    cyctest::closeTo(out.x[0], std::sqrt(2.0), 6, "solveBounded x^2-2 root = sqrt(2)");
    cyctest::lessThan(out.norm, 1e-7, "solveBounded x^2-2 norm < tol");
  }

  // (b) n=2 linear system: r = A·x − b with A=[[2,1],[1,3]], b=[5,10] → x=[1,3].
  {
    BoundedProblem p;
    p.n = 2;
    p.lower = {-10.0, -10.0};
    p.upper = {10.0, 10.0};
    p.fdStep = {1e-6, 1e-6};
    p.residuals = [](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      return std::vector<double>{2.0 * x[0] + 1.0 * x[1] - 5.0, 1.0 * x[0] + 3.0 * x[1] - 10.0};
    };
    SolveOptions opts;
    opts.maxIterations = 150;
    opts.tol = 1e-7;
    const SolveOutcome out = solveBounded(p, {0.0, 0.0}, opts);
    cyctest::check(out.converged, "solveBounded 2x2 linear converged");
    cyctest::closeTo(out.x[0], 1.0, 5, "solveBounded 2x2 x0 = 1");
    cyctest::closeTo(out.x[1], 3.0, 5, "solveBounded 2x2 x1 = 3");
  }

  // (c) Non-evaluable initial point → deterministic quasi-random recovery scan finds a valid
  //     start, then converges. residuals returns null when x[0] < 0.5 (initial guess is 0).
  {
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {3.0};
    p.fdStep = {1e-6};
    p.residuals = [](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      if (x[0] < 0.5) return std::nullopt;  // not evaluable near the initial guess
      return std::vector<double>{x[0] - 2.0};
    };
    SolveOptions opts;
    opts.maxIterations = 150;
    opts.tol = 1e-7;
    const SolveOutcome out = solveBounded(p, {0.0}, opts);
    cyctest::check(out.converged, "solveBounded recovery-scan converged");
    cyctest::closeTo(out.x[0], 2.0, 6, "solveBounded recovery-scan root = 2");
  }

  // (d) Fully non-evaluable problem: recovery scan never finds a point ⇒ norm=Infinity,
  //     converged=false, empty residual, 0 iterations.
  {
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {1.0};
    p.fdStep = {1e-6};
    p.residuals = [](const std::vector<double>&) -> std::optional<std::vector<double>> {
      return std::nullopt;
    };
    SolveOptions opts;
    opts.maxIterations = 150;
    opts.tol = 1e-7;
    const SolveOutcome out = solveBounded(p, {0.5}, opts);
    cyctest::check(!out.converged, "solveBounded all-nonevaluable not converged");
    cyctest::check(out.r.empty(), "solveBounded all-nonevaluable empty residual");
    cyctest::exact(out.iterations, 0, "solveBounded all-nonevaluable 0 iterations");
    cyctest::check(out.norm == std::numeric_limits<double>::infinity(),
                   "solveBounded all-nonevaluable norm = Infinity");
  }

  // (e) presweeps shape the guess: same scalar root as (a) but with presweeps=2. Still converges
  //     to √2; the coordinate-bisection sweep alone brackets and refines the sign change.
  {
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {2.0};
    p.fdStep = {1e-6};
    p.residuals = [](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      return std::vector<double>{x[0] * x[0] - 2.0};
    };
    SolveOptions opts;
    opts.maxIterations = 150;
    opts.tol = 1e-7;
    opts.presweeps = 2;
    const SolveOutcome out = solveBounded(p, {0.1}, opts);
    cyctest::check(out.converged, "solveBounded presweeps converged");
    cyctest::closeTo(out.x[0], std::sqrt(2.0), 6, "solveBounded presweeps root = sqrt(2)");
  }

  // (f) The evaluation budget is hard even when recovery, Jacobian construction and the
  //     coordinate sweep would otherwise make more residual calls. The n=1 budget is five.
  {
    int calls = 0;
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {1.0};
    p.fdStep = {1e-6};
    p.residuals = [&](const std::vector<double>&) -> std::optional<std::vector<double>> {
      calls++;
      return std::vector<double>{1.0};  // singular Newton system forces the sweep fallback
    };
    SolveOptions opts;
    opts.maxIterations = 1;
    opts.tol = 1e-12;
    const SolveOutcome out = solveBounded(p, {0.5}, opts);
    cyctest::exact(out.evals, 5, "solveBounded fallback spends no more than n=1 budget");
    cyctest::exact(calls, 5, "solveBounded residual callable is never invoked past budget");

    opts.maxIterations = 0;
    const SolveOutcome zeroBudget = solveBounded(p, {0.5}, opts);
    cyctest::exact(zeroBudget.evals, 0, "solveBounded zero iteration budget has zero evaluations");
    cyctest::exact(calls, 5, "solveBounded zero budget does not call residuals");
  }

  // (g) Finite-difference probes must use the same coupled projection as all other samples.
  //     Before that invariant, the first Newton Jacobian probes the off-manifold points and this
  //     residual callback records them. The singular projected column deliberately falls back to
  //     the deterministic coordinate sweep, which still reaches the constrained root.
  {
    int offManifoldCalls = 0;
    BoundedProblem p;
    p.n = 2;
    p.lower = {0.0, 0.0};
    p.upper = {1.0, 1.0};
    p.fdStep = {1e-6, 1e-6};
    p.project = [](std::vector<double>& x) { x[1] = x[0]; };
    p.residuals = [&](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      if (std::fabs(x[1] - x[0]) > 1e-12) offManifoldCalls++;
      return std::vector<double>{x[0] - 0.6, x[1] - 0.6};
    };
    SolveOptions opts;
    opts.maxIterations = 20;
    opts.tol = 1e-7;
    const SolveOutcome out = solveBounded(p, {0.2, 0.2}, opts);
    cyctest::exact(offManifoldCalls, 0,
                   "solveBounded finite-difference probes remain on the projected manifold");
    cyctest::check(out.converged, "solveBounded projected-manifold problem converged");
    cyctest::closeTo(out.x[0], 0.6, 6, "solveBounded projected-manifold x0 root");
    cyctest::closeTo(out.x[1], 0.6, 6, "solveBounded projected-manifold x1 root");
  }

  // (h) The current point may already be a coarse-grid abscissa. It is one candidate, not two
  //     residual evaluations: a constant residual makes two deterministic sweeps consume
  //     1 initial + 2 Jacobians + 2 * (9 unique candidates + 1 post-sweep) = 23 calls.
  {
    int calls = 0;
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {1.0};
    p.fdStep = {1e-6};
    p.residuals = [&](const std::vector<double>&) -> std::optional<std::vector<double>> {
      calls++;
      return std::vector<double>{1.0};  // singular Newton system selects coordinate sweeps
    };
    SolveOptions opts;
    opts.maxIterations = 10;
    opts.tol = 1e-12;
    const SolveOutcome out = solveBounded(p, {0.5}, opts);
    cyctest::exact(out.evals, 23, "solveBounded deduplicates a grid-aligned current candidate");
    cyctest::exact(calls, 23, "solveBounded evaluates each sorted candidate abscissa once");
  }

  // (i) A useful damped Newton point can occupy the final budget slot. Here the full and half
  //     steps increase |r|; alpha=0.25 decreases it and is the fifth (last allowed) evaluation.
  {
    int calls = 0;
    BoundedProblem p;
    p.n = 1;
    p.lower = {0.0};
    p.upper = {10.0};
    p.fdStep = {1e-6};
    p.residuals = [&](const std::vector<double>& x) -> std::optional<std::vector<double>> {
      calls++;
      return std::vector<double>{std::exp(x[0]) - 11.0};
    };
    SolveOptions opts;
    opts.maxIterations = 1;  // n=1 => exactly five residual evaluations
    opts.tol = 1e-12;
    const SolveOutcome out = solveBounded(p, {0.0}, opts);
    cyctest::exact(out.evals, 5, "solveBounded line search consumes the full permitted budget");
    cyctest::exact(calls, 5, "solveBounded line search calls residuals through final budget slot");
    cyctest::closeTo(out.x[0], 2.5, 5,
                     "solveBounded accepts final-slot damped Newton improvement");
    cyctest::lessThan(std::fabs(out.r[0]), 10.0,
                       "solveBounded final-slot Newton point improves the residual");
  }

  // exact() takes doubles; iterations is int — wrap the 0-iterations check via a double compare.
  return cyctest::summary("cycle_solver_utils_test");
}
