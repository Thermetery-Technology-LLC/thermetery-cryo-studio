// ============================================================================================
// cryo/cycle/warnings.hpp — 1:1 transliteration of src/engine/cycle/warnings.ts.
//
// SimWarning generation for solved loops. Thresholds per module contract (>110/135 C discharge,
// >10/16 PR, <1 atm evap, >0.9 Pcrit cond, cap-tube bound pins, line-loss codes). The (code,
// severity) emission is the only parity-gated surface; message text is report-only (JS number
// formatting differs from C++ — never gated).
// ============================================================================================
#pragma once

#include <optional>
#include <vector>

#include "cryo/types.hpp"  // SimWarning, LineDrops

namespace cryo::cycle {

struct LoopWarningArgs {
  double Pe{0};
  double Pc{0};
  double pressureRatio{0};
  double dischargeT{0};
  double Pcrit{0};
  bool isCaptube{false};
  bool shPinnedLow{false};
  bool shPinnedHigh{false};
  /** Per-line pressure drops at the solved state; absent when the loop has no active lines. */
  std::optional<cryo::LineDrops> lineDrops;
  /** True when h3 exceeds the saturated-liquid enthalpy at the liquid-line exit pressure. */
  bool liquidLineFlash{false};
  /** True when a line viscosity lookup failed and the representative fallback was used. */
  bool viscosityFallback{false};
};

std::vector<cryo::SimWarning> loopWarnings(const LoopWarningArgs& a);

}  // namespace cryo::cycle
