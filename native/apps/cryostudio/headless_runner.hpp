// ============================================================================================
// headless_runner.hpp — execute the single command selected by headless_dispatch.
//
// This is the only bridge from CLI precedence into command-family implementations. Keeping it
// outside main.cpp makes it impossible for a selected headless command to fall through into
// GLFW/Vulkan initialization.
// ============================================================================================
#pragma once

#include <optional>

#include "cli_options.hpp"

namespace cryostudio {

/// Execute the selected headless command. `nullopt` means the options select the windowed app.
std::optional<int> runHeadlessCommand(const Options& opts);

}  // namespace cryostudio
