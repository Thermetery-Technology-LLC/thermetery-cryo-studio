// ============================================================================================
// workshop_view_state_test.cpp — instance ownership and asymmetric unmount reset contract.
// ============================================================================================
#include <cstdio>

#include "ui/workshop/workshop_view_state.hpp"

namespace {
int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}
}  // namespace

int main() {
  cryostudio::ui::WorkshopAdapterState first;
  cryostudio::ui::WorkshopAdapterState second;
  check(first.renderWidth == -1 && first.renderHeight == -1 && !first.resizeFailed &&
            !first.leftCaptured && !first.doubleClickPending && !first.panCaptured &&
            !first.hudCollapsed,
        "adapter defaults start with an invalid target and no transient input");

  first.renderWidth = 800;
  first.renderHeight = 600;
  first.resizeFailed = true;
  first.leftCaptured = true;
  first.doubleClickPending = true;
  first.panCaptured = true;
  first.hudCollapsed = true;
  check(second.renderWidth == -1 && !second.leftCaptured && !second.hudCollapsed,
        "separate view instances do not share process-global adapter state");

  first.resetGestureCapture();
  check(!first.leftCaptured && !first.doubleClickPending && !first.panCaptured,
        "unmount reset clears every pointer capture");
  check(first.renderWidth == 800 && first.renderHeight == 600 && first.resizeFailed &&
            first.hudCollapsed,
        "unmount reset retains renderer cache/failure and the session HUD preference");

  first.invalidateRenderTarget();
  check(first.renderWidth == -1 && first.renderHeight == -1 && !first.resizeFailed,
        "renderer replacement invalidates dimensions and clears the old failure");
  check(first.hudCollapsed, "renderer replacement does not reset the HUD preference");

  return failures == 0 ? 0 : 1;
}
