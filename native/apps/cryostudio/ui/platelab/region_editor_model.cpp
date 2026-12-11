#include "ui/platelab/region_editor_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/heat_region.hpp"
#include "cryo/plate/stl.hpp"  // E19 no-cap: meshBounds (which bound coarsened the preview)
#include "cryo/plate/voxelize.hpp"
#include "cryo/plate/adaptive_plate.hpp"
#include "faces.hpp"  // cryo_conduction's private findLoadedCellsOnFace (include dir: CMakeLists)
#include "ui/platelab/placement_preview.hpp"

namespace cryostudio::ui {
namespace {
// E19 no-cap: the placement preview is built on the UI thread, so it is bounded at these many
// cells (the design's own cap keys bind when lower). Not a run cap: the solve uses the design's
// voxel size.
constexpr std::int64_t kPreviewMaxTotalCells = 10'000'000;
constexpr std::int64_t kPreviewMaxSolidCells = 5'000'000;
using Vec3 = std::array<double, 3>;
double bounded(double v, double hi) { return std::clamp(v, 0.0, std::max(0.0, hi)); }
Vec3 extent(const cryo::SourceBodySpec& b) { return {b.w, b.d, b.h}; }
cryo::HeatRegionSpec clampRegion(cryo::HeatRegionSpec r, const cryo::SourceBodySpec& b) {
  const Vec3 lim = extent(b);
  double* pos[] = {&r.x, &r.y, &r.z};
  double* size[] = {&r.w, &r.d, &r.h};
  for (int a = 0; a < 3; ++a) {
    // Exact positive extents are resolved by the solver grid.
    *size[a] = std::min(*size[a], std::max(0.0, lim[a]));
    *pos[a] = bounded(*pos[a], lim[a] - *size[a]);
  }
  return r;
}
std::string uniqueCopy(const std::vector<cryo::HeatRegionSpec>& regions, const std::string& id) {
  const std::string base = id + " copy";
  std::string candidate = base;
  for (int n = 2; std::any_of(regions.begin(), regions.end(), [&](const auto& r) {
         return r.id == candidate;
       }); ++n) candidate = base + " " + std::to_string(n);
  return candidate;
}
bool sameValue(double a, double b) { return a == b || (std::isnan(a) && std::isnan(b)); }
constexpr const char* kPlanRefusal =
    "Load not placed: the solve refuses a rectangle that overlaps the IHS slab edge or a source "
    "body footprint in plan view. Move or resize it.";
}  // namespace

void selectPlacementTool(RegionEditorState& editor, PlacementTool tool) {
  editor.tool = tool;
  editor.dragStart.reset();
  editor.dragMoved = false;
  editor.message.clear();
}

bool placementEscapeCancels(bool escapePressed, bool viewportFocusedOrHovered,
                            bool textInputActive) {
  return escapePressed && viewportFocusedOrHovered && !textInputActive;
}

void clampPlacementFields(RegionEditorState& editor) {
  if (!std::isfinite(editor.power) || editor.power < 0) editor.power = 0;
  // Invalid drafts recover to defaults; valid submillimetre values remain exact.
  if (!std::isfinite(editor.widthMm) || editor.widthMm <= 0) editor.widthMm = 5;
  if (!std::isfinite(editor.heightMm) || editor.heightMm <= 0) editor.heightMm = 5;
  if (!std::isfinite(editor.thicknessMm) || editor.thicknessMm <= 0) editor.thicknessMm = 1;
}

OrbitDrag placementOrbitDrag(bool viewCanOrbit, bool armed, bool leftDragging,
                             bool rightDragging) {
  if (!viewCanOrbit) return OrbitDrag::None;
  if (rightDragging) return OrbitDrag::Right;
  return !armed && leftDragging ? OrbitDrag::Left : OrbitDrag::None;
}

const char* placementClickRefusal(PlacementTool tool, const CadRayHit& hit,
                                  const Pick3dOwner& owner) {
  if (!hit.hit || hit.dir < 0) return "Choose an axis-aligned face.";
  if (tool == PlacementTool::Region && owner.kind != PickOwnerKind::SourceBody)
    return "Place regions on a source body. Tag an imported component as a body first.";
  if (tool == PlacementTool::Load && owner.kind == PickOwnerKind::SourceBody)
    return "Use Place region to put heat inside a source body.";
  return nullptr;
}

PlacementGesture placementGesture(const CadRayHit& start, const CadRayHit& end,
    const Pick3dOwner& startOwner, const Pick3dOwner& endOwner,
    double defaultWidthMm, double defaultHeightMm, bool screenDragged) {
  PlacementGesture out;
  if (!start.hit || !end.hit || start.dir < 0 || end.dir != start.dir ||
      startOwner.kind != endOwner.kind || startOwner.index != endOwner.index ||
      std::abs(start.point[start.dir/2] - end.point[start.dir/2]) > 1e-8) return out;
  out.valid = true; out.point = start.point;
  out.widthMm = defaultWidthMm; out.heightMm = defaultHeightMm;
  const auto axes = loadFaceInPlaneAxes(start.dir);
  const double du = std::abs(end.point[axes[0]] - start.point[axes[0]]) * 1000;
  const double dv = std::abs(end.point[axes[1]] - start.point[axes[1]]) * 1000;
  if (screenDragged) {
    out.dragged = true;
    out.widthMm = du > 0 ? du : defaultWidthMm;
    out.heightMm = dv > 0 ? dv : defaultHeightMm;
    for (const int a : axes) out.point[a] = (start.point[a] + end.point[a]) * 0.5;
  }
  return out;
}

std::array<Vec3,2> loadGestureProbePoints(const PlacementGesture& gesture,
    const CadRayHit& start, const CadRayHit& end, const cryo::HeatSourceRect& load,
    const Vec3& datum, double voxelSize) {
  std::array<Vec3,2> points{start.point,end.point};
  if (!gesture.dragged) return points;
  const auto axes=loadFaceInPlaneAxes(start.dir);
  const std::array<double,2> pos{load.x,load.y},size{load.w,load.d};
  for (int a=0;a<2;++a) {
    const double epsilon=std::min(voxelSize*0.0001,size[a]*0.25);
    const double low=datum[axes[a]]+pos[a]+epsilon;
    const double high=datum[axes[a]]+pos[a]+size[a]-epsilon;
    for (auto& point:points) point[axes[a]]=std::clamp(point[axes[a]],low,high);
  }
  // Keep each CAD hit's normal coordinate: a recessed/occluded surface still fails the
  // first-solid agreement check with exact in-plane authoring coordinates.
  return points;
}

std::vector<std::size_t> plateFaceSourceIndices(const std::vector<cryo::HeatSourceRect>& sources,int face,
    const std::optional<std::array<std::array<double,3>,2>>& bounds,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  std::vector<std::size_t> indices;
  if(face<0 || face>5)return indices;
  for(std::size_t i=0;i<sources.size();++i)
    if(static_cast<int>(sources[i].face.value_or(cryo::LoadFaceDir::NegZ))==face) {
      if(bounds && ihs) {
        const auto attachment=cryo::plate::describePlateSourceAttachment(sources[i],(*bounds)[0],(*bounds)[1],ihs);
        if(attachment && attachment->surfaceId!="plate")continue;
      }
      indices.push_back(i);
    }
  return indices;
}
std::set<int> plateFaceSourceSelection(const std::set<int>& selected,
    const std::vector<cryo::HeatSourceRect>& sources,int face) {
  std::set<int> visible;
  for(const auto i:plateFaceSourceIndices(sources,face))if(selected.contains(static_cast<int>(i)))visible.insert(static_cast<int>(i));
  return visible;
}

std::set<int> planarSourceSelection(const std::set<int>& selected,
                                    const std::vector<cryo::HeatSourceRect>& sources) {
  std::set<int> out;
  for (const int index : selected) if (index >= 0 && static_cast<std::size_t>(index) < sources.size()) {
    const auto& source = sources[static_cast<std::size_t>(index)];
    if (!source.face || static_cast<int>(*source.face) >= 4) out.insert(index);
  }
  return out;
}

cryo::HeatRegionSpec withRegionGeom(cryo::HeatRegionSpec r, RegionGeomField field,
                                    double valueMm, const cryo::SourceBodySpec& body) {
  if (!std::isfinite(valueMm)) return r;
  const int f = static_cast<int>(field), a = f % 3;
  if (f < 0 || f > 5) return r;
  double* pos[] = {&r.x, &r.y, &r.z};
  double* size[] = {&r.w, &r.d, &r.h};
  const double lim = extent(body)[a];
  const double v = valueMm * 0.001;
  if (f < 3) *pos[a] = bounded(v, lim - *size[a]);
  else if (v > 0 && std::isfinite(lim) && lim - *pos[a] > 0)
    *size[a] = std::min(v, lim - *pos[a]);
  return r;
}

cryo::HeatRegionSpec regionFromPick(const cryo::SourceBodySpec& body, int dir,
                                    const Vec3& point, const Vec3& datum,
                                    double widthMm, double heightMm, double thicknessMm,
                                    double power) {
  cryo::HeatRegionSpec r;
  if (dir < 0 || dir > 5 || !std::isfinite(widthMm) || widthMm <= 0 ||
      !std::isfinite(heightMm) || heightMm <= 0 ||
      !std::isfinite(thicknessMm) || thicknessMm <= 0) return r;
  const auto axes = loadFaceInPlaneAxes(dir);
  const int normal = dir / 2;
  const Vec3 center{point[0] - datum[0] - body.x, point[1] - datum[1] - body.y,
                    datum[2] - point[2]};
  Vec3 size{};
  size[axes[0]] = widthMm * 0.001;
  size[axes[1]] = heightMm * 0.001;
  size[normal] = thicknessMm * 0.001;
  Vec3 pos{};
  for (int a = 0; a < 3; ++a) {
    pos[a] = center[a] - size[a] * 0.5;
  }
  const bool highLocal = normal == 2 ? dir % 2 == 0 : dir % 2 != 0;
  // Retain a stepped component's actual clicked depth, rather than jumping to its bbox face.
  pos[normal] = center[normal] - (highLocal ? size[normal] : 0.0);
  r = {"region", pos[0], pos[1], pos[2], size[0], size[1], size[2], power};
  return clampRegion(r, body);
}

cryo::HeatRegionSpec withRegionFace(cryo::HeatRegionSpec r, int oldDir, int newDir,
                                    const cryo::SourceBodySpec& body) {
  if (oldDir < 0 || oldDir > 5 || newDir < 0 || newDir > 5) return r;
  const auto oldAxes = loadFaceInPlaneAxes(oldDir), newAxes = loadFaceInPlaneAxes(newDir);
  const Vec3 pos{r.x, r.y, r.z}, size{r.w, r.d, r.h};
  Vec3 nextPos{}, nextSize{};
  for (int a = 0; a < 2; ++a) {
    nextPos[newAxes[a]] = pos[oldAxes[a]];
    nextSize[newAxes[a]] = size[oldAxes[a]];
  }
  const int normal = newDir / 2;
  nextSize[normal] = size[oldDir / 2];
  const bool highLocal = normal == 2 ? newDir % 2 == 0 : newDir % 2 != 0;
  nextPos[normal] = highLocal ? extent(body)[normal] - nextSize[normal] : 0.0;
  r.x = nextPos[0]; r.y = nextPos[1]; r.z = nextPos[2];
  r.w = nextSize[0]; r.d = nextSize[1]; r.h = nextSize[2];
  return clampRegion(r, body);
}

std::vector<cryo::HeatRegionSpec> withDuplicatedRegion(
    std::vector<cryo::HeatRegionSpec> regions, std::size_t index,
    const cryo::SourceBodySpec& body) {
  if (index >= regions.size()) return regions;
  auto r = regions[index];
  r.id = uniqueCopy(regions, r.id);
  const double tile = r.x + r.w + 0.002;
  if (tile + r.w <= body.w) r.x = tile;
  else {
    r.x = bounded(r.x + 0.002, body.w - r.w);
    r.y = bounded(r.y + 0.002, body.d - r.d);
  }
  regions.push_back(r);
  return regions;
}

cryo::HeatSourceRect loadFromPick(int dir, const Vec3& point, const Vec3& datum,
                                 double widthMm, double heightMm, double power) {
  cryo::HeatSourceRect r;
  if (dir < 0 || dir > 5 || !std::isfinite(widthMm) || widthMm <= 0 ||
      !std::isfinite(heightMm) || heightMm <= 0) return r;
  const auto axes = loadFaceInPlaneAxes(dir);
  r.w = widthMm * 0.001;
  r.d = heightMm * 0.001;
  r.x = point[axes[0]] - datum[axes[0]] - r.w * 0.5;
  r.y = point[axes[1]] - datum[axes[1]] - r.d * 0.5;
  r.power = power;
  r.face = static_cast<cryo::LoadFaceDir>(std::clamp(dir, 0, 5));
  return r;
}

std::vector<cryo::HeatSourceRect> withSourceFace(std::vector<cryo::HeatSourceRect> sources,
                                                 std::size_t index, int face,
                                                 const Vec3& plateExtent) {
  if (index >= sources.size() || face < 0 || face > 5) return sources;
  cryo::HeatSourceRect& s = sources[index];
  const int oldFace = static_cast<int>(s.face.value_or(cryo::LoadFaceDir::NegZ));
  s.face = face == 4 ? std::nullopt
                     : std::optional<cryo::LoadFaceDir>(static_cast<cryo::LoadFaceDir>(face));
  const auto oldAxes = loadFaceInPlaneAxes(oldFace), newAxes = loadFaceInPlaneAxes(face);
  if (oldAxes == newAxes) return sources;  // same face pair: x/y already mean the same axes
  // A slot whose world axis the old face also spans keeps that axis' value; the remaining slot
  // takes the axis the old face dropped (so -z -> +x moves y to u and x to v).
  const std::array<double, 2> pos{s.x, s.y}, size{s.w, s.d};
  const int dropped = oldAxes[0] == newAxes[0] || oldAxes[0] == newAxes[1] ? 1 : 0;
  std::array<double, 2> nextPos{}, nextSize{};
  for (int a = 0; a < 2; ++a) {
    const int from = newAxes[a] == oldAxes[0] ? 0 : newAxes[a] == oldAxes[1] ? 1 : dropped;
    nextPos[a] = pos[from];
    nextSize[a] = size[from];
  }
  s.x = nextPos[0]; s.y = nextPos[1]; s.w = nextSize[0]; s.d = nextSize[1];
  const double faceW = plateExtent[newAxes[0]], faceD = plateExtent[newAxes[1]];
  const int i = static_cast<int>(index);
  for (const cryo::app::GeomField f : {cryo::app::GeomField::X, cryo::app::GeomField::Y,
                                       cryo::app::GeomField::W, cryo::app::GeomField::D}) {
    const cryo::HeatSourceRect& c = sources[index];
    const double v = f == cryo::app::GeomField::X ? c.x : f == cryo::app::GeomField::Y ? c.y
                   : f == cryo::app::GeomField::W ? c.w : c.d;
    if (auto next = cryo::app::withTypedGeom(sources, i, f, cryo::app::toMm(v), faceW, faceD))
      sources = std::move(*next);
  }
  return sources;
}

const char* faceLoadWettingNote() {
  return "Loaded faces lose coolant contact. The solve reports the wetted-area delta.";
}

PlacementCheck checkLoadPlacement(const cryo::VoxelGridInfo& grid,
                                   const std::vector<std::uint8_t>& solid,
                                   const Vec3& datum, const Vec3& pickedPoint,
                                   const cryo::HeatSourceRect& load,
                                   const std::vector<std::int32_t>* cellOwner) {
  PlacementCheck out;
  const int dir = static_cast<int>(load.face.value_or(cryo::LoadFaceDir::NegZ));
  if (!(grid.dx > 0) || grid.nx <= 0 || grid.ny <= 0 || grid.nz <= 0 ||
      solid.size() != static_cast<std::size_t>(grid.nx) * grid.ny * grid.nz) {
    out.reason = "Placement needs a valid voxel preview at the current voxel size.";
    return out;
  }
  const auto axes = loadFaceInPlaneAxes(dir);
  const cryo::conduction::LoadRect rect{
      load.x + datum[axes[0]] - grid.origin[axes[0]],
      load.y + datum[axes[1]] - grid.origin[axes[1]], load.w, load.d};
  const cryo::conduction::GridView view{grid.nx, grid.ny, grid.nz, grid.dx, &solid};
  out.chargedCells = cryo::conduction::findLoadedCellsOnFace(view, rect, dir);
  Vec3 inside = pickedPoint;
  inside[dir / 2] += (dir % 2 == 0 ? 1.0 : -1.0) * grid.dx * 0.0001;
  const std::array<int, 3> dims{grid.nx, grid.ny, grid.nz};
  std::array<int, 3> cell{};
  bool inGrid = true;
  for (int a = 0; a < 3; ++a) {
    cell[a] = static_cast<int>(std::floor((inside[a] - grid.origin[a]) / grid.dx));
    inGrid = inGrid && cell[a] >= 0 && cell[a] < dims[a];
  }
  if (inGrid) out.pickedCell = cell[0] + static_cast<std::int64_t>(grid.nx) *
                                           (cell[1] + static_cast<std::int64_t>(grid.ny) * cell[2]);
  out.ok = out.pickedCell >= 0 && std::find(out.chargedCells.begin(), out.chargedCells.end(),
                                          out.pickedCell) != out.chargedCells.end();
  if (!out.ok) {
    out.reason = "Load not placed: this surface is behind an overhang or is unresolved at the "
                 "current voxel size. The engine would charge a different surface. Choose an "
                 "outer face or a finer voxel size.";
    return out;
  }
  // The picked column agrees; the rest of the rectangle must too. A column whose first solid
  // cell belongs to another owner (a die under the plate, a component on top, the IHS slab)
  // would put watts on that body or refuse the solve. A deeper plate skyline is the plate's own
  // face (LOAD_FACE_NON_PLANAR) and stays legal.
  if (cellOwner && cellOwner->size() == solid.size()) {
    const std::int32_t picked = (*cellOwner)[static_cast<std::size_t>(out.pickedCell)];
    out.ok = std::all_of(out.chargedCells.begin(), out.chargedCells.end(), [&](std::int64_t c) {
      return (*cellOwner)[static_cast<std::size_t>(c)] == picked;
    });
    if (!out.ok)
      out.reason = "Load not placed: part of the rectangle would land on a source body or the "
                   "IHS slab, not on the picked face. Keep the rectangle on one exposed face.";
  }
  return out;
}

std::optional<std::string> loadPlanRefusal(const cryo::HeatSourceRect& load,
    const std::vector<cryo::SourceBodySpec>& bodies, const std::optional<cryo::IhsBlockSpec>& ihs,
    std::int64_t nx, std::int64_t ny, double dx) {
  if (!(load.w > 0) || !(load.d > 0)) return std::nullopt;
  // Copied from simulate_prep.hpp (preparePlate): the IHS coverage loop has no isFaceLoad skip, so
  // the raw x/y/w/d of a +z or side rect is held to the slab footprint too.
  // testPlanGuardsAgainstRealEngine runs the real engine on the same designs.
  if (ihs) {
    const cryo::plate::SlabCoverage coverage =
        cryo::plate::rectSlabCoverage(load.x, load.y, load.w, load.d, *ihs);
    if (coverage == cryo::plate::SlabCoverage::Partial ||
        (coverage == cryo::plate::SlabCoverage::Inside &&
         !cryo::plate::ihsLandingContained(nx, ny, dx, load.x, load.y, load.w, load.d, *ihs)))
      return kPlanRefusal;
  }
  // Copied from simulate_prep.hpp: only an underside (-z) rect is tested against an ANALYTIC
  // body's footprint, and only a body that passes the spec check (a BAD_SOURCE_BODY is skipped).
  if (load.face && *load.face != cryo::LoadFaceDir::NegZ) return std::nullopt;
  for (const auto& b : bodies) {
    if (b.component) continue;  // a component is judged by its mask columns after rasterization
    const bool okBox = std::isfinite(b.x) && std::isfinite(b.y) && std::isfinite(b.w) &&
                       std::isfinite(b.d) && std::isfinite(b.h) && b.w > 0 && b.d > 0 && b.h > 0;
    if (b.id.empty() || !okBox || !std::isfinite(b.power) || b.power < 0) continue;
    const bool separate = load.x + load.w <= b.x || b.x + b.w <= load.x ||
                          load.y + load.d <= b.y || b.y + b.d <= load.y;
    if (!separate) return kPlanRefusal;
  }
  return std::nullopt;
}

PlacementCommit placementCommit(const RegionEditorState& editor, const CadRayHit& start,
    const CadRayHit& end, const Pick3dOwner& endOwner, bool releasedOverViewport,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources, const Vec3& datum,
    const std::vector<cryo::TriangleMesh>* components, const PlacementPreview* preview,
    bool canPlaceRegion, bool canPlaceLoad,
    const std::optional<std::array<std::array<double,3>,2>>& adaptiveBounds,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  PlacementCommit out;
  const auto gesture = placementGesture(start, end, editor.dragOwner, endOwner,
                                        editor.widthMm, editor.heightMm, editor.dragMoved);
  if (!releasedOverViewport || !gesture.valid) {
    out.message = "Placement cancelled: keep the drag on the same face.";
    return out;
  }
  if (editor.tool == PlacementTool::Region) {
    if (endOwner.index < 0 || static_cast<std::size_t>(endOwner.index) >= bodies.size()) {
      out.message = "Placement cancelled: that source body is no longer in the list.";
      return out;
    }
    const auto& body = bodies[static_cast<std::size_t>(endOwner.index)];
    out.region = regionFromPick(body, start.dir, gesture.point,
        sourceBodyRegionDatum(body, datum, components), gesture.widthMm, gesture.heightMm,
        editor.thicknessMm, editor.power);
    if (!cryo::plate::heatRegionGeometryValid(out.region)) {
      out.message = "Region not placed: dimensions and power must be finite and valid.";
      return out;
    }
    out.region.id.clear();  // applyHeatRegions' normalizeRegionIds assigns the next free id
    if (!canPlaceRegion) return {};  // no store to write to: claim nothing was added
    out.kind = PlacementCommit::Kind::Region;
    out.bodyIndex = static_cast<std::size_t>(endOwner.index);
    out.message = "Region added. Refine its dimensions and watts in the body list.";
    return out;
  }
  if (editor.tool != PlacementTool::Load) return out;
  auto load = loadFromPick(start.dir, gesture.point, datum, gesture.widthMm, gesture.heightMm,
                           editor.power);
  if(adaptiveBounds) {
    const auto attachment=cryo::plate::describePlateSourceAttachment(load,(*adaptiveBounds)[0],(*adaptiveBounds)[1],ihs);
    if(!attachment || !std::isfinite(load.power) || load.power<0 || !(load.w>0 && load.d>0)) {
      out.message="Load not placed: use finite positive dimensions and nonnegative power.";return out;
    }
    const auto axis=attachment->axis;
    const auto axes=loadFaceInPlaneAxes(start.dir);
    const double availableU=(*adaptiveBounds)[1][axes[0]]-(*adaptiveBounds)[0][axes[0]];
    const double availableV=(*adaptiveBounds)[1][axes[1]]-(*adaptiveBounds)[0][axes[1]];
    if(!std::isfinite(load.x) || !std::isfinite(load.y) || !std::isfinite(load.w) || !std::isfinite(load.d) ||
       load.x<0 || load.y<0 || load.x+load.w>availableU || load.y+load.d>availableV) {
      out.message="Load not placed: the rectangle must fit on its supported authored face.";return out;
    }
    if(std::abs(start.point[axis]-attachment->min[axis])>1e-9 || std::abs(end.point[axis]-attachment->min[axis])>1e-9) {
      out.message="Load not placed: this CAD surface is not the supported plate/IHS attachment plane.";return out;
    }
    if(!canPlaceLoad)return {};
    load.label=cryo::app::uniqueSourceLabel(sources,"face "+std::string(cryo::toString(*load.face))+" load");
    out.load=std::move(load);out.kind=PlacementCommit::Kind::Load;
    out.message="Physical load added. Prepare Adaptive to assess its assignment and resolution.";return out;
  }
  if (!preview || !preview->ok) {
    out.message = preview ? preview->error
                          : "Placement needs a valid voxel preview at the current voxel size.";
    return out;
  }
  const auto& grid = preview->grid;
  if (const auto refusal = loadPlanRefusal(load, bodies, preview->ihs, grid.nx, grid.ny, grid.dx)) {
    out.message = *refusal;
    return out;
  }
  for (const auto& probe : loadGestureProbePoints(gesture, start, end, load, datum, grid.dx)) {
    const auto check = checkLoadPlacement(grid, grid.solid, datum, probe, load,
                                          &preview->cellOwner);
    if (!check.ok) {
      out.message = check.reason;
      return out;
    }
  }
  if (!canPlaceLoad) return {};  // no store to write to: claim nothing was added
  load.label = cryo::app::uniqueSourceLabel(
      sources, "face " + std::string(cryo::toString(*load.face)) + " load");
  out.load = std::move(load);
  out.kind = PlacementCommit::Kind::Load;
  out.message = "Load added. The placement rows will report its realized area.";
  return out;
}

std::string regionAdvisory(const cryo::SourceBodySpec& body, double voxelSize,
                           const std::vector<std::int64_t>* regionCells, bool adaptive) {
  if (body.regions.empty()) return {};
  std::string out;
  const auto add = [&](const char* s) { if (!out.empty()) out += " "; out += s; };
  double power = 0;
  bool thin = false, outside = false, overlap = false;
  for (std::size_t i = 0; i < body.regions.size(); ++i) {
    const auto& r = body.regions[i];
    // the engine's claimed sum skips invalid ones
    if (cryo::plate::heatRegionGeometryValid(r)) power += r.power;
    thin |= std::min({r.w, r.d, r.h}) < voxelSize;
    outside |= r.x < 0 || r.y < 0 || r.z < 0 || r.x + r.w > body.w ||
               r.y + r.d > body.d || r.z + r.h > body.h;
    for (std::size_t j = 0; j < i; ++j) {
      const auto& q = body.regions[j];
      overlap |= r.x < q.x + q.w && q.x < r.x + r.w && r.y < q.y + q.d &&
                 q.y < r.y + r.d && r.z < q.z + q.h && q.z < r.z + r.h;
    }
  }
  // A component's bbox can contain empty space (an L, a ring); only its voxel outline tells.
  const bool missesOutline = body.component && regionCells &&
      regionCells->size() == body.regions.size() &&
      std::any_of(regionCells->begin(), regionCells->end(), [](std::int64_t n) { return n == 0; });
  if (power > body.power + cryo::plate::kRegionPowerSlack)
    add("Region power exceeds body power; the solve will refuse this body.");
  if (outside) add("A region extends outside the body; only resolved body cells can receive heat.");
  if (!adaptive && missesOutline)
    add("A region selects no cell of the component's voxel outline; the solve drops its watts.");
  if (overlap) add(adaptive?"Regions overlap; prepare the physical assignments before solving.":"Regions overlap; shared voxel cells will cause the solve to refuse.");
  if (!adaptive && thin) add("A region is thinner than one voxel and may receive no cells. Use the voxel-size offer.");
  if(adaptive)add("Prepare Adaptive to assess physical region containment and resolution.");
  add("Region watts partition body power; the remaining watts heat the rest of the body.");
  return out;
}

const char* placementToolHint(PlacementTool tool) {
  if (tool == PlacementTool::Measure) return "Click two surface points to measure their distance.";
  if (tool == PlacementTool::Region)
    return "Drag an axis-aligned body face to place a hot spot. Right-drag rotates. Escape cancels.";
  if (tool == PlacementTool::Load)
    return "Drag an outer plate face to place a load. Loaded faces lose coolant contact; the solve "
           "reports the wetted-area delta. Right-drag rotates. Escape cancels.";
  if (tool == PlacementTool::Inlet)
    return "Click a plate face over a channel to place the inlet; drag to size its footprint. The "
           "box reaches into the cavity below. Right-drag rotates. Escape cancels.";
  if (tool == PlacementTool::Outlet)
    return "Click a plate face over a channel to place the outlet; drag to size its footprint. The "
           "box reaches into the cavity below. Right-drag rotates. Escape cancels.";
  return "Drag to rotate. Choose Place region, Place load, Place inlet or Place outlet to author "
         "on a face.";
}

Vec3 sourceBodyRegionDatum(const cryo::SourceBodySpec& body, Vec3 datum,
                           const std::vector<cryo::TriangleMesh>* components) {
  if (body.component && components && *body.component >= 0 &&
      static_cast<std::size_t>(*body.component) < components->size()) {
    const auto& positions = (*components)[static_cast<std::size_t>(*body.component)].positions;
    if (positions.size() >= 3) {
      datum[2] = positions[2];
      for (std::size_t i = 5; i < positions.size(); i += 3)
        datum[2] = std::max(datum[2], static_cast<double>(positions[i]));
    }
  }
  return datum;
}

int nearestRegionFace(const cryo::HeatRegionSpec& r, const cryo::SourceBodySpec& b) {
  const std::array<double, 6> distance{r.x, b.w-r.x-r.w, r.y, b.d-r.y-r.d,
                                      b.h-r.z-r.h, r.z};
  int best = 5;
  for (int dir = 0; dir < 6; ++dir) if (distance[dir] < distance[best]) best = dir;
  return best;
}

PlacementPreview buildPlacementPreview(const cryo::TriangleMesh& plateMesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  PlacementPreview preview;
  const std::int64_t previewTotal =
      std::min(maxTotalCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS), kPreviewMaxTotalCells);
  const std::int64_t previewSolid =
      std::min(maxSolidCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS), kPreviewMaxSolidCells);
  static_cast<cryo::plate::VoxelizeOutcome&>(preview) =
      cryo::plate::voxelize(plateMesh, voxelSize, previewTotal, previewSolid);
  // A voxel size that trips the solve's cell caps must not take authoring down with it (every
  // load tint vanished and every drag was refused "Too many solid voxels"). Retry coarser, a fixed
  // ladder of sizes so the result is deterministic, and remember what was asked for.
  const auto capRefusal = [](const cryo::plate::VoxelizeOutcome& o) {
    return !o.ok && std::any_of(o.warnings.begin(), o.warnings.end(), [](const auto& w) {
      return w.code == "TOO_MANY_SOLID_CELLS" || w.code == "GRID_TOO_LARGE";
    });
  };
  // E19 no-cap: was it the design's own cap (the solve refuses too) or only the preview bound?
  bool solveCapTripped = false;
  if (capRefusal(preview)) {
    for (const cryo::SimWarning& w : preview.warnings) {
      if (w.code == "GRID_TOO_LARGE") {
        const cryo::plate::MeshBounds bb = cryo::plate::meshBounds(plateMesh);
        const cryo::plate::VoxelGridEstimate e = cryo::plate::voxelGridEstimate(
            {bb.max[0] - bb.min[0], bb.max[1] - bb.min[1], bb.max[2] - bb.min[2]}, voxelSize);
        solveCapTripped = e.total > maxTotalCells.value_or(cryo::plate::MAX_STRUCTURAL_CELLS);
      } else if (w.code == "TOO_MANY_SOLID_CELLS") {
        solveCapTripped = maxSolidCells.has_value() && *maxSolidCells <= kPreviewMaxSolidCells;
      }
    }
  }
  double usedSize = voxelSize;
  for (int step = 0; step < 16 && capRefusal(preview) && std::isfinite(voxelSize) &&
                     voxelSize > 0; ++step) {
    usedSize *= 1.5;
    static_cast<cryo::plate::VoxelizeOutcome&>(preview) =
        cryo::plate::voxelize(plateMesh, usedSize, previewTotal, previewSolid);
    if (preview.ok) {
      preview.requestedVoxelSize = voxelSize;
      preview.previewBoundOnly = !solveCapTripped;
    }
  }
  if (!preview.ok) return preview;
  const auto refuse = [&](const char* reason) {
    preview.ok = false;
    preview.error = reason;
  };
  // Legacy slab/box augmentation converts footprint coordinates to integer cell indices.
  // Reject finite-but-unrepresentable inputs before those casts, even in a mixed CAD/box list.
  const auto safeFootprint = [&](double x, double y, double w, double d) {
    if (!std::isfinite(w) || !std::isfinite(d) || w <= 0 || d <= 0) return false;
    for (double coordinate : {x, y, x + w, y + d}) {
      const double cell = coordinate / preview.grid.dx;
      if (!std::isfinite(cell) || std::abs(cell) > cryo::plate::MAX_STRUCTURAL_CELLS)
        return false;
    }
    return true;
  };
  // Match voxelize.cpp's total-cell cap and ceil(extent / dx) layer counts before allocating.
  // Every engine augmentation also enforces these caps; the preview keeps its own explanation.
  const std::int64_t cap = previewTotal;
  const std::int64_t columns = static_cast<std::int64_t>(preview.grid.nx) * preview.grid.ny;
  const double allowedLayers = static_cast<double>(cap / columns - preview.grid.nz);
  const auto withinSolidCap = [&]() {
    preview.solidCount = static_cast<std::int64_t>(
        std::count(preview.grid.solid.begin(), preview.grid.solid.end(), std::uint8_t{1}));
    if (preview.solidCount > previewSolid)
      refuse("Placement preview exceeds the solid-cell cap after augmentation.");
  };
  if (ihs) {
    if (!bodies.empty()) {
      refuse("Placement preview cannot combine an IHS slab and source bodies; the solve refuses this composition.");
      return preview;
    }
    if (!safeFootprint(ihs->x, ihs->y, ihs->w, ihs->d) ||
        !std::isfinite(ihs->thicknessMm) || ihs->thicknessMm <= 0) {
      refuse("Placement preview needs finite, positive IHS dimensions within the supported grid range.");
      return preview;
    }
    // copied from voxelize.cpp augmentGridForIhs: addedLayers = max(1, ceil(t / dx))
    const double layers = std::max(1.0, std::ceil(ihs->thicknessMm * 0.001 / preview.grid.dx));
    if (!std::isfinite(layers) || layers > allowedLayers) {
      refuse("Placement preview exceeds the total-cell cap after IHS augmentation.");
      return preview;
    }
    auto slab = cryo::plate::augmentGridForIhs(preview.grid, *ihs, previewTotal, previewSolid);
    if (slab.capExceeded) {
      refuse("Placement preview exceeds the cell caps after IHS augmentation.");
      return preview;
    }
    preview.grid = std::move(slab.grid);
    preview.addedLayers = slab.addedLayers;
    preview.ihs = *ihs;
    // Every solid cell in the added bottom layers is the slab's.
    const std::size_t slabCells = static_cast<std::size_t>(columns * slab.addedLayers);
    preview.cellOwner.assign(preview.grid.solid.size(), 0);
    for (std::size_t c = 0; c < slabCells && c < preview.grid.solid.size(); ++c)
      if (preview.grid.solid[c] != 0) preview.cellOwner[c] = 1;
    withinSolidCap();
    return preview;
  }
  if (bodies.empty()) return preview;
  std::vector<const cryo::SourceBodySpec*> bodyRefs;
  for (const auto& body : bodies) {
    // Tagged components are governed by their resolved mesh, not stale analytic box fields.
    if (!body.component && (!safeFootprint(body.x, body.y, body.w, body.d) ||
                           !std::isfinite(body.h) || body.h <= 0)) {
      refuse("Placement preview needs finite, positive source-body dimensions within the supported grid range.");
      return preview;
    }
    bodyRefs.push_back(&body);
  }
  // Explain the analytic-body bound before calling the engine's allocation preflight.
  // The component arm performs the same bounded preflight, including mixed box bodies.
  if (std::none_of(bodies.begin(), bodies.end(), [](const auto& b) { return b.component.has_value(); })) {
    for (const auto& body : bodies) {
      // copied from voxelize.cpp augmentGridForBodies: layers = max(1, ceil(h / dx)) per body
      const double layers = std::max(1.0, std::ceil(body.h / preview.grid.dx));
      if (!std::isfinite(layers) || layers > allowedLayers) {
        preview.ok = false;
        preview.error = "Placement preview exceeds the total-cell cap after source-body augmentation.";
        return preview;
      }
    }
  }
  std::vector<std::optional<cryo::TriangleMesh>> resolved;
  if (components) {
    resolved.resize(components->size());
    for (const auto& body : bodies) if (body.component && *body.component >= 0 &&
        static_cast<std::size_t>(*body.component) < components->size() &&
        (!hiddenComponents || std::find(hiddenComponents->begin(), hiddenComponents->end(),
                                       *body.component) == hiddenComponents->end()))
      resolved[static_cast<std::size_t>(*body.component)] =
          (*components)[static_cast<std::size_t>(*body.component)];
  }
  auto augmented = cryo::plate::augmentGridForBodies(preview.grid, bodyRefs, resolved,
                                                     previewTotal, previewSolid);
  if (augmented.capExceeded) {
    preview.ok = false;
    preview.error = "Placement preview exceeds the cell caps after source-body augmentation.";
    return preview;
  }
  preview.grid = std::move(augmented.grid);
  preview.addedLayers = augmented.addedLayers;
  preview.placements = std::move(augmented.placements);
  preview.cellOwner.assign(preview.grid.solid.size(), 0);
  for (std::size_t b = 0; b < preview.placements.size(); ++b)
    for (const std::int64_t c : preview.placements[b].cells)
      preview.cellOwner[static_cast<std::size_t>(c)] = 2 + static_cast<std::int32_t>(b);
  withinSolidCap();
  return preview;
}

