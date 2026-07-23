// ============================================================================================
// assemble.cpp — port of the fdm.ts assembly (front half of solveConduction).
// Same names, same constants, same arithmetic association. Section-anchor comments preserved.
// ============================================================================================
#include "assemble.hpp"

#include <cmath>
#include <limits>
#include <unordered_map>

namespace cryo::conduction {

namespace {
const double kNaN = std::numeric_limits<double>::quiet_NaN();

int64_t countSolid(const std::vector<uint8_t>& solid) {
  int64_t c = 0;
  for (size_t i = 0; i < solid.size(); i++) c += solid[i];
  return c;
}
double sumPower(const std::vector<NeumannSource>& neumann) {
  double s = 0;
  for (const auto& src : neumann) s += src.Q;
  return s;
}
bool isFinite(double v) { return std::isfinite(v); }
}  // namespace

AssembledSystem assemble(const ConductionProblem& problem) {
  const int64_t nx = problem.nx;
  const int64_t ny = problem.ny;
  const int64_t nz = problem.nz;
  const double dx = problem.dx;
  const std::vector<uint8_t>& solid = problem.solid;
  const double k = problem.k;
  const std::vector<RobinFace>& robin = problem.robin;
  const std::vector<NeumannSource>& neumann = problem.neumann;

  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;

  AssembledSystem A;
  A.active.assign(static_cast<size_t>(total), -1);

  // T (full grid) is filled by the caller from x; here we only build the system. But the
  // early-out paths need a NaN-filled T of the right length.
  auto makeNaNField = [&]() {
    return std::vector<double>(static_cast<size_t>(total), kNaN);
  };

  if (robin.empty()) {
    ConductionSolution sol;
    sol.ok = false;
    sol.T = makeNaNField();
    sol.iterations = 0;
    sol.residual = kNaN;
    sol.excludedSolidCells = countSolid(solid);
    sol.excludedPower = sumPower(neumann);
    sol.error = "No Robin faces: the conduction system is singular (nothing carries heat away)";
    A.earlyOut = true;
    A.solution = std::move(sol);
    return A;
  }

  // --- per-cell Robin accumulation -----------------------------------------
  const double area = dx * dx;
  std::unordered_map<int64_t, double> sumHA;   // cell → Σ h·A
  std::unordered_map<int64_t, double> sumHAT;  // cell → Σ h·A·Tf
  for (const auto& f : robin) {
    sumHA[f.cell] += f.h * area;
    sumHAT[f.cell] += f.h * area * f.Tf;
  }
  auto getHA = [&](int64_t cell) -> double {
    auto it = sumHA.find(cell);
    return it == sumHA.end() ? 0.0 : it->second;
  };
  auto getHAT = [&](int64_t cell) -> double {
    auto it = sumHAT.find(cell);
    return it == sumHAT.end() ? 0.0 : it->second;
  };

  // --- connected components; keep only those with Robin coupling ------------
  // comp: -1 void/unvisited; otherwise component id.
  std::vector<int32_t> comp(static_cast<size_t>(total), -1);
  std::vector<double> compRobin;
  std::vector<int64_t> stack;
  int32_t nComp = 0;
  for (int64_t s = 0; s < total; s++) {
    if (solid[static_cast<size_t>(s)] == 0 || comp[static_cast<size_t>(s)] != -1) continue;
    const int32_t c = nComp++;
    double rSum = 0;
    comp[static_cast<size_t>(s)] = c;
    stack.push_back(s);
    while (!stack.empty()) {
      const int64_t idx = stack.back();
      stack.pop_back();
      rSum += getHA(idx);
      const int64_t i = idx % nx;
      const int64_t j = ((idx - i) / nx) % ny;
      const int64_t kk = (idx - i - nx * j) / nxny;
      const int64_t nbs[6] = {
          i > 0 ? idx - 1 : -1,       i < nx - 1 ? idx + 1 : -1,
          j > 0 ? idx - nx : -1,      j < ny - 1 ? idx + nx : -1,
          kk > 0 ? idx - nxny : -1,   kk < nz - 1 ? idx + nxny : -1,
      };
      for (int d = 0; d < 6; d++) {
        const int64_t nb = nbs[d];
        if (nb >= 0 && solid[static_cast<size_t>(nb)] == 1 && comp[static_cast<size_t>(nb)] == -1) {
          comp[static_cast<size_t>(nb)] = c;
          stack.push_back(nb);
        }
      }
    }
    compRobin.push_back(rSum);
  }

  // --- active-cell numbering -------------------------------------------------
  int64_t n = 0;
  int64_t excludedSolidCells = 0;
  for (int64_t idx = 0; idx < total; idx++) {
    if (solid[static_cast<size_t>(idx)] == 0) continue;
    if (compRobin[static_cast<size_t>(comp[static_cast<size_t>(idx)])] > 0)
      A.active[static_cast<size_t>(idx)] = static_cast<int32_t>(n++);
    else
      excludedSolidCells++;
  }
  if (n == 0) {
    ConductionSolution sol;
    sol.ok = false;
    sol.T = makeNaNField();
    sol.iterations = 0;
    sol.residual = kNaN;
    sol.excludedSolidCells = excludedSolidCells;
    sol.excludedPower = sumPower(neumann);
    sol.error = "No solid cells are thermally coupled to a fluid (all components excluded)";
    A.earlyOut = true;
    A.solution = std::move(sol);
    return A;
  }

  // --- assemble diag, RHS, neighbor table ------------------------------------
  const double G = k * dx;  // k·dx²/dx
  // E9/α lumped-mass backward-Euler term (D-E9-3). ACTIVE iff rhoCp > 0 && dt > 0 && prevT
  // non-empty; the mass coefficient is computed ONCE here and the per-cell adds live behind
  // the guard below — when the trio is absent/zero/empty the term is SKIPPED entirely (never
  // "+ 0.0"), so the steady result stays byte-identical. Expression shape mirrors fdm.ts
  // character-for-character (exact-FP-parity rule).
  const double rhoCp = problem.rhoCp;
  const double dtStep = problem.dt;
  const std::vector<double>* massPrevT =
      rhoCp > 0 && dtStep > 0 && !problem.prevT.empty() ? &problem.prevT : nullptr;
  const double mC = massPrevT ? (rhoCp * dx * dx * dx) / dtStep : 0.0;
  std::vector<double> diag(static_cast<size_t>(n), 0.0);
  std::vector<double> b(static_cast<size_t>(n), 0.0);
  std::vector<int32_t> nbTable(static_cast<size_t>(n * 6), -1);
  for (int64_t idx = 0; idx < total; idx++) {
    const int32_t m = A.active[static_cast<size_t>(idx)];
    if (m < 0) continue;
    const int64_t i = idx % nx;
    const int64_t j = ((idx - i) / nx) % ny;
    const int64_t kk = (idx - i - nx * j) / nxny;
    int64_t deg = 0;
    const int64_t nbs[6] = {
        i > 0 ? idx - 1 : -1,       i < nx - 1 ? idx + 1 : -1,
        j > 0 ? idx - nx : -1,      j < ny - 1 ? idx + nx : -1,
        kk > 0 ? idx - nxny : -1,   kk < nz - 1 ? idx + nxny : -1,
    };
    for (int d = 0; d < 6; d++) {
      const int64_t nb = nbs[d];
      if (nb >= 0 && A.active[static_cast<size_t>(nb)] >= 0) {
        nbTable[static_cast<size_t>(m * 6 + d)] = A.active[static_cast<size_t>(nb)];
        deg++;
      }
    }
    diag[static_cast<size_t>(m)] = G * static_cast<double>(deg) + getHA(idx);
    b[static_cast<size_t>(m)] = getHAT(idx);
    if (massPrevT) {
      // E9/α (D-E9-3): diag[m] += mC; b[m] += mC·Tⁿ[idx] — SPD preserved (diag grows).
      diag[static_cast<size_t>(m)] += mC;
      b[static_cast<size_t>(m)] += mC * (*massPrevT)[static_cast<size_t>(idx)];
    }
  }
  double excludedPower = 0;
  for (const auto& src : neumann) {
    const int32_t m = A.active[static_cast<size_t>(src.cell)];
    if (m >= 0)
      b[static_cast<size_t>(m)] += src.Q;
    else
      excludedPower += src.Q;
  }

  // --- PCG (Jacobi) init -----------------------------------------------------
  // Initial guess: conductance-weighted mean fluid temperature (constant field).
  double hAll = 0;
  double hTAll = 0;
  for (const auto& f : robin) {
    if (A.active[static_cast<size_t>(f.cell)] >= 0) {
      hAll += f.h * area;
      hTAll += f.h * area * f.Tf;
    }
  }
  const double x0scalar = hAll > 0 ? hTAll / hAll : 0.0;

  std::vector<double> x0(static_cast<size_t>(n), x0scalar);
  if (!problem.initialT.empty()) {
    const std::vector<double>& init = problem.initialT;
    for (int64_t idx = 0; idx < total; idx++) {
      const int32_t m = A.active[static_cast<size_t>(idx)];
      if (m >= 0 && isFinite(init[static_cast<size_t>(idx)]))
        x0[static_cast<size_t>(m)] = init[static_cast<size_t>(idx)];
    }
  }

  A.earlyOut = false;
  A.n = n;
  A.G = G;
  A.diag = std::move(diag);
  A.b = std::move(b);
  A.nbTable = std::move(nbTable);
  A.x0 = std::move(x0);
  A.excludedSolidCells = excludedSolidCells;
  A.excludedPower = excludedPower;
  return A;
}

}  // namespace cryo::conduction
