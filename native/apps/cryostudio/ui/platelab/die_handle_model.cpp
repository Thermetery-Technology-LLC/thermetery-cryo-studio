#include "ui/platelab/die_handle_model.hpp"

#include <algorithm>
#include <cmath>

#include "cryo/plate/adaptive_plate.hpp"
#include "ui/platelab/pick3d_model.hpp"

namespace cryostudio::ui {
namespace {

// -1 and +1 mark the moving edge in each face axis; zero marks its midpoint.
std::array<int, 2> edges(DieHandle handle) {
  switch (handle) {
    case DieHandle::Move:     return { 0,  0};
    case DieHandle::MinU:     return {-1,  0};
    case DieHandle::MaxU:     return { 1,  0};
    case DieHandle::MinV:     return { 0, -1};
    case DieHandle::MaxV:     return { 0,  1};
    case DieHandle::MinUMinV: return {-1, -1};
    case DieHandle::MaxUMinV: return { 1, -1};
    case DieHandle::MaxUMaxV: return { 1,  1};
    case DieHandle::MinUMaxV: return {-1,  1};
  }
  return {};
}

// The engine's IHS containment check uses an exact upper bound. A subtraction followed by
// an addition can round past the fixed edge by one ULP.
double remaining(double edge, double used) {
  const double result = edge - used;
  return used + result > edge ? std::nextafter(result, 0.0) : result;
}

void dragAxis(bool move, int edge, double delta, double lo, double hi, double& pos, double& size) {
  if (delta == 0.0 || (!move && edge == 0)) return;
  if (move) {
    pos = std::clamp(pos + delta, lo, std::max(lo, remaining(hi, size)));
    return;
  }
  // Keep the opposite edge fixed when dragging through it. The mouse affordance stops at
  // one micron; a smaller pre-existing footprint can still be translated or enlarged.
  const double minimumSize = std::min(size, 1e-6);
  if (edge < 0) {
    const double fixed = pos + size;
    pos = std::clamp(pos + delta, lo, std::max(lo, remaining(fixed, minimumSize)));
    size = remaining(fixed, pos);
  } else {
    size = std::clamp(size + delta, minimumSize, std::max(minimumSize, remaining(hi, pos)));
  }
}

}  // namespace

std::optional<DieHandlePlane> dieHandlePlane(const cryo::HeatSourceRect& load,
    const OrbitBounds& bounds, const std::optional<cryo::IhsBlockSpec>& ihs) {
  const auto attachment = cryo::plate::describePlateSourceAttachment(load, bounds[0], bounds[1], ihs);
  if (!attachment) return std::nullopt;
  DieHandlePlane plane;
  plane.dir = 2 * attachment->axis + (attachment->direction > 0 ? 1 : 0);
  plane.axes = loadFaceInPlaneAxes(plane.dir);
  plane.origin = bounds[0];
  plane.origin[attachment->axis] = attachment->min[attachment->axis];
  for (int i = 0; i < 2; ++i) {
    const auto axis = plane.axes[i];
    plane.maxOffset[i] = bounds[1][axis] - bounds[0][axis];
  }
  if (ihs && attachment->surfaceId == "ihs") {
    plane.minOffset = {std::max(0.0, ihs->x), std::max(0.0, ihs->y)};
    plane.maxOffset = {std::min(plane.maxOffset[0], ihs->x + ihs->w),
                       std::min(plane.maxOffset[1], ihs->y + ihs->d)};
  }
  if (load.x < plane.minOffset[0] || load.y < plane.minOffset[1] ||
      load.x + load.w > plane.maxOffset[0] + 1e-12 ||
      load.y + load.d > plane.maxOffset[1] + 1e-12) return std::nullopt;
  return plane;
}

std::array<double, 3> dieHandlePoint(const DieHandlePlane& plane, const cryo::HeatSourceRect& load,
    DieHandle handle) {
  const auto edge = edges(handle);
  auto point = plane.origin;
  point[plane.axes[0]] += load.x + 0.5 * (edge[0] + 1) * load.w;
  point[plane.axes[1]] += load.y + 0.5 * (edge[1] + 1) * load.d;
  return point;
}

std::optional<std::array<double, 3>> dieHandlePlaneHit(const DieHandlePlane& plane, const CursorRay& ray) {
  if (plane.dir < 0 || plane.dir >= 6) return std::nullopt;
  const int normal = plane.dir / 2;
  if (std::abs(ray.dir[normal]) < 1e-12) return std::nullopt;
  const double t = (plane.origin[normal] - ray.origin[normal]) / ray.dir[normal];
  if (!std::isfinite(t) || t < 0.0) return std::nullopt;
  auto point = ray.origin;
  for (int axis = 0; axis < 3; ++axis) {
    point[axis] += t * ray.dir[axis];
    if (!std::isfinite(point[axis])) return std::nullopt;
  }
  return point;
}

std::optional<cryo::HeatSourceRect> dragDieHandle(const DieHandlePlane& plane,
    const cryo::HeatSourceRect& start, DieHandle handle, const std::array<double, 3>& grab,
    const CursorRay& current) {
  const auto hit = dieHandlePlaneHit(plane, current);
  if (!hit) return std::nullopt;
  const auto edge = edges(handle);
  const double du = (*hit)[plane.axes[0]] - grab[plane.axes[0]];
  const double dv = (*hit)[plane.axes[1]] - grab[plane.axes[1]];
  if (!std::isfinite(du) || !std::isfinite(dv)) return std::nullopt;
  auto draft = start;
  dragAxis(handle == DieHandle::Move, edge[0], du, plane.minOffset[0], plane.maxOffset[0], draft.x, draft.w);
  dragAxis(handle == DieHandle::Move, edge[1], dv, plane.minOffset[1], plane.maxOffset[1], draft.y, draft.d);
  return draft;
}

}  // namespace cryostudio::ui