std::string placementPreviewNote(const PlacementPreview* preview) {
  if (!preview) return {};
  const auto mm = [](double metres) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3g", metres * 1000.0);
    return std::string(buf);
  };
  if (!preview->ok)
    return "Placement preview unavailable (" + preview->error +
           "); loads are drawn on the bounding box and cannot be checked against the surface.";
  if (preview->requestedVoxelSize && preview->previewBoundOnly)
    return "Preview shown at " + mm(preview->grid.dx) + " mm: the " +
           mm(*preview->requestedVoxelSize) +
           " mm voxel size is too fine to preview interactively. The solve uses " +
           mm(*preview->requestedVoxelSize) + " mm. Loads stay placeable.";
  if (preview->requestedVoxelSize)
    return "Preview shown at " + mm(preview->grid.dx) + " mm: the " +
           mm(*preview->requestedVoxelSize) +
           " mm voxel size exceeds a solve cell cap, so the solve will refuse until the voxel "
           "size or the caps change. Loads stay placeable.";
  return {};
}

std::vector<std::vector<std::int64_t>> previewRegionCellCounts(
    const PlacementPreview& preview, const std::vector<cryo::SourceBodySpec>& bodies) {
  std::vector<std::vector<std::int64_t>> out(bodies.size());
  // A coarsened preview is not the grid the solve would build: a thin region could read 0 cells
  // here and be called empty. No counts keeps the bbox-only advisory.
  if (!preview.ok || preview.requestedVoxelSize || preview.placements.size() != bodies.size())
    return out;
  const auto& g = preview.grid;
  for (std::size_t b = 0; b < bodies.size(); ++b) {
    const auto& body = bodies[b];
    const auto& placement = preview.placements[b];
    if (!body.component || body.regions.empty() ||
        placement.status != cryo::plate::BodyPlacement::Placed) continue;
    // The engine's own partition over the same cells and datum (simulate_prep.hpp).
    const auto part = cryo::plate::partitionBodyRegions(g.nx, g.ny, g.dx, preview.addedLayers,
                                                        body, placement.cells,
                                                        placement.regionDatum);
    // An overlap is a refusal, not a drop: the partition counts a shared cell for the first
    // region only, so a region wholly inside an earlier one would read 0 and be called empty.
    // No counts keeps every overlay and falls back to the bbox-only advisory, which already says
    // "Regions overlap".
    if (part.overlap) continue;
    out[b].resize(body.regions.size());
    for (std::size_t r = 0; r < body.regions.size(); ++r)
      out[b][r] = part.regionValid[r] != 0 ? part.regionCellCount[r] : -1;
  }
  return out;
}

