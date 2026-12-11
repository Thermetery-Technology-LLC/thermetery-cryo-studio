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

void snapPlateCamera(PlateViewportState& state, PlateCameraView view, bool heightfield) {
  double azimuth = 0.0, elevation = 0.0;
  switch (view) {
    case PlateCameraView::Isometric:
      azimuth = kDefaultAzimuthDeg;
      elevation = kDefaultElevationDeg;
      break;
    case PlateCameraView::Top: elevation = 90.0; break;
    case PlateCameraView::Bottom: elevation = -90.0; break;
    case PlateCameraView::Front: break;  // looking from -Y
    case PlateCameraView::Back: azimuth = 180.0; break;
    case PlateCameraView::Left: azimuth = -90.0; break;
    case PlateCameraView::Right: azimuth = 90.0; break;
  }
  if (heightfield) {
    state.hfAz = azimuth;
    state.hfEl = elevation;
  } else {
    setPlateViewportCamera(state, azimuth, elevation);
  }
}

void beginPlateCanvasDrag(PlateCanvasNavigation& navigation, int button, bool pressedInside,
    bool shift, bool canOrbit, bool leftToolCaptures, std::array<double, 2> screenPosition,
    bool panTool) {
  if (button < 0 || button >= 3) return;
  auto& action = navigation.buttons[button];
  action = PlateCanvasDrag::None;
  navigation.pressedAt[button] = navigation.consumedAt[button] = screenPosition;
  navigation.passedThreshold[button] = false;
  if (!pressedInside) return;
  if (button == 2 || (button == 0 && (shift || (canOrbit && panTool)))) action = PlateCanvasDrag::Pan;
  else if (canOrbit && (button == 1 || !leftToolCaptures)) action = PlateCanvasDrag::Orbit;
}

PlateCanvasDrag consumePlateCanvasDrag(PlateCanvasNavigation& navigation, int button,
    bool held, bool released, bool leftToolCaptured) {
  if (button < 0 || button >= 3) return PlateCanvasDrag::None;
  auto& captured = navigation.buttons[button];
  if ((!held && !released) ||
      (button == 0 && leftToolCaptured && captured != PlateCanvasDrag::Pan))
    captured = PlateCanvasDrag::None;
  const auto action = captured;
  if (released) captured = PlateCanvasDrag::None;
  return action;
}

PlateCanvasDragStep advancePlateCanvasDrag(PlateCanvasNavigation& navigation, int button,
    bool held, bool released, bool leftToolCaptured,
    const std::array<double, 2>& screenPosition, double thresholdPixels) {
  const auto action = consumePlateCanvasDrag(navigation, button, held, released, leftToolCaptured);
  PlateCanvasDragStep step{action, {}};
  if (action == PlateCanvasDrag::None || !std::isfinite(screenPosition[0]) ||
      !std::isfinite(screenPosition[1])) return step;
  const auto& start = navigation.pressedAt[button];
  const double distance = std::hypot(screenPosition[0] - start[0], screenPosition[1] - start[1]);
  navigation.passedThreshold[button] = navigation.passedThreshold[button] ||
      distance >= std::max(0.0, thresholdPixels);
  if (navigation.passedThreshold[button]) {
    step.delta = {screenPosition[0] - navigation.consumedAt[button][0],
                   screenPosition[1] - navigation.consumedAt[button][1]};
    navigation.consumedAt[button] = screenPosition;
  }
  return step;
}

bool plateCanvasClick(const PlateCanvasNavigation& navigation, int button,
    const std::array<double, 2>& releasePosition, double thresholdPixels) {
  if (button < 0 || button >= 3) return false;
  const auto& start = navigation.pressedAt[button];
  return navigation.buttons[button] == PlateCanvasDrag::Orbit && !navigation.passedThreshold[button] &&
      std::hypot(releasePosition[0] - start[0], releasePosition[1] - start[1]) < thresholdPixels;
}

