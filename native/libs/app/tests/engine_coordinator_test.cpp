#include "cryo/app/engine_coordinator.hpp"

#include "golden.hpp"

using cryo::testing::check;
using cryo::testing::exitCode;
using namespace cryo::app;

int main() {
  const EngineCoordinator booting;
  check(workerStatus(booting) == WorkerStatus::Booting, "default coordinator is booting");
  check(!startEngineJob(booting, EngineJobKind::Cycle).has_value(),
        "booting coordinator refuses work");

  const EngineCoordinator ready = setEngineAvailability(booting, EngineAvailability::Ready);
  check(workerStatus(ready) == WorkerStatus::Ready, "ready availability derives ready status");

  const auto first = startEngineJob(ready, EngineJobKind::Cycle);
  check(first.has_value(), "ready coordinator admits the first job");
  check(first && first->token == EngineJobToken{EngineJobKind::Cycle, 1},
        "first claim receives generation one");
  check(first && workerStatus(first->coordinator) == WorkerStatus::Busy,
        "an active claim derives busy status");
  check(first && first->coordinator.availability == EngineAvailability::Ready,
        "activity does not overwrite availability");
  check(first && !startEngineJob(first->coordinator, EngineJobKind::Plate).has_value(),
        "an active cycle refuses a conflicting plate job");

  const EngineJobToken stale{EngineJobKind::Cycle, 99};
  const EngineCoordinator stillOwned = finishEngineJob(first->coordinator, stale);
  check(stillOwned.active == first->coordinator.active,
        "a stale completion cannot release the current owner");

  const EngineCoordinator released = finishEngineJob(first->coordinator, first->token);
  check(workerStatus(released) == WorkerStatus::Ready, "the owner releases back to ready");
  const auto second = startEngineJob(released, EngineJobKind::Plate);
  check(second && second->token == EngineJobToken{EngineJobKind::Plate, 2},
        "the next admitted job advances the generation");

  const EngineCoordinator failed =
      setEngineAvailability(released, EngineAvailability::Error);
  check(workerStatus(failed) == WorkerStatus::Error, "error availability derives error status");
  check(!startEngineJob(failed, EngineJobKind::Plate).has_value(),
        "an errored coordinator refuses work");

  return exitCode();
}
