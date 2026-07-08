// ============================================================================================
// workshop_cli.cpp — N8.0 SKELETON STUB. The Wave-3 gate-infra lane replaces these bodies per
// the workshop_cli.hpp contract (dump/check/image/e2e + autoRouteAll). Loud failure until
// then: the flags parse, and invoking them reports not-implemented with exit 1 (never a
// silent no-op — stuck-report rule).
// ============================================================================================
#include "workshop_cli.hpp"

#include <cstdio>

namespace cryostudio::workshop {

int autoRouteAll(cryo::app::AppState& app) {
  (void)app;
  std::fprintf(stderr, "workshop: --auto-route not implemented yet (N8 gate-infra lane)\n");
  return 1;
}

int runWorkshopCli(cryo::app::AppState& app, const WorkshopCliOptions& opts) {
  (void)app;
  (void)opts;
  std::fprintf(stderr, "workshop: headless workshop modes not implemented yet (N8 gate-infra lane)\n");
  return 1;
}

}  // namespace cryostudio::workshop
