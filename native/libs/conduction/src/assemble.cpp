// ============================================================================================
// assemble.cpp — port of the fdm.ts assembly (front half of solveConduction).
// Same names, same constants, same arithmetic association. Section-anchor comments preserved.
//
// Factored (byte-neutral) into buildTopology() + assembleValues() so AssemblyCache can reuse
// the O(total)-grid topology passes across solves whose Robin/Neumann/warm-start VALUES moved
// but whose topology did not (the coupled Picard ladder). FP-identity discipline:
//   * per-cell Robin sums accumulate in Robin face order — exactly the order the map-based
//     original accumulated each cell's entry, so every ΣhA / ΣhATf double is bit-equal;
//   * diag stays the two-term `G·deg + ΣhA` add; the E9 mass add and the Neumann adds keep
//     their original positions in the accumulation chain;
//   * x0's conductance-weighted mean runs the verbatim original loop.
// The topology half keeps the original flood-fill arithmetic (map-based rSum) so component
// exclusion is bit-equal for ANY input, including pathological negative-h faces (which are
// simply never cached — their exclusion verdict depends on h magnitudes, not the cell set).
// ============================================================================================
#include "assemble.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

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

/// Everything assembly derives from the grid shape, the solid mask, and the Robin CELL SET
/// alone. `robinCells`/`robinHZero`/`solid` (plus the dims) are the cache key; the rest is the
/// derived topology. Immutable once built (`active`/`nbTable` are shared into every
/// AssembledSystem that reuses them).
struct AssemblyTopology {
  // ---- key ----
  int64_t nx{0}, ny{0}, nz{0};
  double dx{0.0};
  std::vector<uint8_t> solid;
  std::vector<int64_t> robinCells;  ///< f.cell per face, Robin order.
  std::vector<uint8_t> robinHZero;  ///< f.h·area == 0.0 per face (a VANISHED h moves topology).
  /// False ⇔ some f.h is negative or non-finite: component exclusion then depends on h
  /// magnitudes (sums can cancel), so the cell set alone is not a sound key.
  bool cacheable{true};

  // ---- derived ----
  int64_t n{0};
  std::shared_ptr<const std::vector<int32_t>> active;  ///< length total; −1 = not active.
  std::vector<int64_t> activeIdx;  ///< length n; grid idx of unknown m (ascending — m is rank).
  std::vector<uint8_t> deg;        ///< length n; active-neighbor count (0..6).
  std::shared_ptr<const std::vector<int32_t>> nbTable;  ///< length 6n.
  int64_t excludedSolidCells{0};
};

