// ============================================================================================
// plate_e2e_cli.hpp — app-lane headless Plate Lab parity runner.
// ============================================================================================
#pragma once

#include <optional>

#include "cryo/plate/transient.hpp"
#include "cryo/plate_loop.hpp"  // CoolantFluidSpec
#include "cryo/types.hpp"

namespace cryostudio {

struct Options;

int runPlateE2eCommand(const Options& opts);

/// E19 run window (lead ruling 41): the --plate-cancel-probe mode of --run-transient. The march
/// goes to the worker's transient lane, tokened and on the worker's own backend, as the window
/// submits it; the probe cancels it with requestTransientCancel at the trigger. A cancelled
/// march publishes its completed steps, so the end line is "plate-probe: stopped after X ms;
/// published=1 cancelled=1 steps=K" (K: the series length, the seed row included) and exit 0
/// requires cancelled=1. Called by runTransientCommand once it has built the march's input.
int runTransientCancelProbe(const Options& opts, cryo::plate::TransientInput input,
                            cryo::plate::TransientSpec spec,
                            std::optional<cryo::SystemSpec> cycleSpec,
                            std::optional<cryo::CoolantFluidSpec> fluid);

}  // namespace cryostudio
