#pragma once

#include "ui/platelab/plate_viewport_model.hpp"

namespace cryostudio::ui {

// Reuse the selected component's transformed vertex bounds and the selection's realized
// footprint across unchanged frames. Both inputs can be rebuilt in place on a new revision.
struct PlateFrameSelectionCache {
  std::weak_ptr<const cryo::TriangleMesh> assembly;
  const cryo::TriangleMesh* component{nullptr};
  std::uint64_t revision{0};
  std::optional<OrbitBounds> componentBounds;
  std::weak_ptr<const cryo::TriangleMesh> quadMesh;
  const PlacementQuad* quads{nullptr};
  std::size_t quadCount{0};
  std::uint64_t quadRevision{0};
  std::optional<ViewportEditSelection> quadSelection;
  std::optional<OrbitBounds> quadBounds;
};

/// Resolve the current authored selection in world metres, independently of camera or view size.
std::optional<OrbitBounds> plateFrameSelectionBounds(const PlateViewportState& state,
    const PlateViewportGeometry& geometry, PlateFrameSelectionCache& cache,
    const std::vector<PlacementQuad>* currentQuads = nullptr);

}  // namespace cryostudio::ui
