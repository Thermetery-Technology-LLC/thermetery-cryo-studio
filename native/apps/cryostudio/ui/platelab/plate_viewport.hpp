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
#include <string>
#include <vector>

#include <imgui.h>

#include "cryo/types.hpp"  // TriangleMesh
#include "ui/platelab/plate_viewport_model.hpp"
#include "ui/platelab/plate_frame_selection.hpp"
#include "ui/platelab/cad_plan.hpp"
#include "ui/platelab/port_placement_model.hpp"
#include "ui/run_history_panel_model.hpp"  // RetainedResultFacts (E18 2E.4)
#include "surface_scene.hpp"

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio::ui {

using PlateViewportPixels = std::vector<std::array<uint8_t, 4>>;

struct PlateViewportTextureView {
  ImTextureID textureId{};
  int width{0};
  int height{0};
  /// D-V4-9: the renderer backend's point-sampling draw callback — the shell passes
  /// ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest (registered by the ImGui Vulkan backend
  /// at init; 0.4.2 review NOTE-1 adopted the built-in over a hand-rolled descriptor). The backend
  /// ignores per-texture samplers and draws through a global LINEAR sampler, so the
  /// "Smooth shading = off" (and 3D/CAD) images emit this around the ImGui::Image, then
  /// ImDrawCallback_ResetRenderState (see drawImageWithSampler). null ⇒ the nearest override is
  /// unavailable and the default linear sampler is kept (the pre-fix behaviour).
  ImDrawCallback setSamplerNearest{nullptr};
};

// PlateViewportGeometry + PlateViewportRenderKey + makePlateRenderKey live in
// plate_viewport_model.hpp (ImGui-free, regression-pinned by plate_viewport_model_test —
// P2 viz review MAJOR-1); re-exported here via the model include above.

/// Device-neutral adapter supplied by the window shell. Re-querying `currentTexture` after an
/// upload is load-bearing because a size change may recreate the descriptor.
struct PlateViewportDeps {
  std::function<void(int width, int height, const PlateViewportPixels& pixels)> upload;
  std::function<PlateViewportTextureView()> currentTexture;
  std::function<PlateViewportTextureView(std::shared_ptr<const cryostudio::SurfaceScene>,
      const cryostudio::OrbitCamera&, int width, int height)> renderSurface;
  std::string surfaceUnavailableReason;
  std::function<void(cryo::HeatSourceRect)> placeLoad;
  std::function<void(std::size_t, cryo::HeatRegionSpec)> placeRegion;
  /// E18 2B: write a picked port (plate-local box) into that end; a user mutator, so it marks
  /// the open transaction (applyPortPlacement). Set by the shell only while the port tools are
  /// offered (portToolsOffered); unset hides Place inlet / Place outlet.
  std::function<void(PortEnd, cryo::PortBox)> placePort;
  std::function<void(std::size_t, cryo::HeatSourceRect)> updateLoad;
  std::function<void(std::size_t, std::size_t, cryo::HeatRegionSpec)> updateRegion;
  std::function<void(std::size_t)> removeLoad;
  std::function<void(std::size_t,std::size_t)> removeRegion;
  std::function<void(std::size_t)> removeBody;
  std::function<void(std::size_t,cryo::SourceBodySpec)> updateBody;
  std::function<void(std::optional<std::size_t>)> selectComponent;
  /// E18 2E.4 (spec 2E "Recording and UI"): the validity facts of a retained plate result (its
  /// ledger fingerprint, the current plate fingerprint, its engine stamp), from which the
  /// viewport prints the stale cause (retainedResultNote) instead of revision numbers. Unset (the
  /// transient window): no note and no comparison status.
  std::function<RetainedResultFacts(const std::shared_ptr<const cryo::PlateSimResult>&)>
      retainedResultFacts;
  bool adaptiveAuthoring{false};
  double voxelSize{0.001};
  std::optional<std::int64_t> maxTotalCells;
  std::optional<std::int64_t> maxSolidCells;
  std::optional<cryo::IhsBlockSpec> ihsBlock;
};

/// Rendering-only cache kept separate from the pure transition model. The weak owner prevents
/// retaining a large old result and also avoids raw-address ABA if an allocator reuses its address.
struct PlateComparisonRasterKey {
  const cryo::PlateSimResult* current{nullptr};
  const cryo::PlateSimResult* reference{nullptr};
  std::optional<std::array<std::array<double,3>,2>> bounds;
  SliceAxis axis{SliceAxis::Z};double plane{0};
  cryo::app::PlateProbeSide side{cryo::app::PlateProbeSide::Positive};int samples{48};
  bool operator==(const PlateComparisonRasterKey&) const = default;
};
struct PlateViewportCache {
  PlateFrameSelectionCache frameSelection;
  std::shared_ptr<const cryo::AdaptivePlateField> preparedSectionField;
  SliceAxis preparedSectionAxis{SliceAxis::Z};
  double preparedSectionPlane{0};
  std::vector<std::array<double,4>> preparedSectionRects;
  std::optional<PlateComparisonRasterKey> comparisonKey;
  PlateComparisonSamples comparisonSamples;
  std::weak_ptr<const cryo::PlateSimResult> adaptiveResult;
  std::shared_ptr<const cryo::app::PlateFieldView> adaptiveField;
  std::optional<PlatePhysicalSliceData> adaptiveSlice;
  std::optional<PlateCadGeometryKey> cadKey;
  std::weak_ptr<const cryo::TriangleMesh> cadMeshOwner;
  std::weak_ptr<const cryo::TriangleMesh> cadRawOwner;
  CadPlan cad;
  std::optional<std::array<std::array<double, 3>, 2>> cadBounds;
  std::uint64_t cadRevision{0};
  std::optional<PlateSurfaceSceneKey> surfaceKey;
  std::weak_ptr<const cryo::PlateSimResult> surfaceResult;
  std::shared_ptr<const cryostudio::SurfaceScene> surfaceScene;
  PlateViewportTextureView surfaceTexture;
  std::weak_ptr<const cryo::TriangleMesh> rulerGeometry;
  const cryo::TriangleMesh* rulerMesh{nullptr};
  std::weak_ptr<const cryo::PlateSimResult> legendResult;
  std::optional<std::array<double, 2>> legendRange;
  /// Last uploaded render identity; a mismatch (or nullopt) drives a single re-render + upload.
  std::optional<PlateViewportRenderKey> lastRenderKey;
  std::optional<PlateViewportRenderKey> failedRenderKey;
  std::string renderError;
  /// The engine-built placement preview, rebuilt only when what it reads changes (a label, watts
  /// or region edit never re-voxelizes), and the per-region cell counts derived from it per input
  /// revision. The shell hands the counts to the load-map region advisory.
  PlacementPreviewCache placement;
  std::vector<PlacementQuad> placementQuadCache;
};

/// Upload the current 2D slice, 3D surface (with optional CAD overlay), or pre-solve CAD preview
/// through the shell adapter. No-op without an upload callback or anything to draw.
void refreshPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                          const PlateViewportGeometry& geometry, const PlateViewportState& state,
                          const PlateViewportDeps& deps, int renderWidth = 640,
                          int renderHeight = 480, const cryostudio::OrbitCamera* camera = nullptr);

