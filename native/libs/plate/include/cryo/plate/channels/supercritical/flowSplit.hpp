// ============================================================================================
// cryo/plate/channels/supercritical/flowSplit.hpp — parallel-channel flow split (supercritical)
//
// Specialized transliteration of the flowSplit algorithm over SupercriticalMarchResult — the
// SAME recorded deviation as singlePhase/flowSplit.hpp: the web reuses the type-only-generic
// splitFlow; the native mirror specializes to avoid editing frozen files. IDENTICAL algorithm
// and arithmetic (0.7 damping, FD 1e-3·ṁ, ±50% clamp, floor 0.02·total/N + exact-mass rescale,
// cap 12, spread < 1e-3 pre-update exit, negative-slope magnitude surrogate, slope floor,
// warm-start validation, single-channel zero-iteration contract). SplitOptions shared.
// ============================================================================================
#pragma once

#include <functional>
#include <vector>

#include "cryo/plate/channels/flowSplit.hpp"                    // SplitOptions
#include "cryo/plate/channels/supercritical/march.hpp"          // SupercriticalMarchResult

namespace cryo::plate {

struct SupercriticalSplitResult {
  std::vector<double> mdot;
  std::vector<SupercriticalMarchResult> results;
  std::vector<double> dP;
  double dPCommon{0};
  double spread{0};
  int iterations{0};
  bool converged{false};
  bool ledinegg{false};  ///< Carried for parity (supercritical ⇒ never emitted as a warning).
  double ratio{1};
};

SupercriticalSplitResult splitFlowSupercritical(
    double mdotTotal, const std::vector<double>& meanAreas,
    const std::function<SupercriticalMarchResult(int, double)>& evalChannel,
    const SplitOptions& opts = {});

}  // namespace cryo::plate
