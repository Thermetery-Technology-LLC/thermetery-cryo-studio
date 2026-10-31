#include "ui/platelab/ruler_model.hpp"

#include <cmath>

namespace cryostudio::ui {
namespace {
double dot(const RulerPoint& a, const RulerPoint& b) {
  return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}
RulerPoint sub(const RulerPoint& a, const RulerPoint& b) {
  return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
}
}  // namespace

bool rulerFinite(const RulerPoint& point) {
  return std::isfinite(point[0]) && std::isfinite(point[1]) && std::isfinite(point[2]);
}

double rulerLength(const PlateRulerState& state) {
  if (state.points != 2) return 0;
  const auto d = sub(state.second, state.first);
  return std::hypot(d[0], d[1], d[2]);
}

std::optional<RulerPoint> rulerPlaneHit(const RulerPoint& origin, const RulerPoint& direction,
                                      const RulerPoint& point, const RulerPoint& normal) {
  if (!rulerFinite(origin) || !rulerFinite(direction) || !rulerFinite(point) || !rulerFinite(normal))
    return std::nullopt;
  const double denominator = dot(direction, normal);
  if (std::abs(denominator) < 1e-12) return std::nullopt;
  const double t = dot(sub(point, origin), normal) / denominator;
  if (!std::isfinite(t) || t < 0) return std::nullopt;
  RulerPoint hit{origin[0] + t * direction[0], origin[1] + t * direction[1],
                 origin[2] + t * direction[2]};
  return rulerFinite(hit) ? std::optional<RulerPoint>{hit} : std::nullopt;
}

void placeRulerPoint(PlateRulerState& state, const RulerPoint& point) {
  if (!rulerFinite(point) || state.points >= 2) return;
  if (state.points == 0) state.first = point;
  else state.second = point;
  ++state.points;
}

void beginRulerDrag(PlateRulerState& state, RulerHandle handle, const RulerPoint& anchor,
                    const RulerPoint& normal) {
  if (handle == RulerHandle::None || state.points == 0 || !rulerFinite(anchor) ||
      !rulerFinite(normal) || dot(normal, normal) < 1e-24 ||
      (state.points < 2 && handle != RulerHandle::First)) return;
  state.drag = handle;
  state.originalFirst = state.first;
  state.originalSecond = state.second;
  state.dragAnchor = anchor;
  state.dragNormal = normal;
}

void moveRulerDrag(PlateRulerState& state, const RulerPoint& origin, const RulerPoint& direction,
                   const std::optional<RulerPoint>& surfaceHit) {
  if (state.drag == RulerHandle::None) return;
  if (state.drag != RulerHandle::Segment && surfaceHit && rulerFinite(*surfaceHit)) {
    (state.drag == RulerHandle::First ? state.first : state.second) = *surfaceHit;
    return;
  }
  const auto hit = rulerPlaneHit(origin, direction, state.dragAnchor, state.dragNormal);
  if (!hit) return;
  const auto delta = sub(*hit, state.dragAnchor);
  for (int i = 0; i < 3; ++i) {
    if (state.drag == RulerHandle::First || state.drag == RulerHandle::Segment)
      state.first[i] = state.originalFirst[i] + delta[i];
    if (state.drag == RulerHandle::Second || state.drag == RulerHandle::Segment)
      state.second[i] = state.originalSecond[i] + delta[i];
  }
}

void endRulerDrag(PlateRulerState& state, bool cancel) {
  if (cancel && state.drag != RulerHandle::None) {
    state.first = state.originalFirst;
    state.second = state.originalSecond;
  }
  state.drag = RulerHandle::None;
}

void clearRuler(PlateRulerState& state) {
  const bool enabled = state.enabled;
  state = PlateRulerState{};
  state.enabled = enabled;
}

}  // namespace cryostudio::ui
