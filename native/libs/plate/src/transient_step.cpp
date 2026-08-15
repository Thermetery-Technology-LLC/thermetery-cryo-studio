// ============================================================================================
// transient_step.cpp — owned per-step transient load vector and backward-Euler solve assembly.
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

StepOutcome solveStep(const TransientSchedule& schedule, const simprep::PreparedPlate& prep,
                      const std::vector<const PowerProfile*>& trackProfile, double k,
                      double tolerance, int64_t maxIterations,
                      const std::vector<cc::RobinFace>& robin, double rhoCp,
                      cc::ConductionBackend* backend, int threadCount, int64_t stepIndex,
                      const std::vector<double>& prevT) {
  StepOutcome outcome;
  outcome.tS = schedule.timeS[static_cast<std::size_t>(stepIndex - 1)];
  const double previousTime =
      stepIndex >= 2 ? schedule.timeS[static_cast<std::size_t>(stepIndex - 2)] : 0.0;
  outcome.dtS = outcome.tS - previousTime;
  // Intentionally a fresh vector: no buffer-reuse claim is made without an end-to-end
  // byte-equivalence proof through every backend's ConductionProblem ownership path.
  std::vector<cc::NeumannSource> neumann;
  buildStepLoads(prep, trackProfile, outcome.tS, neumann, outcome.appliedW);
  const VoxelGrid& grid = prep.grid();
  cc::ConductionProblem problem;
  problem.nx = grid.nx;
  problem.ny = grid.ny;
  problem.nz = grid.nz;
  problem.dx = grid.dx;
  problem.solid = std::make_shared<const std::vector<std::uint8_t>>(grid.solid);
  problem.k = k;
  problem.robin = robin;
  problem.neumann = std::move(neumann);
  problem.tolerance = tolerance;
  problem.maxIterations = maxIterations;
  // C1 is plumbing only: these stay the two independent copies the plain-vector version made.
  // Collapsing them onto ONE shared buffer (and hoisting the solid mask out of the per-step
  // problem entirely) is the march restructure, not the type change.
  problem.initialT = std::make_shared<const std::vector<double>>(prevT);  // warm start from Tⁿ
  problem.rhoCp = rhoCp;
  problem.dt = outcome.dtS;
  problem.prevT = std::make_shared<const std::vector<double>>(prevT);  // D-E9-3 mass-term Tⁿ
  outcome.sol = backend->solve(problem, threadCount);
  return outcome;
}

}  // namespace cryo::plate::transient_detail
