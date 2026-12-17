// ============================================================================================
// poisson.cpp - see poisson.hpp.
// ============================================================================================
#include "poisson.hpp"

#include <limits>
#include <stdexcept>
#include <utility>

namespace e19a {

namespace cc = cryo::conduction;

PoissonWrapper::PoissonWrapper(const Geometry& g, int threads) : g_(g), threads_(threads) {
  backend_ = cc::makeConductionBackend(cc::BackendPreference::Cpu, threads);
  if (!backend_) throw std::runtime_error("PoissonWrapper: no CPU backend");
  std::vector<uint8_t> mask(static_cast<std::size_t>(g.totalCells()), 0);
  for (const int64_t idx : g.cellOf) mask[static_cast<std::size_t>(idx)] = 1;
  mask_ = cc::freezeMask(std::move(mask));
  // one Robin face per outflow face, in fluid order (ascending fluid index, then direction)
  std::vector<uint8_t> isOut(static_cast<std::size_t>(6 * g.fluidCells()), 0);
  for (const auto& list : g.outflow)
    for (const PortFace& pf : list) isOut[static_cast<std::size_t>(6 * static_cast<int64_t>(pf.fluid) + pf.dir)] = 1;
  const double h = 2.0 / g.dx;
  for (int64_t P = 0; P < g.fluidCells(); ++P)
    for (int d = 0; d < 6; ++d)
      if (isOut[static_cast<std::size_t>(6 * P + d)] != 0)
        robin_.push_back(cc::RobinFace{g.cellOf[static_cast<std::size_t>(P)], h, 0.0});
}

PoissonWrapper::Out PoissonWrapper::solve(const std::vector<double>& Q, std::vector<double>& phi, bool warm,
                                          double tol) {
  const int64_t nF = g_.fluidCells();
  if (static_cast<int64_t>(Q.size()) != nF) throw std::runtime_error("PoissonWrapper: Q has the wrong size");
  cc::ConductionProblem prob;
  prob.nx = g_.nx;
  prob.ny = g_.ny;
  prob.nz = g_.nz;
  prob.dx = g_.dx;
  prob.solid = mask_;
  prob.k = 1.0;
  prob.robin = robin_;
  prob.neumann.reserve(static_cast<std::size_t>(nF));
  for (int64_t P = 0; P < nF; ++P)
    prob.neumann.push_back(cc::NeumannSource{g_.cellOf[static_cast<std::size_t>(P)], Q[static_cast<std::size_t>(P)]});
  prob.tolerance = tol;
  prob.maxIterations = 100000;
  if (warm) {
    if (static_cast<int64_t>(phi.size()) != nF) throw std::runtime_error("PoissonWrapper: warm phi has the wrong size");
    std::vector<double> full(static_cast<std::size_t>(g_.totalCells()), std::numeric_limits<double>::quiet_NaN());
    for (int64_t P = 0; P < nF; ++P) full[static_cast<std::size_t>(g_.cellOf[static_cast<std::size_t>(P)])] = phi[static_cast<std::size_t>(P)];
    prob.initialT = cc::freezeField(std::move(full));
  }
  const cc::ConductionSolution sol = backend_->solve(prob, threads_);
  Out out{sol.ok, sol.iterations, sol.residual};
  phi.assign(static_cast<std::size_t>(nF), 0.0);
  if (sol.T.size() == static_cast<std::size_t>(g_.totalCells())) {
    for (int64_t P = 0; P < nF; ++P) phi[static_cast<std::size_t>(P)] = sol.T[static_cast<std::size_t>(g_.cellOf[static_cast<std::size_t>(P)])];
  } else {
    out.ok = false;
  }
  if (sol.excludedSolidCells != 0) out.ok = false;  // every bore has outflow faces, so none may be excluded
  return out;
}

}  // namespace e19a