std::vector<PlacementQuad> placementQuads(
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::TriangleMesh>* components,
    const cryo::plate::VoxelGrid* placementGrid, const std::vector<int>* hiddenComponents,
    const std::vector<std::vector<std::int64_t>>* regionCells,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  std::vector<PlacementQuad> out;
  const auto box = [&](const Vec3& lo, const Vec3& hi, std::size_t bi, std::size_t ri) {
    for (int dir = 0; dir < 6; ++dir) {
      const auto axes = loadFaceInPlaneAxes(dir);
      PlacementQuad q; q.region = true; q.bodyIndex = bi; q.regionIndex = ri; q.dir = dir;
      for (int corner = 0; corner < 4; ++corner) {
        q.points[corner] = lo;
        q.points[corner][dir / 2] = dir % 2 ? hi[dir / 2] : lo[dir / 2];
        q.points[corner][axes[0]] = (corner == 1 || corner == 2) ? hi[axes[0]] : lo[axes[0]];
        q.points[corner][axes[1]] = corner >= 2 ? hi[axes[1]] : lo[axes[1]];
      }
      out.push_back(q);
    }
  };
  for (std::size_t bi = 0; bi < bodies.size(); ++bi) {
    const auto& b = bodies[bi];
    if (b.component && (!components || *b.component < 0 ||
        static_cast<std::size_t>(*b.component) >= components->size() ||
        (*components)[static_cast<std::size_t>(*b.component)].positions.empty() ||
        (hiddenComponents && std::find(hiddenComponents->begin(), hiddenComponents->end(),
                                      *b.component) != hiddenComponents->end()))) continue;
    const auto datum = sourceBodyRegionDatum(b, bounds[0], components);
    const std::vector<std::int64_t>* cells =
        regionCells && bi < regionCells->size() && (*regionCells)[bi].size() == b.regions.size()
            ? &(*regionCells)[bi] : nullptr;
    for (std::size_t ri = 0; ri < b.regions.size(); ++ri) {
      if (cells && (*cells)[ri] == 0) continue;  // misses the outline: nothing is heated there
      const auto& r = b.regions[ri];
      const Vec3 lo{bounds[0][0] + b.x + r.x, bounds[0][1] + b.y + r.y,
                     datum[2] - r.z - r.h};
      const Vec3 hi{lo[0] + r.w, lo[1] + r.d, lo[2] + r.h};
      box(lo, hi, bi, ri);
    }
  }
  // The exact authored IHS is an analytic CAD attachment, not the rounded voxel
  // augmentation. The engine supplies the shared containment and normal anchor.
  const auto onIhs=[&](const cryo::HeatSourceRect& source){
    const auto attachment=cryo::plate::describePlateSourceAttachment(source,bounds[0],bounds[1],ihs);
    return attachment && attachment->surfaceId=="ihs";
  };
  if(ihs)for(std::size_t si=0;si<sources.size();++si) {
    const auto attachment=cryo::plate::describePlateSourceAttachment(sources[si],bounds[0],bounds[1],ihs);
    if(!attachment || attachment->surfaceId!="ihs")continue;
    const int dir=attachment->axis*2+(attachment->direction>0?1:0);
    const auto axes=loadFaceInPlaneAxes(dir);PlacementQuad quad;quad.sourceIndex=si;quad.dir=dir;
    for(int corner=0;corner<4;++corner) {
      quad.points[corner]=attachment->min;
      if(corner==1 || corner==2)quad.points[corner][axes[0]]=attachment->max[axes[0]];
      if(corner>=2)quad.points[corner][axes[1]]=attachment->max[axes[1]];
    }
    out.push_back(quad);
  }
  // A face load follows the engine's skyline, including recessed and stepped faces. Its
  // realized voxel faces are the tint; drawing on the global bbox would invent contact area.
  // No realized grid (the preview was refused): still draw each face load on the plate's bounding
  // box so a placed load never vanishes; the rectangle is the authored one, not the skyline.
  for (std::size_t si = 0; si < sources.size(); ++si) if (!placementGrid && !onIhs(sources[si])) {
    const auto& r = sources[si];
    const int dir = static_cast<int>(r.face.value_or(cryo::LoadFaceDir::NegZ));
    if (dir < 0 || dir > 5) continue;
    const auto axes = loadFaceInPlaneAxes(dir);
    const Vec3 lo = bounds[0], hi = bounds[1];
    Vec3 base = lo;
    base[dir / 2] = dir % 2 ? hi[dir / 2] : lo[dir / 2];
    PlacementQuad q;
    q.outlineOnly = true; q.sourceIndex = si; q.dir = dir;
    for (int corner = 0; corner < 4; ++corner) {
      q.points[corner] = base;
      const double u = (corner == 1 || corner == 2) ? r.w : 0.0;
      const double v = corner >= 2 ? r.d : 0.0;
      q.points[corner][axes[0]] = lo[axes[0]] + r.x + u;
      q.points[corner][axes[1]] = lo[axes[1]] + r.y + v;
    }
    out.push_back(q);
  }
  for (std::size_t si = 0; si < sources.size(); ++si) if (placementGrid && !onIhs(sources[si])) {
    const auto& r = sources[si];
    const int dir = static_cast<int>(r.face.value_or(cryo::LoadFaceDir::NegZ));
    if (dir < 0 || dir > 5) continue;
    const auto axes = loadFaceInPlaneAxes(dir);
    const auto& g = *placementGrid;
    const cryo::conduction::GridView view{g.nx,g.ny,g.nz,g.dx,&g.solid};
    const cryo::conduction::LoadRect rect{
        r.x + bounds[0][axes[0]] - g.origin[axes[0]],
        r.y + bounds[0][axes[1]] - g.origin[axes[1]], r.w, r.d};
    std::optional<std::array<std::int64_t,3>> previous;
    for (const auto cell : cryo::conduction::findLoadedCellsOnFace(view,rect,dir)) {
      const std::array<std::int64_t,3> ijk{cell % g.nx, (cell / g.nx) % g.ny,
                                           cell / (static_cast<std::int64_t>(g.nx)*g.ny)};
      // Combine adjacent cells on the same realized plane into row strips. This preserves
      // every step/hole while bounding draw work by rows instead of the loaded face area.
      if (previous && (*previous)[dir/2] == ijk[dir/2] &&
          (*previous)[axes[1]] == ijk[axes[1]] && (*previous)[axes[0]]+1 == ijk[axes[0]]) {
        const double edge = g.origin[axes[0]] + (static_cast<double>(ijk[axes[0]])+1)*g.dx;
        out.back().points[1][axes[0]]=edge; out.back().points[2][axes[0]]=edge;
        previous=ijk;
        continue;
      }
      PlacementQuad q; q.sourceIndex = si; q.dir = dir;
      for (int c = 0; c < 4; ++c) {
        for (int a=0;a<3;++a) q.points[c][a]=g.origin[a]+static_cast<double>(ijk[a])*g.dx;
        if (dir%2) q.points[c][dir/2]+=g.dx;
        if (c==1 || c==2) q.points[c][axes[0]]+=g.dx;
        if (c>=2) q.points[c][axes[1]]+=g.dx;
      }
      out.push_back(q);
      previous=ijk;
    }
  }
  return out;
}

