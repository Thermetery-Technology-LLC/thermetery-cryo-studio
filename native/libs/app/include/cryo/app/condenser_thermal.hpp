// ============================================================================================
// condenser_thermal.hpp — pure condenser cooling-side editor policy. Mirrors
// src/domain/graph/condenserThermal.ts statement-for-statement.
// ============================================================================================
#pragma once

#include "cryo/app/graph_types.hpp"

namespace cryo::app {

enum class CondenserCoolingMode : uint8_t { FixedTemperature, FlowDriven, Manual };

CondenserCoolingMode condenserCoolingMode(const CondenserData& data);

/// Volumetric heat capacity ρ·cp in J/(m³·K).
double mediumVolumetricHeatCapacity(CondenserMedium medium);

/// Convert a fan/pump knob in m³/h to the engine's cooling-side capacity in W/K.
double condenserCapacityFromFlow(CondenserMedium medium, double flowM3h);

CondenserData withFixedTemperature(const CondenserData& data, bool enabled);
CondenserData withMedium(const CondenserData& data, CondenserMedium medium);
CondenserData withVolumetricFlow(const CondenserData& data, double flowM3h);
CondenserData withManualCapacity(const CondenserData& data, double capacity);

}  // namespace cryo::app
