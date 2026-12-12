// ============================================================================================
// run_progress.hpp — the measured fraction of a running conduction solve (E19 run window).
//
// Pure and ImGui-free. The solver thread feeds every report of a SolveMonitor (the conduction
// contract's per-iteration hook) to a SolveTracker; the tracker says how far the solve in
// progress has come. The number is measured, never animated:
//
//   fraction = clamp(max(it / maxIt, ln(r0 / best) / ln(r0 / tol)), 0, 1)
//
// where r0 is the relative residual at iteration 0 and best the smallest residual reported since.
// The recursive PCG residual is not monotone, so the log term reads the running minimum; with
// `it` growing as well, the fraction never moves backwards inside one solve. It reaches 1 on the
// report where the engine stops: the residual is at the tolerance, or the iteration cap is hit.
// ============================================================================================
#pragma once

#include <cstdint>
#include <limits>
#include <optional>

#include "cryo/conduction.hpp"

namespace cryostudio {

/// What the worker publishes about the conduction solve in progress.
struct SolveProgress {
  std::int64_t solveIndex{0};  ///< 1-based count of conduction solves this job started PCG on
  std::int64_t iteration{0};
  double residual{std::numeric_limits<double>::quiet_NaN()};
  double tolerance{0.0};
  /// Monotone within solveIndex; 1 on that solve's last report, and earlier only on a GPU
  /// report between chunk boundaries whose residual is already at the tolerance or whose
  /// iteration already reaches maxIterations (the engine tests both at the chunk's end).
  double fraction{0.0};
  bool singleSolve{false};  ///< solve 1 started right after cryo::plate::kSingleSolveProgressNote
};

/// The fraction of one solve at a report. 1 when r0 <= tolerance or best <= tolerance or
/// iteration >= maxIterations; 0 when r0 is not finite; otherwise the formula above, in [0, 1].
double solveFraction(std::int64_t iteration, std::int64_t maxIterations, double initialResidual,
                     double bestResidual, double tolerance) noexcept;

/// Turns the reports of one job into SolveProgress values.
class SolveTracker {
 public:
  /// A report whose residual is not finite is a poll only: nullopt, nothing changes. A finite
  /// report at iteration 0 starts a new solve (index + 1, r0 and best reset); `startsAsSingleSolve`
  /// is read there, and counts only for solve 1 (a second solve is never a single solve). Any
  /// other finite report folds into the running minimum. Before any solve has started, a report
  /// that is not at iteration 0 gives nullopt.
  std::optional<SolveProgress> onReport(const cryo::conduction::SolveIteration& report,
                                        bool startsAsSingleSolve);

 private:
  std::int64_t solveIndex_{0};
  double r0_{0.0};
  double best_{0.0};
  bool single_{false};
};

}  // namespace cryostudio