PlacementPreviewKey placementPreviewKey(const std::shared_ptr<const cryo::TriangleMesh>& owner,
    const cryo::TriangleMesh* mesh, double voxelSize,
    const std::vector<cryo::SourceBodySpec>& bodies, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  PlacementPreviewKey key;
  key.mesh = owner;
  key.meshPtr = mesh;
  key.voxelSize = voxelSize;
  key.maxTotalCells = maxTotalCells;
  key.maxSolidCells = maxSolidCells;
  if (ihs) key.ihs = std::array<double, 5>{ihs->x, ihs->y, ihs->w, ihs->d, ihs->thicknessMm};
  if (hiddenComponents) key.hidden = *hiddenComponents;
  key.bodies.reserve(bodies.size());
  for (const auto& b : bodies)
    key.bodies.push_back({b.component, {b.x, b.y, b.w, b.d, b.h}});
  return key;
}

bool samePlacementPreviewKey(const PlacementPreviewKey& a, const PlacementPreviewKey& b) {
  const auto sameArray = [](const auto& x, const auto& y) {
    return std::equal(x.begin(), x.end(), y.begin(), y.end(), sameValue);
  };
  // Two empty owners compare equal under owner_before, so the raw pointer the preview is built
  // from is compared as well: an owner-less producer still invalidates on a mesh change.
  if (a.meshPtr != b.meshPtr || a.mesh.owner_before(b.mesh) || b.mesh.owner_before(a.mesh))
    return false;
  if (!sameValue(a.voxelSize, b.voxelSize) || a.maxTotalCells != b.maxTotalCells ||
      a.maxSolidCells != b.maxSolidCells || a.ihs.has_value() != b.ihs.has_value() ||
      (a.ihs && !sameArray(*a.ihs, *b.ihs)) || a.hidden != b.hidden ||
      a.bodies.size() != b.bodies.size())
    return false;
  for (std::size_t i = 0; i < a.bodies.size(); ++i) {
    const auto& p = a.bodies[i];
    const auto& q = b.bodies[i];
    if (p.component != q.component || !sameArray(p.box, q.box))
      return false;
  }
  return true;
}

