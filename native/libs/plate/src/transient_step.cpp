// ============================================================================================
// transient_step.cpp — the march-owned backward-Euler load vector and ConductionProblem.
//
// BUFFER REUSE — the proof that authorizes it. This file used to refuse to reuse anything
// ("no buffer-reuse claim is made without an end-to-end byte-equivalence proof through every
// backend's ConductionProblem ownership path"), and rebuilt a whole ConductionProblem — mask,
// warm start, and Tⁿ — from scratch on every step. That proof now exists:
//
//   * OWNERSHIP. `solid`/`initialT`/`prevT` are `shared_ptr<const std::vector<...>>` and are
//     FROZEN AFTER HANDOFF (cryo/conduction.hpp). assemble.cpp is their only consumer; it
//     reads them inside assembly and neither backend retains a pointer into them past solve()
//     (the CPU engine copies into the assembled system; the GPU engine uploads and keeps only
//     device buffers). So a buffer shared by many problems cannot be observed changing, and a
//     problem reused across steps cannot carry stale state — every field a step reads is
//     rewritten by that step.
//   * VALUES. The reused Neumann vector is cleared and refilled in the same track/cell order,
//     so assembly's face-order accumulation sees the identical addend sequence. Sharing ONE Tⁿ
//     buffer between `initialT` and `prevT` is a refcount where there were two copies of the
//     same bytes: the two fields are read independently and never compared, so the assembled
//     diag/b/x0 are bit-identical either way.
//   * EVIDENCE. Dump-SHA matrix (the a14a232 protocol) against a pre-change binary:
//     --dump-transient-json (plate-e9-transient-gpu + --plate-use-sample), --dump-plate-json
//     and --dump-3d, each across CRYO_HOST_THREADS ∈ {1,3,20,unset} × backends {cpu,gpu} —
//     every leg byte-identical, including the GPU steady dump and the GPU transient's
//     ring-vs-re-march verdict. Gates: plate::transient (replay 1v4, ring-vs-re-march, cancel,
//     pool, gamma bitwise), cryostudio::transient_cli and ::transient_cli_gpu (the N-5 ring
//     gate), cryostudio::transient_golden, cpu::conduction_{transient,anchor,determinism,
//     golden,assembly_cache}, the gpu_cg_* suites, every steady plate/coupled golden, and
//     cryoparity. Recorded in the dated PLAN-v2 amendment for this change set.
//
// What is still deliberately NOT reused: the per-step StepOutcome's solution field, which the
// march moves onward into its own shared chain (see transient.cpp), and the Robin set, which
// only a macro-window boundary may replace.
// ============================================================================================
#include "transient_step.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace cryo::plate::transient_detail {

void buildStepLoads(const simprep::PreparedPlate& prep,
                    const std::vector<const PowerProfile*>& trackProfile, double tS,
                    std::vector<cc::NeumannSource>& neumann, double& appliedW) {
  neumann.clear();
  appliedW = 0;
  for (std::size_t i = 0; i < prep.loadTracks.size(); ++i) {
    const simprep::LoadTrack& track = prep.loadTracks[i];
    const PowerProfile* profile = trackProfile[i];
    const double power = profile != nullptr ? evalProfileLeft(*profile, tS) : track.rect->power;
    const double perCell = power / static_cast<double>(track.cells.size());
    for (int64_t cell : track.cells) neumann.push_back({cell, perCell});
    appliedW += power;
  }
}

