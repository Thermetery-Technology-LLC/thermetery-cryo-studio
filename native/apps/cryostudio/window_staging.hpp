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
struct WindowDocumentSession;

struct WindowStagingResult {
  bool ok{false};
  std::string error;
  std::optional<std::string> activeDocumentPath;
  WindowStartupRun startupRun{WindowStartupRun::None};
  /// Complete stdout marker lines, without trailing newlines.
  std::vector<std::string> notices;
};

/// E17 1A.7 ([F] ruling 53): open the design a command-line flag (--open, --plate-demo) names.
/// `argPath` is in the native argument encoding (the ANSI code page on Windows, bytes on POSIX);
/// it is decoded once with nativeArgToUtf8 and handed to openWindowDesign, which reads UTF-8. A
/// path that cannot be decoded fails with "cannot open design file: <argPath>", and a failed open
/// names `argPath` as given.
bool openStartupDesign(cryo::app::AppState& app, WindowDocumentSession& session,
                       const std::string& argPath, std::string& error);

/// Validate and execute the window-only startup staging encoded by `opts`.
///
/// With no source and no source-dependent modifier this is a successful no-op. `--ws-demo`
/// remains valid in that case and changes only the final view. On failure `error` is suitable
/// for stderr as-is and no startup Run is selected.
WindowStagingResult stageWindowStartup(cryo::app::AppState& app, const Options& opts);

}  // namespace cryostudio
