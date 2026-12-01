#include "ui/platelab/die_handle_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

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

std::optional<double> nearestGridLine(double requested, double lo, double hi, double spacing) {
  if (lo > hi) return std::nullopt;
  const double bounded = std::clamp(requested, lo, hi);
  // fmod works even when the grid index would overflow a double or an integer.
  const double remainder = std::fmod(bounded, spacing);
  const double lower = bounded - remainder;
  const double upper = lower + spacing;
  // Projecting the cursor onto the face can place an exact half-step a few ULPs low.
  // Resolve midpoint ties toward the higher plate-local coordinate.
  const double tieTolerance = 8.0 * std::numeric_limits<double>::epsilon() * std::abs(bounded);
  const bool preferUpper = remainder > 0.0 && remainder >= (spacing - remainder) - tieTolerance;
  const std::array<double, 2> candidates = preferUpper
      ? std::array{upper, lower} : std::array{lower, upper};
  for (double line : candidates) {
    // A legal end such as 0.3 - 0.2 can differ from the grid's 0.1 by a few ULPs.
    const double tolerance = 8.0 * std::numeric_limits<double>::epsilon() * std::abs(line);
    if (std::isfinite(line) && line >= lo - tolerance && line <= hi + tolerance)
      return std::clamp(line, lo, hi);
  }
  return std::nullopt;
}

void dragAxis(bool move, int edge, double delta, double lo, double hi, double& pos, double& size,
              std::optional<double> spacing) {
  if ((!spacing && delta == 0.0) || (!move && edge == 0)) return;
  // Keep the opposite edge fixed when dragging through it. The mouse affordance stops at
  // one micron; a smaller pre-existing footprint can still be translated or enlarged.
  const double minimumSize = std::min(size, 1e-6);
  if (move || edge < 0) {
    const double fixed = pos + size;
    const double limit = std::max(lo, move ? remaining(hi, size) : remaining(fixed, minimumSize));
    const double requested = pos + delta;
    const double next = spacing
        ? nearestGridLine(requested, lo, limit, *spacing).value_or(pos)
        : std::clamp(requested, lo, limit);
    if (!move && (!spacing || next != pos)) size = remaining(fixed, next);
    pos = next;
  } else if (spacing) {
    const double fixed = pos;
    const double end = fixed + size;
    const auto next = nearestGridLine(end + delta, fixed + minimumSize, hi, *spacing);
    if (next && *next != end) size = std::max(minimumSize, remaining(*next, fixed));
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
    const CursorRay& current, std::optional<double> snapSpacing) {
  if (snapSpacing && (!std::isfinite(*snapSpacing) || *snapSpacing <= 0.0)) return std::nullopt;
  const auto hit = dieHandlePlaneHit(plane, current);
  if (!hit) return std::nullopt;
  const auto edge = edges(handle);
  const double du = (*hit)[plane.axes[0]] - grab[plane.axes[0]];
  const double dv = (*hit)[plane.axes[1]] - grab[plane.axes[1]];
  if (!std::isfinite(du) || !std::isfinite(dv)) return std::nullopt;
  const bool move = handle == DieHandle::Move;
  if ((du == 0.0 || (!move && edge[0] == 0)) && (dv == 0.0 || (!move && edge[1] == 0)))
    return start;
  auto draft = start;
  dragAxis(move, edge[0], du, plane.minOffset[0], plane.maxOffset[0], draft.x, draft.w, snapSpacing);
  dragAxis(move, edge[1], dv, plane.minOffset[1], plane.maxOffset[1], draft.y, draft.d, snapSpacing);
  return draft;
}

}  // namespace cryostudio::ui
