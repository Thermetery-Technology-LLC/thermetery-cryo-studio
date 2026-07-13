// ============================================================================================
// engine_coordinator.hpp — single-worker availability + top-level job ownership.
// Native mirror of src/store/engineCoordinator.ts. Pure value transitions only.
// ============================================================================================
#pragma once

#include <cstdint>
#include <optional>

namespace cryo::app {

enum class EngineAvailability : uint8_t { Booting, Ready, Error };
enum class EngineJobKind : uint8_t { Cycle, Plate };
enum class WorkerStatus : uint8_t { Booting, Ready, Busy, Error };

inline constexpr const char* toString(WorkerStatus status) {
  switch (status) {
    case WorkerStatus::Booting: return "booting";
    case WorkerStatus::Ready: return "ready";
    case WorkerStatus::Busy: return "busy";
    case WorkerStatus::Error: return "error";
  }
  return "booting";
}

struct EngineJobToken {
  EngineJobKind kind{EngineJobKind::Cycle};
  uint64_t generation{0};

  bool operator==(const EngineJobToken&) const = default;
};

struct EngineCoordinator {
  EngineAvailability availability{EngineAvailability::Booting};
  uint64_t nextGeneration{1};
  std::optional<EngineJobToken> active;
};

struct StartedEngineJob {
  EngineCoordinator coordinator;
  EngineJobToken token;
};

inline WorkerStatus workerStatus(const EngineCoordinator& coordinator) {
  if (coordinator.active.has_value()) return WorkerStatus::Busy;
  switch (coordinator.availability) {
    case EngineAvailability::Booting: return WorkerStatus::Booting;
    case EngineAvailability::Ready: return WorkerStatus::Ready;
    case EngineAvailability::Error: return WorkerStatus::Error;
  }
  return WorkerStatus::Booting;
}

inline EngineCoordinator setEngineAvailability(EngineCoordinator coordinator,
                                               EngineAvailability availability) {
  coordinator.availability = availability;
  return coordinator;
}

inline std::optional<StartedEngineJob> startEngineJob(const EngineCoordinator& coordinator,
                                                      EngineJobKind kind) {
  if (coordinator.availability != EngineAvailability::Ready || coordinator.active.has_value()) {
    return std::nullopt;
  }
  const EngineJobToken token{kind, coordinator.nextGeneration};
  EngineCoordinator next = coordinator;
  next.nextGeneration++;
  next.active = token;
  return StartedEngineJob{next, token};
}

inline bool ownsEngineJob(const EngineCoordinator& coordinator, const EngineJobToken& token) {
  return coordinator.active.has_value() && *coordinator.active == token;
}

inline EngineCoordinator finishEngineJob(EngineCoordinator coordinator,
                                         const EngineJobToken& token) {
  if (ownsEngineJob(coordinator, token)) coordinator.active = std::nullopt;
  return coordinator;
}

}  // namespace cryo::app
