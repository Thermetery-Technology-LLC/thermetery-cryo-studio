// ============================================================================================
// cryo/cycle/solverUtils.hpp — 1:1 transliteration of src/engine/cycle/solverUtils.ts.
//
// Generic bounded root-finder used by the cycle solver: damped Newton with a
// finite-difference Jacobian, plus a coordinate-bisection fallback for when
// Newton stalls or the Jacobian is not evaluable/singular.
//
// The residual function may return null for points where the thermodynamic
// state is not evaluable (property call out of EOS range); the solver treats
// those points as "worse than anything evaluable".
//
// TS→C++ mapping (documented so the F reviewer can diff line-by-line):
//   number[]                     -> std::vector<double>
//   number[] | null (residuals)  -> std::optional<std::vector<double>>
//   Infinity                     -> std::numeric_limits<double>::infinity()
//   optional project?(x)         -> std::function<void(std::vector<double>&)> (empty == absent)
//   presweeps?                   -> std::optional<int>
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <vector>

namespace cryo::cycle {

double clamp(double v, double lo, double hi);

struct BoundedProblem {
  /** Number of unknowns (= number of residuals). */
  int n{0};
  std::vector<double> lower;
  std::vector<double> upper;
  /** Absolute finite-difference step per unknown. */
  std::vector<double> fdStep;
  /** Residual vector at x, or null when the point is not evaluable. */
  std::function<std::optional<std::vector<double>>(const std::vector<double>&)> residuals;
  /**
   * Optional in-place projection enforcing coupled constraints
   * (e.g. ln Pc >= ln Pe + ln 1.02). Must keep x inside [lower, upper].
   */
  std::function<void(std::vector<double>&)> project;
};

struct SolveOptions {
  /** Outer iteration cap (Newton iterations + bisection sweeps). */
  int maxIterations{0};
  /** Converged when max |r_i| < tol. */
  double tol{0};
  /** Coordinate-bisection sweeps run up-front to shape the initial guess. */
  std::optional<int> presweeps;
};

struct SolveOutcome {
  std::vector<double> x;
  /** Residual vector at x; empty when no point was ever evaluable. */
  std::vector<double> r;
  /** max |r_i| at x (Infinity when never evaluated). */
  double norm{0};
  int iterations{0};
  bool converged{false};
  /** Total residual-vector evaluations spent. */
  int evals{0};
};

/**
 * Bring `x` in-place into the problem's feasible box: clamp to [lower, upper], apply the coupled
 * projection, clamp again (the projection may push a coordinate back out). Exposed (v0.7) so a
 * caller can land a WARM-START point on exactly the same box the solver would, and then test that
 * point for evaluability before spending a solve on it — solveBounded uses this very function on its
 * own initial point, so there is no second copy to drift.
 */
void clampProjectPoint(const BoundedProblem& p, std::vector<double>& x);

/** Gaussian elimination with partial pivoting. Returns null when singular. */
std::optional<std::vector<double>> solveLinear(const std::vector<std::vector<double>>& A,
                                               const std::vector<double>& b, int n);

SolveOutcome solveBounded(const BoundedProblem& p, const std::vector<double>& x0,
                          const SolveOptions& opts);

}  // namespace cryo::cycle
