// ============================================================================================
// window_frame_renderer_test.cpp — pure frame-loop admission/counting policy.
// ============================================================================================
#include <cstdio>

#include "window_frame_renderer.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

}  // namespace

int main() {
  using cryostudio::FrameOutcome;
  using cryostudio::ZeroExtentAction;

  check(cryostudio::zeroExtentAction(false) == ZeroExtentAction::Wait,
        "an interactive minimized window waits for a usable extent");
  check(cryostudio::zeroExtentAction(true) == ZeroExtentAction::Fail,
        "a bounded frame gate fails instead of spinning forever at zero extent");
  check(cryostudio::countsAsPresented(FrameOutcome::Presented),
        "a successful present advances the frame count");
  check(!cryostudio::countsAsPresented(FrameOutcome::Rebuild),
        "an out-of-date swapchain does not false-green the frame count");
  check(!cryostudio::countsAsPresented(FrameOutcome::Fatal),
        "a fatal render failure does not false-green the frame count");

  return failures == 0 ? 0 : 1;
}
