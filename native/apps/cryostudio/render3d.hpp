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

// Render the surface voxels of `r` into a w*h row-major RGBA8 image from a camera orbiting the
// plate at (azimuthDeg around +z, elevationDeg above the xy-plane). Empty result / no solid ⇒ a
// cleared (dark) image. Deterministic. The interactive viewport drags az/el; --dump-3d uses the
// defaults (a front-above isometric view).
//
// `maxLayers` is the web Viewport3D z-cutoff (voxelMesh.count = cumByLayer[layers]): draw only
// the surface voxels of z-layers BELOW maxLayers, cutting the solid open to expose the interior
// field. < 0 (the default, and the --dump-3d path — byte outputs unchanged) ⇒ all layers;
// otherwise clamped to [1, nz].
std::vector<std::array<uint8_t, 4>> renderSurface3D(const cryo::PlateSimResult& r, int w, int h,
                                                    double azimuthDeg = 35.0,
                                                    double elevationDeg = 33.0,
                                                    int maxLayers = -1);

}  // namespace cryostudio
