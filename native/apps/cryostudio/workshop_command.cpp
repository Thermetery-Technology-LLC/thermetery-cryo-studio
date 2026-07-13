// ============================================================================================
// workshop_command.cpp — source loading and delegation for headless Workshop modes.
// ============================================================================================
#include "workshop_command.hpp"

#include <cstdio>
#include <string>

#include "cli_options.hpp"
#include "cryo/app/app_state.hpp"
#include "headless_app_source.hpp"
#include "workshop_cli.hpp"

namespace cryostudio {

int runWorkshopCommand(const Options& opts) {
  cryo::app::AppState app;
  std::string loadError;
  if (!loadHeadlessAppSource(app, opts.loadDemo, opts.openPath, loadError)) {
    std::fprintf(stderr, "workshop: %s\n", loadError.c_str());
    return 1;
  }
  return workshop::runWorkshopCli(app, opts.ws);
}

}  // namespace cryostudio
