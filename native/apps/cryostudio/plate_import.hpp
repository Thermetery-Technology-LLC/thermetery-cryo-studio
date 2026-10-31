// ============================================================================================
// plate_import.hpp — shared STL-to-AppState import boundary for native shell paths.
// ============================================================================================
#pragma once

#include <string>

namespace cryo::app {
class AppState;
}

namespace cryostudio {

/// Parse a CAD STL in millimetres, scale to SI, and route it through AppState's transform-aware
/// import pipeline. Used by Plate E2E and windowed review staging.
bool importStlIntoApp(cryo::app::AppState& app, const std::string& stlPath, std::string& error,
                      bool acceptLegacyBindings = false);

}  // namespace cryostudio