void resetPlateViewportCamera(PlateViewportState& state) {
  setPlateViewportCamera(state, kDefaultAzimuthDeg, kDefaultElevationDeg);
  // The heightfield keeps its own orbit; "Reset camera" means every 3D view in this viewport.
  state.hfAz = kDefaultAzimuthDeg;
  state.hfEl = kDefaultElevationDeg;
  state.navigation = {1.0, {}, false, true};
  state.hfNavigation = {1.0, {}, false, true};
  state.zoom2d = 1.0;
  state.panPx2dX = state.panPx2dY = 0.0;
}

std::array<int, 2> plateViewportRenderSize(double logicalWidth, double logicalHeight,
                                          double framebufferScaleX, double framebufferScaleY,
                                          double renderScale) {
  const auto positive = [](double x, double fallback) {
    return std::isfinite(x) && x > 0 ? x : fallback;
  };
  const double scale = std::clamp(positive(renderScale, 1.0), 0.25, 1.0);
  const auto dimension = [&](double logical, double framebuffer) {
    const double pixels = positive(logical, 1.0) * positive(framebuffer, 1.0) * scale;
    return std::max(1, static_cast<int>(std::round(std::min(
        pixels, static_cast<double>(std::numeric_limits<int>::max())))));
  };
  return {dimension(logicalWidth, framebufferScaleX), dimension(logicalHeight, framebufferScaleY)};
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

void plateViewportResultArrived(PlateViewportState& state, const cryo::PlateSimResult& result,
                               uint64_t inputRevision) {
  state.publishedResultRevision = inputRevision;
  state.adaptiveAuthoring = false;
  if (!result.adaptive) plateViewportResultArrived(state, result.grid.nz);
  else state.showCad = false; // retain physical section positions across remeshing
}

bool plateViewportUsesCadAuthoring(const PlateViewportState& state,
                                  const cryo::PlateSimResult* result) {
  return result && result->ok && state.adaptiveAuthoring;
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
  out.colSpacing = dx;
  out.rowSpacing = dx;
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

std::array<std::array<double,3>,2> plateAdaptiveDisplayBounds(const cryo::AdaptivePlateField& field) {
  std::array<std::array<double,3>,2> bounds;
  bounds[0].fill(std::numeric_limits<double>::infinity());
  bounds[1].fill(-std::numeric_limits<double>::infinity());
  for(const auto& cell:field.cells) for(size_t axis=0;axis<3;++axis) {
    bounds[0][axis]=std::min(bounds[0][axis],cell.min[axis]);
    bounds[1][axis]=std::max(bounds[1][axis],cell.max[axis]);
  }
  if(field.cells.empty()) return {field.domainMin,field.domainMax};
  return bounds;
}

bool observePlateComparisonRun(PlateRunComparison& state,std::shared_ptr<const cryo::PlateSimResult> result,
    cryo::app::PlateFieldIdentity identity,std::optional<uint64_t> revision) {
  if(!result || !result->ok)return false;
  if(state.current && state.current->result==result && state.current->identity==identity &&
      state.current->inputRevision==revision)return true;
  const auto view=result->adaptive?cryo::app::makeAdaptivePlateFieldView(result,identity).view:
      cryo::app::makeUniformPlateFieldView(result,identity).view;
  if(!view)return false;
  if(!state.bounds) {
    if(result->adaptive)state.bounds=plateAdaptiveDisplayBounds(*result->adaptive);
    else {
      const auto& grid=result->grid;
      state.bounds=std::array<std::array<double,3>,2>{grid.origin,
          {grid.origin[0]+grid.nx*grid.dx,grid.origin[1]+grid.ny*grid.dx,grid.origin[2]+grid.nz*grid.dx}};
    }
    for(size_t axis=0;axis<3;++axis)state.probe[axis]=((*state.bounds)[0][axis]+(*state.bounds)[1][axis])*.5;
    state.plane=state.probe[2];
    double low=std::numeric_limits<double>::infinity(),high=-low;
    if(result->adaptive) for(const auto& cell:result->adaptive->cells) {
      if(!cell.excluded && std::isfinite(cell.temperature)){low=std::min(low,cell.temperature);high=std::max(high,cell.temperature);}
    } else for(size_t cell=0;cell<result->T.size();++cell) {
      if(cell<result->solid.size() && result->solid[cell] && std::isfinite(result->T[cell])) {
        low=std::min(low,static_cast<double>(result->T[cell]));high=std::max(high,static_cast<double>(result->T[cell]));
      }
    }
    if(high>=low)state.colorDomainK={low,high};
  }
  state.current=PlateCompletedFieldCapture{std::move(result),view,std::move(identity),revision};
  return true;
}
std::shared_ptr<const cryo::PlateSimResult> retainedPlateViewportResult(
    std::shared_ptr<const cryo::PlateSimResult> current,std::shared_ptr<const cryo::PlateSimResult> lastCompleted) {
  if(current && current->ok)return current;
  if(lastCompleted && lastCompleted->ok)return lastCompleted;
  return current;
}
bool keepPlateComparisonReference(PlateRunComparison& state) {
  if(!state.current)return false;
  state.reference=state.current;return true;
}
PlateComparisonSamples samplePlateRunComparison(const PlateRunComparison& state,int cols,int rows) {
  PlateComparisonSamples out;
  if(!state.bounds)return out;
  cryo::app::PlatePhysicalProbe probe;probe.position=state.probe;probe.side.fill(state.side);
  const auto sample=[&](const auto& capture,auto& point,auto& section) {
    if(!capture || !capture->view)return;
    point=capture->view->probe(probe);
    section=extractPlatePhysicalSlice(*capture->view,*state.bounds,state.axis,state.plane,cols,rows,state.side);
  };
  sample(state.current,out.currentProbe,out.currentSection);
  sample(state.reference,out.referenceProbe,out.referenceSection);
  return out;
}

double platePhysicalSlicePosition(const PlateViewportState& state,
    const std::array<std::array<double, 3>, 2>& bounds) {
  const auto axis = static_cast<size_t>(axisOrigin(state.sliceAxis));
  const double lo = bounds[0][axis], hi = bounds[1][axis];
  if (!std::isfinite(lo) || !std::isfinite(hi) || !(hi > lo))
    return std::numeric_limits<double>::quiet_NaN();
  const auto p = state.physicalSlicePosition[axis];
  return p && std::isfinite(*p) ? std::clamp(*p, lo, hi) : lo + (hi - lo) * 0.5;
}

PlatePhysicalSliceData extractPlatePhysicalSlice(const cryo::app::PlateFieldView& field,
    const std::array<std::array<double, 3>, 2>& bounds, SliceAxis axis,
    double worldPosition, int cols, int rows, cryo::app::PlateProbeSide side) {
  PlatePhysicalSliceData out;
  if (cols <= 0 || rows <= 0 || !std::isfinite(worldPosition)) return out;
  for (size_t a = 0; a < 3; ++a)
    if (!std::isfinite(bounds[0][a]) || !std::isfinite(bounds[1][a]) ||
        !(bounds[1][a] > bounds[0][a])) return out;
  const SliceAxis colAxis = axis == SliceAxis::X ? SliceAxis::Y : SliceAxis::X;
  const SliceAxis rowAxis = axis == SliceAxis::Z ? SliceAxis::Y : SliceAxis::Z;
  const auto normal = static_cast<size_t>(axisOrigin(axis));
  const auto ca = static_cast<size_t>(axisOrigin(colAxis));
  const auto ra = static_cast<size_t>(axisOrigin(rowAxis));
  cryo::app::PlatePhysicalSection section;
  section.origin = bounds[0];
  section.origin[normal] = worldPosition;
  section.spanU[ca] = bounds[1][ca] - bounds[0][ca];
  section.spanV[ra] = bounds[1][ra] - bounds[0][ra];
  section.width = static_cast<size_t>(cols);
  section.height = static_cast<size_t>(rows);
  section.side[normal] = side;
  out.raster = field.section(section);
  if (out.raster.status != cryo::app::PlateRasterStatus::Complete) return out;
  auto& slice = out.slice;
  slice.axis = axis;
  slice.worldPos = worldPosition;
  slice.cols = cols; slice.rows = rows;
  slice.colAxis = colAxis; slice.rowAxis = rowAxis;
  slice.colSpacing = section.spanU[ca] / cols;
  slice.rowSpacing = section.spanV[ra] / rows;
  slice.colOrigin = bounds[0][ca] + 0.5 * slice.colSpacing;
  slice.rowOrigin = bounds[0][ra] + 0.5 * slice.rowSpacing;
  double lo = std::numeric_limits<double>::infinity(), hi = -lo;
  slice.values.reserve(out.raster.samples.size());
  for (const auto& sample : out.raster.samples) {
    const double t = sample.validity == cryo::app::PlateFieldValidity::Valid && sample.temperature
                         ? *sample.temperature : std::numeric_limits<double>::quiet_NaN();
    slice.values.push_back(static_cast<float>(t));
    if (std::isfinite(t)) { lo = std::min(lo, t); hi = std::max(hi, t); }
  }
  if (hi >= lo) slice.range = std::array<double, 2>{lo, hi};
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

// Frame render-key identity (moved out of plate_viewport.cpp's anonymous namespace so it is
// testable — P2 viz review MAJOR-1). Pointer members carry allocation identity; inputRevision
// carries CONTENT identity (a Load-face / Center-on-origin re-derive copy-assigns new vertices
// into the same bodies buffer, so bodies->data() alone is a stale key).
PlateViewportGeometry plateViewportThermalGeometry(PlateViewportGeometry geometry) {
  if(!geometry.station)return geometry;
  geometry.mesh=nullptr;geometry.meshOwner.reset();geometry.rawImport=nullptr;geometry.rawImportOwner.reset();
  geometry.bodies=nullptr;geometry.hiddenBodies=nullptr;geometry.sourceBodies=nullptr;geometry.sourceRects=nullptr;
  geometry.bounds.reset();geometry.ihs.reset();geometry.preparedGeometry.reset();geometry.preparationRevision.reset();return geometry;
}

std::vector<std::array<double,4>> preparedMeshSection(const cryo::AdaptivePlateField& field,SliceAxis axis,double plane) {
  std::vector<std::array<double,4>> rectangles;
  if(!std::isfinite(plane))return rectangles;
  const size_t normal=axis==SliceAxis::X?0:axis==SliceAxis::Y?1:2;
  const size_t col=normal==0?1:0,row=normal==2?1:2;
  for(const auto& cell:field.cells) {
    // One side at shared boundaries; include the outermost maximum for inspection.
    if(plane<cell.min[normal] || plane>cell.max[normal] ||
       (plane==cell.max[normal] && plane!=field.domainMax[normal]))continue;
    rectangles.push_back({cell.min[col],cell.min[row],cell.max[col],cell.max[row]});
  }
  return rectangles;
}
bool focusPlatePreparationDiagnostic(PlateViewportState& state,const cryo::app::PlatePreparationDiagnostic& diagnostic,
    const PlateViewportGeometry& geometry) {
  if(diagnostic.physicalRevision!=std::to_string(geometry.inputRevision))return false;
  state.adaptiveAuthoring=true;state.showPreparedMesh=true;state.diagnosticLocation=diagnostic.worldLocation;
  state.diagnosticNeedsFrame=diagnostic.worldLocation.has_value();
  static const std::vector<cryo::HeatSourceRect> noSources;
  static const std::vector<cryo::SourceBodySpec> noBodies;
  const auto& sources=geometry.sourceRects?*geometry.sourceRects:noSources;
  const auto& bodies=geometry.sourceBodies?*geometry.sourceBodies:noBodies;
  state.directEdit={};state.selectedBodyId.reset();state.selectedPort.reset();
  if(diagnostic.entityId) {
    const auto& id=*diagnostic.entityId;
    for(size_t i=0;i<sources.size();++i)if(id=="source:"+std::to_string(i)) {
      const int dir=static_cast<int>(sources[i].face.value_or(cryo::LoadFaceDir::NegZ));
      if(dir>5)break;
      state.directEdit.selected=ViewportEditSelection{false,i,0,dir};state.directEdit.load=sources[i];
      state.directEdit.identity=sources[i].label.value_or("");state.directEdit.revision=geometry.inputRevision;break;
    }
    for(size_t b=0;b<bodies.size();++b) {
      if(id==bodies[b].id)state.selectedBodyId=id;
      for(size_t r=0;r<bodies[b].regions.size();++r)if(id==bodies[b].regions[r].id || id==bodies[b].id+":"+bodies[b].regions[r].id) {
        state.directEdit={};state.directEdit.selected=ViewportEditSelection{true,r,b,5};
        state.directEdit.region=bodies[b].regions[r];state.directEdit.identity=bodies[b].regions[r].id;
        state.directEdit.bodyIdentity=bodies[b].id;state.directEdit.revision=geometry.inputRevision;
      }
    }
  }
  if(diagnostic.worldLocation)for(size_t axis=0;axis<3;++axis) {
    const double value=(*diagnostic.worldLocation)[axis];state.physicalSlicePosition[axis]=value;
    if(geometry.bounds)state.navigation.targetOffset[axis]=value-((*geometry.bounds)[0][axis]+(*geometry.bounds)[1][axis])*.5;
  }
  return true;
}

PlateCadGeometryKey makePlateCadGeometryKey(const PlateViewportGeometry& geometry) {
  PlateCadGeometryKey key;
  key.mesh = geometry.mesh;
  key.rawImport = geometry.rawImport;
  key.bodies = geometry.bodies && !geometry.bodies->empty() ? geometry.bodies->data() : nullptr;
  key.bodyCount = geometry.bodies ? geometry.bodies->size() : 0;
  key.importFrame = geometry.importFrame;
  key.bounds = geometry.bounds;
  if(geometry.ihs)key.ihs=std::array<double,5>{geometry.ihs->x,geometry.ihs->y,geometry.ihs->w,geometry.ihs->d,geometry.ihs->thicknessMm};
  if (geometry.hiddenBodies) key.hidden = *geometry.hiddenBodies;
  if (geometry.sourceBodies) {
    key.sourceBodies.reserve(geometry.sourceBodies->size());
    for (const auto& body : *geometry.sourceBodies)
      key.sourceBodies.push_back({{body.x, body.y, body.w, body.d, body.h}, body.component});
  }
  return key;
}

PlateSurfaceSceneKey makePlateSurfaceSceneKey(const cryo::PlateSimResult* result,
    std::uint64_t cadRevision, const PlateViewportState& state, int mode) {
  PlateSurfaceSceneKey key;
  key.mode = mode;
  key.result = mode == 4 ? nullptr : result;
  key.cadRevision = mode == 3 || mode == 4 ? cadRevision : 0;
  if (mode == 2 || mode == 3) key.cutoff = state.cutoff3d;
  if (mode == 5) { key.slice = state.sliceK; key.sliceAxis = state.sliceAxis; }
  return key;
}

PlateViewportRenderKey makePlateRenderKey(const cryo::PlateSimResult* result,
                                          const PlateViewportGeometry& geometry,
                                          std::size_t cadSurfaceCount,
                                          const PlateViewportState& state, int mode,
                                          int renderWidth, int renderHeight) {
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
  if (result && result->adaptive) {
    key.physicalSlicePosition = state.physicalSlicePosition;
    key.physicalSectionPixels = state.physicalSectionPixels;
    key.physicalProbeSide = state.physicalProbeSide;
  }
  key.sliceAxis = state.sliceAxis;
  key.cutoff3d = state.cutoff3d;
  key.camAz = state.camAz;
  key.camEl = state.camEl;
  key.hfAz = state.hfAz;
  key.hfEl = state.hfEl;
  if (mode >= 2) {
    key.navigation = mode == 5 ? state.hfNavigation : state.navigation;
    key.renderWidth = renderWidth;
    key.renderHeight = renderHeight;
  }
  key.hidden = geometry.hiddenBodies ? *geometry.hiddenBodies : kNoHidden;
  return key;
}

}  // namespace cryostudio::ui
