// ============================================================================================
// window_staging.hpp — pure-ish startup policy for the native windowed shell.
//
// File I/O and AppState mutation live behind one structured result so window_app.cpp only has
// to print diagnostics/notices and retain one typed one-shot Run intent. Source selection is
// explicit: at most one of --plate-demo, --demo-run, --load-demo, and --open may be supplied.
// ============================================================================================
#pragma once

#include <string>
#include <optional>
#include <vector>

#include "window_startup_run.hpp"

namespace cryo::app {
class AppState;
}

namespace cryostudio {

struct Options;

struct WindowStagingResult {
  bool ok{false};
  std::string error;
  std::optional<std::string> activeDocumentPath;
  WindowStartupRun startupRun{WindowStartupRun::None};
  /// Complete stdout marker lines, without trailing newlines.
  std::vector<std::string> notices;
};

/// Validate and execute the window-only startup staging encoded by `opts`.
///
/// With no source and no source-dependent modifier this is a successful no-op. `--ws-demo`
/// remains valid in that case and changes only the final view. On failure `error` is suitable
/// for stderr as-is and no startup Run is selected.
WindowStagingResult stageWindowStartup(cryo::app::AppState& app, const Options& opts);

}  // namespace cryostudio
