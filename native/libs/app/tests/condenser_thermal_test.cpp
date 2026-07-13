// Direct mirror gate for src/domain/graph/condenserThermal.test.ts.
#include <cmath>
#include <limits>
#include <variant>

#include "cryo/app/condenser_thermal.hpp"
#include "golden.hpp"

using cryo::app::CondenserCoolingMode;
using cryo::app::CondenserData;
using cryo::app::CondenserMedium;
using cryo::app::PartKind;
using cryo::app::condenserCapacityFromFlow;
using cryo::app::condenserCoolingMode;
using cryo::app::defaultPartData;
using cryo::app::mediumVolumetricHeatCapacity;
using cryo::app::withFixedTemperature;
using cryo::app::withManualCapacity;
using cryo::app::withMedium;
using cryo::app::withVolumetricFlow;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

CondenserData condenser() {
  return std::get<CondenserData>(defaultPartData(PartKind::Condenser));
}

}  // namespace

int main() {
  check(mediumVolumetricHeatCapacity(CondenserMedium::Air) == 1191,
        "air volumetric heat capacity");
  check(mediumVolumetricHeatCapacity(CondenserMedium::Water) == 4.167e6,
        "water volumetric heat capacity");
  check(condenserCapacityFromFlow(CondenserMedium::Air, 100) == 33.083333333333336,
        "air capacity keeps the mirrored arithmetic expression");
  check(condenserCapacityFromFlow(CondenserMedium::Water, 0.2) == 231.5,
        "water capacity keeps the mirrored arithmetic expression");

  CondenserData fixed = condenser();
  fixed.mediumFlowCapacity = std::numeric_limits<double>::infinity();
  check(condenserCoolingMode(fixed) == CondenserCoolingMode::FixedTemperature,
        "non-finite capacity is fixed-temperature mode");
  CondenserData flow = condenser();
  flow.airflow = 100;
  flow.mediumFlowCapacity = 33;
  check(condenserCoolingMode(flow) == CondenserCoolingMode::FlowDriven,
        "positive flow is flow-driven mode");
  check(condenserCoolingMode(condenser()) == CondenserCoolingMode::Manual,
        "zero flow with finite capacity is manual mode");

  CondenserData original = condenser();
  original.UA = 321;
  original.airflow = 123;
  original.mediumFlowCapacity = 42;
  fixed = withFixedTemperature(original, true);
  check(fixed.airflow == 0 && std::isinf(fixed.mediumFlowCapacity) && fixed.UA == 321,
        "fixed-temperature transition preserves unrelated fields");
  fixed.airflow = 99;  // inconsistent loaded state
  const CondenserData manual = withFixedTemperature(fixed, false);
  check(manual.airflow == 0 && manual.mediumFlowCapacity == 500 && manual.UA == 321,
        "fixed-temperature exit normalizes to the graph default");
  check(original.airflow == 123 && original.mediumFlowCapacity == 42,
        "transitions do not mutate their input");

  flow = condenser();
  flow.airflow = 100;
  flow.mediumFlowCapacity = 1;
  const CondenserData waterFlow = withMedium(flow, CondenserMedium::Water);
  check(waterFlow.medium == CondenserMedium::Water && waterFlow.airflow == 100 &&
            waterFlow.mediumFlowCapacity == 115750,
        "medium change re-derives a flow-driven capacity");
  CondenserData manualInput = condenser();
  manualInput.mediumFlowCapacity = 777;
  const CondenserData waterManual = withMedium(manualInput, CondenserMedium::Water);
  check(waterManual.mediumFlowCapacity == 777,
        "medium change preserves a manual capacity");

  const CondenserData positiveFlow = withVolumetricFlow(manualInput, 100);
  check(positiveFlow.airflow == 100 &&
            positiveFlow.mediumFlowCapacity == 33.083333333333336,
        "positive flow derives capacity");
  const CondenserData zeroFlow = withVolumetricFlow(manualInput, 0);
  check(zeroFlow.airflow == 0 && zeroFlow.mediumFlowCapacity == 777,
        "zero flow preserves the last valid manual capacity");
  manualInput.mediumFlowCapacity = 0;
  check(withVolumetricFlow(manualInput, 0).mediumFlowCapacity == 500,
        "zero flow falls back from an invalid capacity to the graph default");
  manualInput.mediumFlowCapacity = std::numeric_limits<double>::infinity();
  check(withVolumetricFlow(manualInput, 0).mediumFlowCapacity == 500,
        "zero flow exits an inconsistent fixed state with a valid capacity");

  flow.UA = 654;
  const CondenserData entered = withManualCapacity(flow, 900);
  check(entered.airflow == 0 && entered.mediumFlowCapacity == 900 && entered.UA == 654,
        "manual capacity takes ownership and preserves unrelated fields");

  return exitCode();
}
