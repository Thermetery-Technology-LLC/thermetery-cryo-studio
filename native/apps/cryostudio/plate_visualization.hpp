// ============================================================================================
// plate_visualization.hpp — native slice colorization: the CLI-artifact renderer and the live
// viewport/web-twin renderer. TWO DELIBERATELY DIFFERENT RENDERINGS live here (section-slice
// review ui MINOR-1 — divergence recorded):
//
//   colorizePlateSlice  — the LEGACY CLI/artifact z-slice renderer (legacy_plate_cli.cpp).
//                         No row flip (dst = i + nx*j, y-min at the TOP) and opaque void gray
//                         {40,40,48,255}. Byte-pinned by plate_visualization_test; it covers
//                         the CLI path ONLY — since the section-slice lane it no longer
//                         represents what the interactive viewport shows.
//
//   colorizeSliceData   — the VIEWPORT section renderer (plate_viewport.cpp), the 1:1 twin of
//                         the web SliceView canvas paint: whole-result-range normalization,
//                         row flip (row 0 = axis min painted at the BOTTOM so +z/+y points up),
//                         and voids receding at the shared tempColor neutral gray with alpha 90.
//                         Byte-pinned by plate_visualization_test (same file), so a later edit
//                         to the flip / void alpha / ramp bytes cannot ship green.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "ui/platelab/plate_viewport_model.hpp"  // PlateSliceData (ImGui-free)

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio {

std::vector<std::array<uint8_t, 4>> colorizePlateSlice(const cryo::PlateSimResult& result,
                                                       int sliceK);

/// Colorize an extracted section into an RGBA8 cols×rows image — 1:1 with the web SliceView
/// canvas paint: normalize to the WHOLE-result finite `range`, sample the shared tempColor ramp,
/// flip rows so row 0 (axis min) lands at the bottom (+z / +y up), and let voids recede at the
/// neutral gray with reduced alpha (the ImGui image pipeline alpha-blends it over the panel).
std::vector<std::array<uint8_t, 4>> colorizeSliceData(
    const ui::PlateSliceData& slice, const std::optional<std::array<double, 2>>& range);

}  // namespace cryostudio
