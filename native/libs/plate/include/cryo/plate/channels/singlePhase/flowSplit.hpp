// ============================================================================================
// cryo/plate/channels/singlePhase/flowSplit.hpp — parallel-channel flow split (single-phase)
//
// Specialized transliteration of the flowSplit algorithm (flowSplit.cpp) over SinglePhaseMarch-
// Result. Recorded deviation vs the web: the web reuses the type-only-generic splitFlow; the
// native mirror uses this specialized copy because C++ template deduction over the frozen lambda
// call site in couple.cpp would force editing byte-frozen two-phase files. IDENTICAL algorithm
// and arithmetic (0.7 damping, FD 1e-3·ṁ, ±50% clamp, floor 0.02·total/N + exact-mass rescale,
// cap 12, spread < 1e-3 pre-update exit, negative-slope magnitude surrogate, slope floor,
// warm-start validation, single-channel zero-iteration contract) — so the single-phase golden's
// byte-parity holds. SplitOptions is shared with the two-phase split.
// ============================================================================================
#pragma once

#include <functional>
#include <vector>

#include "cryo/plate/channels/flowSplit.hpp"                 // SplitOptions
#include "cryo/plate/channels/singlePhase/march.hpp"         // SinglePhaseMarchResult

namespace cryo::plate {

struct SinglePhaseSplitResult {
  std::vector<double> mdot;                     ///< Per-channel mass flows, kg/s; Σ = ṁ_total.
  std::vector<SinglePhaseMarchResult> results;  ///< March results at the returned ṁ_i.
  std::vector<double> dP;                       ///< Per-channel ΔP at the returned ṁ_i, Pa.
  double dPCommon{0};                           ///< Slope-weighted common ΔP target, Pa.
  double spread{0};                             ///< Final relative ΔP spread.
  int iterations{0};
  bool converged{false};
  bool ledinegg{false};                         ///< Carried for parity (single-phase ⇒ never set).
  double ratio{1};                              ///< max(ṁ_i)/min(ṁ_i).
};

SinglePhaseSplitResult splitFlowSinglePhase(
    double mdotTotal, const std::vector<double>& meanAreas,
    const std::function<SinglePhaseMarchResult(int, double)>& evalChannel,
    const SplitOptions& opts = {});

}  // namespace cryo::plate
