#pragma once

#include <array>
#include <optional>
#include <vector>

#include "render3d.hpp"
#include "surface_scene.hpp"

namespace cryostudio::ui {
struct HeightfieldMesh;

enum class PlateSurfaceMode { CadPreview, Temperature, TemperatureWithCad };

/// Camera-independent GPU geometry. CAD positions and voxel boundaries remain in world SI.
/// The thermal color domain is the whole result, including when maxLayers cuts the solid.
/// Cut surfaces are real exposed voxel faces. Missing/nonfinite temperatures use the existing
/// gray tempColor fallback; invalid grid geometry produces no voxel draw.
SurfaceScene buildPlateSurfaceScene(const cryo::PlateSimResult* result,
    const std::vector<CadSurfaceRef>& surfaces, PlateSurfaceMode mode, int maxLayers = -1);

/// The same normalized display-space relief and flat quad colors as renderSliceHeightfield,
/// without projection/rasterization. Build only when slice data or its color range changes.
SurfaceScene buildPlateHeightfieldScene(const HeightfieldMesh& mesh,
    const std::optional<std::array<double, 2>>& colorRange);

}  // namespace cryostudio::ui
