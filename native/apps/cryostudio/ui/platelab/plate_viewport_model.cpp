// ============================================================================================
// plate_viewport_model.cpp — pure native Plate Lab viewport policy.
// ============================================================================================
#include "ui/platelab/plate_viewport_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include "cryo/types.hpp"  // VoxelGridInfo

namespace cryostudio::ui {

namespace {
/// Grid dimension count along a section axis.
int axisCount(const cryo::VoxelGridInfo& grid, SliceAxis axis) {
  return axis == SliceAxis::X ? grid.nx : axis == SliceAxis::Y ? grid.ny : grid.nz;
}
/// origin[] index for a section axis (x=0, y=1, z=2) — mirrors slice.ts `axisNo`.
int axisOrigin(SliceAxis axis) { return axis == SliceAxis::X ? 0 : axis == SliceAxis::Y ? 1 : 2; }
}  // namespace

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
  // The heightfield keeps its own orbit; "Reset camera" means every 3D view in this viewport.
  state.hfAz = kDefaultAzimuthDeg;
  state.hfEl = kDefaultElevationDeg;
}

void orbitPlateViewport(PlateViewportState& state, double deltaX, double deltaY) {
  state.camAz += deltaX * kOrbitDegreesPerPixel;
  state.camEl = std::clamp(state.camEl - deltaY * kOrbitDegreesPerPixel, kMinElevationDeg,
                           kMaxElevationDeg);
}

void orbitPlateHeightfield(PlateViewportState& state, double deltaX, double deltaY) {
  state.hfAz += deltaX * kOrbitDegreesPerPixel;
  state.hfEl =
      std::clamp(state.hfEl - deltaY * kOrbitDegreesPerPixel, kMinElevationDeg, kMaxElevationDeg);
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

// --------------------------------------------------------------------------------------------
// Section-slice extraction — expression-for-expression twin of src/ui/platelab/slice.ts.
// --------------------------------------------------------------------------------------------
int plateSliceCount(const cryo::VoxelGridInfo& grid, SliceAxis axis) { return axisCount(grid, axis); }

int clampPlateSliceIndex(const cryo::VoxelGridInfo& grid, SliceAxis axis, int index) {
  const int n = plateSliceCount(grid, axis);
  return std::min(std::max(index, 0), std::max(0, n - 1));
}

PlateSliceData extractPlateSlice(const cryo::VoxelGridInfo& grid, const std::vector<uint8_t>& solid,
                                 const std::vector<float>& T, SliceAxis axis, int index) {
  const int nx = grid.nx;
  const int ny = grid.ny;
  const double dx = grid.dx;
  const int idx = clampPlateSliceIndex(grid, axis, index);

  const int cols = axis == SliceAxis::Z ? grid.nx : axis == SliceAxis::Y ? grid.nx : grid.ny;
  const int rows = axis == SliceAxis::Z ? grid.ny : grid.nz;
  const SliceAxis colAxis = axis == SliceAxis::X ? SliceAxis::Y : SliceAxis::X;
  const SliceAxis rowAxis = axis == SliceAxis::Z ? SliceAxis::Y : SliceAxis::Z;

  const double worldPos = grid.origin[axisOrigin(axis)] + (idx + 0.5) * dx;
  const double colOrigin = grid.origin[axisOrigin(colAxis)] + 0.5 * dx;
  const double rowOrigin = grid.origin[axisOrigin(rowAxis)] + 0.5 * dx;

  PlateSliceData out;
  out.axis = axis;
  out.index = idx;
  out.worldPos = worldPos;
  out.cols = cols;
  out.rows = rows;
  out.colAxis = colAxis;
  out.rowAxis = rowAxis;
  out.colOrigin = colOrigin;
  out.rowOrigin = rowOrigin;
  out.values.assign(static_cast<std::size_t>(std::max(0, cols)) *
                        static_cast<std::size_t>(std::max(0, rows)),
                    std::nanf(""));

  double lo = std::numeric_limits<double>::infinity();
  double hi = -std::numeric_limits<double>::infinity();
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      int i = 0;
      int j = 0;
      int k = 0;
      if (axis == SliceAxis::Z) {
        i = c;
        j = r;
        k = idx;
      } else if (axis == SliceAxis::Y) {
        i = c;
        j = idx;
        k = r;
      } else {
        i = idx;
        j = c;
        k = r;
      }
      const std::size_t flat = static_cast<std::size_t>(i) +
                               static_cast<std::size_t>(nx) *
                                   (static_cast<std::size_t>(j) +
                                    static_cast<std::size_t>(ny) * static_cast<std::size_t>(k));
      const bool inSolid = flat < solid.size() && solid[flat] != 0;
      const float t = (inSolid && flat < T.size()) ? T[flat] : std::nanf("");
      out.values[static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) +
                 static_cast<std::size_t>(c)] = t;
      if (std::isfinite(t)) {
        const double td = static_cast<double>(t);
        if (td < lo) lo = td;
        if (td > hi) hi = td;
      }
    }
  }
  if (hi >= lo) out.range = std::array<double, 2>{lo, hi};
  return out;
}

