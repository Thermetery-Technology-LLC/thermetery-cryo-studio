// ============================================================================================
// render3d.hpp — CPU software 3D render of the solved plate's SURFACE VOXELS.
//
// A painter's-algorithm splat from a fixed isometric camera, each surface voxel shaded by its
// exposed-face normal and colored by temperature (viz::tempColor over the finite range). Pure,
// deterministic, host-side — no Vulkan. This is the offscreen artifact behind `--dump-3d` and a
// verifiable stand-in for the interactive GPU-instanced viewport (which needs a live window to
// review, blocked in this environment). Reuses viz::extractSurfaceVoxels + the same color ramp
// the GPU path would sample, so the 3D structure (top surface + channel openings) is faithful.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "cryo/types.hpp"  // PlateSimResult

namespace cryostudio {

// Render the surface voxels of `r` into a w*h row-major RGBA8 image. Empty result / no solid ⇒
// a cleared (dark) image. Deterministic.
std::vector<std::array<uint8_t, 4>> renderSurface3D(const cryo::PlateSimResult& r, int w, int h);

}  // namespace cryostudio