StepOutcome solveWaterStep(SinglePhaseCoupleArgs& args, const simprep::PreparedPlate& prep,
                          const std::vector<const PowerProfile*>& profiles, double tS, double dtS,
                          const std::shared_ptr<const std::vector<double>>& prevT) {
  args.dt = dtS;
  args.prevT = prevT;
  args.loadFaceMask = prep.loadFaceMask.empty() ? nullptr : &prep.loadFaceMask;
  args.neumann.clear();
  args.appliedPower = 0;
  auto stages = prep.tecTracks;
  std::size_t stageIndex = 0;
  for (std::size_t i = 0; i < prep.loadTracks.size(); ++i) {
    const auto& track = prep.loadTracks[i];
    const double watts = profiles[i] ? evalProfileLeft(*profiles[i], tS) : track.rect->power;
    args.appliedPower += watts;
    // Preparation emits the load and TEC tracks in source order. Retain original rectangle
    // identity for the contact-temperature series even when labels repeat.
    if (stageIndex < stages.size() && stages[stageIndex].rect == track.rect) {
      stages[stageIndex++].Qdie = watts;
    } else {
      const double perCell = watts / static_cast<double>(track.cells.size());
      for (const auto cell : track.cells) args.neumann.push_back({cell, perCell});
    }
  }
  std::optional<TecFold> fold;
  if (!stages.empty()) fold.emplace(std::move(stages), args.neumann, 1.0);
  args.tecFold = fold ? &*fold : nullptr;
  // E19 run window (P8): the march-owned args point at this call's `fold` and hold Tⁿ only for
  // the duration of the call. Declared after `fold`, this restorer clears both when the call
  // ends, on a return or when a SolveCancelled from the backend's solve monitor unwinds out of
  // runSinglePhaseChannels, so args.tecFold never outlives the TecFold it points at.
  struct ArgsRestorer {
    SinglePhaseCoupleArgs& target;
    explicit ArgsRestorer(SinglePhaseCoupleArgs& a) : target(a) {}
    ArgsRestorer(const ArgsRestorer&) = delete;
    ArgsRestorer& operator=(const ArgsRestorer&) = delete;
    ~ArgsRestorer() {
      target.tecFold = nullptr;
      target.prevT.reset();
    }
  };
  StepOutcome step;
  step.tS = tS;
  step.dtS = dtS;
  {
    const ArgsRestorer restore{args};
    step.water = runSinglePhaseChannels(args);
  }
  step.appliedW = step.water->appliedPower;
  step.sol = std::move(step.water->sol);
  if (!step.water->ok) {
    step.sol.ok = false;
    if (!step.water->warnings.empty()) step.sol.error = step.water->warnings.back().message;
  }
  return step;
}

StepSolver::StepSolver(const VoxelGrid& grid,
                       std::shared_ptr<const std::vector<std::uint8_t>> solid, double k,
                       double tolerance, int64_t maxIterations, double rhoCp,
                       cc::ConductionBackend* backend, int threadCount)
    : backend_(backend), threadCount_(threadCount) {
  problem_.nx = grid.nx;
  problem_.ny = grid.ny;
  problem_.nz = grid.nz;
  problem_.dx = grid.dx;
  // The march's ONE frozen mask, shared — not re-copied here. Because it is the same buffer the
  // seed solve primed the backend's AssemblyCache with, topologyMatches answers by pointer
  // identity from step 1 and never re-scans the mask (assemble.cpp).
  problem_.solid = std::move(solid);
  problem_.k = k;
  problem_.tolerance = tolerance;
  problem_.maxIterations = maxIterations;
  problem_.rhoCp = rhoCp;
}

void StepSolver::setRobin(const std::vector<cc::RobinFace>& robin) { problem_.robin = robin; }

StepOutcome StepSolver::step(const TransientSchedule& schedule,
                             const simprep::PreparedPlate& prep,
                             const std::vector<const PowerProfile*>& trackProfile,
                             int64_t stepIndex,
                             const std::shared_ptr<const std::vector<double>>& prevT,
                             SinglePhaseCoupleArgs* water) {
  StepOutcome outcome;
  outcome.tS = schedule.timeS[static_cast<std::size_t>(stepIndex - 1)];
  const double previousTime =
      stepIndex >= 2 ? schedule.timeS[static_cast<std::size_t>(stepIndex - 2)] : 0.0;
  outcome.dtS = outcome.tS - previousTime;
  if (water) return solveWaterStep(*water, prep, trackProfile, outcome.tS, outcome.dtS, prevT);
  buildStepLoads(prep, trackProfile, outcome.tS, problem_.neumann, outcome.appliedW);
  problem_.dt = outcome.dtS;
  problem_.initialT = prevT;  // warm start from Tⁿ
  problem_.prevT = prevT;     // the D-E9-3 mass-term Tⁿ — the SAME buffer, held by refcount
  outcome.sol = backend_->solve(problem_, threadCount_);
  return outcome;
}

}  // namespace cryo::plate::transient_detail
