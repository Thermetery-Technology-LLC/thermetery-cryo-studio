// ============================================================================================
// energy.cpp - see energy.hpp and plan 3.1, 3.3.
// ============================================================================================
#include "energy.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace e19a {

namespace {

// Anderson mixing for the lagged van Leer flux at fixed wall values. Each
// column holds a difference of successive residuals and the corresponding
// difference of unmixed outputs. Orthogonalizing both with the same
// coefficients lets us minimize the residual without normal equations.
class EnergyMixer {
  struct Column {
    std::vector<double> dr, dy;
  };
  std::vector<Column> basis_;
  std::vector<double> previousResidual_, previousOutput_;
  double previousNorm_{};

 public:
  void mix(Pool& pool, const std::vector<double>& residual, std::vector<double>& x, double norm) {
    constexpr std::size_t depth = 6;
    const auto n = residual.size();
    const auto dot = [&](const std::vector<double>& a, const std::vector<double>& b) {
      return dotFixed(pool, a.data(), b.data(), static_cast<int64_t>(n));
    };
    const bool restart = previousOutput_.empty() || norm > 2 * previousNorm_;
    previousNorm_ = norm;
    if (restart || basis_.size() == depth) basis_.clear();

    if (!restart) {
      auto& diff = basis_.emplace_back();
      diff.dr = std::move(previousResidual_);
      diff.dy = std::move(previousOutput_);
      for (std::size_t i = 0; i < n; ++i) {
        diff.dr[i] = residual[i] - diff.dr[i];
        diff.dy[i] = x[i] - diff.dy[i];
      }
      const double original = dot(diff.dr, diff.dr);
      for (std::size_t j = 0; j + 1 < basis_.size(); ++j) {
        const auto& q = basis_[j];
        const double projection = dot(q.dr, diff.dr);
        for (std::size_t i = 0; i < n; ++i) {
          diff.dr[i] -= projection * q.dr[i];
          diff.dy[i] -= projection * q.dy[i];
        }
      }
      const double diagonal = dot(diff.dr, diff.dr);
      if (diagonal > 1e-12 * original) {
        const double scale = 1.0 / std::sqrt(diagonal);
        for (std::size_t i = 0; i < n; ++i) {
          diff.dr[i] *= scale;
          diff.dy[i] *= scale;
        }
      } else {
        basis_.pop_back();
      }
    }
    previousResidual_ = residual;
    previousOutput_ = x;
    for (const auto& q : basis_) {
      const double projection = dot(q.dr, previousResidual_);
      for (std::size_t i = 0; i < n; ++i) x[i] -= projection * q.dy[i];
    }
    for (std::size_t i = 0; i < n; ++i) {
      if (!std::isfinite(x[i]) || std::abs(x[i] - previousOutput_[i]) > 32 * norm) {
        x = previousOutput_;
        basis_.clear();
        break;
      }
    }
  }
};

/// Outward flux of cell P through its face in direction d, given the face index on axis d/2.
inline double outwardFlux(const Flow& flow, int d, int32_t face) {
  const double m = flow.m[static_cast<std::size_t>(d / 2)][static_cast<std::size_t>(face)];
  return (d % 2 == 1) ? m : -m;
}

/// The fluid cell on the other side of an Interior face of P in direction d, or -1 when the face
/// is not Interior (a port face, or none).
inline int32_t interiorOther(const Mac& mac, int32_t P, int d) {
  const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * static_cast<int64_t>(P) + d)];
  if (f < 0) return -1;
  const FaceSpace& F = mac.F[static_cast<std::size_t>(d / 2)];
  if (F.kind[static_cast<std::size_t>(f)] != FaceKind::Interior) return -1;
  return (d % 2 == 1) ? F.hi[static_cast<std::size_t>(f)] : F.lo[static_cast<std::size_t>(f)];
}

}  // namespace

void assembleEnergy(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                    const std::vector<double>& Gsf, const std::vector<double>& wall, Op7& A,
                    std::vector<double>& rhs, const EnergyExtras* ex) {
  const int64_t n = g.fluidCells();
  const int64_t nWet = static_cast<int64_t>(g.wettedSolid.size());
  if (static_cast<int64_t>(Gsf.size()) != nWet || static_cast<int64_t>(wall.size()) != nWet)
    throw std::runtime_error("assembleEnergy: Gsf and wall need one value per wetted face");
  A.n = n;
  A.diag.assign(static_cast<std::size_t>(n), 0.0);
  A.off.assign(static_cast<std::size_t>(6 * n), 0.0);
  A.nb.assign(static_cast<std::size_t>(6 * n), -1);
  rhs.assign(static_cast<std::size_t>(n), 0.0);
  const double cp = props.cp;
  const double Dk = props.kf * g.dx;
  const std::array<std::vector<double>, 3>* thIn = ex != nullptr ? ex->inflowTheta : nullptr;
  const std::vector<double>* src = ex != nullptr ? ex->source : nullptr;
  forEach(pool, n, [&](int64_t lo, int64_t hi) {
    for (int64_t P = lo; P < hi; ++P) {
      double diag = 0.0;
      double b = src != nullptr ? (*src)[static_cast<std::size_t>(P)] : 0.0;
      const int32_t P32 = static_cast<int32_t>(P);
      for (int d = 0; d < 6; ++d) {
        const std::size_t e = static_cast<std::size_t>(6 * P + d);
        const int32_t f = mac.cellFace[e];
        if (f < 0) {
          const int32_t w = g.wallFace[e];
          if (w >= 0) {
            const double G = Gsf[static_cast<std::size_t>(w)];
            diag += G;
            b += G * wall[static_cast<std::size_t>(w)];
          }
          continue;
        }
        const FaceSpace& F = mac.F[static_cast<std::size_t>(d / 2)];
        const double Fc = outwardFlux(flow, d, f) * cp;
        switch (F.kind[static_cast<std::size_t>(f)]) {
          case FaceKind::Interior: {
            const int32_t Q = interiorOther(mac, P32, d);
            diag += Dk + (Fc > 0.0 ? Fc : 0.0);
            A.off[e] = Dk + (Fc < 0.0 ? -Fc : 0.0);
            A.nb[e] = Q;
            break;
          }
          case FaceKind::Inflow: {
            // Danckwerts: convective inflow m c_p theta_in, no diffusion
            if (Fc > 0.0) {
              diag += Fc;
            } else {
              const double tin = thIn != nullptr ? (*thIn)[static_cast<std::size_t>(d / 2)][static_cast<std::size_t>(f)] : 0.0;
              b += -Fc * tin;
            }
            break;
          }
          case FaceKind::Outflow:
            diag += Fc;  // theta_f = theta_P, no diffusion
            break;
        }
      }
      A.diag[static_cast<std::size_t>(P)] = diag;
      rhs[static_cast<std::size_t>(P)] = b;
    }
  });
}

