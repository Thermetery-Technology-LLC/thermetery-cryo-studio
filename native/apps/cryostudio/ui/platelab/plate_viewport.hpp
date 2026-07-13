// ============================================================================================
// plate_viewport.hpp — ImGui/texture adapter for the native Plate Lab viewport.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

#include <imgui.h>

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
};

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
};

/// Upload the current 2D slice or 3D surface through the shell adapter. No-op without a
/// successful result or upload callback.
void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportState& state, const PlateViewportDeps& deps);

/// Draw controls, field image, legend, orbit interaction, and the 2D point probe.
void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       PlateViewportState& state, PlateViewportCache& cache,
                       const PlateViewportDeps& deps);

}  // namespace cryostudio::ui
