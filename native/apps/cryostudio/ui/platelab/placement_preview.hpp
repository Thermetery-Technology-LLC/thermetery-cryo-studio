// ============================================================================================
// placement_preview.hpp — E14/M6: the full type of the engine-built placement preview.
//
// Split from region_editor_model.hpp, which only forward-declares it: that header reaches the
// viewport-model tests through plate_viewport_model.hpp, and those link cryo_core alone, so they
// must not need cryo_plate's voxelize.hpp on their include path.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/plate/voxelize.hpp"
#include "ui/platelab/region_editor_model.hpp"

namespace cryostudio::ui {

/// The voxelized plate plus the engine's own IHS / source-body augmentation. `cellOwner` is
/// empty for a plate-only grid; otherwise it is parallel to `grid.solid`: 0 plate, 1 IHS slab,
/// 2 + b source body b. `placements` is parallel to the bodies (empty without bodies). `ihs` is
/// the slab the preview was built with (loadPlanRefusal's coverage guard reads its footprint).
struct PlacementPreview : cryo::plate::VoxelizeOutcome {
  std::int64_t addedLayers{0};
  std::vector<cryo::plate::BodyPlacement> placements;
  std::vector<std::int32_t> cellOwner;
  std::optional<cryo::IhsBlockSpec> ihs;
  /// The voxel size the user asked for, set only when the preview had to be built coarser
  /// (`grid.dx` is then larger) because the requested size trips a solve cap. Authoring must not
  /// depend on the solve's caps: the solve still refuses, but loads stay placeable and visible.
  std::optional<double> requestedVoxelSize;
  /// E19 no-cap: set with requestedVoxelSize when only the preview's own bound (10,000,000
  /// total, 5,000,000 solid cells on the UI thread) coarsened it, not a cap key the solve uses.
  bool previewBoundOnly{false};
};

}  // namespace cryostudio::ui
