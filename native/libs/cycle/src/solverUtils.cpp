// ============================================================================================
// solverUtils.cpp — deterministic native bounded root-finder.
//
// Probe ordering, damping factors, bracket rules, iteration caps and exit conditions are part
// of the native cycle contract. Projection is applied before every residual sample so Newton's
// local linearization and the fallback both operate on the same feasible manifold.
// ============================================================================================
#include "cryo/cycle/solverUtils.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace cryo::cycle {

double clamp(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

namespace {

double normInf(const std::vector<double>& r) {
  double m = 0;
  for (const double v : r) {
    const double a = std::fabs(v);
    // A NaN residual must fail closed (like norm2, whose NaN propagates through
    // the sqrt): `NaN > m` is false, so without this a NaN would leave m at 0
    // and masquerade as converged. Return Infinity so `norm < tol` is false.
    if (std::isnan(a)) return std::numeric_limits<double>::infinity();
    if (a > m) m = a;
  }
  return m;
}

double norm2(const std::vector<double>& r) {
  double s = 0;
  for (const double v : r) s += v * v;
  return std::sqrt(s);
}

// Deterministic quasi-random fractions for initial-point recovery.
constexpr double IRRATIONALS[] = {
    0.6180339887498949, 0.4142135623730951, 0.7320508075688772, 0.3162277660168379,
    0.5477225575051661, 0.2645751311064591,
};
constexpr int IRRATIONALS_LEN = 6;

using EvalR =
    std::function<std::optional<std::vector<double>>(const std::vector<double>&)>;
using Project = std::function<void(std::vector<double>&)>;

std::optional<std::vector<std::vector<double>>> jacobian(const BoundedProblem& p,
                                                         const std::vector<double>& x,
                                                         const std::vector<double>& r,
                                                         const EvalR& evalR,
                                                         const Project& clampProject) {
  std::vector<std::vector<double>> J(
      static_cast<std::size_t>(p.n), std::vector<double>(static_cast<std::size_t>(p.n), 0.0));
  for (int j = 0; j < p.n; j++) {
    double h = p.fdStep[j];
    if (x[j] + h > p.upper[j]) h = -h;
    const auto probe = [&](double step) {
      std::vector<double> xp = x;
      xp[j] = clamp(x[j] + step, p.lower[j], p.upper[j]);
      clampProject(xp);
      std::optional<std::vector<double>> rp = evalR(xp);
      return std::pair{std::move(xp), std::move(rp)};
    };
    auto [xp, rp] = probe(h);
    double dh = xp[j] - x[j];
    // A coupled projection can make the preferred finite-difference offset a no-op. In that
    // case, as for an unevaluable preferred point, use the opposite side before abandoning the
    // Jacobian column. Both probes remain on the residual's feasible manifold.
    if (!rp || dh == 0) {
      auto oppositeProbe = probe(-h);
      xp = std::move(oppositeProbe.first);
      rp = std::move(oppositeProbe.second);
      if (!rp) return std::nullopt;
      dh = xp[j] - x[j];
    }
    if (dh == 0) return std::nullopt;
    for (int i = 0; i < p.n; i++) J[i][j] = ((*rp)[i] - r[i]) / dh;
  }
  return J;
}

void solve1D(const BoundedProblem& p, std::vector<double>& x, int i, const EvalR& evalR,
             const Project& clampProject) {
  const double lo = p.lower[i];
  const double hi = p.upper[i];

  const auto evalAt = [&](double t) -> std::optional<double> {
    std::vector<double> xt = x;
    xt[i] = t;
    clampProject(xt);
    const std::optional<std::vector<double>> rt = evalR(xt);
    if (rt && std::isfinite((*rt)[i])) return (*rt)[i];
    return std::nullopt;
  };

  // Coarse grid across the full range, plus the current position.
  const int GRID = 9;
  std::vector<double> ts;
  ts.push_back(clamp(x[i], lo, hi));
  for (int k = 0; k < GRID; k++) ts.push_back(lo + ((hi - lo) * k) / (GRID - 1));
  std::sort(ts.begin(), ts.end(), [](double a, double b) { return a < b; });
  ts.erase(std::unique(ts.begin(), ts.end()), ts.end());

  struct Sample {
    double t;
    double f;
  };
  std::vector<Sample> samples;
  for (const double t : ts) {
    const std::optional<double> f = evalAt(t);
    if (f) samples.push_back({t, *f});
  }
  if (samples.empty()) return;

  // Prefer the sign-change bracket nearest the current position.
  const Sample* a = nullptr;
  const Sample* b = nullptr;
  double bestDist = std::numeric_limits<double>::infinity();
  for (std::size_t k = 0; k + 1 < samples.size(); k++) {
    const Sample& s0 = samples[k];
    const Sample& s1 = samples[k + 1];
    if ((s0.f < 0 && s1.f > 0) || (s0.f > 0 && s1.f < 0)) {
      const double d = std::fabs(0.5 * (s0.t + s1.t) - x[i]);
      if (d < bestDist) {
        bestDist = d;
        a = &s0;
        b = &s1;
      }
    }
  }

  if (a && b) {
    Sample sa = *a;
    Sample sb = *b;
    for (int k = 0; k < 20; k++) {
      const double tm = 0.5 * (sa.t + sb.t);
      const std::optional<double> fm = evalAt(tm);
      if (!fm) break;
      if (std::fabs(*fm) < 1e-13) {
        sa = {tm, *fm};
        break;
      }
      if ((*fm < 0) == (sa.f < 0))
        sa = {tm, *fm};
      else
        sb = {tm, *fm};
    }
    x[i] = std::fabs(sa.f) <= std::fabs(sb.f) ? sa.t : sb.t;
  } else {
    Sample bestS = samples[0];
    for (const Sample& s : samples)
      if (std::fabs(s.f) < std::fabs(bestS.f)) bestS = s;
    x[i] = bestS.t;
  }
  clampProject(x);
}

void coordinateSweep(const BoundedProblem& p, std::vector<double>& x, const EvalR& evalR,
                     const Project& clampProject) {
  for (int i = 0; i < p.n; i++) solve1D(p, x, i, evalR, clampProject);
}

}  // namespace

std::optional<std::vector<double>> solveLinear(const std::vector<std::vector<double>>& A,
                                               const std::vector<double>& b, int n) {
  std::vector<std::vector<double>> M;
  M.reserve(A.size());
  for (std::size_t i = 0; i < A.size(); i++) {
    std::vector<double> row = A[i];
    row.push_back(b[i]);
    M.push_back(std::move(row));
  }
  for (int col = 0; col < n; col++) {
    int piv = col;
    for (int row = col + 1; row < n; row++) {
      if (std::fabs(M[row][col]) > std::fabs(M[piv][col])) piv = row;
    }
    if (!std::isfinite(M[piv][col]) || std::fabs(M[piv][col]) < 1e-14) return std::nullopt;
    if (piv != col) {
      std::vector<double> t = M[piv];
      M[piv] = M[col];
      M[col] = t;
    }
    for (int row = col + 1; row < n; row++) {
      const double f = M[row][col] / M[col][col];
      for (int c = col; c <= n; c++) M[row][c] -= f * M[col][c];
    }
  }
  std::vector<double> sol(static_cast<std::size_t>(n), 0.0);
  for (int i = n - 1; i >= 0; i--) {
    double acc = M[i][n];
    for (int c = i + 1; c < n; c++) acc -= M[i][c] * sol[c];
    sol[i] = acc / M[i][i];
  }
  for (const double v : sol)
    if (!std::isfinite(v)) return std::nullopt;
  return sol;
}

// solverUtils.ts:112-122 (v0.7 extraction) — the body lifted VERBATIM out of solveBounded's
// clampProject lambda, which now delegates to it, so there is no second copy to drift.
void clampProjectPoint(const BoundedProblem& p, std::vector<double>& x) {
  for (int i = 0; i < p.n; i++) x[i] = clamp(x[i], p.lower[i], p.upper[i]);
  if (p.project) p.project(x);
  for (int i = 0; i < p.n; i++) x[i] = clamp(x[i], p.lower[i], p.upper[i]);
}

// solverUtils.ts:101-223
SolveOutcome solveBounded(const BoundedProblem& p, const std::vector<double>& x0,
                          const SolveOptions& opts) {
  const int maxEvals = opts.maxIterations * (p.n + 4);
  int evals = 0;

  const auto clampProject = [&](std::vector<double>& x) -> void { clampProjectPoint(p, x); };

  const EvalR evalR = [&](const std::vector<double>& x) -> std::optional<std::vector<double>> {
    if (evals >= maxEvals) return std::nullopt;
    evals++;
    return p.residuals(x);
  };

  std::vector<double> x = x0;  // x0.slice()
  clampProject(x);
  std::optional<std::vector<double>> r = evalR(x);

  // Initial point not evaluable: deterministic quasi-random recovery scan.
  if (!r) {
    for (int k = 1; k <= 24 && !r; k++) {
      std::vector<double> xc(static_cast<std::size_t>(p.n));
      for (int i = 0; i < p.n; i++) {
        const double f =
            std::fmod(0.5 + k * IRRATIONALS[i % IRRATIONALS_LEN], 1.0);
        xc[i] = p.lower[i] + f * (p.upper[i] - p.lower[i]);
      }
      clampProject(xc);
      const std::optional<std::vector<double>> rc = evalR(xc);
      if (rc) {
        for (int i = 0; i < p.n; i++) x[i] = xc[i];
        r = rc;
      }
    }
    if (!r) {
      return SolveOutcome{x, {}, std::numeric_limits<double>::infinity(), 0, false, evals};
    }
  }

  // r is non-null past this point (mirrors TS narrowing).
  std::vector<double> rv = *r;

  std::vector<double> bestX = x;   // best = { x: x.slice(), r: r.slice() }
  std::vector<double> bestR = rv;
  double bestNorm = normInf(rv);
  const auto updateBest = [&](const std::vector<double>& xx,
                              const std::vector<double>& rr) -> void {
    const double nn = normInf(rr);
    if (nn < bestNorm) {
      bestNorm = nn;
      bestX = xx;
      bestR = rr;
    }
  };

  int iterations = 0;

  const auto runSweep = [&]() -> void {
    coordinateSweep(p, x, evalR, clampProject);
    const std::optional<std::vector<double>> rs = evalR(x);
    if (rs) {
      rv = *rs;
      updateBest(x, rv);
    } else {
      // Sweep left x at a non-evaluable point (should not happen) — revert to best.
      for (int i = 0; i < p.n; i++) x[i] = bestX[i];
      rv = bestR;  // best.r.slice()
    }
  };

  // Pre-sweeps: robust coordinate-wise shaping of the initial guess.
  const int presweeps = opts.presweeps ? *opts.presweeps : 0;
  for (int s = 0; s < presweeps && evals < maxEvals; s++) {
    if (normInf(rv) < opts.tol) break;
    iterations++;
    runSweep();
  }

  int sweepFails = 0;
  while (iterations < opts.maxIterations && evals < maxEvals) {
    if (normInf(rv) < opts.tol) break;
    iterations++;

    // --- Newton step with finite-difference Jacobian ---
    const std::optional<std::vector<std::vector<double>>> J =
        jacobian(p, x, rv, evalR, clampProject);
    std::optional<std::vector<double>> step = std::nullopt;
    if (J) {
      std::vector<double> negR(rv.size());
      for (std::size_t i = 0; i < rv.size(); i++) negR[i] = -rv[i];
      step = solveLinear(*J, negR, p.n);
    }

    bool accepted = false;
    if (step) {
      const double base2 = norm2(rv);
      double alpha = 1;
      for (int ls = 0; ls < 8; ls++, alpha *= 0.5) {
        std::vector<double> xn(x.size());
        for (std::size_t i = 0; i < x.size(); i++) xn[i] = x[i] + alpha * (*step)[i];
        clampProject(xn);
        const std::optional<std::vector<double>> rn = evalR(xn);
        if (rn && norm2(*rn) < base2 * (1 - 1e-4 * alpha)) {
          for (int i = 0; i < p.n; i++) x[i] = xn[i];
          rv = *rn;
          accepted = true;
          updateBest(x, rv);
          break;
        }
      }
    }

    if (accepted) {
      sweepFails = 0;
      continue;
    }

    // --- Newton stalled (or J unusable): coordinate-bisection fallback ---
    const double before = normInf(rv);
    runSweep();
    const double after = normInf(rv);
    if (after < before * 0.99) {
      sweepFails = 0;
    } else {
      sweepFails++;
      if (sweepFails >= 2) break;  // no further progress possible
    }
  }

  return SolveOutcome{bestX,   bestR, bestNorm,
                      iterations, bestNorm < opts.tol, evals};
}

}  // namespace cryo::cycle
