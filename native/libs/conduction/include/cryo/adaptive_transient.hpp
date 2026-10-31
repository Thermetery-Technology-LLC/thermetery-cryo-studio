#pragma once
#include "cryo/adaptive_diffusion.hpp"
#include <cstdint>
#include <optional>

namespace cryo::conduction::adaptive {
// Fixed-mesh candidate only. No channel, source-body or plate-mode capability is implied.
struct DiffusionTimeStep {
  double dt{0}; // s; boundary/source values are backward-Euler endpoint values
  std::optional<std::vector<double>> cellPower; // W; absent uses base, empty means zero
  std::optional<std::vector<DiffusionBoundary>> boundary; // absent uses base, empty adiabatic
};
// Compact endpoint source program; weights are nonnegative normalized physical patch shares.
struct DiffusionNeumannProgram {
  std::vector<std::pair<size_t,double>> weights;
  std::vector<double> powers; // W, exactly one endpoint value per step
};
struct DiffusionTransientInput {
  DiffusionInput base; // must not already contain a mass/time/history trio
  std::vector<double> cellCapacity; // positive finite J/K for every cell
  std::optional<std::vector<double>> initialCellTemperature; // K; absent requests a steady seed
  std::vector<DiffusionTimeStep> steps;
  std::vector<DiffusionNeumannProgram> neumannPrograms;
  size_t maxScheduleBytes{64*1024*1024}; // owned schedule/program payload cap, before snapshot copy
  size_t keyframeEvery{10};
  size_t maxSteps{20000};
  size_t maxStoredTemperatures{8000000}; // deterministic keyframe storage budget
};
struct DiffusionTimeLedger {
  double timeS{0};
  double sourceEnergy{0}; // J, signed endpoint power integral over this step
  double boundaryEnergy{0}; // J, signed OUTWARD independently reconstructed patch flux integral
  double storedEnergy{0}; // J, independently summed capacity * cell-temperature change
  double imbalance{0}; // source - boundary - stored, not a forced conservation assignment
};
struct DiffusionTimeKeyframe {
  size_t completedSteps{0};
  std::vector<double> cellTemperature;
};
enum class DiffusionTransientStatus { Complete, Invalid, Failed, Cancelled, BudgetExceeded, AllocationFailed };
struct DiffusionTransientResult {
  DiffusionTransientStatus status{DiffusionTransientStatus::Invalid};
  std::string message;
  // Original owned schedule/policy snapshot: replay cannot accidentally use an edited design.
  std::shared_ptr<const DiffusionTransientInput> specification;
  std::string meshFingerprint;
  std::vector<DiffusionTimeLedger> ledger; // completed steps only; no interpolated steps
  std::vector<DiffusionTimeKeyframe> keyframes; // seed, deterministic cadence, last completed
  std::optional<DiffusionResult> lastStep; // absent for an explicit seed before any solve
  double sourceEnergy{0}, boundaryEnergy{0}, storedEnergy{0}, imbalance{0}; // cumulative J
  bool ok() const { return status == DiffusionTransientStatus::Complete; }
};
using DiffusionTimeObserver = std::function<bool(size_t completedSteps, size_t totalSteps,
    const DiffusionResult&, const DiffusionTimeLedger&)>;
using DiffusionTimeProgress = std::function<void(size_t completedSteps, size_t totalSteps)>;
DiffusionTransientResult runDiffusionTransient(const DiffusionTransientInput&,
    const std::function<bool()>& cancelled = {}, const DiffusionTimeProgress& progress = {},
    const DiffusionTimeObserver& observer = {});
struct DiffusionTransientReplay {
  DiffusionTransientStatus status{DiffusionTransientStatus::Invalid};
  std::string message;
  size_t completedSteps{0};
  std::vector<double> cellTemperature;
  std::optional<DiffusionResult> field; // explicit initial temperatures are not a solved field
};
// Re-solves from a prior completed keyframe on the original fixed mesh and exact step schedule.
// No interpolation; cancellation/failure exposes no partial replay field.
DiffusionTransientReplay replayDiffusionTransient(const DiffusionTransientResult&, size_t completedSteps,
    const std::function<bool()>& cancelled = {});
} // namespace cryo::conduction::adaptive
