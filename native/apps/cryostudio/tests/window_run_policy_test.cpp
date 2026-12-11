// ============================================================================================
// window_run_policy_test.cpp — async cycle navigation intent is generation-owned.
// ============================================================================================
#include <cstdio>

#include "ui/chrome_state.hpp"
#include "window_run_policy.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

cryo::app::EngineJobToken cycleToken(uint64_t generation) {
  return {cryo::app::EngineJobKind::Cycle, generation};
}

}  // namespace

int main() {
  cryostudio::CycleCompletionPolicy policy;

  check(!policy.consume(cycleToken(1)).has_value(), "no run has no navigation intent");

  const cryostudio::ui::WorkspaceRunRequest builder{
      cryo::app::EngineJobKind::Cycle, cryo::app::AppView::Builder};
  policy.started(cycleToken(1), builder.keepWorkspaceOnCycleCompletion());
  const std::optional<bool> topBar = policy.consume(cycleToken(1));
  check(topBar.has_value() && !*topBar, "top-bar run retains navigate-to-Results intent");
  check(!policy.consume(cycleToken(1)).has_value(), "completion intent is consumed once");

  policy.started(cycleToken(2), /*stay=*/true);
  check(!policy.consume(cycleToken(1)).has_value(),
        "stale completion cannot consume the active generation");
  const std::optional<bool> workshop = policy.consume(cycleToken(2));
  check(workshop.has_value() && *workshop, "Workshop HUD run retains stay intent");

  policy.started(cycleToken(3), /*stay=*/true);
  policy.started(cycleToken(4), /*stay=*/false);
  check(!policy.consume(cycleToken(3)).has_value(), "new generation replaces old intent");
  const std::optional<bool> latest = policy.consume(cycleToken(4));
  check(latest.has_value() && !*latest, "latest generation owns completion intent");

  const cryostudio::ui::WorkspaceRunRequest plateMenu{
      cryo::app::EngineJobKind::Cycle, cryo::app::AppView::Platelab};
  policy.started(cycleToken(5), plateMenu.keepWorkspaceOnCycleCompletion());
  check(policy.consume(cycleToken(5)) == true, "Plate Lab's Simulate > Run cycle retains its workspace");

  return failures == 0 ? 0 : 1;
}
