// ============================================================================================
// cryo/app/workshop/temp_scale.hpp — 1:1 mirror of src/ui/workshop/materials/tempScale.ts
// (81 lines). N8.0 [F] contract; lane V2 implements src/workshop/temp_scale.cpp.
//
// Blue → cyan → yellow → red colormap, byte-for-byte the platelab ramp (web pins the
// equivalence by test; the native plate viz owns its own copy — this one stays coupled to
// the WEB file, not to plate/viz). Colors are LINEAR [0,1] channels, never sRGB bytes.
//
// Pinned semantics:
//   colormap(t): non-finite → NEUTRAL_GRAY {0.35, 0.35, 0.4}; clamp01; x < 1/3 → [0, 3x, 1];
//     x < 2/3 → [f, 1, 1−f] with f = (x−1/3)·3; else [1, 1−f, 0] with f = (x−2/3)·3.
//   normalizeTemp(T, tMin, tMax): non-finite T → NaN; non-finite bound or tMax ≤ tMin → 0.5;
//     else clamp01((T−tMin)/(tMax−tMin)).
//   tempToRGB = colormap ∘ normalizeTemp.
//   rgbToHex: per channel round(clamp01·255) & 0xff (non-finite → 0), packed 0xRRGGBB.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>

namespace cryo::app::workshop {

/// RGB triple, each channel in [0,1] linear.
using RGB = std::array<double, 3>;

/// Neutral gray for non-finite / undefined scalars.
inline constexpr RGB kNeutralGray{0.35, 0.35, 0.4};

RGB colormap(double t);
double normalizeTemp(double T, double tMin, double tMax);
RGB tempToRGB(double T, double tMin, double tMax);
uint32_t rgbToHex(const RGB& rgb);

}  // namespace cryo::app::workshop
