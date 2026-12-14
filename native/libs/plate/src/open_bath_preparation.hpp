#pragma once
#include "cryo/plate/adaptive_geometry.hpp"
#include "cryo/plate/adaptive_plate.hpp"

namespace cryo::plate {

// Only the internal open-bath geometry test opts into a normal-line
// intersection on a tessellation seam. Existing solvers retain nearest-only.
enum class PatchProjection { NearestOnly, OpenBath };
AdaptivePlatePreparation prepareAdaptivePlate(
    const PlateSimInput&, const AdaptiveDiscretizationPolicy&,
    const std::function<bool()>&, const std::vector<conduction::adaptive::RefinementRegion>&,
    PatchProjection);
GeometryPreparation prepareAdaptiveGeometry(
    const std::vector<GeometrySolid>&, const AdaptiveDiscretizationPolicy&,
    const std::vector<conduction::adaptive::RefinementRegion>&, const std::function<bool()>&,
    GeometryPreparationLimits, PatchProjection);

}  // namespace cryo::plate
