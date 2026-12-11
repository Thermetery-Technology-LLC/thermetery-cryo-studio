// ============================================================================================
// poisson.hpp - the Poisson wrapper of plan 2.6 (the kickoff's D-E19-6 wrapper).
//
// Solves A phi = Q on the fluid cells with the conduction CPU backend, in conduction-operator
// form:  sum_nb dx (phi_P - phi_nb) + [outflow] 2 dx phi_P = Q_P, i.e. homogeneous Neumann on
// walls and inflow faces and the half-cell Dirichlet phi = 0 on outflow faces. The problem has
// k = 1, solid = the frozen fluid mask (same pointer every call), one RobinFace{cell, 2/dx, 0}
// per outflow face (fluid order) and one NeumannSource{cell, Q_P} per fluid cell (fluid order);
// the assembly's Robin term h dx^2 = 2 dx and conductance k dx = dx are exactly the operator.
// ============================================================================================
#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "cryo/conduction.hpp"
#include "geometry.hpp"

namespace e19a {

class PoissonWrapper {
 public:
  PoissonWrapper(const Geometry& g, int threads);
  struct Out {
    bool ok;
    int64_t iterations;
    double relRes;
  };
  /// Q and phi in fluid order. warm: phi is the start vector (scattered to the full grid as
  /// initialT); cold: initialT is null and the assembly's constant guess is 0 (all Tf = 0).
  Out solve(const std::vector<double>& Q, std::vector<double>& phi, bool warm, double tol);
  int64_t outflowFaces() const { return static_cast<int64_t>(robin_.size()); }

 private:
  const Geometry& g_;
  int threads_;
  std::unique_ptr<cryo::conduction::ConductionBackend> backend_;
  std::shared_ptr<const std::vector<uint8_t>> mask_;
  std::vector<cryo::conduction::RobinFace> robin_;
};

}  // namespace e19a
