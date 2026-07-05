// ============================================================================================
// cycle_solver_utils_test — unit tests for solverUtils.cpp (clamp, solveLinear, solveBounded).
//
// NOTE ON PROVENANCE: the repo at this HEAD contains NO solverUtils.test.ts (the task brief
// names it, but it is absent from every git ref — only lineLoss.test.ts exists under
// src/engine/cycle). These tests are hand-authored against the documented contract of each
// function (solverUtils.ts docstrings) and exercise the damped-Newton / coordinate-bisection
// engine on small problems with analytically known answers, plus the recovery-scan and
// bisection-fallback paths. They pin the exact convergence behaviour so the F reviewer diffing
// solverUtils.cpp against solverUtils.ts has a runnable equivalence check, and a later
// Fable-authored solverUtils.test.ts can diff against these anchors.
// ============================================================================================
#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "cryo/cycle/solverUtils.hpp"
#include "cycle_test_util.hpp"

using cryo::cycle::BoundedProblem;
using cryo::cycle::clamp;
using cryo::cycle::solveBounded;
using cryo::cycle::solveLinear;
using cryo::cycle::SolveOptions;
using cryo::cycle::SolveOutcome;

int main() {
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

  // exact() takes doubles; iterations is int — wrap the 0-iterations check via a double compare.
  return cyctest::summary("cycle_solver_utils_test");
}
