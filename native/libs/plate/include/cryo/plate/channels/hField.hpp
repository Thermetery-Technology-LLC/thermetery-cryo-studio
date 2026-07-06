// ============================================================================================
// cryo/plate/channels/hField.hpp — per-face film-coefficient / fluid-temperature field
// (1:1 port of src/engine/plate/channels/hField.ts).
//
// Builds the Robin closure (h, Tf) for every wetted face from the marched channel state and the
// proposed wall field. Verbatim-carry (golden ≤ correlations/wallFlux gates): X_ONSET 0.05 /
// X_DRYOUT 0.95 / X_EXIT_WARN 0.90, single/two-phase blends, GW validity envelope flags,
// Kandlikar ΔT-independent path, dryout stats + marginK (chf ⇒ 0).
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cryo/plate/channels/geodesic.hpp"  // ChannelBins
#include "cryo/plate/channels/march.hpp"      // MarchResult
#include "cryo/plate/channels/satTable.hpp"   // SatInterp
#include "cryo/types.hpp"                      // BoilingCorrelation

namespace cryo::plate {

inline constexpr double X_ONSET = 0.05;
inline constexpr double X_DRYOUT = 0.95;
inline constexpr double X_EXIT_WARN = 0.9;
inline constexpr double GW_G_MIN = 50;
inline constexpr double GW_G_MAX = 4000;
inline constexpr double GW_DH_MIN = 2e-3;

struct ChannelFieldPack {
  const ChannelBins* bins{nullptr};        ///< Borrowed channel geometry.
  const MarchResult* march{nullptr};       ///< Borrowed marched state at this channel's ṁ.
  const std::vector<int32_t>* faceSolidCell{nullptr};  ///< Wetted-face solid-cell indices.
  const std::vector<int16_t>* binOfFace{nullptr};      ///< Per-face s-bin index.
  std::vector<double> qppBin;              ///< Per-bin LAGGED heat flux, W/m² (owned).
  /// Per-face wall temperatures proposed by the outer iteration (view; nullptr ⇒ absent, use
  /// the full-grid Twall lookup). Length TwFaceLen when present.
  const double* TwFace{nullptr};
  std::size_t TwFaceLen{0};
};

struct HFieldOptions {
  /// Shared, mutating saturation interpolator (abstract; clamp flags aggregate — see march.hpp).
  ISatInterp* interp{nullptr};
  double Pcrit{0};
  double molarMassGPerMol{0};  ///< SatTable.molarMass × 1000 (Cooper convention).
  std::string fluid;           ///< CoolProp fluid name (Kandlikar Ffl lookup).
  cryo::BoilingCorrelation correlation{cryo::BoilingCorrelation::GungorWinterton};
  /// Full-grid wall T (view); used when a pack has no TwFace. nullptr at outer 0. Length
  /// TwallLen when present (= nx·ny·nz).
  const double* Twall{nullptr};
  std::size_t TwallLen{0};
};

struct ChannelDryout {
  bool flag{false};
  bool exitOnly{false};             ///< Only the exit bin crossed X_EXIT_WARN (warning).
  std::optional<double> onsetS;     ///< First bin-midpoint s with x ≥ X_DRYOUT, m; else null.
  double marginK{0};                ///< (X_DRYOUT − x_max)·hfg/cpG at exit — continuous.
};

struct HFieldChannelOut {
  std::vector<double> h;         ///< Per-face film coefficient (secant vs local fluid T).
  std::vector<double> Tf;        ///< Per-face fluid temperature, K.
  std::vector<double> hBinMean;  ///< Per-bin mean h.
  ChannelDryout dryout;
  bool chf{false};              ///< Any face's closure hit the CHF cap this evaluation.
};

struct HFieldResult {
  std::vector<HFieldChannelOut> channels;
  bool correlationRangeHit{false};  ///< A boiling face sat outside GW's validity envelope.
  bool kandlikarFallback{false};    ///< Kandlikar mode used the Ffl fallback for this fluid.
};

HFieldResult evaluateHField(const std::vector<ChannelFieldPack>& packs, const HFieldOptions& opts);

}  // namespace cryo::plate
