// ============================================================================================
// cryo/plate/channels/singlePhase/hField.hpp — single-phase per-face h/Tf field
// (1:1 port of src/engine/plate/channels/singlePhase/hField.ts — E7β, D-E7-8).
//
// h = singlePhaseNu(Re, Pr)·k/Dh at the local liquid state (Re = G·Dh/μ, Pr = cp·μ/k). No
// regimes, no boiling closure, no wall dependence — a pure per-face evaluation. Recorded fidelity
// limitation: singlePhaseNu returns the fully-developed laminar Nu = 4.36 below Re = 2300 (die-T
// over-predicting in short waterblock channels; the frozen closure).
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                 // ChannelBins
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp
#include "cryo/plate/channels/singlePhase/march.hpp"        // SinglePhaseMarchResult

namespace cryo::plate {

struct SinglePhaseFieldPack {
  const ChannelBins* bins{nullptr};                     ///< Borrowed channel geometry.
  const SinglePhaseMarchResult* march{nullptr};         ///< Borrowed marched state at this ṁ.
  const std::vector<int32_t>* faceSolidCell{nullptr};   ///< Wetted-face solid-cell indices.
  const std::vector<int16_t>* binOfFace{nullptr};       ///< Per-face s-bin index.
};

struct SinglePhaseHFieldOptions {
  LiquidInterp* interp{nullptr};  ///< Shared, mutating liquid interpolator.
};

struct SinglePhaseHFieldChannelOut {
  std::vector<double> h;         ///< Per-face film coefficient, W/(m²·K).
  std::vector<double> Tf;        ///< Per-face fluid temperature, K.
  std::vector<double> hBinMean;  ///< Per-bin mean h.
};

struct SinglePhaseHFieldResult {
  std::vector<SinglePhaseHFieldChannelOut> channels;
};

SinglePhaseHFieldResult evaluateSinglePhaseHField(const std::vector<SinglePhaseFieldPack>& packs,
                                                  const SinglePhaseHFieldOptions& opts);

}  // namespace cryo::plate
