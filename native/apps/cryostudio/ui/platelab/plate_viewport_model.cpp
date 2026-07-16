// ============================================================================================
// plate_viewport_model.cpp — pure native Plate Lab viewport policy.
// ============================================================================================
#include "ui/platelab/plate_viewport_model.hpp"

#include <algorithm>

namespace cryostudio::ui {

namespace {
constexpr double kDefaultAzimuthDeg = 35.0;
constexpr double kDefaultElevationDeg = 33.0;
constexpr double kOrbitDegreesPerPixel = 0.4;
// Full vertical orbit, matching the web OrbitControls (polar 0..pi ⇒ elevation -90..+90). Negative
// elevation orbits the camera UNDER the plate so the base/CPU-contact face is inspectable (BUG 2).
// The one-degree pole guard mirrors render3d's makeOrbitCamera limit (the z-up lookAt basis
// degenerates at exactly ±90°); render3d re-clamps a hair wider (±89°) so it never further
// restricts a value this model already produced.
constexpr double kMinElevationDeg = -88.0;
constexpr double kMaxElevationDeg = 88.0;
}  // namespace

void setPlateViewportCamera(PlateViewportState& state, double azimuthDeg, double elevationDeg) {
  state.camAz = azimuthDeg;
  state.camEl = elevationDeg;
}

void resetPlateViewportCamera(PlateViewportState& state) {
  setPlateViewportCamera(state, kDefaultAzimuthDeg, kDefaultElevationDeg);
}

void orbitPlateViewport(PlateViewportState& state, double deltaX, double deltaY) {
  state.camAz += deltaX * kOrbitDegreesPerPixel;
  state.camEl = std::clamp(state.camEl - deltaY * kOrbitDegreesPerPixel, kMinElevationDeg,
                           kMaxElevationDeg);
}

void stagePlateViewport3d(PlateViewportState& state, int requestedLayers) {
  if (requestedLayers == 0) return;
  state.view3d = true;
  state.cutoff3d = requestedLayers < 0 ? -1 : requestedLayers;
}

void plateViewportResultArrived(PlateViewportState& state, int nz) {
  state.sliceK = nz / 2;
  // Web notePlateResult: a fresh field hides the CAD overlay so the temperature is visible first.
  state.showCad = false;
}

int effectivePlateViewportLayers(const PlateViewportState& state, int nz) {
  const int layerCount = std::max(1, nz);
  return state.cutoff3d < 0 ? layerCount : std::clamp(state.cutoff3d, 1, layerCount);
}

void setPlateViewportLayers(PlateViewportState& state, int layers, int nz) {
  const int layerCount = std::max(1, nz);
  const int canonical = std::clamp(layers, 1, layerCount);
  state.cutoff3d = canonical >= layerCount ? -1 : canonical;
}

PlateProbeIndex plateViewportProbeIndex(float u, float v, int nx, int ny, int sliceK) {
  return PlateProbeIndex{static_cast<int>(u * static_cast<float>(nx)),
                         static_cast<int>(v * static_cast<float>(ny)), sliceK};
}

// Frame render-key identity (moved out of plate_viewport.cpp's anonymous namespace so it is
// testable — P2 viz review MAJOR-1). Pointer members carry allocation identity; inputRevision
// carries CONTENT identity (a Load-face / Center-on-origin re-derive copy-assigns new vertices
// into the same bodies buffer, so bodies->data() alone is a stale key).
PlateViewportRenderKey makePlateRenderKey(const cryo::PlateSimResult* result,
                                          const PlateViewportGeometry& geometry,
                                          std::size_t cadSurfaceCount,
                                          const PlateViewportState& state, int mode) {
  static const std::vector<int> kNoHidden{};
  PlateViewportRenderKey key;
  key.result = result;
  key.meshIdentity = geometry.bodies && !geometry.bodies->empty()
                         ? static_cast<const void*>(geometry.bodies->data())
                         : static_cast<const void*>(geometry.mesh);
  key.inputRevision = geometry.inputRevision;
  key.surfaceCount = cadSurfaceCount;
  key.mode = mode;
  key.showCad = state.showCad;
  key.sliceK = state.sliceK;
  key.cutoff3d = state.cutoff3d;
  key.camAz = state.camAz;
  key.camEl = state.camEl;
  key.hidden = geometry.hiddenBodies ? *geometry.hiddenBodies : kNoHidden;
  return key;
}

}  // namespace cryostudio::ui
