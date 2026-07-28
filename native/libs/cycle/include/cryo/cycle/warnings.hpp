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
  /** D-V6-4: effective volumetric efficiency at the solved state; at its 0.05 floor the operating
   *  point is enabled only by the clamp. */
  double etaVolEff{0};
  bool isCaptube{false};
  bool shPinnedLow{false};
  bool shPinnedHigh{false};
  /** True when the cap-tube's native-only suction-line HX term is ACTIVE (lengthHX > 0) — see
   *  captube.hpp — so the result carries an approximation badge, and qSuctionHX is surfaced. */
  bool slhxActive{false};
  /** E10γ: reverse SLHX transfer cooled the compressor inlet below the dew line (see
   *  CycleCore::slhxWetSuction) — emits SUCTION_WET_VAPOR. Only meaningful when slhxActive. */
  bool slhxWetSuction{false};
  /** Per-line pressure drops at the solved state; absent when the loop has no active lines. */
  std::optional<cryo::LineDrops> lineDrops;
  /** True when h3 exceeds the saturated-liquid enthalpy at the liquid-line exit pressure. */
  bool liquidLineFlash{false};
  /** True when a line viscosity lookup failed and the representative fallback was used. */
  bool viscosityFallback{false};
};

std::vector<cryo::SimWarning> loopWarnings(const LoopWarningArgs& a);

}  // namespace cryo::cycle
