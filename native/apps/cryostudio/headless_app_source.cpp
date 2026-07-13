// ============================================================================================
// headless_app_source.cpp — one source-loading policy for app-state headless runners.
// ============================================================================================
#include "headless_app_source.hpp"

#include <fstream>
#include <sstream>
#include <string>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"

namespace cryostudio {

bool loadHeadlessAppSource(cryo::app::AppState& app, const std::string& demoId,
                           const std::string& openPath, std::string& error) {
  if (!demoId.empty()) {
    const cryo::app::DemoDesign* demo = cryo::app::findDemo(demoId);
    if (demo == nullptr) {
      error =
          "unknown demo id '" + demoId + "' (expected r290-chiller-1kw or cascade-minus45-400w)";
      return false;
    }
    app.setGraph(demo->nodes, demo->edges);
    return true;
  }
  if (!openPath.empty()) {
    std::ifstream file(openPath, std::ios::binary);
    if (!file) {
      error = "cannot open design file: " + openPath;
      return false;
    }
    std::ostringstream bytes;
    bytes << file.rdbuf();
    cryo::app::AppState::LoadResult loaded = app.loadDesign(bytes.str());
    if (!loaded.ok) {
      error = "design load: " + loaded.error;
      return false;
    }
    return true;
  }
  error = "no cycle source: pass --load-demo <id> or --open <design.json>";
  return false;
}

}  // namespace cryostudio
