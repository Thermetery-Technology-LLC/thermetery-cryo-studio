// ============================================================================================
// cryo/plate/channels/flowSplit.hpp — parallel-channel flow distribution
// (1:1 port of src/engine/plate/channels/flowSplit.ts).
//
// Damped fixed-point on per-channel ṁ so every channel shares a common ΔP. Verbatim-carry
// (golden: iteration count equal AND ṁ ≤ 1e-9 rel): 0.7 damping, FD 1e-3·ṁ, ±50% clamp,
// floor 0.02·total/N + exact-mass rescale, cap 12, spread < 1e-3 PRE-update exit, negative-slope
// magnitude surrogate + ledinegg, slope floor 1e-9·max(dP,1)/ṁ, warm-start validation + rescale,
// single-channel zero-iteration contract.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <vector>

#include "cryo/plate/channels/march.hpp"  // MarchResult

namespace cryo::plate {

struct SplitOptions {
  std::optional<int> maxIterations;              ///< Iteration cap. Default 12 (never adaptive).
  std::optional<double> spreadTol;               ///< Relative spread exit threshold. Default 1e-3.
  /// Warm-start distribution (kg/s). Used instead of mean-area init when length matches and
  /// every entry is finite and positive; rescaled to Σ = ṁ_total. LOAD-BEARING under Ledinegg
  /// multiplicity (keeps the split on one branch).
  std::optional<std::vector<double>> initialMdot;
};

struct SplitResult {
  std::vector<double> mdot;          ///< Converged per-channel mass flows, kg/s; Σ = ṁ_total.
  std::vector<MarchResult> results;  ///< March results at the returned ṁ_i.
  std::vector<double> dP;            ///< Per-channel ΔP at the returned ṁ_i, Pa.
  double dPCommon{0};                ///< Slope-weighted common ΔP target, Pa.
  double spread{0};                  ///< Final relative ΔP spread.
  int iterations{0};
  bool converged{false};
  bool ledinegg{false};              ///< A negative ΔP–ṁ slope was encountered.
  double ratio{1};                   ///< max(ṁ_i)/min(ṁ_i) — maldistribution indicator.
};

/// Distribute ṁ_total across channels. `evalChannel(i, mdot)` returns the march at channel i for
/// the trial ṁ (couple wires this to marchChannel with channel i's bins/duty).
SplitResult splitFlow(double mdotTotal, const std::vector<double>& meanAreas,
                      const std::function<MarchResult(int, double)>& evalChannel,
                      const SplitOptions& opts = {});

}  // namespace cryo::plate
