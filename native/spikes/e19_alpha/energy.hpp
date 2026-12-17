// ============================================================================================
// energy.hpp - the fluid energy operator of plan 3.1 and one evaluation of 3.3.
//
// Unknown: the excess temperature theta = T - T_in per fluid cell. Per fluid cell P (steady,
// conservative, constant c_p):
//
//   sum_{f in P} m_f c_p theta_f^conv - sum_{nb fluid} k_f dx (theta_nb - theta_P)
//     + sum_{walls} G_sf (theta_P - w_f) = S_P
//
// theta_f^conv is upwind in the matrix plus the van Leer deferred correction (convection.hpp) on
// the right-hand side. Inflow faces: Danckwerts (convective flux m c_p theta_in, theta_in = 0 on
// the plates, no diffusion). Outflow faces: theta_f = theta_P (upwind for outflow, zero gradient
// for a backflow face), no diffusion. Cap faces are port faces, so the wall term never visits
// them (G_sf = 0 on caps in any case). Every per-cell sum is a gather over d = 0..5 through
// Mac::cellFace and Geometry::wallFace.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "bicgstab.hpp"
#include "common.hpp"
#include "convection.hpp"
#include "geometry.hpp"
#include "mac.hpp"

namespace e19a {

/// Inputs that only the analytic checks use (V5). Null in every production path.
struct EnergyExtras {
  /// theta_in per face of F[a] (read on Inflow faces only); null: theta_in = 0.
  const std::array<std::vector<double>, 3>* inflowTheta = nullptr;
  /// A source per fluid cell (W), added to the right-hand side; null: none.
  const std::vector<double>* source = nullptr;
};

/// The upwind part: A theta = rhs with the deferred correction left out.
/// Gsf and wall are per wetted face (Robin order): G_sf (W/K, 0 on caps) and the wall value w_f.
void assembleEnergy(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                    const std::vector<double>& Gsf, const std::vector<double>& wall, Op7& A,
                    std::vector<double>& rhs, const EnergyExtras* ex = nullptr);

/// The van Leer deferred correction per fluid cell from theta (a gather over the six faces).
void energyDeferredCorrection(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                              const std::vector<double>& theta, std::vector<double>& dc);

struct EnergyControls {
  Scheme scheme = Scheme::VanLeer;
  double energyTol = 1e-12;  ///< BiCGStab relative tolerance per sweep (true residual)
  int bicgMax = 20000;
  double sweepTolK = 1e-10;  ///< stop when max |delta theta| <= this
  int maxSweeps = 200;
};

struct EnergyResult {
  int sweeps{0};
  bool sweepCapReached{false};
  int64_t bicgIterations{0};  ///< summed over sweeps
  int bicgFailures{0};        ///< sweeps whose BiCGStab did not return Converged
  KrylovStatus lastStatus{KrylovStatus::Converged};
  double lastChange{0};       ///< max |delta theta| of the last sweep
};

/// One evaluation (plan 3.3): assemble the upwind matrix once; sweeps of solve (warm from theta)
/// and recompute the correction until max |delta theta| <= sweepTolK or maxSweeps. With the
/// upwind scheme one solve is the answer (one sweep). theta is the start vector and the result.
/// A fresh six-column Anderson history accelerates the next van Leer sweep after startup.
/// The stopping test, cap and returned field always use the raw linear solve.
EnergyResult solveEnergy(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                         const std::vector<double>& Gsf, const std::vector<double>& wall, const EnergyControls& c,
                         std::vector<double>& theta, const EnergyExtras* ex = nullptr);

}  // namespace e19a