void energyDeferredCorrection(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                              const std::vector<double>& theta, std::vector<double>& dc) {
  const int64_t n = g.fluidCells();
  dc.assign(static_cast<std::size_t>(n), 0.0);
  const double cp = props.cp;
  forEach(pool, n, [&](int64_t lo, int64_t hi) {
    for (int64_t P = lo; P < hi; ++P) {
      const int32_t P32 = static_cast<int32_t>(P);
      double s = 0.0;
      for (int d = 0; d < 6; ++d) {
        const int32_t Q = interiorOther(mac, P32, d);
        if (Q < 0) continue;  // walls and port faces carry no correction
        const int32_t f = mac.cellFace[static_cast<std::size_t>(6 * P + d)];
        const double Fc = outwardFlux(flow, d, f) * cp;
        if (Fc > 0.0) {
          // U = P, D = Q, UU = P's fluid neighbour away from Q
          const int32_t UU = interiorOther(mac, P32, opposite(d));
          if (UU < 0) continue;
          s += dcFace(theta[static_cast<std::size_t>(UU)], theta[static_cast<std::size_t>(P)],
                      theta[static_cast<std::size_t>(Q)], Fc);
        } else if (Fc < 0.0) {
          // U = Q, D = P, UU = Q's fluid neighbour away from P
          const int32_t UU = interiorOther(mac, Q, d);
          if (UU < 0) continue;
          s += dcFace(theta[static_cast<std::size_t>(UU)], theta[static_cast<std::size_t>(Q)],
                      theta[static_cast<std::size_t>(P)], Fc);
        }
      }
      dc[static_cast<std::size_t>(P)] = s;
    }
  });
}

EnergyResult solveEnergy(Pool& pool, const Geometry& g, const Mac& mac, const Props& props, const Flow& flow,
                         const std::vector<double>& Gsf, const std::vector<double>& wall, const EnergyControls& c,
                         std::vector<double>& theta, const EnergyExtras* ex) {
  const int64_t n = g.fluidCells();
  if (static_cast<int64_t>(theta.size()) != n) theta.assign(static_cast<std::size_t>(n), 0.0);
  Op7 A;
  std::vector<double> rhs0;
  assembleEnergy(pool, g, mac, props, flow, Gsf, wall, A, rhs0, ex);
  EnergyResult res;
  std::vector<double> rhs(static_cast<std::size_t>(n)), dc, prev(static_cast<std::size_t>(n)),
      diff(static_cast<std::size_t>(n));
  const bool vl = c.scheme == Scheme::VanLeer;
  EnergyMixer mixer;
  while (true) {
    if (vl) {
      energyDeferredCorrection(pool, g, mac, props, flow, theta, dc);
      forEach(pool, n, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i)
          rhs[static_cast<std::size_t>(i)] = rhs0[static_cast<std::size_t>(i)] + dc[static_cast<std::size_t>(i)];
      });
    } else {
      rhs = rhs0;
    }
    prev = theta;
    const KrylovResult k = bicgstab(pool, A, rhs.data(), theta.data(), c.energyTol, c.bicgMax);
    ++res.sweeps;
    res.bicgIterations += k.iterations;
    res.lastStatus = k.status;
    if (k.status != KrylovStatus::Converged) ++res.bicgFailures;
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i)
        diff[static_cast<std::size_t>(i)] = theta[static_cast<std::size_t>(i)] - prev[static_cast<std::size_t>(i)];
    });
    res.lastChange = maxAbs(pool, diff.data(), n);
    if (!vl) break;
    if (res.lastChange <= c.sweepTolK) break;
    if (res.sweeps >= c.maxSweeps) {
      res.sweepCapReached = true;
      break;
    }
    if (!std::isfinite(res.lastChange)) break;
    // Only extrapolate the next starting point. Both tests above see the
    // unmodified solve, including on the very last allowed sweep.
    if (res.sweeps >= 6) mixer.mix(pool, diff, theta, res.lastChange);
  }
  return res;
}

}  // namespace e19a
