// SIMPLEC on a single straight bore (alpha plan 4).
#pragma once

#include <array>
#include <vector>

#include "cg_cpu.hpp"
#include "projection.hpp"

namespace e19a {

/// Per-run pressure operator. Topology is fixed, face conductances are refreshed
/// from the three relaxed momentum matrices on every outer iteration.
class SimplecPressure {
 public:
  SimplecPressure(const Geometry&, const Mac&, const Props&, double alphaU);
  void relax(int axis, const std::vector<double>& u, Op7&, std::vector<double>& rhs, MatrixViolations&);
  PoissonWrapper::Out correct(Pool&, const std::vector<double>& div, std::vector<double>& phi, Flow& star);

 private:
  const Geometry& g_;
  const Mac& mac_;
  double alphaU_, rhoDx2_;
  std::array<std::vector<double>, 3> conductance_;
  cryo::conduction::AssembledSystem A_;
  cryo::conduction::CpuWorkspace workspace_;
};

FlowRun runSimplec(Pool&, const Geometry&, const Mac&, const Props&, double mdotTotal, double alphaU,
                   const FlowControls&, PoissonWrapper&, TsvWriter* history);

}  // namespace e19a
