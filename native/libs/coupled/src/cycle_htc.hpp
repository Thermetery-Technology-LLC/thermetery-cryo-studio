#pragma once

#include "cryo/coupled/coupled.hpp"

namespace cryo::coupled::detail {
PlateSimResult solveCycleHtcPower(const CoupledPlateArgs& args, PropsAPI& props,
                                  conduction::ConductionBackend* backend, const ProgressFn& progress,
                                  const std::function<bool()>& cancelled);
}
