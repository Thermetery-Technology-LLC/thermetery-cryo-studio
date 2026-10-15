// ============================================================================================
// main.cpp — Cryo Studio process entry point.
// ============================================================================================
#include <cstdio>
#include <optional>

#include "cli_options.hpp"
#include "crash_handler.hpp"
#include "headless_runner.hpp"
#include "window_app.hpp"

int main(int argc, char** argv) {
  // First thing, before any thread exists: crash reports land in %APPDATA%\CryoStudio\crashes.
  cryostudio::crash::installCrashHandler("cryostudio crashlog build " __DATE__ " " __TIME__);
  const cryostudio::Options opts = cryostudio::parseArgs(argc, argv);
  if (!opts.parseError.empty()) {
    std::fprintf(stderr, "%s\n", opts.parseError.c_str());
    return 2;
  }
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.frameLimited) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  if (const std::optional<int> result = cryostudio::runHeadlessCommand(opts)) return *result;
  return cryostudio::runWindowedApp(opts);
}
