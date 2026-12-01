#include "ui/platelab/viewport_edit_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cryostudio::ui {
namespace {
using Vec3 = std::array<double, 3>;
std::array<int, 2> planeAxes(int dir) {
  return dir / 2 == 0 ? std::array<int, 2>{1, 2}
                      : dir / 2 == 1 ? std::array<int, 2>{0, 2} : std::array<int, 2>{0, 1};
}
bool validFace(int dir) { return dir >= 0 && dir < 6; }
bool finite(const Vec3& p) {
  return std::all_of(p.begin(), p.end(), [](double v) { return std::isfinite(v); });
}
std::optional<Vec3> planeHit(const CursorRay& ray, const Vec3& point, int dir, double* t = nullptr) {
  if (!validFace(dir) || !finite(ray.origin) || !finite(ray.dir)) return std::nullopt;
  const int axis = dir / 2;
  if (std::abs(ray.dir[axis]) < 1e-12) return std::nullopt;
  const double distance = (point[axis] - ray.origin[axis]) / ray.dir[axis];
  if (!std::isfinite(distance) || distance < 0) return std::nullopt;
  Vec3 hit{};
  for (int a = 0; a < 3; ++a) hit[a] = ray.origin[a] + distance * ray.dir[a];
  if (t) *t = distance;
  return finite(hit) ? std::optional<Vec3>{hit} : std::nullopt;
}
bool inside(double position, double size, double limit) {
  return std::isfinite(position) && std::isfinite(size) && std::isfinite(limit) &&
         position >= 0 && size > 0 && position + size <= limit + 1e-12;
}
}  // namespace

bool viewportEditMatches(const ViewportEditSelection& s, const PlacementQuad& q) {
  return s.region == q.region && (s.region ? s.index == q.regionIndex && s.bodyIndex == q.bodyIndex
                                            : s.index == q.sourceIndex);
}

std::optional<ViewportEditHit> pickViewportEditQuad(const std::vector<PlacementQuad>& quads,
    const CursorRay& ray, std::optional<double> nearestSurface, bool selectThroughSurfaces,
    double surfaceTolerance) {
  std::optional<ViewportEditHit> nearest;
  for (const auto& q : quads) {
    if (!validFace(q.dir)) continue;
    double t = 0;
    const auto hit = planeHit(ray, q.points[0], q.dir, &t);
    if (!hit || (nearest && t >= nearest->distance)) continue;
    if (!selectThroughSurfaces && nearestSurface && t > *nearestSurface + std::max(0.0, surfaceTolerance)) continue;
    const auto axes = planeAxes(q.dir);
    bool insideQuad = true;
    for (int a : axes) {
      double lo = std::numeric_limits<double>::infinity(), hi = -lo;
      for (const auto& p : q.points) { lo = std::min(lo, p[a]); hi = std::max(hi, p[a]); }
      insideQuad &= std::isfinite(lo) && hi > lo && (*hit)[a] >= lo - 1e-12 && (*hit)[a] <= hi + 1e-12;
    }
    if (!insideQuad) continue;
    nearest = ViewportEditHit{{q.region, q.region ? q.regionIndex : q.sourceIndex,
                               q.bodyIndex, q.dir}, *hit, t};
  }
  return nearest;
}

bool viewportEditPointerMoved(const std::array<double, 2>& start,
                              const std::array<double, 2>& current, double pixelThreshold) {
  return std::hypot(current[0] - start[0], current[1] - start[1]) >=
         std::max(0.0, pixelThreshold);
}

static bool matchesCurrentObject(const ViewportEditState& s,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies) {
  if (!s.selected) return false;
  const auto& pick = *s.selected;
  return validFace(pick.dir) && (pick.region
      ? pick.bodyIndex < bodies.size() && pick.index < bodies[pick.bodyIndex].regions.size() &&
        s.identity == bodies[pick.bodyIndex].regions[pick.index].id &&
        s.bodyIdentity == bodies[pick.bodyIndex].id
      : pick.index < sources.size() && s.identity == sources[pick.index].label.value_or("") &&
        static_cast<int>(sources[pick.index].face.value_or(cryo::LoadFaceDir::NegZ)) == pick.dir);
}

