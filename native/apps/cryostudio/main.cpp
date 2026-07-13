// ============================================================================================
// main.cpp — Cryo Studio process entry point.
// ============================================================================================
#include <cstdio>
#include <optional>

#include "cli_options.hpp"
#include "headless_runner.hpp"
#include "window_app.hpp"

int main(int argc, char** argv) {
  const cryostudio::Options opts = cryostudio::parseArgs(argc, argv);
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.frameLimited) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  if (const std::optional<int> result = cryostudio::runHeadlessCommand(opts)) return *result;
  return cryostudio::runWindowedApp(opts);
}
