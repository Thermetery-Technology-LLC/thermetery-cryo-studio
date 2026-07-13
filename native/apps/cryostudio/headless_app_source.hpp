// ============================================================================================
// headless_app_source.hpp — shared demo/design loading for native headless app runners.
// ============================================================================================
#pragma once

#include <string>

namespace cryo::app {
class AppState;
}

namespace cryostudio {

/// Populate `app` from `demoId`, which takes precedence, or `openPath`. Preserve the historical
/// diagnostics used by Builder layout, Workshop, and cycle runners through `error`.
bool loadHeadlessAppSource(cryo::app::AppState& app, const std::string& demoId,
                           const std::string& openPath, std::string& error);

}  // namespace cryostudio
