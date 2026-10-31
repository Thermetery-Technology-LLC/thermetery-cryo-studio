#pragma once

#include <array>
#include <optional>

namespace cryostudio::ui {

using RulerPoint = std::array<double, 3>;
enum class RulerHandle { None, First, Second, Segment };

/// A session-local measurement in world metres. Moving the camera never changes the endpoints.
struct PlateRulerState {
  bool enabled{false};
  int points{0};
  RulerPoint first{};
  RulerPoint second{};
  RulerHandle drag{RulerHandle::None};
  RulerPoint originalFirst{};
  RulerPoint originalSecond{};
  RulerPoint dragAnchor{};
  RulerPoint dragNormal{};
  std::array<double, 2> pointerOffset{};  ///< endpoint grip offset in normalized image coordinates
  std::array<double, 2> pointerStart{};
};

bool rulerFinite(const RulerPoint& point);
double rulerLength(const PlateRulerState& state);
std::optional<RulerPoint> rulerPlaneHit(const RulerPoint& origin, const RulerPoint& direction,
                                      const RulerPoint& point, const RulerPoint& normal);
void placeRulerPoint(PlateRulerState& state, const RulerPoint& point);
void beginRulerDrag(PlateRulerState& state, RulerHandle handle, const RulerPoint& anchor,
                    const RulerPoint& normal);
/// Endpoints may follow a surface hit. A segment drag always translates both endpoints together
/// on the original view plane, preserving the measured length and the initial grab offset.
void moveRulerDrag(PlateRulerState& state, const RulerPoint& origin, const RulerPoint& direction,
                   const std::optional<RulerPoint>& surfaceHit);
void endRulerDrag(PlateRulerState& state, bool cancel = false);
void clearRuler(PlateRulerState& state);

}  // namespace cryostudio::ui
