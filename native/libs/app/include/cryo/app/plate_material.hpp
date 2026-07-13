// ============================================================================================
// plate_material.hpp — mirror of src/domain/plate/materialPresets.ts.
// ============================================================================================
#pragma once

#include <cstdint>

#include "cryo/types.hpp"

namespace cryo::app {

enum class PlateMaterialKind : std::uint8_t { Copper, Aluminum, Custom };

/// Presets match by name and conductivity; edited values are intentionally custom.
PlateMaterialKind plateMaterialKind(const cryo::PlateMaterial& material);

cryo::PlateMaterial plateMaterialForKind(PlateMaterialKind kind, double currentConductivity);

}  // namespace cryo::app
