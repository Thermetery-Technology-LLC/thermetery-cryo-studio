// ============================================================================================
// cryo/cycle/resultAnalysis.hpp — pure LoopResult energy analysis.
//
// 1:1 mirror of src/engine/cycle/resultAnalysis.ts. The state-point meanings and energy
// arithmetic are cycle-domain knowledge; Results renderers consume this analysis and never
// reconstruct the physics themselves. No PropsAPI calls or solver work occur here.
// ============================================================================================
#pragma once

#include <limits>

#include "cryo/types.hpp"

namespace cryo::cycle {

struct LoopEnergyAnalysis {
  /// True when state points 1, 2 and 4 plus all required loop totals were finite.
  bool available{false};
  /// Compressor work delivered to the refrigerant gas, W: m_dot * (h2 - h1).
  double gasWork{std::numeric_limits<double>::quiet_NaN()};
  /// Heat picked up between evaporator outlet and compressor inlet, W.
  double suctionHeatGain{std::numeric_limits<double>::quiet_NaN()};
  /// Qevap + gasWork + suctionHeatGain, W.
  double accountedInput{std::numeric_limits<double>::quiet_NaN()};
  /// (accountedInput - Qcond) / |Qcond| * 100; NaN when unavailable or Qcond is zero.
  double closurePct{std::numeric_limits<double>::quiet_NaN()};
};

/// Reconstruct a loop's first-law terms from its public result only.
LoopEnergyAnalysis analyzeLoopEnergy(const LoopResult& loop);

}  // namespace cryo::cycle
