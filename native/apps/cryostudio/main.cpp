// ============================================================================================
// main.cpp — Cryo Studio process entry point.
// ============================================================================================
#include <cstdio>
#include <optional>

#ifdef _WIN32
#include <windows.h>
#endif

#include "cli_options.hpp"
#include "crash_handler.hpp"
#include "headless_runner.hpp"
#include "window_app.hpp"

int main([[maybe_unused]] int argc, [[maybe_unused]] char** argv) {
  // First thing, before any thread exists: crash reports land in %APPDATA%\CryoStudio\crashes.
  cryostudio::crash::installCrashHandler("cryostudio crashlog build " __DATE__ " " __TIME__);
#ifdef _WIN32
  const cryostudio::Options opts = cryostudio::parseWindowsCommandLine(GetCommandLineW());
#else
  const cryostudio::Options opts = cryostudio::parseArgs(argc, argv);
#endif
  if (!opts.parseError.empty()) {
    std::fprintf(stderr, "%s\n", opts.parseError.c_str());
    return 2;
  }
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.frameLimited) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  if (const std::optional<int> result = cryostudio::runHeadlessCommand(opts)) return *result;
  return cryostudio::runWindowedApp(opts);
}
