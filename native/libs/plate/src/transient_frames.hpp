// Internal pure frame-retention, replay-selection, and result-readout helpers.
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/plate/transient.hpp"

namespace cryo::plate::transient_detail {

std::optional<double> firstCrossing(const std::vector<double>& timeS,
                                    const std::vector<double>& values, double limit);
double timeAbove(const std::vector<double>& timeS, const std::vector<double>& values,
                 double limit);
std::vector<uint8_t> planKeyframes(const TransientSchedule& schedule,
                                   const TransientFramesSpec& frames, int64_t totalCells);

/// Deliberately linear: keyframe counts are budget-bounded and this exactly preserves the
/// existing tie and ordering semantics for foreign/unsorted input.
const TransientKeyframe* nearestKeyframeAtOrBefore(
    const std::vector<TransientKeyframe>& keyframes, int64_t stepIndex);

}  // namespace cryo::plate::transient_detail
