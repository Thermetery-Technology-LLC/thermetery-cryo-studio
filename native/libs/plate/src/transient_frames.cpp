// ============================================================================================
// transient_frames.cpp — pure transient result readout, retention, and replay-selection helpers.
// ============================================================================================
#include "transient_frames.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace cryo::plate::transient_detail {

std::optional<double> firstCrossing(const std::vector<double>& timeS,
                                    const std::vector<double>& v, double limit) {
  for (std::size_t i = 0; i < v.size(); ++i) {
    if (!std::isfinite(v[i])) continue;
    if (v[i] >= limit) {
      if (i == 0) return 0.0;
      const double a = v[i - 1];
      if (!std::isfinite(a) || a >= limit) return timeS[i - 1];  // degenerate: cross at start
      const double f = (limit - a) / (v[i] - a);
      return timeS[i - 1] + f * (timeS[i] - timeS[i - 1]);
    }
  }
  return std::nullopt;
}

/// Piecewise-linear measure of {t : v(t) > limit} over the series span (NaN intervals skipped).
double timeAbove(const std::vector<double>& timeS, const std::vector<double>& v, double limit) {
  double total = 0;
  for (std::size_t i = 1; i < v.size(); ++i) {
    const double a = v[i - 1], b = v[i];
    if (!std::isfinite(a) || !std::isfinite(b)) continue;
    const double dt = timeS[i] - timeS[i - 1];
    if (a >= limit && b >= limit) total += dt;
    else if (a < limit && b > limit) total += dt * (b - limit) / (b - a);
    else if (a > limit && b < limit) total += dt * (a - limit) / (a - b);
  }
  return total;
}

std::vector<uint8_t> planKeyframes(const TransientSchedule& sch, const TransientFramesSpec& fr,
                                   int64_t totalCells) {
  const int64_t N = sch.totalSteps;
  std::vector<uint8_t> keep(static_cast<std::size_t>(N) + 1, 0);
  const int64_t bytesPerFrame = totalCells * 8 + 64;
  const int64_t budget = fr.budgetBytes.value_or(kTransientDefaultFrameBudgetBytes);
  int64_t maxFrames = budget / std::max<int64_t>(bytesPerFrame, 1);
  if (maxFrames < 2) maxFrames = 2;  // physical floor: the seed + the final state
  const int64_t reservePeak = fr.keepPeak ? 1 : 0;
  keep[0] = 1;
  keep[static_cast<std::size_t>(N)] = 1;
  int64_t count = 2;

  std::vector<int64_t> forcedSteps;  // interior forced nodes (the final step is already kept)
  for (int64_t s = 1; s < N; ++s)
    if (sch.forcedNode[static_cast<std::size_t>(s - 1)]) forcedSteps.push_back(s);

  if (count + static_cast<int64_t>(forcedSteps.size()) + reservePeak <= maxFrames) {
    for (int64_t s : forcedSteps) {
      keep[static_cast<std::size_t>(s)] = 1;
      count++;
    }
  } else {
    // Budget cannot hold every breakpoint: thin them deterministically (every ceil-th),
    // seed/final/peak still guaranteed. Recorded α posture: the byte budget outranks the
    // retain-all-breakpoints preference when they conflict.
    const int64_t avail = std::max<int64_t>(maxFrames - count - reservePeak, 0);
    if (avail > 0) {
      const int64_t stride =
          (static_cast<int64_t>(forcedSteps.size()) + avail - 1) / avail;  // ceil
      for (std::size_t j = 0; j < forcedSteps.size(); j += static_cast<std::size_t>(stride)) {
        if (count + reservePeak >= maxFrames) break;
        keep[static_cast<std::size_t>(forcedSteps[j])] = 1;
        count++;
      }
    }
  }
  // Regular stride frames from the leftover budget.
  const int64_t remaining = maxFrames - count - reservePeak;
  if (!sch.macroBoundary.empty()) {
    // DYNAMIC (D-E9β-8): regular frames only on macro boundaries; the stride counts boundaries.
    std::vector<int64_t> cand;
    for (int64_t s = 1; s < N; ++s)
      if (sch.macroBoundary[static_cast<std::size_t>(s - 1)] == 1 &&
          keep[static_cast<std::size_t>(s)] == 0)
        cand.push_back(s);
    const int64_t nCand = static_cast<int64_t>(cand.size());
    int64_t stride = fr.keyframeStride.value_or(0);
    if (stride <= 0 && remaining > 0)
      stride = std::max<int64_t>(1, (nCand + remaining) / (remaining + 1));
    if (stride > 0 && remaining > 0 && nCand > 0) {
      while (stride < nCand && nCand / stride > remaining) stride *= 2;
      int64_t added = 0;
      for (int64_t j = stride - 1; j < nCand && added < remaining; j += stride) {
        keep[static_cast<std::size_t>(cand[static_cast<std::size_t>(j)])] = 1;
        added++;
      }
    }
    return keep;
  }
  int64_t stride = fr.keyframeStride.value_or(0);
  if (stride <= 0 && remaining > 0) stride = std::max<int64_t>(1, (N + remaining) / (remaining + 1));
  if (stride > 0 && remaining > 0) {
    // An explicit stride is tightened (raised) deterministically until it fits the budget.
    while (stride < N && (N - 1) / stride > remaining) stride *= 2;
    int64_t added = 0;
    for (int64_t s = stride; s < N && added < remaining; s += stride) {
      if (keep[static_cast<std::size_t>(s)]) continue;
      keep[static_cast<std::size_t>(s)] = 1;
      added++;
    }
  }
  return keep;
}

/// Deliberately retains the original linear selection algorithm.  A binary search would need a
/// sorted-input contract that the public result object does not impose.
const TransientKeyframe* nearestKeyframeAtOrBefore(
    const std::vector<TransientKeyframe>& keyframes, int64_t stepIndex) {
  const TransientKeyframe* base = nullptr;
  for (const TransientKeyframe& keyframe : keyframes) {
    if (keyframe.stepIndex <= stepIndex &&
        (base == nullptr || keyframe.stepIndex > base->stepIndex)) {
      base = &keyframe;
    }
  }
  return base;
}

}  // namespace cryo::plate::transient_detail
