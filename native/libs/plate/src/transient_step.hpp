// Internal ownership of the per-step backward-Euler load vector and ConductionProblem.
#pragma once

#include <cstdint>
#include <vector>

#include "cryo/plate/transient.hpp"
#include "simulate_prep.hpp"

namespace cryo::plate::transient_detail {

namespace cc = cryo::conduction;

struct StepOutcome {
  cc::ConductionSolution sol;
  double appliedW{0};
  double dtS{0};
  double tS{0};
};

/// The vector intentionally remains per-step-owned: changing its allocation/reuse lifetime
/// needs a byte-equivalence proof for the backend and is not part of this structural split.
void buildStepLoads(const simprep::PreparedPlate& prep,
                    const std::vector<const PowerProfile*>& trackProfile, double tS,
                    std::vector<cc::NeumannSource>& neumann, double& appliedW);

StepOutcome solveStep(const TransientSchedule& schedule, const simprep::PreparedPlate& prep,
                      const std::vector<const PowerProfile*>& trackProfile, double k,
                      double tolerance, int64_t maxIterations,
                      const std::vector<cc::RobinFace>& robin, double rhoCp,
                      cc::ConductionBackend* backend, int threadCount, int64_t stepIndex,
                      const std::vector<double>& prevT);

}  // namespace cryo::plate::transient_detail
