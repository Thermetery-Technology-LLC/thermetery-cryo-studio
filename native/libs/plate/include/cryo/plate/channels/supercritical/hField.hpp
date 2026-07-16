// ============================================================================================
// cryo/plate/channels/supercritical/hField.hpp — supercritical per-face h/Tf field via the
// Jackson closure (1:1 port of src/engine/plate/channels/supercritical/hField.ts — E7ζ,
// D-E7-27, EXPERIMENTAL).
//
// WALL-DEPENDENT (unlike the β single-phase field): Jackson reads ρ_w and c̄p at the wall, so the
// orchestrator threads the current (lagged) per-face wall-temperature iterate in each outer loop.
// Re_b ≥ 4000 ⇒ Jackson; Re_b < 4000 ⇒ singlePhaseNu WITHOUT property-ratio factors (the caller
// emits SC_LOW_RE). CLAMP-CONSISTENCY: the T_w fed to the Jackson c̄p denominator is band-clamped
// consistently with the clamped h_w/ρ_w lookups (the ζ.1 spurious-hot-fixed-point regression).
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                  // ChannelBins
#include "cryo/plate/channels/supercritical/scTable.hpp"     // SupercriticalInterp
#include "cryo/plate/channels/supercritical/march.hpp"       // SupercriticalMarchResult

namespace cryo::plate {

struct SupercriticalFieldPack {
  const ChannelBins* bins{nullptr};
  const SupercriticalMarchResult* march{nullptr};
  const std::vector<int32_t>* faceSolidCell{nullptr};
  const std::vector<int16_t>* binOfFace{nullptr};
  const std::vector<double>* wallT{nullptr};  ///< Per-face lagged wall temperature, K.
};

struct SupercriticalHFieldOptions {
  SupercriticalInterp* interp{nullptr};  ///< Shared, mutating interpolator.
  double Tpc{0};                         ///< Pseudo-critical temperature, K (n-branch key).
};

struct SupercriticalHFieldChannelOut {
  std::vector<double> h;         ///< Per-face film coefficient, W/(m²·K).
  std::vector<double> Tf;        ///< Per-face fluid (bulk) temperature, K.
  std::vector<double> hBinMean;  ///< Per-bin mean h.
};

struct SupercriticalHFieldResult {
  std::vector<SupercriticalHFieldChannelOut> channels;
  bool lowRe{false};   ///< True if ANY face ran Re_b < 4000 (⇒ SC_LOW_RE).
  double reMin{0};     ///< Minimum bulk Reynolds number seen across all faces.
};

SupercriticalHFieldResult evaluateSupercriticalHField(
    const std::vector<SupercriticalFieldPack>& packs, const SupercriticalHFieldOptions& opts);

}  // namespace cryo::plate