void setPlateSliceAxis(PlateViewportState& state, SliceAxis axis, const cryo::VoxelGridInfo& grid) {
  state.sliceAxis = axis;
  state.sliceK = plateSliceCount(grid, axis) / 2;  // floor(count/2); mirrors web setIndex(null)
}

PlateSliceHover plateSliceHover(float u, float v, int cols, int rows) {
  const int col = static_cast<int>(std::floor(static_cast<double>(u) * cols));
  const int rowDisp = static_cast<int>(std::floor(static_cast<double>(v) * rows));
  const int row = rows - 1 - rowDisp;
  const bool inside = col >= 0 && col < cols && row >= 0 && row < rows;
  return PlateSliceHover{col, row, inside};
}

std::vector<PlateLoadStackBox> plateViewportLoadStack(const PlateViewportGeometry& geometry) {
  if (!geometry.bounds.has_value()) return {};
  const auto& bounds = *geometry.bounds;
  for (int axis = 0; axis < 3; ++axis) {
    if (!std::isfinite(bounds[0][axis]) || !std::isfinite(bounds[1][axis]) ||
        bounds[1][axis] < bounds[0][axis])
      return {};
  }
  const auto validFootprint = [](double x, double y, double w, double d) {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(w) && std::isfinite(d) &&
           w > 0.0 && d > 0.0;
  };
  const auto finiteBox = [](const PlateViewportBox& box) {
    for (const auto& corner : box)
      for (const double value : corner)
        if (!std::isfinite(value)) return false;
    return true;
  };

  static const std::vector<cryo::HeatSourceRect> kNoSources;
  const std::vector<cryo::HeatSourceRect>& sources =
      geometry.loadSources ? *geometry.loadSources : kNoSources;
  std::vector<PlateLoadStackBox> plan;
  plan.reserve(sources.size() + (geometry.ihsBlock.has_value() ? 1 : 0));

  const cryo::IhsBlockSpec* activeIhs = nullptr;
  double ihsThickness = 0.0;
  if (geometry.ihsBlock.has_value()) {
    const cryo::IhsBlockSpec& block = *geometry.ihsBlock;
    ihsThickness = block.thicknessMm * 1e-3;
    if (validFootprint(block.x, block.y, block.w, block.d) &&
        std::isfinite(ihsThickness) && ihsThickness > 0.0) {
      const double minX = bounds[0][0] + block.x;
      const double minY = bounds[0][1] + block.y;
      const PlateViewportBox box{{{minX, minY, bounds[0][2] - ihsThickness},
                                  {minX + block.w, minY + block.d, bounds[0][2]}}};
      if (finiteBox(box)) {
        activeIhs = &block;
        plan.push_back(PlateLoadStackBox{PlateLoadStackRole::Ihs,
                                         std::nullopt,
                                         box,
                                         {0x53, 0xd7, 0xf0},
                                         0.28,
                                         1});
      }
    }
  }

  constexpr double eps = 1e-12;
  for (std::size_t sourceIndex = 0; sourceIndex < sources.size(); ++sourceIndex) {
    const cryo::HeatSourceRect& source = sources[sourceIndex];
    if (!validFootprint(source.x, source.y, source.w, source.d)) continue;
    const bool onIhs = activeIhs != nullptr && source.x >= activeIhs->x - eps &&
                       source.y >= activeIhs->y - eps &&
                       source.x + source.w <= activeIhs->x + activeIhs->w + eps &&
                       source.y + source.d <= activeIhs->y + activeIhs->d + eps;
    const double topZ = bounds[0][2] - (onIhs ? ihsThickness : 0.0);
    const double minX = bounds[0][0] + source.x;
    const double minY = bounds[0][1] + source.y;
    const PlateViewportBox box{{{minX, minY, topZ - kPlateSourceLayerThicknessM},
                                {minX + source.w, minY + source.d, topZ}}};
    if (!finiteBox(box)) continue;
    plan.push_back(PlateLoadStackBox{PlateLoadStackRole::Source,
                                     sourceIndex,
                                     box,
                                     {0xff, 0x8a, 0x2a},
                                     0.72,
                                     2});
  }
  return plan;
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
  key.sliceAxis = state.sliceAxis;
  key.cutoff3d = state.cutoff3d;
  key.camAz = state.camAz;
  key.camEl = state.camEl;
  key.hfAz = state.hfAz;
  key.hfEl = state.hfEl;
  key.loadStack = plateViewportLoadStack(geometry);
  key.hidden = geometry.hiddenBodies ? *geometry.hiddenBodies : kNoHidden;
  return key;
}

}  // namespace cryostudio::ui