PlacementPreviewInputs makePlacementPreviewInputs(
    const std::weak_ptr<const cryo::TriangleMesh>& owner, const cryo::TriangleMesh* mesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  PlacementPreviewInputs in;
  in.mesh = mesh;
  in.voxelSize = voxelSize;
  in.bodies = &bodies;
  in.components = components;
  in.hiddenComponents = hiddenComponents;
  in.maxTotalCells = maxTotalCells;
  in.maxSolidCells = maxSolidCells;
  in.ihs = ihs;
  in.meshOwner = owner;
  return in;
}

const PlacementPreview* currentPlacementPreview(const PlacementPreviewCache& cache,
                                                const PlacementPreviewInputs& in) {
  if (!in.mesh || !cache.grid) return nullptr;
  const auto& key = cache.key;
  if (key.meshPtr != in.mesh || key.mesh.owner_before(in.meshOwner) ||
      in.meshOwner.owner_before(key.mesh) || !sameValue(key.voxelSize, in.voxelSize) ||
      key.maxTotalCells != in.maxTotalCells || key.maxSolidCells != in.maxSolidCells ||
      key.ihs.has_value() != in.ihs.has_value()) return nullptr;
  if (in.ihs) {
    const auto& slab = *in.ihs;
    const std::array<double, 5> dimensions{slab.x, slab.y, slab.w, slab.d, slab.thicknessMm};
    if (!std::equal(dimensions.begin(), dimensions.end(), key.ihs->begin(), sameValue)) return nullptr;
  }
  if (in.hiddenComponents ? key.hidden != *in.hiddenComponents : !key.hidden.empty()) return nullptr;
  const auto bodyCount = in.bodies ? in.bodies->size() : 0;
  if (bodyCount != key.bodies.size()) return nullptr;
  for (std::size_t i = 0; i < bodyCount; ++i) {
    const auto& body = (*in.bodies)[i];
    const auto& stored = key.bodies[i];
    const std::array<double, 5> dimensions{body.x, body.y, body.w, body.d, body.h};
    if (stored.component != body.component ||
        !std::equal(dimensions.begin(), dimensions.end(), stored.box.begin(), sameValue)) return nullptr;
  }
  return cache.grid.get();
}

