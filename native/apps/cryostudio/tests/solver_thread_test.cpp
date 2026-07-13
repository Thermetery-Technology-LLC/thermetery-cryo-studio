#include <chrono>
#include <cstdio>
#include <optional>
#include <thread>

#include "cryo/app/engine_coordinator.hpp"
#include "cryo/plate/sample.hpp"
#include "solver_thread.hpp"

namespace {
int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  failures++;
}

cryo::PlateSimInput sampleInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material = cryo::PlateMaterial{"copper", 390};
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  input.load.sources.push_back(cryo::HeatSourceRect{0.01, 0.01, 0.04, 0.04, 200, "test"});
  return input;
}
}  // namespace

int main() {
  cryostudio::SolverThread solver;
  check(!solver.busy(), "a new solver is idle");

  const cryo::app::EngineJobToken token{cryo::app::EngineJobKind::Plate, 42};
  solver.submitPlateAuto(sampleInput(), token);
  check(solver.busy(), "submit marks queued ownership busy before returning");
  const cryostudio::SolverThread::ProgressSnapshot queuedProgress = solver.progressSnapshot();
  check(queuedProgress.token == std::optional(token),
        "the queued progress snapshot carries the submitted generation token");

  std::optional<cryostudio::SolverThread::Done> done;
  for (int i = 0; i < 20000 && !done; ++i) {
    done = solver.takePlateAutoResult();
    if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  check(done.has_value() && done->result != nullptr, "the queued plate job publishes a result");
  check(done.has_value() && done->token == std::optional(token),
        "the completion preserves its generation token");
  const cryostudio::SolverThread::ProgressSnapshot finalProgress = solver.progressSnapshot();
  check(finalProgress.token == std::optional(token),
        "worker progress callbacks retain their source generation token");

  for (int i = 0; i < 2000 && solver.busy(); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  check(!solver.busy(), "busy clears after the batch only when no mailbox remains pending");
  return failures == 0 ? 0 : 1;
}