bool syncViewportEditSelection(ViewportEditState& s,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision) {
  if (!s.selected) return false;
  if (!matchesCurrentObject(s, sources, bodies)) { s = {}; return false; }
  const auto& pick = *s.selected;
  if (revision != s.revision) {
    s.drag.reset();
    s.dirty = false;
    s.message.clear();
    s.revision = revision;
    if (pick.region) s.region = bodies[pick.bodyIndex].regions[pick.index];
    else s.load = sources[pick.index];
  }
  return true;
}

bool viewportEditContextMatches(const ViewportEditState& state,
    const std::vector<cryo::HeatSourceRect>& sources,const std::vector<cryo::SourceBodySpec>& bodies,
    std::uint64_t captured,std::uint64_t current) {
  return captured == current && state.revision == captured && matchesCurrentObject(state, sources, bodies);
}

bool discardViewportEditDraft(ViewportEditState& state,
    const std::vector<cryo::HeatSourceRect>& sources,const std::vector<cryo::SourceBodySpec>& bodies,
    std::uint64_t revision) {
  if(!syncViewportEditSelection(state,sources,bodies,revision))return false;
  if(state.selected->region)state.region=bodies[state.selected->bodyIndex].regions[state.selected->index];
  else state.load=sources[state.selected->index];
  state.drag.reset();state.dirty=false;state.message.clear();return true;
}

bool selectViewportEditObject(ViewportEditState& s, const ViewportEditSelection& p,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision) {
  if (!validFace(p.dir) || (p.region
      ? p.bodyIndex >= bodies.size() || p.index >= bodies[p.bodyIndex].regions.size()
      : p.index >= sources.size())) return false;
  s = {};
  s.selected = p;
  s.revision = revision;
  if (p.region) {
    s.region = bodies[p.bodyIndex].regions[p.index];
    s.identity = s.region.id;
    s.bodyIdentity = bodies[p.bodyIndex].id;
  } else {
    s.load = sources[p.index];
    s.identity = s.load.label.value_or("");
    if (static_cast<int>(s.load.face.value_or(cryo::LoadFaceDir::NegZ)) != p.dir) {
      s = {};
      return false;
    }
  }
  return true;
}

bool beginViewportEditDrag(ViewportEditState& s, const ViewportEditHit& hit,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision) {
  if (!finite(hit.point) || !selectViewportEditObject(s, hit.selection, sources, bodies, revision))
    return false;
  s.drag = ViewportEditDrag{hit.point, {}, s.load, s.region, false};
  return true;
}

bool beginSelectedDieHandleDrag(ViewportEditState& s, const ViewportEditHit& hit,
    const std::vector<cryo::HeatSourceRect>& sources,
    const std::vector<cryo::SourceBodySpec>& bodies, std::uint64_t revision) {
  if (s.drag || hit.selection.region || s.selected != hit.selection || !finite(hit.point) ||
      !viewportEditContextMatches(s, sources, bodies, s.revision, revision)) return false;
  s.drag.emplace();
  s.drag->anchor = hit.point;
  s.drag->load = s.load;
  s.drag->wasDirty = s.dirty;
  return true;
}

