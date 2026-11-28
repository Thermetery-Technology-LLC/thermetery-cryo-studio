// ============================================================================================
// window_staging.cpp — bounded window-startup source and modifier policy.
// ============================================================================================
#include "window_staging.hpp"
#include "window_startup.hpp"

#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <utility>

#include "cli_options.hpp"
#include "export_write.hpp"
#include "plate_import.hpp"

#include "cryo/app/app_state.hpp"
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
  WindowDocumentSession session;
  return openStartupDesign(app, session, path, error);
}

// E17 1A.2: a staged demo is the same clean Untitled document replace as the menu's demo
// (openWindowDemo), so --load-demo and --demo-run start unmodified.
bool stageDemo(cryo::app::AppState& app, const std::string& id, std::string& error) {
  WindowDocumentSession session;
  return openWindowDemo(app, session, id, error);
}

}  // namespace

bool openStartupDesign(cryo::app::AppState& app, WindowDocumentSession& session,
                       const std::string& argPath, std::string& error) {
  // E17 1A.7 ([F] ruling 53): openWindowDesign reads UTF-8, a command-line path is in the native
  // encoding (the ANSI code page on Windows), so it is decoded once here, and the errors keep
  // naming the path as given.
  const std::optional<std::string> utf8Path = nativeArgToUtf8(argPath);
  if (!utf8Path.has_value()) {
    error = "cannot open design file: " + argPath;
    return false;
  }
  if (openWindowDesign(app, session, *utf8Path, error)) return true;
  if (*utf8Path != argPath) {
    for (const char* prefix : {"cannot open design file: ", "cannot read design file: "}) {
      if (error == prefix + *utf8Path) {
        error = prefix + argPath;
        break;
      }
    }
  }
  return false;
}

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
        // E18 [F] ruling 35 (2A.4): keeps a generator design's block when loadDesign already
        // staged the sample that design names.
        app.stageSamplePlate();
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
    case StartupSource::Open: {
      WindowDocumentSession session;
      if (!openStartupDesign(app, session, opts.openPath, error)) {
        return failure("open: " + error);
      }
      // E17 1A.2: no rebase after the mesh import. loadDesign took the saved baseline; the
      // imported mesh is not in that file, so --open --mesh starts modified (as do --plate-demo
      // with the sample mesh and --import-stl, which change the loaded plate the same way).
      if (!opts.meshPath.empty() && !importStlIntoApp(app, opts.meshPath, error)) {
        return failure("open: mesh: " + error);
      }
      result.activeDocumentPath=session.activeDocumentPath;
      app.setView(cryo::app::AppView::Builder);
      result.notices.push_back("open: staged '" + opts.openPath + "' on the Builder view");
      if (!opts.meshPath.empty()) {
        result.notices.push_back("open: imported mesh '" + opts.meshPath + "'");
      }
      break;
    }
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
