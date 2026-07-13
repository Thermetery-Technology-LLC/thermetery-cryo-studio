// ============================================================================================
// builder_layout_cli.hpp — headless Builder layout dump and byte-golden runner.
// ============================================================================================
#pragma once

#include <string>

namespace cryo::app {
class AppState;
}

namespace cryostudio {

struct Options;

/// Load the configured demo/design source, then run the Builder layout artifact command.
int runBuilderLayoutCommand(const Options& opts);

/// Measure the loaded graph through the production embedded font, write its deterministic layout
/// JSON, and optionally byte-compare it with `goldenPath`. Returns the process exit code.
int runBuilderLayoutDump(const cryo::app::AppState& app, const std::string& outputPath,
                         const std::string& goldenPath);

}  // namespace cryostudio
