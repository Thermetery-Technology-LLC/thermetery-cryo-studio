// ============================================================================================
// momentum.hpp - the face momentum systems of plan 2.5 and the start-field projection of 2.10
// (step 0).
//
// One component per axis a: the unknowns are the velocities u_f = m_f / (rho dx^2) of the Interior
// faces of F[a]. The control volume of face f between P (low) and Q (high) has six sides, in the
// direction order d = 0..5; each side is classified once per run (MomentumTopology):
//
//   Unknown      an Interior a-face at distance dx, normally       a_nb = D + max(-F, 0)
//   Known        a known value at distance dx: an inflow face, a wall face (value 0), the a-face
//                of a staircase corner (wall 0 or port value)      a_nb = D + max(-F, 0), to rhs
//   GhostWall    lateral, both sides walls: ghost -u_f, 2 mu dx on the diagonal, F = 0
//   InflowPlane  lateral, both sides inflow faces: prescribed tangent at dx/2 (0 on the plates)
//   Fold         an outflow face (axial) or an outflow plane (lateral): zero gradient, F on the diagonal
//
// Port diffusion is quadratic-exact when the opposite side is an Unknown N. With
// P the current velocity and B the prescribed inlet tangent, the two sides together
// give D (4P - 4N/3 - 8B/3) at a tangential inlet and (2D/3)(P - N) at an axial
// outlet. Without N, retain 2D(P - B) for the inlet side and zero diffusion for the
// outlet side. Lateral outlet folds always contribute zero diffusion.
//
// with D = mu dx and the convective fluxes of 2.5 (Picard, from the lagged field), signed outward:
// +a: (m_f + m_{Q,+a}) / 2, -a: -(m_{P,-a} + m_f) / 2, +b: (m_{P,+b} + m_{Q,+b}) / 2,
// -b: -(m_{P,-b} + m_{Q,-b}) / 2. The diagonal combines rho V / dtau, the diffusion terms
// above, max(F, 0) on ordinary faces and F on folds.
// rhs = rho V / dtau u^n + sum_known a_nb u_nb - (p_Q - p_P) dx^2 + DC(u^n). Every row is a gather
// over its own six sides; the assembly is a parallelFor over rows with row-owned writes.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

#include "bicgstab.hpp"
#include "common.hpp"
#include "convection.hpp"
#include "geometry.hpp"
#include "mac.hpp"
#include "poisson.hpp"

namespace e19a {

enum class SideKind : uint8_t { Unknown, Known, GhostWall, InflowPlane, Fold };

struct MomentumSide {
  SideKind kind{SideKind::GhostWall};
  int32_t node{-1};       ///< Unknown: the a-face; Known: the a-face holding the value, -1 = value 0
  int8_t fluxAxis{0};     ///< axis of the two faces whose mean is the side's convective flux
  int8_t sign{1};         ///< +1 for a + side, -1 for a - side
  int32_t fluxA{-1}, fluxB{-1};  ///< faces on fluxAxis, -1 = a wall (flux 0)
};

/// The six classified sides of every momentum row of one axis (row order = FaceSpace::faceOf).
struct MomentumTopology {
  int axis{0};
  std::vector<MomentumSide> side;  ///< 6 per row
};

/// Classify every side once; throws std::runtime_error on a configuration plan 2.5 does not cover.
MomentumTopology buildMomentumTopology(const Geometry& g, const Mac& mac, int axis);
std::array<MomentumTopology, 3> buildMomentumTopologies(const Geometry& g, const Mac& mac);

/// Inputs that only the analytic checks use (V12). Null in every production path.
struct MomentumExtras {
  /// The velocity field for known port values, the deferred correction and the transient term,
  /// when it differs from the advecting flux (V12: a frozen flux advects a manufactured field).
  const Flow* field = nullptr;
  /// The known tangential value at an inflow plane, for the row face on `axis` and the side in
  /// direction `dir`; empty: 0 (the plates).
  std::function<double(int axis, int32_t face, int dir)> inflowTangent;
  /// A source per face of F[axis] (N), added to the right-hand side; null: none.
  const std::array<std::vector<double>, 3>* source = nullptr;
};

/// Diagonal-dominance count of the assembled rows (V8): a_P > 0, a_nb >= 0 and a_P >= sum a_nb
/// over every neighbour at full distance (Unknown and Known; ghosts and folds are not neighbours).
/// A violating row whose sides include a fold with F < 0 (backflow at an outflow face) counts as
/// outflowBackflow, any other as interior.
struct MatrixViolations {
  int64_t rows{0};
  int64_t interior{0};
  int64_t outflowBackflow{0};
  double minRelMargin{std::numeric_limits<double>::infinity()};  ///< min over rows of (a_P - sum a_nb) / a_P
};

/// Assemble A u = rhs for one axis. dtau = +infinity gives the steady operator (no transient term).
void assembleMomentum(Pool& pool, const Geometry& g, const Mac& mac, const MomentumTopology& topo,
                      const Props& props, const Flow& lag, double dtau, Scheme scheme, Op7& A,
                      std::vector<double>& rhs, const MomentumExtras* ex = nullptr,
                      MatrixViolations* stats = nullptr);

/// Velocities of the Interior faces of F[axis] in row order (u = m / (rho dx^2)).
std::vector<double> rowVelocities(const Mac& mac, const Props& props, double dx, int axis, const Flow& flow);

/// The steady residual r = |b - A_steady u - G p|_2 over all three components (deferred
/// correction at u), with the per-axis norms in perAxis when it is not null.
double steadyMomentumResidual(Pool& pool, const Geometry& g, const Mac& mac,
                              const std::array<MomentumTopology, 3>& topo, const Props& props, const Flow& flow,
                              Scheme scheme, std::array<double, 3>* perAxis = nullptr);

/// Mass flow per bore of a run: the total split equally over the bores (plan 2.11).
std::vector<double> mdotPerBore(const Geometry& g, double mdotTotal);

/// The raw start field (2.10): inflow faces at the plug flux mdot_b / N_in, every other face 0,
/// p = 0.
Flow initialFlow(const Geometry& g, const Mac& mac, double mdotTotal);

/// Outward-signed sum of the face fluxes of every fluid cell (a gather in d = 0..5 order).
void cellDivergence(Pool& pool, const Geometry& g, const Mac& mac, const Flow& flow, std::vector<double>& div);

/// The correction of 2.6 step 4: Interior m -= dtau dx (phi_hi - phi_lo); Outflow (outward
/// normal s) m += s 2 dtau dx phi_P. Inflow faces are unchanged. Each face writes its own value.
void correctFluxes(Pool& pool, const Geometry& g, const Mac& mac, double dtau, const std::vector<double>& phi,
                   Flow& flow);

/// Step 0 (2.10): the Poisson of 2.6 step 3 with m* = the current fluxes (cold), the correction,
/// p unchanged. dtau cancels and is taken as 1 s. Returns the Poisson result; phi is its field.
PoissonWrapper::Out projectStartField(Pool& pool, const Geometry& g, const Mac& mac, PoissonWrapper& pw, Flow& flow,
                                      double poissonTol, std::vector<double>& phi);

}  // namespace e19a
