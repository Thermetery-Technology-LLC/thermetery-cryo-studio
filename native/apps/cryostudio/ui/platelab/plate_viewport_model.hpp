// ============================================================================================
// plate_viewport_model.hpp — pure state transitions for the native Plate Lab viewport.
//
// This owns presentation policy only: slice selection, 2D/3D mode, camera orbit, and the
// z-cutoff sentinel. ImGui input and FieldTexture uploads live in plate_viewport.cpp.
// ============================================================================================
#pragma once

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

/// Map normalized image coordinates to the historical truncating, deliberately unclamped voxel
/// indices used by the hover probe. Exact right/bottom edges therefore produce nx/ny.
PlateProbeIndex plateViewportProbeIndex(float u, float v, int nx, int ny, int sliceK);

}  // namespace cryostudio::ui
