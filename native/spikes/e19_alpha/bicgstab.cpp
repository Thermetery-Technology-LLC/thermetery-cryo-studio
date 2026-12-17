// ============================================================================================
// bicgstab.cpp - see bicgstab.hpp and plan 2.8.
//
// Right-preconditioned BiCGStab with M = diag(A), shadow residual rhat = r0. Breakdown guards
// with eps_b = 1e-30: |rho| < eps_b |rhat| |r|, |rhat . v| < eps_b |rhat| |v|, |omega| < eps_b.
// The first breakdown restarts once from the current x with rhat = r (r recomputed as b - A x);
// a second returns Breakdown. When the recursive residual meets relTol the true residual
// |b - A x| / |b| is computed; Converged only if it meets relTol too. A miss restarts with
// r = b - A x, rhat = r (residualRestarts); a miss after the second such restart returns
// Stagnated. A non-finite scalar returns NonFinite. b = 0 returns x = 0.
// ============================================================================================
#include "bicgstab.hpp"

#include <cmath>

namespace e19a {

const char* krylovStatusName(KrylovStatus s) {
  switch (s) {
    case KrylovStatus::Converged: return "converged";
    case KrylovStatus::MaxIterations: return "maxIterations";
    case KrylovStatus::Breakdown: return "breakdown";
    case KrylovStatus::Stagnated: return "stagnated";
    case KrylovStatus::NonFinite: return "nonFinite";
  }
  return "nonFinite";
}

void applyOp7(Pool& pool, const Op7& A, const double* x, double* y) {
  const double* diag = A.diag.data();
  const double* off = A.off.data();
  const int32_t* nb = A.nb.data();
  forEach(pool, A.n, [&](int64_t b, int64_t e) {
    for (int64_t i = b; i < e; ++i) {
      double s = diag[i] * x[i];
      const int64_t base = 6 * i;
      for (int d = 0; d < 6; ++d) {
        const int32_t j = nb[base + d];
        if (j >= 0) s -= off[base + d] * x[j];
      }
      y[i] = s;
    }
  });
}

KrylovResult bicgstab(Pool& pool, const Op7& A, const double* b, double* x, double relTol, int maxIt,
                      const BicgTestHook* hook) {
  constexpr double kEpsB = 1e-30;
  const int64_t n = A.n;
  const std::size_t un = static_cast<std::size_t>(n);
  KrylovResult res;
  const double bnorm = norm2Fixed(pool, b, n);
  if (!std::isfinite(bnorm)) {
    res.status = KrylovStatus::NonFinite;
    return res;
  }
  if (bnorm == 0.0) {
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) x[i] = 0.0;
    });
    res.status = KrylovStatus::Converged;
    res.trueRelRes = 0.0;
    return res;
  }
  std::vector<double> r(un), rhat(un), p(un), v(un), phat(un), s(un), shat(un), t(un);
  const double* diag = A.diag.data();

  // r = b - A x (the true residual); returns |r| / |b|
  const auto trueResidual = [&]() {
    applyOp7(pool, A, x, t.data());
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) r[static_cast<std::size_t>(i)] = b[i] - t[static_cast<std::size_t>(i)];
    });
    return norm2Fixed(pool, r.data(), n) / bnorm;
  };
  double rhoPrev = 1.0, alpha = 1.0, omega = 1.0;
  // restart: r = b - A x, rhat = r, p = v = 0
  const auto restart = [&]() {
    const double rel = trueResidual();
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        const std::size_t u = static_cast<std::size_t>(i);
        rhat[u] = r[u];
        p[u] = 0.0;
        v[u] = 0.0;
      }
    });
    rhoPrev = 1.0;
    alpha = 1.0;
    omega = 1.0;
    return rel;
  };
  const auto finish = [&](KrylovStatus st) {
    res.status = st;
    if (st != KrylovStatus::NonFinite) res.trueRelRes = trueResidual();
    return res;
  };

  const double rel0 = restart();
  if (!std::isfinite(rel0)) return finish(KrylovStatus::NonFinite);
  if (rel0 <= relTol) {
    res.status = KrylovStatus::Converged;
    res.trueRelRes = rel0;
    return res;
  }

  // On a breakdown: restart once, then give up. Returns true when the loop may continue.
  const auto onBreakdown = [&]() {
    if (res.breakdownRestarts >= 1) return false;
    ++res.breakdownRestarts;
    restart();
    return true;
  };

  while (res.iterations < maxIt) {
    ++res.iterations;
    const double rho = dotFixed(pool, rhat.data(), r.data(), n);
    const double nrh = norm2Fixed(pool, rhat.data(), n);
    const double nr = norm2Fixed(pool, r.data(), n);
    if (!std::isfinite(rho) || !std::isfinite(nrh) || !std::isfinite(nr)) return finish(KrylovStatus::NonFinite);
    if (std::fabs(rho) < kEpsB * nrh * nr) {
      if (onBreakdown()) continue;
      return finish(KrylovStatus::Breakdown);
    }
    const double beta = (rho / rhoPrev) * (alpha / omega);
    if (!std::isfinite(beta)) return finish(KrylovStatus::NonFinite);
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        const std::size_t u = static_cast<std::size_t>(i);
        p[u] = r[u] + beta * (p[u] - omega * v[u]);
        phat[u] = p[u] / diag[i];
      }
    });
    applyOp7(pool, A, phat.data(), v.data());
    const double rv = dotFixed(pool, rhat.data(), v.data(), n);
    const double nv = norm2Fixed(pool, v.data(), n);
    if (!std::isfinite(rv) || !std::isfinite(nv)) return finish(KrylovStatus::NonFinite);
    if (std::fabs(rv) < kEpsB * nrh * nv) {
      if (onBreakdown()) continue;
      return finish(KrylovStatus::Breakdown);
    }
    alpha = rho / rv;
    if (!std::isfinite(alpha)) return finish(KrylovStatus::NonFinite);
    forEach(pool, n, [&](int64_t lo, int64_t hi) {
      for (int64_t i = lo; i < hi; ++i) {
        const std::size_t u = static_cast<std::size_t>(i);
        s[u] = r[u] - alpha * v[u];
      }
    });
    const double ns = norm2Fixed(pool, s.data(), n);
    if (!std::isfinite(ns)) return finish(KrylovStatus::NonFinite);

    bool testTrue = false;     // go to the true-residual test
    bool breakdown = false;
    if (ns / bnorm <= relTol) {
      // half step: x += alpha phat, r = s
      forEach(pool, n, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i) {
          const std::size_t u = static_cast<std::size_t>(i);
          x[i] += alpha * phat[u];
          r[u] = s[u];
        }
      });
      if (hook != nullptr && hook->onRecursiveResidual != nullptr) hook->onRecursiveResidual(r.data(), n);
      testTrue = true;
    } else {
      forEach(pool, n, [&](int64_t lo, int64_t hi) {
        for (int64_t i = lo; i < hi; ++i) {
          const std::size_t u = static_cast<std::size_t>(i);
          shat[u] = s[u] / diag[i];
        }
      });
      applyOp7(pool, A, shat.data(), t.data());
      const double tt = dotFixed(pool, t.data(), t.data(), n);
      if (!std::isfinite(tt)) return finish(KrylovStatus::NonFinite);
      if (tt == 0.0) {
        // |t| = 0: s is the solution (x += alpha phat); judged by the true residual
        forEach(pool, n, [&](int64_t lo, int64_t hi) {
          for (int64_t i = lo; i < hi; ++i) {
            const std::size_t u = static_cast<std::size_t>(i);
            x[i] += alpha * phat[u];
            r[u] = s[u];
          }
        });
        testTrue = true;
      } else {
        omega = dotFixed(pool, t.data(), s.data(), n) / tt;
        if (!std::isfinite(omega)) return finish(KrylovStatus::NonFinite);
        if (std::fabs(omega) < kEpsB) {
          forEach(pool, n, [&](int64_t lo, int64_t hi) {
            for (int64_t i = lo; i < hi; ++i) x[i] += alpha * phat[static_cast<std::size_t>(i)];
          });
          breakdown = true;
        } else {
          forEach(pool, n, [&](int64_t lo, int64_t hi) {
            for (int64_t i = lo; i < hi; ++i) {
              const std::size_t u = static_cast<std::size_t>(i);
              x[i] += alpha * phat[u] + omega * shat[u];
              r[u] = s[u] - omega * t[u];
            }
          });
          if (hook != nullptr && hook->onRecursiveResidual != nullptr) hook->onRecursiveResidual(r.data(), n);
          rhoPrev = rho;
          const double nrNew = norm2Fixed(pool, r.data(), n);
          if (!std::isfinite(nrNew)) return finish(KrylovStatus::NonFinite);
          testTrue = nrNew / bnorm <= relTol;
        }
      }
    }
    if (breakdown) {
      if (onBreakdown()) continue;
      return finish(KrylovStatus::Breakdown);
    }
    if (testTrue) {
      const double tr = trueResidual();
      if (!std::isfinite(tr)) return finish(KrylovStatus::NonFinite);
      if (tr <= relTol) {
        res.status = KrylovStatus::Converged;
        res.trueRelRes = tr;
        return res;
      }
      if (res.residualRestarts >= 2) {
        res.status = KrylovStatus::Stagnated;
        res.trueRelRes = tr;
        return res;
      }
      ++res.residualRestarts;
      restart();
    }
  }
  return finish(KrylovStatus::MaxIterations);
}

}  // namespace e19a
