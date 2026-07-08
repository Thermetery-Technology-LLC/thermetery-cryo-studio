// ============================================================================================
// cryo/app/tubes/tubeParams.hpp — 1:1 mirror of src/ui/workshop/tubes/tubeParams.ts (17
// lines). N8.0 [F] contract + implementation (trivial, header-only).
//
// The mandatory straight lead-out every port enforces before the first fillet; one place so
// the router, auto-router, writeback path and inspector all agree.
// ============================================================================================
#pragma once

#include <algorithm>

namespace cryo::app::tubes {

/// Absolute lead-out floor, m (30 mm).
inline constexpr double kMinLeadOut = 0.03;

/// Mandatory straight lead-out at a port for a gauge of given min bend radius, m.
inline double leadOutFor(double minBendRadius) {
  return std::max(2 * minBendRadius, kMinLeadOut);
}

}  // namespace cryo::app::tubes
