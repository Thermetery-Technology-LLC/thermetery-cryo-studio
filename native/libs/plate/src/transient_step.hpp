// Internal ownership of the per-step backward-Euler load vector and ConductionProblem.
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "cryo/plate/transient.hpp"
#include "cryo/plate/channels/singlePhase/couple.hpp"
#include "cryo/plate/voxelize.hpp"
#include "simulate_prep.hpp"

namespace cryo::plate::transient_detail {

namespace cc = cryo::conduction;

struct StepOutcome {
  cc::ConductionSolution sol;
  double appliedW{0};
  double dtS{0};
  double tS{0};
  std::optional<SinglePhaseCoupleOutcome> water;
};

/// One detailed water solve at the scheduled cold loads. Empty prevT selects the steady seed.
StepOutcome solveWaterStep(SinglePhaseCoupleArgs& args, const simprep::PreparedPlate& prep,
                          const std::vector<const PowerProfile*>& profiles, double tS, double dtS,
                          const std::shared_ptr<const std::vector<double>>& prevT);

/// Rebuild the step's Neumann loads IN PLACE — cleared, then refilled track by track, cell by
/// cell, in the same order — and report the total applied power. Reusing a caller's buffer
/// reuses its CAPACITY only: every element is rewritten from scratch, so what assembly reads is
/// element-for-element what a freshly built vector would have carried.
void buildStepLoads(const simprep::PreparedPlate& prep,
                    const std::vector<const PowerProfile*>& trackProfile, double tS,
                    std::vector<cc::NeumannSource>& neumann, double& appliedW);

/// Per-march owner of the backward-Euler ConductionProblem.
///
/// Everything that does not move between steps — grid dims, dx, k, the solid mask, tolerances,
/// rhoCp, and the Robin set of the CURRENT macro window — is set once, on construction (or on
/// setRobin, for the dynamic-pool posture whose BC is rebuilt at window boundaries). A step
/// rewrites only what actually changes: the Neumann loads (in place), dt, and the Tⁿ handoff.
///
/// Tⁿ arrives as a shared frozen field and is installed on BOTH `initialT` (the warm start) and
/// `prevT` (the D-E9-3 mass term) — one buffer serving both roles by refcount, where the
/// pre-ownership code copied the caller's vector twice per step. At 25.5M cells that pair of
/// copies alone was ~408 MB of memcpy + allocation per step, on top of the ~25.5 MB mask copy
/// the march now makes exactly once, before the seed solve.
///
/// The mask arrives ALREADY FROZEN and is expected to be the very buffer the march's seed solve
/// used (MarchContext::solidMask): same backend, same pointer, so the backend's AssemblyCache
/// matches it by identity from step 1 instead of content-scanning the mask on every solve.
///
/// LIFETIME: `backend` must outlive the solver, and every buffer handed to `step()` must stay
/// alive until the call returns (the shared_ptr guarantees it).
class StepSolver {
 public:
  StepSolver(const VoxelGrid& grid, std::shared_ptr<const std::vector<std::uint8_t>> solid,
             double k, double tolerance, int64_t maxIterations, double rhoCp,
             cc::ConductionBackend* backend, int threadCount);

  /// Install the Robin set for the current macro window. Call once before the first step, and
  /// again after anything rebuilds the march's frozen set (the dynamic-pool boundary update).
  void setRobin(const std::vector<cc::RobinFace>& robin);

  /// Solve step `stepIndex` (1-based) from Tⁿ = `*prevT`.
  StepOutcome step(const TransientSchedule& schedule, const simprep::PreparedPlate& prep,
                   const std::vector<const PowerProfile*>& trackProfile, int64_t stepIndex,
                   const std::shared_ptr<const std::vector<double>>& prevT,
                   SinglePhaseCoupleArgs* water = nullptr);

 private:
  cc::ConductionBackend* backend_{nullptr};
  int threadCount_{0};
  cc::ConductionProblem problem_;
};

}  // namespace cryo::plate::transient_detail