bool moveViewportEditDrag(ViewportEditState& s, const CursorRay& ray,
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies, bool pastDragThreshold) {
  if (!s.selected || !s.drag || !pastDragThreshold) return false;
  if (s.drag->dieHandle) {
    const auto& gesture = *s.drag->dieHandle;
    const auto& start = s.drag->load;
    const auto draft = dragDieHandle(gesture.plane, start, gesture.handle, s.drag->anchor, ray,
                                     gesture.snapSpacing);
    if (!draft) return false;
    s.load = *draft;
    s.drag->moved = true;
    s.dirty = s.drag->wasDirty || s.load.x != start.x || s.load.y != start.y ||
              s.load.w != start.w || s.load.d != start.d;
    return true;
  }
  const auto& p = *s.selected;
  const auto point = planeHit(ray, s.drag->anchor, p.dir);
  if (!point) return false;
  Vec3 delta{};
  for (int a = 0; a < 3; ++a) delta[a] = (*point)[a] - s.drag->anchor[a];
  delta[p.dir / 2] = 0;
  if (p.region) {
    if (p.bodyIndex >= bodies.size()) return false;
    const auto& b = bodies[p.bodyIndex];
    s.region = s.drag->region;
    s.region.x = std::clamp(s.region.x + delta[0], 0.0, std::max(0.0, b.w - s.region.w));
    s.region.y = std::clamp(s.region.y + delta[1], 0.0, std::max(0.0, b.d - s.region.d));
    s.region.z = std::clamp(s.region.z - delta[2], 0.0, std::max(0.0, b.h - s.region.h));
  } else {
    const auto axes = planeAxes(p.dir);
    s.load = s.drag->load;
    s.load.x = std::clamp(s.load.x + delta[axes[0]], 0.0,
        std::max(0.0, bounds[1][axes[0]] - bounds[0][axes[0]] - s.load.w));
    s.load.y = std::clamp(s.load.y + delta[axes[1]], 0.0,
        std::max(0.0, bounds[1][axes[1]] - bounds[0][axes[1]] - s.load.d));
  }
  s.drag->moved = true;
  s.dirty = true;
  return true;
}

void cancelViewportEditDrag(ViewportEditState& s) {
  if (!s.drag) return;
  s.load = s.drag->load;
  s.region = s.drag->region;
  s.dirty = s.drag->wasDirty;
  s.drag.reset();
}

std::string viewportEditDraftRefusal(const ViewportEditState& s,
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies) {
  if (!s.selected || !validFace(s.selected->dir)) return "Select a supported load or region face.";
  if (s.selected->region) {
    if (s.selected->bodyIndex >= bodies.size()) return "The selected source body no longer exists.";
    const auto& b = bodies[s.selected->bodyIndex];
    const auto& r = s.region;
    if (!inside(r.x, r.w, b.w) || !inside(r.y, r.d, b.d) || !inside(r.z, r.h, b.h))
      return "Region dimensions must be positive and fit inside the source body.";
    if (!std::isfinite(r.power) || r.power < 0) return "Power must be finite and nonnegative.";
  } else {
    const auto axes = planeAxes(s.selected->dir);
    const auto& r = s.load;
    if (!inside(r.x, r.w, bounds[1][axes[0]] - bounds[0][axes[0]]) ||
        !inside(r.y, r.d, bounds[1][axes[1]] - bounds[0][axes[1]]))
      return "Load dimensions must be positive and fit on the selected face.";
    if (!std::isfinite(r.power) || r.power < 0) return "Power must be finite and nonnegative.";
  }
  return {};
}

bool finishViewportEditDrag(ViewportEditState& s, bool insideViewport, std::uint64_t revision,
    const std::array<std::array<double, 3>, 2>& bounds,
    const std::vector<cryo::SourceBodySpec>& bodies) {
  if (!s.drag) return false;
  const bool unchangedDie = s.selected && !s.selected->region &&
      s.load.x == s.drag->load.x && s.load.y == s.drag->load.y &&
      s.load.w == s.drag->load.w && s.load.d == s.drag->load.d;
  if (!insideViewport || revision != s.revision || !s.drag->moved || unchangedDie) {
    cancelViewportEditDrag(s);
    return false;
  }
  s.message = viewportEditDraftRefusal(s, bounds, bodies);
  if (!s.message.empty()) { cancelViewportEditDrag(s); return false; }
  s.drag.reset();
  return true;
}

}  // namespace cryostudio::ui
