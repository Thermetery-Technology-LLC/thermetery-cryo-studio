// ============================================================================================
// workshop_command.hpp — app-shell wrapper for the existing headless Workshop CLI.
// ============================================================================================
#pragma once

namespace cryostudio {

struct Options;

int runWorkshopCommand(const Options& opts);

}  // namespace cryostudio
