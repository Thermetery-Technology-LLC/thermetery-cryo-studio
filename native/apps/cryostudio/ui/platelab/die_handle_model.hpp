#pragma once

#include "render3d.hpp"

namespace cryostudio::ui {

enum class DieHandle {
  Move, MinU, MaxU, MinV, MaxV, MinUMinV, MaxUMinV, MaxUMaxV, MinUMaxV
};

struct DieHandlePlane {
  int dir{-1};
  std::array<int, 2> axes{};
  std::array<double, 3> origin{};  // plate datum with its normal coordinate on the editing plane
  std::array<double, 2> minOffset{}, maxOffset{};  // permitted plate-local U/V coordinates
};

/// The engine owns attachment resolution. An attached IHS restricts dragging to its footprint.
std::optional<DieHandlePlane> dieHandlePlane(const cryo::HeatSourceRect& load,
    const OrbitBounds& bounds, const std::optional<cryo::IhsBlockSpec>& ihs = {});
std::array<double, 3> dieHandlePoint(const DieHandlePlane& plane, const cryo::HeatSourceRect& load,
    DieHandle handle);
std::optional<std::array<double, 3>> dieHandlePlaneHit(const DieHandlePlane& plane, const CursorRay& ray);
/// Compute a new draft from the original load and mouse-down hit, so sampling rate and the
/// off-center grab inside a handle's screen-space target do not affect its dimensions.
/// When supplied, snapSpacing is in metres from the plate-local face datum. Move snaps
/// the footprint's minimum corner; a resize snaps only the edges controlled by its handle.
std::optional<cryo::HeatSourceRect> dragDieHandle(const DieHandlePlane& plane,
    const cryo::HeatSourceRect& start, DieHandle handle, const std::array<double, 3>& grab,
    const CursorRay& current, std::optional<double> snapSpacing = std::nullopt);

}  // namespace cryostudio::ui