namespace {

/// The fdm.ts "no Robin faces" early return, shared by both assemble() entry points.
AssembledSystem earlyNoRobin(const ConductionProblem& problem) {
  AssembledSystem A;
  ConductionSolution sol;
  sol.ok = false;
  sol.T.assign(static_cast<size_t>(problem.nx * problem.ny * problem.nz), kNaN);
  sol.iterations = 0;
  sol.residual = kNaN;
  sol.excludedSolidCells = countSolid(problem.solid);
  sol.excludedPower = sumPower(problem.neumann);
  sol.error = "No Robin faces: the conduction system is singular (nothing carries heat away)";
  A.earlyOut = true;
  A.solution = std::move(sol);
  return A;
}

/// Topology half: per-cell Robin accumulation (for the exclusion sums), connected components,
/// active renumbering, degree + neighbor table. Verbatim arithmetic from the original body.
AssemblyTopology buildTopology(const ConductionProblem& problem) {
  const int64_t nx = problem.nx;
  const int64_t ny = problem.ny;
  const int64_t nz = problem.nz;
  const double dx = problem.dx;
  const std::vector<uint8_t>& solid = problem.solid;
  const std::vector<RobinFace>& robin = problem.robin;

  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;

  AssemblyTopology t;
  t.nx = nx;
  t.ny = ny;
  t.nz = nz;
  t.dx = dx;
  t.solid = solid;
  t.robinCells.reserve(robin.size());
  t.robinHZero.reserve(robin.size());
  const double area = dx * dx;
  for (const auto& f : robin) {
    t.robinCells.push_back(f.cell);
    // The exclusion sums accumulate f.h * area, so THAT product's zero-ness is the key bit —
    // a subnormal h whose product underflows to exactly 0.0 excludes just like h == 0
    // (review finding: keying on the raw h literal missed the underflow case). With all
    // terms >= 0, a per-cell sum is 0 iff every term is exactly 0, so the per-face pattern
    // fully determines the component-exclusion verdict.
    t.robinHZero.push_back(f.h * area == 0.0 ? 1 : 0);
    if (!(f.h >= 0.0)) t.cacheable = false;  // negative or NaN h
  }

  // --- per-cell Robin accumulation -----------------------------------------
  std::unordered_map<int64_t, double> sumHA;  // cell → Σ h·A
  for (const auto& f : robin) sumHA[f.cell] += f.h * area;
  auto getHA = [&](int64_t cell) -> double {
    auto it = sumHA.find(cell);
    return it == sumHA.end() ? 0.0 : it->second;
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
  auto active = std::make_shared<std::vector<int32_t>>(static_cast<size_t>(total), -1);
  int64_t n = 0;
  int64_t excludedSolidCells = 0;
  for (int64_t idx = 0; idx < total; idx++) {
    if (solid[static_cast<size_t>(idx)] == 0) continue;
    if (compRobin[static_cast<size_t>(comp[static_cast<size_t>(idx)])] > 0)
      (*active)[static_cast<size_t>(idx)] = static_cast<int32_t>(n++);
    else
      excludedSolidCells++;
  }
  t.excludedSolidCells = excludedSolidCells;
  t.n = n;
  if (n == 0) {
    t.active = std::move(active);
    return t;  // assembleValues produces the all-excluded early-out.
  }

  // --- neighbor table + degree (the topological half of the assembly loop) ----
  t.activeIdx.reserve(static_cast<size_t>(n));
  t.deg.assign(static_cast<size_t>(n), 0);
  auto nbTable = std::make_shared<std::vector<int32_t>>(static_cast<size_t>(n * 6), -1);
  for (int64_t idx = 0; idx < total; idx++) {
    const int32_t m = (*active)[static_cast<size_t>(idx)];
    if (m < 0) continue;
    t.activeIdx.push_back(idx);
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
      if (nb >= 0 && (*active)[static_cast<size_t>(nb)] >= 0) {
        (*nbTable)[static_cast<size_t>(m * 6 + d)] = (*active)[static_cast<size_t>(nb)];
        deg++;
      }
    }
    t.deg[static_cast<size_t>(m)] = static_cast<uint8_t>(deg);
  }
  t.active = std::move(active);
  t.nbTable = std::move(nbTable);
  return t;
}

/// Value half: diag, RHS, x0, excludedPower from the current problem VALUES over a (possibly
/// reused) topology. Accumulation orders match the original exactly — see the header note.
AssembledSystem assembleValues(const ConductionProblem& problem, const AssemblyTopology& t) {
  const std::vector<RobinFace>& robin = problem.robin;
  const std::vector<NeumannSource>& neumann = problem.neumann;
  const int64_t total = t.nx * t.ny * t.nz;

  AssembledSystem A;
  A.active = t.active;

  if (t.n == 0) {
    ConductionSolution sol;
    sol.ok = false;
    sol.T.assign(static_cast<size_t>(total), kNaN);
    sol.iterations = 0;
    sol.residual = kNaN;
    sol.excludedSolidCells = t.excludedSolidCells;
    sol.excludedPower = sumPower(neumann);
    sol.error = "No solid cells are thermally coupled to a fluid (all components excluded)";
    A.earlyOut = true;
    A.solution = std::move(sol);
    return A;
  }

  const int64_t n = t.n;
  const double dx = t.dx;
  const double area = dx * dx;
  const std::vector<int32_t>& active = *t.active;

  // --- per-active-cell Robin accumulation ------------------------------------
  // Face order — each cell's partial sums grow in the same order the map-based original
  // accumulated its entry, so the doubles are bit-equal.
  std::vector<double> sumHA(static_cast<size_t>(n), 0.0);   // m → Σ h·A
  std::vector<double> sumHAT(static_cast<size_t>(n), 0.0);  // m → Σ h·A·Tf
  for (const auto& f : robin) {
    const int32_t m = active[static_cast<size_t>(f.cell)];
    if (m >= 0) {
      sumHA[static_cast<size_t>(m)] += f.h * area;
      sumHAT[static_cast<size_t>(m)] += f.h * area * f.Tf;
    }
  }

  // --- assemble diag, RHS ------------------------------------------------------
  const double G = problem.k * dx;  // k·dx²/dx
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
  for (int64_t m = 0; m < n; m++) {
    diag[static_cast<size_t>(m)] =
        G * static_cast<double>(t.deg[static_cast<size_t>(m)]) + sumHA[static_cast<size_t>(m)];
    b[static_cast<size_t>(m)] = sumHAT[static_cast<size_t>(m)];
    if (massPrevT) {
      // E9/α (D-E9-3): diag[m] += mC; b[m] += mC·Tⁿ[idx] — SPD preserved (diag grows).
      diag[static_cast<size_t>(m)] += mC;
      b[static_cast<size_t>(m)] +=
          mC * (*massPrevT)[static_cast<size_t>(t.activeIdx[static_cast<size_t>(m)])];
    }
  }
  double excludedPower = 0;
  for (const auto& src : neumann) {
    const int32_t m = active[static_cast<size_t>(src.cell)];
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
    if (active[static_cast<size_t>(f.cell)] >= 0) {
      hAll += f.h * area;
      hTAll += f.h * area * f.Tf;
    }
  }
  const double x0scalar = hAll > 0 ? hTAll / hAll : 0.0;

  std::vector<double> x0(static_cast<size_t>(n), x0scalar);
  if (!problem.initialT.empty()) {
    const std::vector<double>& init = problem.initialT;
    // Active cells in ascending grid order — the original's idx sweep visited them in exactly
    // this order (m is the rank of its grid idx).
    for (int64_t m = 0; m < n; m++) {
      const int64_t idx = t.activeIdx[static_cast<size_t>(m)];
      if (isFinite(init[static_cast<size_t>(idx)]))
        x0[static_cast<size_t>(m)] = init[static_cast<size_t>(idx)];
    }
  }

  A.earlyOut = false;
  A.n = n;
  A.G = G;
  A.diag = std::move(diag);
  A.b = std::move(b);
  A.nbTable = t.nbTable;
  A.x0 = std::move(x0);
  A.excludedSolidCells = t.excludedSolidCells;
  A.excludedPower = excludedPower;
  return A;
}

/// True ⇔ `t` was built from a problem with the same grid shape, solid mask, and Robin cell
/// set (with the same h·area == 0 pattern, all h ≥ 0) — the exact inputs the topology half
/// reads. The zero test is on the PRODUCT (matching the exclusion sums), so a subnormal h
/// whose h·area underflows to 0.0 keys the same as h == 0.
bool topologyMatches(const AssemblyTopology& t, const ConductionProblem& problem) {
  if (!t.cacheable) return false;
  if (problem.nx != t.nx || problem.ny != t.ny || problem.nz != t.nz || problem.dx != t.dx)
    return false;
  const std::vector<RobinFace>& robin = problem.robin;
  if (robin.size() != t.robinCells.size()) return false;
  const double area = problem.dx * problem.dx;  // dx already matched t.dx above
  for (size_t i = 0; i < robin.size(); i++) {
    const RobinFace& f = robin[i];
    if (f.cell != t.robinCells[i]) return false;
    if (!(f.h >= 0.0)) return false;  // negative/NaN h: exclusion sums become h-dependent
    if ((f.h * area == 0.0) != (t.robinHZero[i] != 0)) return false;
  }
  if (problem.solid.size() != t.solid.size()) return false;
  if (!std::equal(t.solid.begin(), t.solid.end(), problem.solid.begin())) return false;
  return true;
}

}  // namespace

AssembledSystem assemble(const ConductionProblem& problem) {
  if (problem.robin.empty()) return earlyNoRobin(problem);
  const AssemblyTopology t = buildTopology(problem);
  return assembleValues(problem, t);
}

AssembledSystem AssemblyCache::assemble(const ConductionProblem& problem) {
  if (problem.robin.empty()) return earlyNoRobin(problem);
  std::shared_ptr<const AssemblyTopology> topo;
  {
    std::lock_guard<std::mutex> lock(mu_);
    topo = topo_;
  }
  if (topo && topologyMatches(*topo, problem)) return assembleValues(problem, *topo);
  auto built = std::make_shared<AssemblyTopology>(buildTopology(problem));
  AssembledSystem A = assembleValues(problem, *built);
  if (built->cacheable) {
    std::lock_guard<std::mutex> lock(mu_);
    topo_ = std::move(built);
  }
  return A;
}

}  // namespace cryo::conduction
