// ============================================================================================
// window_staging.cpp — bounded window-startup source and modifier policy.
// ============================================================================================
#include "window_staging.hpp"

#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

#include "cli_options.hpp"
#include "plate_import.hpp"

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"

namespace cryostudio {
namespace {

enum class StartupSource { None, PlateDemo, DemoRun, LoadDemo, Open };

const char* sourceFlag(StartupSource source) {
  switch (source) {
    case StartupSource::PlateDemo: return "plate-demo";
    case StartupSource::DemoRun: return "demo-run";
    case StartupSource::LoadDemo: return "load-demo";
    case StartupSource::Open: return "open";
    case StartupSource::None: break;
  }
  return "window startup";
}

WindowStagingResult failure(std::string error) {
  WindowStagingResult result;
  result.error = std::move(error);
  return result;
}

StartupSource selectSource(const Options& opts, int& count) {
  StartupSource source = StartupSource::None;
  const auto consider = [&](bool present, StartupSource candidate) {
    if (!present) return;
    ++count;
    source = candidate;
  };
  consider(!opts.plateDemo.empty(), StartupSource::PlateDemo);
  consider(!opts.demoRun.empty(), StartupSource::DemoRun);
  consider(!opts.loadDemo.empty(), StartupSource::LoadDemo);
  consider(!opts.openPath.empty(), StartupSource::Open);
  return source;
}

bool loadDesign(cryo::app::AppState& app, const std::string& path, std::string& error) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    error = "cannot open design file: " + path;
    return false;
  }
  std::ostringstream bytes;
  bytes << file.rdbuf();
  cryo::app::AppState::LoadResult loaded = app.loadDesign(bytes.str());
  if (!loaded.ok) {
    error = "design load: " + loaded.error;
    return false;
  }
  error.clear();
  return true;
}

bool stageDemo(cryo::app::AppState& app, const std::string& id, std::string& error) {
  const cryo::app::DemoDesign* demo = cryo::app::findDemo(id);
  if (demo == nullptr) {
    error = "unknown demo id '" + id + "'";
    return false;
  }
  app.setGraph(demo->nodes, demo->edges);
  error.clear();
  return true;
}

}  // namespace

WindowStagingResult stageWindowStartup(cryo::app::AppState& app, const Options& opts) {
  int sourceCount = 0;
  const StartupSource source = selectSource(opts, sourceCount);
  if (sourceCount > 1) {
    return failure("window startup: choose at most one of --plate-demo, --demo-run, "
                   "--load-demo, and --open");
  }

  // Geometry flags deliberately name different pipelines. Reject every other combination
  // before loading a design so a typo cannot silently run against unintended geometry.
  if (!opts.meshPath.empty() && source != StartupSource::Open) {
    return failure("window startup: --mesh requires --open");
  }
  if (!opts.importStl.empty() && source != StartupSource::PlateDemo) {
    return failure("window startup: --import-stl requires --plate-demo");
  }
  if (!opts.selectNode.empty() && source == StartupSource::None) {
    return failure("window startup: --select requires a startup source");
  }

  WindowStagingResult result;
  std::string error;

  switch (source) {
    case StartupSource::PlateDemo: {
      if (!loadDesign(app, opts.plateDemo, error)) {
        if (error == "cannot open design file: " + opts.plateDemo) {
          // Preserve the established --plate-demo stderr marker byte-for-byte.
          return failure("plate-demo: cannot open " + opts.plateDemo);
        }
        return failure("plate-demo: " + error);
      }
      if (app.plate.expectedMeshName.has_value() &&
          *app.plate.expectedMeshName == cryo::plate::kSampleMeshName) {
        app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                         std::string(cryo::plate::kSampleMeshName));
      }
      if (!opts.importStl.empty() && !importStlIntoApp(app, opts.importStl, error, opts.acceptLegacyBindings)) {
        return failure("plate-demo: import-stl: " + error);
      }
      app.setView(cryo::app::AppView::Platelab);
      result.startupRun = WindowStartupRun::DemoPlate;
      result.notices.push_back("plate-demo: staged '" + opts.plateDemo +
                               "'; Run fires when the engine is ready");
      break;
    }
    case StartupSource::DemoRun:
      if (!stageDemo(app, opts.demoRun, error)) {
        return failure("demo-run: " + error);
      }
      app.setView(cryo::app::AppView::Results);
      result.startupRun = WindowStartupRun::DemoCycle;
      result.notices.push_back("demo-run: staged '" + opts.demoRun +
                               "'; Run fires when the engine is ready");
      break;
    case StartupSource::LoadDemo:
      if (!stageDemo(app, opts.loadDemo, error)) {
        return failure("load-demo: " + error);
      }
      app.setView(cryo::app::AppView::Builder);
      result.notices.push_back("load-demo: staged '" + opts.loadDemo +
                               "' on the Builder view");
      break;
    case StartupSource::Open:
      if (!loadDesign(app, opts.openPath, error)) {
        return failure("open: " + error);
      }
      if (!opts.meshPath.empty() && !importStlIntoApp(app, opts.meshPath, error)) {
        return failure("open: mesh: " + error);
      }
      app.setView(cryo::app::AppView::Builder);
      result.notices.push_back("open: staged '" + opts.openPath + "' on the Builder view");
      if (!opts.meshPath.empty()) {
        result.notices.push_back("open: imported mesh '" + opts.meshPath + "'");
      }
      break;
    case StartupSource::None: break;
  }

  if (!opts.selectNode.empty()) {
    app.setSelectedNode(opts.selectNode);
    result.notices.push_back(std::string(sourceFlag(source)) + ": selected '" +
                             opts.selectNode + "'");
  }
  if (opts.ws.wsDemo) {
    app.setView(cryo::app::AppView::Workshop);
    result.notices.push_back("ws-demo: staged the Workshop view");
  }

  result.ok = true;
  return result;
}

}  // namespace cryostudio
