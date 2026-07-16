// ============================================================================================
// plate_viewport_model.hpp — pure state transitions for the native Plate Lab viewport.
//
// This owns presentation policy only: slice selection, 2D/3D mode, camera orbit, the z-cutoff
// sentinel, and the frame render-key identity (makePlateRenderKey — ImGui-free so it is testable;
// P2 viz review MAJOR-1). ImGui input and FieldTexture uploads live in plate_viewport.cpp.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "cryo/types.hpp"  // TriangleMesh

namespace cryo {
struct PlateSimResult;
}

namespace cryostudio::ui {

struct PlateViewportState {
  int sliceK{0};
  bool view3d{false};
  double camAz{35.0};
  double camEl{33.0};
  int cutoff3d{-1};  // -1 means the full solid
  /// "CAD surface" overlay toggle (web uiPrefsStore.plateShowCad). Default on so the imported/
  /// preset mesh shows immediately pre-solve; reset off when a fresh result arrives so the field
  /// is visible first (web notePlateResult). The pre-solve preview always shows the mesh.
  bool showCad{true};
};

struct PlateProbeIndex {
  int i{0};
  int j{0};
  int k{0};
};

void setPlateViewportCamera(PlateViewportState& state, double azimuthDeg, double elevationDeg);
void resetPlateViewportCamera(PlateViewportState& state);
void orbitPlateViewport(PlateViewportState& state, double deltaX, double deltaY);

/// Apply the --view3d convention: zero leaves the current mode untouched, negative selects the
/// full solid, and positive values select that many z layers.
void stagePlateViewport3d(PlateViewportState& state, int requestedLayers);

/// Select the middle z slice when a new result arrives.
void plateViewportResultArrived(PlateViewportState& state, int nz);

/// Convert the -1 full-solid sentinel to the live slider value in [1, max(1, nz)].
int effectivePlateViewportLayers(const PlateViewportState& state, int nz);

/// Store a live slider value, canonicalizing the full-solid endpoint back to -1.
void setPlateViewportLayers(PlateViewportState& state, int layers, int nz);

/// Borrowed derived plate geometry the viewport draws pre-solve (translucent CAD preview) and
/// overlays post-solve. Mirrors the web Viewport3D selectors: plate.mesh (merged solve mesh),
/// plate.bodies (ALL split bodies, hidden included), meshImport.hiddenBodies, and meshBounds. All
/// pointers are borrowed from AppState and must outlive the call. `inputRevision` is
/// AppState::plateInputRevision — the monotonic counter every mesh mutation bumps — carried so
/// the render key observes CONTENT edits whose container pointers are reused (P2 viz MAJOR-1:
/// a Load-face / Center-on-origin re-derive copy-assigns into the same bodies buffer, leaving
/// bodies->data() unchanged while every vertex moved).
struct PlateViewportGeometry {
  const cryo::TriangleMesh* mesh{nullptr};
  const std::vector<cryo::TriangleMesh>* bodies{nullptr};
  const std::vector<int>* hiddenBodies{nullptr};
  std::optional<std::array<std::array<double, 3>, 2>> bounds;
  std::uint64_t inputRevision{0};
};

/// Compact identity of what a frame would upload; a change re-renders exactly once (the pre-solve
/// preview's initial paint, a mesh/hidden/camera edit, a mode/overlay toggle, a new field).
/// `inputRevision` is the load-bearing mesh-CONTENT identity (P2 viz MAJOR-1): pointer identity
/// alone (result / meshIdentity) misses a re-derive that reuses the same allocation.
struct PlateViewportRenderKey {
  const void* result{nullptr};
  const void* meshIdentity{nullptr};
  std::uint64_t inputRevision{0};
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

/// Build the frame render key (ImGui-free — regression-pinned by plate_viewport_model_test).
/// `cadSurfaceCount` is CadPlan::surfaces.size() (the plan's shape identity; its contents are a
/// pure function of geometry + hidden, both keyed).
PlateViewportRenderKey makePlateRenderKey(const cryo::PlateSimResult* result,
                                          const PlateViewportGeometry& geometry,
                                          std::size_t cadSurfaceCount,
                                          const PlateViewportState& state, int mode);

/// Map normalized image coordinates to the historical truncating, deliberately unclamped voxel
/// indices used by the hover probe. Exact right/bottom edges therefore produce nx/ny.
PlateProbeIndex plateViewportProbeIndex(float u, float v, int nx, int ny, int sliceK);

}  // namespace cryostudio::ui
