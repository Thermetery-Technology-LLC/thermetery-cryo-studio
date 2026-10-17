#include "ui/platelab/region_editor_model.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/app/loadmap.hpp"
#include "cryo/app/plate_geometry.hpp"
#include "cryo/app/units.hpp"
#include "cryo/plate/voxelize.hpp"
#include "../../../../libs/conduction/src/faces.hpp"

namespace cryostudio::ui {
namespace {
using Vec3 = std::array<double, 3>;
double bounded(double v, double hi) { return std::clamp(v, 0.0, std::max(0.0, hi)); }
Vec3 extent(const cryo::SourceBodySpec& b) { return {b.w, b.d, b.h}; }
cryo::HeatRegionSpec clampRegion(cryo::HeatRegionSpec r, const cryo::SourceBodySpec& b) {
  const Vec3 lim = extent(b);
  double* pos[] = {&r.x, &r.y, &r.z};
  double* size[] = {&r.w, &r.d, &r.h};
  for (int a = 0; a < 3; ++a) {
    const double floor = std::min(a == 2 ? 0.0001 : cryo::app::kSnapM, lim[a]);
    *size[a] = std::clamp(*size[a], std::max(0.0, floor), std::max(0.0, lim[a]));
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
}  // namespace

PlacementGesture placementGesture(const CadRayHit& start, const CadRayHit& end,
    const Pick3dOwner& startOwner, const Pick3dOwner& endOwner,
    double defaultWidthMm, double defaultHeightMm) {
  PlacementGesture out;
  if (!start.hit || !end.hit || start.dir < 0 || end.dir != start.dir ||
      startOwner.kind != endOwner.kind || startOwner.index != endOwner.index ||
      std::abs(start.point[start.dir/2] - end.point[start.dir/2]) > 1e-8) return out;
  out.valid = true; out.point = start.point;
  out.widthMm = defaultWidthMm; out.heightMm = defaultHeightMm;
  const auto axes = loadFaceInPlaneAxes(start.dir);
  const double du = std::abs(end.point[axes[0]] - start.point[axes[0]]) * 1000;
  const double dv = std::abs(end.point[axes[1]] - start.point[axes[1]]) * 1000;
  if (du >= 0.5 || dv >= 0.5) {
    out.dragged = true;
    out.widthMm = std::max(0.5, du); out.heightMm = std::max(0.5, dv);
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
  // first-solid agreement check even when the in-plane rectangle has snapped to the grid.
  return points;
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
  double* pos[] = {&r.x, &r.y, &r.z};
  double* size[] = {&r.w, &r.d, &r.h};
  const double lim = extent(body)[a];
  const double v = a == 2 ? valueMm * 0.001 : cryo::app::snapM(valueMm * 0.001);
  if (f < 3) *pos[a] = bounded(v, lim - *size[a]);
  else *size[a] = std::clamp(v, std::min(lim, a == 2 ? 0.0001 : cryo::app::kSnapM),
                                std::max(std::min(lim, a == 2 ? 0.0001 : cryo::app::kSnapM),
                                         lim - *pos[a]));
  return r;
}

cryo::HeatRegionSpec regionFromPick(const cryo::SourceBodySpec& body, int dir,
                                    const Vec3& point, const Vec3& datum,
                                    double widthMm, double heightMm, double depthMm,
                                    double power) {
  cryo::HeatRegionSpec r;
  if (dir < 0 || dir > 5) return r;
  const auto axes = loadFaceInPlaneAxes(dir);
  const int normal = dir / 2;
  const Vec3 center{point[0] - datum[0] - body.x, point[1] - datum[1] - body.y,
                    datum[2] - point[2]};
  Vec3 size{};
  size[axes[0]] = widthMm * 0.001;
  size[axes[1]] = heightMm * 0.001;
  size[normal] = depthMm * 0.001;
  size[0] = cryo::app::snapM(size[0]);
  size[1] = cryo::app::snapM(size[1]);
  Vec3 pos{};
  for (int a = 0; a < 3; ++a) {
    pos[a] = center[a] - size[a] * 0.5;
    if (a != 2) pos[a] = cryo::app::snapM(pos[a]);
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
  const double tile = cryo::app::snapM(r.x + r.w + 0.002);
  if (tile + r.w <= body.w) r.x = tile;
  else {
    r.x = bounded(cryo::app::snapM(r.x + 0.002), body.w - r.w);
    r.y = bounded(cryo::app::snapM(r.y + 0.002), body.d - r.d);
  }
  regions.push_back(r);
  return regions;
}

cryo::HeatSourceRect loadFromPick(int dir, const Vec3& point, const Vec3& datum,
                                 double widthMm, double heightMm, double power) {
  const auto axes = loadFaceInPlaneAxes(dir);
  cryo::HeatSourceRect r;
  r.w = std::max(cryo::app::kSnapM, cryo::app::snapM(widthMm * 0.001));
  r.d = std::max(cryo::app::kSnapM, cryo::app::snapM(heightMm * 0.001));
  r.x = cryo::app::snapM(point[axes[0]] - datum[axes[0]] - r.w * 0.5);
  r.y = cryo::app::snapM(point[axes[1]] - datum[axes[1]] - r.d * 0.5);
  r.power = power;
  r.face = static_cast<cryo::LoadFaceDir>(std::clamp(dir, 0, 5));
  return r;
}

PlacementCheck checkLoadPlacement(const cryo::VoxelGridInfo& grid,
                                   const std::vector<std::uint8_t>& solid,
                                   const Vec3& datum, const Vec3& pickedPoint,
                                   const cryo::HeatSourceRect& load) {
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
  if (!out.ok)
    out.reason = "Load not placed: this surface is behind an overhang or is unresolved at the "
                 "current voxel size. The engine would charge a different surface. Choose an "
                 "outer face or a finer voxel size.";
  return out;
}

std::string regionAdvisory(const cryo::SourceBodySpec& body, double voxelSize) {
  if (body.regions.empty()) return {};
  std::string out;
  const auto add = [&](const char* s) { if (!out.empty()) out += " "; out += s; };
  double power = 0;
  bool thin = false, outside = false, overlap = false;
  for (std::size_t i = 0; i < body.regions.size(); ++i) {
    const auto& r = body.regions[i];
    power += r.power;
    thin |= std::min({r.w, r.d, r.h}) < voxelSize;
    outside |= r.x < 0 || r.y < 0 || r.z < 0 || r.x + r.w > body.w ||
               r.y + r.d > body.d || r.z + r.h > body.h;
    for (std::size_t j = 0; j < i; ++j) {
      const auto& q = body.regions[j];
      overlap |= r.x < q.x + q.w && q.x < r.x + r.w && r.y < q.y + q.d &&
                 q.y < r.y + r.d && r.z < q.z + q.h && q.z < r.z + r.h;
    }
  }
  if (power > body.power) add("Region power exceeds body power; the solve will refuse this body.");
  if (outside) add("A region extends outside the body; only resolved body cells can receive heat.");
  if (overlap) add("Regions overlap; shared voxel cells will cause the solve to refuse.");
  if (thin) add("A region is thinner than one voxel and may receive no cells. Use the voxel-size offer.");
  add("Region watts partition body power; the remaining watts heat the rest of the body.");
  return out;
}

const char* placementToolHint(PlacementTool tool) {
  if (tool == PlacementTool::Region)
    return "Drag an axis-aligned body face to place a hot spot. Right-drag rotates. Escape cancels.";
  if (tool == PlacementTool::Load)
    return "Drag an outer plate face to place a load. Loaded faces lose coolant contact; the solve "
           "reports the wetted-area delta. Right-drag rotates. Escape cancels.";
  return "Drag to rotate. Choose Place region or Place load to author on a face.";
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

cryo::plate::VoxelizeOutcome buildPlacementPreview(const cryo::TriangleMesh& plateMesh,
    double voxelSize, const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::TriangleMesh>* components, const std::vector<int>* hiddenComponents,
    std::optional<std::int64_t> maxTotalCells, std::optional<std::int64_t> maxSolidCells,
    const std::optional<cryo::IhsBlockSpec>& ihs) {
  auto preview = cryo::plate::voxelize(plateMesh, voxelSize, maxTotalCells, maxSolidCells);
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
  const std::int64_t cap = std::min(maxTotalCells.value_or(cryo::plate::MAX_TOTAL_CELLS),
                                    cryo::plate::MAX_STRUCTURAL_CELLS);
  const std::int64_t columns = static_cast<std::int64_t>(preview.grid.nx) * preview.grid.ny;
  const double allowedLayers = static_cast<double>(cap / columns - preview.grid.nz);
  const auto withinSolidCap = [&]() {
    preview.solidCount = static_cast<std::int64_t>(
        std::count(preview.grid.solid.begin(), preview.grid.solid.end(), std::uint8_t{1}));
    if (preview.solidCount > maxSolidCells.value_or(cryo::plate::MAX_SOLID_CELLS))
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
    const double layers = std::max(1.0, std::ceil(ihs->thicknessMm * 0.001 / preview.grid.dx));
    if (!std::isfinite(layers) || layers > allowedLayers) {
      refuse("Placement preview exceeds the total-cell cap after IHS augmentation.");
      return preview;
    }
    preview.grid = cryo::plate::augmentGridForIhs(preview.grid, *ihs).grid;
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
  // The legacy analytic-body engine path deliberately predates post-augmentation caps.
  // A passive UI preview must still bound its allocation before entering that path. The
  // component arm already performs its own bounded preflight, including mixed box bodies.
  if (std::none_of(bodies.begin(), bodies.end(), [](const auto& b) { return b.component.has_value(); })) {
    for (const auto& body : bodies) {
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
                                                     maxTotalCells, maxSolidCells);
  if (augmented.capExceeded) {
    preview.ok = false;
    preview.error = "Placement preview exceeds the cell caps after source-body augmentation.";
    return preview;
  }
  preview.grid = std::move(augmented.grid);
  withinSolidCap();
  return preview;
}

std::vector<PlacementQuad> placementQuads(
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::TriangleMesh>* components,
    const cryo::plate::VoxelGrid* placementGrid, const std::vector<int>* hiddenComponents) {
  std::vector<PlacementQuad> out;
  const auto box = [&](const Vec3& lo, const Vec3& hi, bool region) {
    for (int dir = 0; dir < 6; ++dir) {
      const auto axes = loadFaceInPlaneAxes(dir);
      PlacementQuad q; q.region = region;
      for (int corner = 0; corner < 4; ++corner) {
        q.points[corner] = lo;
        q.points[corner][dir / 2] = dir % 2 ? hi[dir / 2] : lo[dir / 2];
        q.points[corner][axes[0]] = (corner == 1 || corner == 2) ? hi[axes[0]] : lo[axes[0]];
        q.points[corner][axes[1]] = corner >= 2 ? hi[axes[1]] : lo[axes[1]];
      }
      out.push_back(q);
    }
  };
  for (const auto& b : bodies) {
    if (b.component && (!components || *b.component < 0 ||
        static_cast<std::size_t>(*b.component) >= components->size() ||
        (*components)[static_cast<std::size_t>(*b.component)].positions.empty() ||
        (hiddenComponents && std::find(hiddenComponents->begin(), hiddenComponents->end(),
                                      *b.component) != hiddenComponents->end()))) continue;
    const auto datum = sourceBodyRegionDatum(b, bounds[0], components);
    for (const auto& r : b.regions) {
      const Vec3 lo{bounds[0][0] + b.x + r.x, bounds[0][1] + b.y + r.y,
                     datum[2] - r.z - r.h};
      const Vec3 hi{lo[0] + r.w, lo[1] + r.d, lo[2] + r.h};
      box(lo, hi, true);
    }
  }
  // A face load follows the engine's skyline, including recessed and stepped faces. Its
  // realized voxel faces are the tint; drawing on the global bbox would invent contact area.
  for (const auto& r : sources) if (r.face && placementGrid) {
    const int dir = static_cast<int>(*r.face);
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
      PlacementQuad q;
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
}  // namespace cryostudio::ui
