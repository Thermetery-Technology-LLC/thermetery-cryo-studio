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
};

/// Borrowed derived plate geometry the viewport draws pre-solve (translucent CAD preview) and
/// overlays post-solve. Mirrors the web Viewport3D selectors: plate.mesh (merged solve mesh),
/// plate.bodies (ALL split bodies, hidden included), meshImport.hiddenBodies, and meshBounds. All
/// pointers are borrowed from AppState and must outlive the call.
struct PlateViewportGeometry {
  const cryo::TriangleMesh* mesh{nullptr};
  const std::vector<cryo::TriangleMesh>* bodies{nullptr};
  const std::vector<int>* hiddenBodies{nullptr};
  std::optional<std::array<std::array<double, 3>, 2>> bounds;
};

/// Compact identity of what a frame would upload; a change re-renders exactly once (the pre-solve
/// preview's initial paint, a mesh/hidden/camera edit, a mode/overlay toggle, a new field).
struct PlateViewportRenderKey {
  const void* result{nullptr};
  const void* meshIdentity{nullptr};
  std::size_t surfaceCount{0};
  int mode{0};
  bool showCad{false};
  int sliceK{0};
  int cutoff3d{-1};
  double camAz{0.0};
  double camEl{0.0};
  std::vector<int> hidden;
  bool operator==(const PlateViewportRenderKey&) const = default;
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
  /// Last uploaded render identity; a mismatch (or nullopt) drives a single re-render + upload.
  std::optional<PlateViewportRenderKey> lastRenderKey;
};

/// Upload the current 2D slice, 3D surface (with optional CAD overlay), or pre-solve CAD preview
/// through the shell adapter. No-op without an upload callback or anything to draw.
void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportGeometry& geometry, const PlateViewportState& state,
                          const PlateViewportDeps& deps);

/// Draw controls, field image, legend, orbit interaction, and the 2D point probe. Renders the
/// derived CAD surface pre-solve and offers the "CAD surface" overlay toggle post-solve.
void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       const PlateViewportGeometry& geometry, PlateViewportState& state,
                       PlateViewportCache& cache, const PlateViewportDeps& deps);

}  // namespace cryostudio::ui