/// Bring the cached region cell counts to `geometry.inputRevision` (region_editor_model
/// refreshRegionCellCounts). The load-map advisory reads them, so the shell calls this each frame
/// the advisory is shown: whatever the viewport mode, the same region gets the same advisory.
void refreshPlateRegionCells(PlateViewportCache& cache, const PlateViewportGeometry& geometry,
                             const PlateViewportDeps& deps);

/// Render the active CAD tool or selected object in the properties rail. Returns false when
/// there is no selection or tool to inspect. Reacquire geometry after viewport edit callbacks.
bool drawPlateCadInspector(const PlateViewportGeometry& geometry, PlateViewportState& state,
                           PlateViewportCache& cache, const PlateViewportDeps& deps);

/// Draw controls, field image, legend, orbit interaction, the 2D per-voxel hover probe, and the
/// optional heat-flux streamline overlay (`materialK` = plate material conductivity, W/(m·K),
/// passed at the call boundary for q = -k·∇T). Renders the derived CAD surface pre-solve and offers
/// the "CAD surface" overlay toggle post-solve.
void drawPlateViewport(const std::shared_ptr<const cryo::PlateSimResult>& result,
                       const PlateViewportGeometry& geometry, PlateViewportState& state,
                       PlateViewportCache& cache, const PlateViewportDeps& deps, double materialK);

}  // namespace cryostudio::ui
