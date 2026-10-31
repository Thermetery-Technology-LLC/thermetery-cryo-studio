#pragma once
#include "cryo/plate/adaptive_plate.hpp"
namespace cryo::plate {
// Pure structural compatibility, never a fingerprint-only authorization. Sourcebody powers,
// material/contact data and all physical geometry remain frozen; rect powers and coolant
// operating states may change. Allocation failures may throw from this comparison.
bool canRebindAdaptivePlate(const PlateSimInput& preparedInput,const PlateSimInput& nextInput);
// Runtime copy shares only immutable mesh/geometry/partition ownership. Rescales exact prepared
// source patch areas without rebuilding geometry. Refusals are explicit; never remeshes/falls back.
AdaptivePlatePreparation rebindAdaptivePlate(const AdaptivePlatePreparation&,const PlateSimInput&);
} // namespace cryo::plate
