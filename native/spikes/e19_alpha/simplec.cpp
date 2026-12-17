#include "simplec.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace e19a {

SimplecPressure::SimplecPressure(const Geometry& g, const Mac& mac, const Props& props, double alphaU)
    : g_(g), mac_(mac), alphaU_(alphaU), rhoDx2_(props.rho * g.dx * g.dx) {
  if (g.kind != CaseKind::Bore || (g.cpm != 2 && g.cpm != 4))
    throw std::runtime_error("simplec requires --case bore --cpm 2 or 4");
  if (!(alphaU > 0.0 && alphaU < 1.0)) throw std::runtime_error("simplec requires 0 < --alpha-u < 1");
  A_.n = g.fluidCells();
  A_.active = g.fid;
  const auto n = g.cellOf.size();
  auto nb = std::make_shared<std::vector<int32_t>>(6 * n);
  for (std::size_t p = 0; p < n; ++p)
    for (int d = 0; d < 6; ++d)
      (*nb)[6 * p + static_cast<std::size_t>(d)] = g.fluidNeighbour(static_cast<int32_t>(p), d);
  A_.nbTable = nb;
  A_.Gf.assign(6 * n, 0.0);
  A_.diag.resize(n);
  A_.b.resize(n);
  A_.x0.assign(n, 0.0);
  for (std::size_t a = 0; a < 3; ++a) conductance_[a].assign(mac.F[a].kind.size(), 0.0);
}

void SimplecPressure::relax(int axis, const std::vector<double>& u, Op7& A, std::vector<double>& rhs,
                            MatrixViolations& stats) {
  const auto a = static_cast<std::size_t>(axis);
  stats.rows += A.n;
  for (std::size_t r = 0; r < u.size(); ++r) {
    A.diag[r] /= alphaU_;
    rhs[r] += (1.0 - alphaU_) * A.diag[r] * u[r];
    double sum = 0.0;
    for (std::size_t d = 0; d < 6; ++d) sum += A.off[6 * r + d];
    const double margin = A.diag[r] - sum;
    if (!(margin > 0.0) || !std::isfinite(margin))
      throw std::runtime_error("simplec: invalid relaxed momentum diagonal");
    stats.minRelMargin = std::min(stats.minRelMargin, margin / A.diag[r]);
    const auto f = static_cast<std::size_t>(mac_.F[a].faceOf[r]);
    conductance_[a][f] = rhoDx2_ * (g_.dx * g_.dx / margin);
  }
}

PoissonWrapper::Out SimplecPressure::correct(Pool& pool, const std::vector<double>& div,
                                             std::vector<double>& phi, Flow& star) {
  // The pressure correction is zero half a cell beyond the last cell centre.
  // The common loop checked this upstream Interior face before entering the solve.
  for (const PortFace& port : g_.outflow.front()) {
    const auto slot = 6 * static_cast<std::size_t>(port.fluid) + static_cast<std::size_t>(port.dir);
    auto& G = conductance_[static_cast<std::size_t>(port.dir / 2)];
    G[static_cast<std::size_t>(mac_.cellFace[slot])] =
        2.0 * G[static_cast<std::size_t>(mac_.cellFace[slot ^ 1u])];
  }
  // One value per face, gathered by both adjacent fluid cells. Inlet and wall
  // conductances vanish. The outlet contributes only to the diagonal.
  forEach(pool, A_.n, [&](int64_t lo, int64_t hi) {
    for (int64_t i = lo; i < hi; ++i) {
      const auto p = static_cast<std::size_t>(i);
      double diag = 0.0;
      for (std::size_t d = 0; d < 6; ++d) {
        const auto slot = 6 * p + d;
        const int32_t face = mac_.cellFace[slot];
        if (face < 0) continue;
        const double G = conductance_[d / 2][static_cast<std::size_t>(face)];
        if ((*A_.nbTable)[slot] >= 0) A_.Gf[slot] = G;
        diag += G;
      }
      A_.diag[p] = diag;
      A_.b[p] = -div[p];
    }
  });
  cryo::conduction::ConductionProblem problem;
  problem.nx = g_.nx;
  problem.ny = g_.ny;
  problem.nz = g_.nz;
  problem.dx = g_.dx;
  problem.tolerance = 1e-10;
  problem.maxIterations = 100000;
  const auto sol = cryo::conduction::solveAssembled(A_, problem, pool.tp, workspace_);
  if (sol.T.size() != static_cast<std::size_t>(g_.totalCells()))
    throw std::runtime_error("simplec: pressure solve did not return a full grid");
  phi.resize(g_.cellOf.size());
  for (std::size_t p = 0; p < phi.size(); ++p) phi[p] = sol.T[static_cast<std::size_t>(g_.cellOf[p])];
  for (std::size_t a = 0; a < 3; ++a) {
    const auto& F = mac_.F[a];
    forEach(pool, F.size(), [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        const auto f = static_cast<std::size_t>(i);
        if (F.kind[f] == FaceKind::Inflow) continue;
        const double left = F.lo[f] < 0 ? 0.0 : phi[static_cast<std::size_t>(F.lo[f])];
        const double right = F.hi[f] < 0 ? 0.0 : phi[static_cast<std::size_t>(F.hi[f])];
        star.m[a][f] -= conductance_[a][f] * (right - left);
      }
    });
  }
  return {sol.ok, sol.iterations, sol.residual};
}

}  // namespace e19a
