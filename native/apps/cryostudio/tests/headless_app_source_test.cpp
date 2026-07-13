// ============================================================================================
// headless_app_source_test.cpp — direct source precedence and diagnostic contract.
// ============================================================================================
#include <cstdio>
#include <string>

#include "cryo/app/app_state.hpp"
#include "headless_app_source.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  {
    cryo::app::AppState app;
    std::string error;
    const bool loaded = cryostudio::loadHeadlessAppSource(
        app, "r290-chiller-1kw", "__missing_design_must_not_be_opened__.json", error);
    check(loaded && !app.nodes.empty(), "demo source loads before an invalid design path");
  }
  {
    cryo::app::AppState app;
    std::string error;
    const bool loaded =
        cryostudio::loadHeadlessAppSource(app, "unknown-demo", "", error);
    check(!loaded &&
              error == "unknown demo id 'unknown-demo' (expected r290-chiller-1kw or "
                       "cascade-minus45-400w)",
          "unknown demo diagnostic is stable");
  }
  {
    cryo::app::AppState app;
    std::string error;
    const bool loaded = cryostudio::loadHeadlessAppSource(
        app, "", "__definitely_missing_cryo_design__.json", error);
    check(!loaded && error == "cannot open design file: __definitely_missing_cryo_design__.json",
          "missing design diagnostic is stable");
  }
  {
    cryo::app::AppState app;
    std::string error;
    const bool loaded = cryostudio::loadHeadlessAppSource(app, "", "", error);
    check(!loaded &&
              error == "no cycle source: pass --load-demo <id> or --open <design.json>",
          "missing source diagnostic is stable");
  }
  return failures == 0 ? 0 : 1;
}
