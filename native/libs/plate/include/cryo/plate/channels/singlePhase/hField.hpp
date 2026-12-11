// ============================================================================================
// cryo/plate/channels/singlePhase/hField.hpp — single-phase per-face h/Tf field
// (E7β port of src/engine/plate/channels/singlePhase/hField.ts; the Nu closure rewritten natively
// in E18 spec 2D, step 2D.3, under D-E18-6 — the web h field keeps Nu = 4.36).
//
// h = Nu·k/Dh at the bin's local liquid state (Re = G·Dh/μ, Pr = cp·μ/k, the bin's own G and Dh;
// G is the channel flux G_c on Uniform since E18 2D.8, SinglePhaseFieldPack::channelG),
// with Nu = singlePhaseDuctNu(Re, Pr, shape, Dh, x_a, x_b) over the bin's edges x_a = j·ds and
// x_b = (j+1)·ds (the same edges the march uses): the bin mean of the laminar duct-shape value
// (fully developed Nu_H1 blended, n = 5, with the wall-shear-scaled Lévêque entrance term), the
// 2300–4000 transition blend and the Gnielinski branch floored by the laminar entrance value (see
// duct.hpp). Nu_H1 is the point value (spec 2D open question 4: H1, lower bound Nu_T/Nu_H1). No
// regimes, no boiling closure, no wall dependence: the outer conjugate loop is unchanged.
// E18 2D.8 amendment: on Uniform a wall face whose void cell is an inlet-port cell takes the
// developed h = Nu_dev·k/Dh_c (singlePhaseDuctNuDeveloped; SinglePhaseFieldPack::inletPortFace),
// not bin 0's entrance mean, so a deeper inlet box no longer puts more wall at the highest h.
// hBinMean (bin 0) and the couple's hMean are face means and include those faces.
//
// D-E7-8 (the frozen fully developed laminar Nu = 4.36 below Re = 2300, singlePhaseNu) is
// SUPERSEDED NATIVELY by D-E18-6 for this field; singlePhaseNu itself stays for the two-phase,
// supercritical and line callers, and the web engine keeps D-E7-8.
// ============================================================================================
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"                 // ChannelBins
#include "cryo/plate/channels/singlePhase/duct.hpp"         // DuctShape
#include "cryo/plate/channels/singlePhase/liquidTable.hpp"  // LiquidInterp
#include "cryo/plate/channels/singlePhase/march.hpp"        // SinglePhaseMarchResult

namespace cryo::plate {

struct SinglePhaseFieldPack {
  const ChannelBins* bins{nullptr};                     ///< Borrowed channel geometry.
  const SinglePhaseMarchResult* march{nullptr};         ///< Borrowed marched state at this ṁ.
  const std::vector<int32_t>* faceSolidCell{nullptr};   ///< Wetted-face solid-cell indices.
  const std::vector<int16_t>* binOfFace{nullptr};       ///< Per-face s-bin index.
  /// The channel's duct shape (borrowed), built once per channel by the orchestrator.
  /// nullptr ⇒ the field uses ductShapeFromBins(*bins, 0). Trailing, so the existing aggregate
  /// initialisers stay valid.
  const DuctShape* duct{nullptr};
  /// E18 2D.8 ([F] ruling 44): > 0 ⇒ every bin's Re uses this channel flux G_c = ṁ/A_c,
  /// kg/(m²·s), the flux the march ran at under SinglePhaseMarchInput::channelFlux (the Uniform
  /// couple sets both). 0 ⇒ the march's per-bin G (Adaptive). Trailing, default 0.
  double channelG{0};
  /// E18 2D.8 amendment: per-face flag, 1 ⇒ the face's void cell is an inlet-port cell. Such a
  /// face takes the developed h = Nu_dev·k/Dh_c (singlePhaseDuctNuDeveloped, Re = G_c·Dh_c/μ,
  /// Dh_c = ductChannelDh(bins), G_c = channelG, else the march's G of the face's bin), with the
  /// properties and Tf of its own bin (bin 0: every inlet-port cell is a geodesic seed at s = 0).
  /// Its heat still goes to that bin. The Uniform couple sets it from the inlet port cells and
  /// faceVoidCell; nullptr ⇒ the field of before (Adaptive, unit packs). Trailing, default null.
  const std::vector<uint8_t>* inletPortFace{nullptr};
};

struct SinglePhaseHFieldOptions {
  LiquidInterp* interp{nullptr};  ///< Shared, mutating liquid interpolator.
};

struct SinglePhaseHFieldChannelOut {
  std::vector<double> h;         ///< Per-face film coefficient, W/(m²·K).
  std::vector<double> Tf;        ///< Per-face fluid temperature, K.
  std::vector<double> hBinMean;  ///< Per-bin mean h (every face of a bin carries the bin's h).
};

struct SinglePhaseHFieldResult {
  std::vector<SinglePhaseHFieldChannelOut> channels;
};

SinglePhaseHFieldResult evaluateSinglePhaseHField(const std::vector<SinglePhaseFieldPack>& packs,
                                                  const SinglePhaseHFieldOptions& opts);

}  // namespace cryo::plate
