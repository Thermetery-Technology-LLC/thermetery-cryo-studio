// ============================================================================================
// cryo/plate/viz.hpp — CPU-side field-visualization helpers (1:1 port of the deterministic parts
// of src/ui/platelab/geometry.ts). These feed N4.4: the 256-texel colormap LUTs (tempColor /
// qualityColor / channelColor), the surface-voxel instance set (extractSurfaceVoxels + its
// z-layer cumulative index), and the CPU-side per-voxel profile lookup for the probe/overlays.
// Pure, deterministic, host-side — NO Vulkan here (the render layer uploads what these produce).
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/types.hpp"  // ChannelResult

namespace cryo::plate::viz {

using Color3 = std::array<double, 3>;  // r,g,b each in [0,1]

/// Surface solid voxels: solid cells with ≥1 void/out-of-domain 6-neighbor. `indices` are linear
/// (i + nx·(j + ny·k)), sorted ascending by k; `cumByLayer[k]` = count in layers < k (length
/// nz+1) so a z-cutoff of L layers draws cumByLayer[L] instances.
struct SurfaceVoxels {
  std::vector<int32_t> indices;
  std::vector<int32_t> cumByLayer;
};
SurfaceVoxels extractSurfaceVoxels(int nx, int ny, int nz, const std::vector<uint8_t>& solid);

/// [Tmin, Tmax] over finite temperatures of solid voxels; nullopt if none.
std::optional<std::array<double, 2>> finiteTempRange(const std::vector<uint8_t>& solid,
                                                     const std::vector<float>& T);

/// Blue → cyan → yellow → red; t in [0,1] (clamped); non-finite ⇒ neutral gray.
Color3 tempColor(double t);
/// Blue → white → red diverging; x in [0,1] (clamped); non-finite ⇒ neutral gray.
Color3 qualityColor(double x);
/// Distinct golden-angle hue per channel id; id < 0 / non-finite ⇒ neutral gray.
Color3 channelColor(int id);
/// HSL → RGB, all in [0,1].
Color3 hslToRgb(double h, double s, double l);

/// Per-voxel profile scalar for the Quality/h overlays: channels[id].<field>[sBin], or NaN when
/// out of a fed channel / bin range (callers map NaN → neutral gray).
double channelProfileValue(const std::vector<cryo::ChannelResult>& channels, int channelId,
                           int sBin, char field /* 'x' or 'h' */);

/// Build a 256-entry RGBA8 LUT by sampling `ramp` at t = i/255 (the texture the shaders sample).
/// ramp is one of tempColor/qualityColor (normalized value ramps).
std::vector<std::array<uint8_t, 4>> buildLut256(Color3 (*ramp)(double));

/// CPU-side point probe (N4.4): the temperature at the voxel containing world-space point `p`
/// (metres), or NaN when `p` is outside the grid or the voxel is void/non-finite. Reads the CPU
/// T array directly — NO GPU readback — so the interactive viewport probe and scripted checks
/// share one deterministic lookup.
double probePoint(const cryo::VoxelGridInfo& grid, const std::vector<float>& T,
                  const std::array<double, 3>& p);

}  // namespace cryo::plate::viz
