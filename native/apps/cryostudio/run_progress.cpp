#include "run_progress.hpp"

#include <algorithm>
#include <cmath>

namespace cryostudio {

double solveFraction(std::int64_t iteration, std::int64_t maxIterations, double initialResidual,
                     double bestResidual, double tolerance) noexcept {
  if (!std::isfinite(initialResidual)) return 0.0;
  if (initialResidual <= tolerance) return 1.0;
  if (initialResidual <= 0.0) return 0.0;
  if (maxIterations > 0 && iteration >= maxIterations) return 1.0;
  double fraction = 0.0;
  if (maxIterations > 0 && iteration > 0)
    fraction = static_cast<double>(iteration) / static_cast<double>(maxIterations);
  if (std::isfinite(bestResidual) && tolerance > 0.0) {
    if (bestResidual <= tolerance) return 1.0;
    // r0 > best > tolerance > 0 or best >= r0: both logs are of ratios of positive finite numbers.
    const double done = std::log(initialResidual / bestResidual);
    const double total = std::log(initialResidual / tolerance);
    if (total > 0.0) fraction = std::max(fraction, done / total);
  }
  return std::clamp(fraction, 0.0, 1.0);
}

std::optional<SolveProgress> SolveTracker::onReport(const cryo::conduction::SolveIteration& report,
                                                    bool startsAsSingleSolve) {
  if (!std::isfinite(report.residual)) return std::nullopt;
  if (report.iteration == 0) {
    ++solveIndex_;
    r0_ = report.residual;
    best_ = report.residual;
    single_ = solveIndex_ == 1 && startsAsSingleSolve;
  } else {
    if (solveIndex_ == 0) return std::nullopt;
    best_ = std::min(best_, report.residual);
  }
  SolveProgress out;
  out.solveIndex = solveIndex_;
  out.iteration = report.iteration;
  out.residual = report.residual;
  out.tolerance = report.tolerance;
  out.fraction = solveFraction(report.iteration, report.maxIterations, r0_, best_, report.tolerance);
  out.singleSolve = single_;
  return out;
}

}  // namespace cryostudio
