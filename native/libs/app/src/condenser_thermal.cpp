// ============================================================================================
// condenser_thermal.cpp — mirror of src/domain/graph/condenserThermal.ts.
// ============================================================================================
#include "cryo/app/condenser_thermal.hpp"

#include <cmath>
#include <limits>
#include <variant>

namespace cryo::app {
namespace {

double defaultManualCapacity() {
  return std::get<CondenserData>(defaultPartData(PartKind::Condenser)).mediumFlowCapacity;
}

double positiveManualCapacity(const CondenserData& data) {
  return std::isfinite(data.mediumFlowCapacity) && data.mediumFlowCapacity > 0
             ? data.mediumFlowCapacity
             : defaultManualCapacity();
}

}  // namespace

CondenserCoolingMode condenserCoolingMode(const CondenserData& data) {
  if (!std::isfinite(data.mediumFlowCapacity)) return CondenserCoolingMode::FixedTemperature;
  return data.airflow > 0 ? CondenserCoolingMode::FlowDriven : CondenserCoolingMode::Manual;
}

double mediumVolumetricHeatCapacity(CondenserMedium medium) {
  // Air at ~25 °C: 1.184 kg/m³ × 1006 J/(kg·K); water: 997 × 4180.
  return medium == CondenserMedium::Water ? 4.167e6 : 1191;
}

double condenserCapacityFromFlow(CondenserMedium medium, double flowM3h) {
  return (mediumVolumetricHeatCapacity(medium) * flowM3h) / 3600;
}

CondenserData withFixedTemperature(const CondenserData& data, bool enabled) {
  CondenserData next = data;
  next.mediumFlowCapacity =
      enabled ? std::numeric_limits<double>::infinity() : defaultManualCapacity();
  next.airflow = 0;
  return next;
}

CondenserData withMedium(const CondenserData& data, CondenserMedium medium) {
  CondenserData next = data;
  next.medium = medium;
  if (condenserCoolingMode(data) == CondenserCoolingMode::FlowDriven) {
    next.mediumFlowCapacity = condenserCapacityFromFlow(medium, data.airflow);
  }
  return next;
}

CondenserData withVolumetricFlow(const CondenserData& data, double flowM3h) {
  CondenserData next = data;
  if (std::isfinite(flowM3h) && flowM3h > 0) {
    next.airflow = flowM3h;
    next.mediumFlowCapacity = condenserCapacityFromFlow(data.medium, flowM3h);
    return next;
  }
  next.airflow = 0;
  next.mediumFlowCapacity = positiveManualCapacity(data);
  return next;
}

CondenserData withManualCapacity(const CondenserData& data, double capacity) {
  CondenserData next = data;
  next.airflow = 0;
  next.mediumFlowCapacity =
      std::isfinite(capacity) && capacity > 0 ? capacity : positiveManualCapacity(data);
  return next;
}

}  // namespace cryo::app