const PlacementPreview* ensurePlacementPreview(PlacementPreviewCache& cache,
                                               const PlacementPreviewInputs& in) {
  if (!in.mesh) return nullptr;
  if (const PlacementPreview* current = currentPlacementPreview(cache, in)) return current;
  cache.grid = std::make_shared<PlacementPreview>(buildPlacementPreview(
      *in.mesh, in.voxelSize, *in.bodies, in.components, in.hiddenComponents, in.maxTotalCells,
      in.maxSolidCells, in.ihs));
  cache.key = placementPreviewKey(in.meshOwner.lock(), in.mesh, in.voxelSize, *in.bodies,
      in.hiddenComponents, in.maxTotalCells, in.maxSolidCells, in.ihs);
  ++cache.builds;
  // Tints and region counts follow the new grid even when the input revision did not move.
  cache.quadRevision.reset();
  cache.regionCellsRevision.reset();
  return cache.grid.get();
}

void refreshRegionCellCounts(PlacementPreviewCache& cache, const PlacementPreviewInputs& in,
                             std::uint64_t inputRevision) {
  const std::vector<cryo::SourceBodySpec> none;
  const std::vector<cryo::SourceBodySpec>& bodies = in.bodies ? *in.bodies : none;
  if (std::any_of(bodies.begin(), bodies.end(),
                  [](const auto& b) { return b.component && !b.regions.empty(); }))
    ensurePlacementPreview(cache, in);
  if (cache.regionCellsRevision == inputRevision) return;
  const PlacementPreview* preview = currentPlacementPreview(cache, in);
  cache.regionCells = preview ? previewRegionCellCounts(*preview, bodies)
                              : std::vector<std::vector<std::int64_t>>{};
  cache.regionCellsRevision = inputRevision;
  cache.quadRevision.reset();  // the quads read the counts
}

std::optional<std::vector<std::vector<std::int64_t>>> regionCellsForAdvisory(
    const PlacementPreviewCache& cache, std::uint64_t inputRevision) {
  if (cache.regionCellsRevision != inputRevision) return std::nullopt;
  return cache.regionCells;
}
}  // namespace cryostudio::ui
