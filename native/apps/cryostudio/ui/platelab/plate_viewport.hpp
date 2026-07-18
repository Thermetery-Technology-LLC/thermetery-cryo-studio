// ============================================================================================
// plate_viewport.hpp — ImGui/texture adapter for the native Plate Lab viewport.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <imgui.h>

#include "cryo/types.hpp"  // TriangleMesh
#include "ui/platelab/plate_viewport_model.hpp"

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio::ui {

using PlateViewportPixels = std::vector<std::array<uint8_t, 4>>;

struct PlateViewportTextureView {
  ImTextureID textureId{};
  int width{0};
  int height{0};
  /// D-V4-9: point-sampling override for the image. The ImGui Vulkan backend ignores per-texture
  /// samplers and binds a global LINEAR sampler, so the "Smooth shading = off" (and 3D/CAD) images
  /// must bind a NEAREST sampler descriptor around the ImGui::Image. `bindNearestSamplerCb` is an
  /// ImDrawList callback that binds `bindNearestSamplerData` (the shell's nearest sampler set) to
  /// set 1; the viewport follows it with ImDrawCallback_ResetRenderState. Both null ⇒ the nearest
  /// override is unavailable and the default linear sampler is kept (the pre-fix behaviour).
  ImDrawCallback bindNearestSamplerCb{nullptr};
  void* bindNearestSamplerData{nullptr};
};

// PlateViewportGeometry + PlateViewportRenderKey + makePlateRenderKey live in
// plate_viewport_model.hpp (ImGui-free, regression-pinned by plate_viewport_model_test —
// P2 viz review MAJOR-1); re-exported here via the model include above.

/// Device-neutral adapter supplied by the window shell. Re-querying `currentTexture` after an
/// upload is load-bearing because a size change may recreate the descriptor.
struct PlateViewportDeps {
  std::function<void(int width, int height, const PlateViewportPixels& pixels)> upload;
  std::function<PlateViewportTextureView()> currentTexture;
};

/// Rendering-only cache kept separate from the pure transition model. The weak owner prevents
/// retaining a large old result and also avoids raw-address ABA if an allocator reuses its address.
struct PlateViewportCache {
  std::weak_ptr<const cryo::PlateSimResult> legendResult;
  std::optional<std::array<double, 2>> legendRange;
  /// Last uploaded render identity; a mismatch (or nullopt) drives a single re-render + upload.
  std::optional<PlateViewportRenderKey> lastRenderKey;
};

/// Upload the current 2D slice, 3D surface (with optional CAD overlay), or pre-solve CAD preview
/// through the shell adapter. No-op without an upload callback or anything to draw.
void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportGeometry& geometry, const PlateViewportState& state,
                          const PlateViewportDeps& deps);

/// Draw controls, field image, legend, orbit interaction, the 2D per-voxel hover probe, and the
/// optional heat-flux streamline overlay (`materialK` = plate material conductivity, W/(m·K),
/// passed at the call boundary for q = -k·∇T). Renders the derived CAD surface pre-solve and offers
/// the "CAD surface" overlay toggle post-solve.
void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       const PlateViewportGeometry& geometry, PlateViewportState& state,
                       PlateViewportCache& cache, const PlateViewportDeps& deps, double materialK);

}  // namespace cryostudio::ui
