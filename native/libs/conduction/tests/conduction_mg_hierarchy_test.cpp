// ============================================================================================
// conduction_mg_hierarchy_test.cpp (label cpu; registered under CRYO_BUILD_GPU — the hierarchy
// exists only for the GPU preconditioner) — invariants of the multigrid hierarchy
// (docs/design/gpu-multigrid-preconditioner.md §2–3). Two independent load-bearing checks:
//   (1) DENSE GALERKIN IDENTITY, level by level: the operator implied by the hierarchy
//       (diag = child-sum − 2·G·intMult, off-diag = −G·mult) must equal the explicit PᵀAP
//       of the previous level entry by entry — including that entries the hierarchy declares
//       absent (nbTable −1) are exactly zero in the product.
//   (2) DIRECT-FROM-FINE cross-check on the deepest level: diag_l computed by the recursion
//       must equal Σ_{fine i ∈ aggregate} diag_0(i) − 2·G·(count of level-0 edges internal to
//       the aggregate), with the aggregate map built by composing parent chains. This is the
//       assertion that catches the "intMult = all internal fine edges" mis-reading, which
//       agrees with the recursion at level 1 and silently diverges (eventually to NEGATIVE
//       diagonals) from level 2 on — the design review's math finding [0].
// Plus: per-level Gershgorin bound WITH strict diag > 0 (the shaders divide unguarded),
// parent/child bijection, adjacency symmetry, byte-deterministic rebuild, odd dims, voids +
// component exclusion, E9 mass term, and the degenerate no-coarsen case.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include "assemble.hpp"
#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "mg_hierarchy.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// 10×6×3 slab with an interior void bar, an isolated (excluded) corner island, Robin top,
// two Neumann loads — small enough for dense algebra, rich enough to exercise renumbering,
// partial boundary blocks in every axis, and exclusion.
ConductionProblem smallProblem() {
  const int64_t nx = 10, ny = 6, nz = 3;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  std::vector<uint8_t> solid(static_cast<size_t>(total), 1);  // frozen into `prob` below
  for (int64_t i = 2; i < 8; i++)  // void bar on the middle layer
    solid[static_cast<size_t>(i + nx * 2 + nxny * 1)] = 0;
  // Isolated 1×1 column at (9,5): sever its in-plane links so component exclusion fires.
  solid[static_cast<size_t>(8 + nx * 5 + nxny * 0)] = 0;
  solid[static_cast<size_t>(8 + nx * 5 + nxny * 1)] = 0;
  solid[static_cast<size_t>(8 + nx * 5 + nxny * 2)] = 0;
  solid[static_cast<size_t>(9 + nx * 4 + nxny * 0)] = 0;
  solid[static_cast<size_t>(9 + nx * 4 + nxny * 1)] = 0;
  solid[static_cast<size_t>(9 + nx * 4 + nxny * 2)] = 0;
  for (int64_t j = 0; j < ny; j++)
    for (int64_t i = 0; i < nx; i++) {
      const int64_t idx = i + nx * j + nxny * (nz - 1);
      if (solid[static_cast<size_t>(idx)] == 1) prob.robin.push_back({idx, 4200.0, 250.0});
    }
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  prob.neumann.push_back({1 + nx * 1, 5.0});
  prob.neumann.push_back({4 + nx * 3, 3.0});
  return prob;
}

// 16×12×8 solid slab with a few voids: reaches THREE coarse levels (8×6×4 → 4×3×2 → 2×2×1)
// under small thresholds — deep enough for the level-2+ recursion divergence to manifest.
ConductionProblem deepProblem() {
  const int64_t nx = 16, ny = 12, nz = 8;
  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = 1e-3;
  prob.k = 390.0;
  const int64_t total = nx * ny * nz;
  const int64_t nxny = nx * ny;
  std::vector<uint8_t> solid(static_cast<size_t>(total), 1);  // frozen into `prob` below
  for (int64_t j = 3; j < 9; j += 2)  // scattered voids on two layers
    for (int64_t i = 3; i < 13; i += 3) {
      solid[static_cast<size_t>(i + nx * j + nxny * 3)] = 0;
      solid[static_cast<size_t>(i + nx * j + nxny * 5)] = 0;
    }
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::move(solid));
  for (int64_t j = 0; j < ny; j++)
    for (int64_t i = 0; i < nx; i++)
      prob.robin.push_back({i + nx * j + nxny * (nz - 1), 4200.0, 250.0});
  prob.neumann.push_back({5 + nx * 5, 8.0});
  return prob;
}

// Dense n×n matrix of the level-l operator implied by the hierarchy.
std::vector<double> denseOperator(int64_t n, const std::vector<double>& diag, double G,
                                  const std::vector<int32_t>& nb,
                                  const std::vector<double>* mult) {
  std::vector<double> A(static_cast<size_t>(n * n), 0.0);
  for (int64_t m = 0; m < n; m++) {
    A[static_cast<size_t>(m * n + m)] = diag[static_cast<size_t>(m)];
    for (int d = 0; d < 6; d++) {
      const int32_t m2 = nb[static_cast<size_t>(m * 6 + d)];
      if (m2 < 0) continue;
      const double w = mult ? G * (*mult)[static_cast<size_t>(m * 6 + d)] : G;
      A[static_cast<size_t>(m * n + m2)] -= w;
    }
  }
  return A;
}

// Pᵀ·A·P with P = injection from parent[].
std::vector<double> galerkinDense(const std::vector<double>& Af, int64_t nf,
                                  const std::vector<int32_t>& parent, int64_t nc) {
  std::vector<double> Ac(static_cast<size_t>(nc * nc), 0.0);
  for (int64_t i = 0; i < nf; i++)
    for (int64_t j = 0; j < nf; j++) {
      const double v = Af[static_cast<size_t>(i * nf + j)];
      if (v != 0.0)
        Ac[static_cast<size_t>(static_cast<int64_t>(parent[static_cast<size_t>(i)]) * nc +
                               parent[static_cast<size_t>(j)])] += v;
    }
  return Ac;
}

// The hierarchy's implied diag at level l+1 from the level-l diag (the recursion the device
// kernel mg_diag_restrict implements).
std::vector<double> impliedCoarseDiag(const MgLevel& co, const std::vector<double>& fineDiag,
                                      double G) {
  std::vector<double> diag(static_cast<size_t>(co.n), 0.0);
  for (int64_t M = 0; M < co.n; M++) {
    double s = 0.0;
    for (int64_t slot = 0; slot < 8; slot++) {
      const int32_t c = co.childTable[static_cast<size_t>(M * 8 + slot)];
      if (c >= 0) s += fineDiag[static_cast<size_t>(c)];
    }
    diag[static_cast<size_t>(M)] = s - 2.0 * G * co.intMult[static_cast<size_t>(M)];
  }
  return diag;
}

bool nearlyEqual(double a, double b, double scale) {
  return std::abs(a - b) <= 1e-12 * scale;
}

void checkLevelAgainstDense(const MgHierarchy& h, size_t l, const std::vector<double>& fineDiag,
                            const std::vector<double>& fineDense, double G,
                            const std::string& name, std::vector<double>& outCoarseDiag,
                            std::vector<double>& outCoarseDense) {
  const MgLevel& fine = h.levels[l];
  const MgLevel& co = h.levels[l + 1];
  const std::string tag = name + " L" + std::to_string(l) + "->L" + std::to_string(l + 1);

  const std::vector<double> ref = galerkinDense(fineDense, fine.n, fine.parent, co.n);
  outCoarseDiag = impliedCoarseDiag(co, fineDiag, G);
  outCoarseDense = denseOperator(co.n, outCoarseDiag, G, co.nbTable, &co.mult);

  double scale = 0.0;
  for (double v : ref) scale = std::max(scale, std::abs(v));
  bool ok = true;
  for (int64_t idx = 0; idx < co.n * co.n && ok; idx++)
    ok = nearlyEqual(ref[static_cast<size_t>(idx)], outCoarseDense[static_cast<size_t>(idx)],
                     scale);
  check(ok, tag + ": Galerkin dense identity (P^T A P == implied operator, all entries)");

  // Gershgorin per level with STRICT positivity (the shaders divide by diag unguarded).
  bool gersh = true;
  for (int64_t M = 0; M < co.n && gersh; M++) {
    double row = 0.0;
    for (int d = 0; d < 6; d++) row += co.mult[static_cast<size_t>(M * 6 + d)];
    gersh = outCoarseDiag[static_cast<size_t>(M)] > 0.0 &&
            outCoarseDiag[static_cast<size_t>(M)] >= G * row - 1e-12 * scale;
  }
  check(gersh, tag + ": coarse diag > 0 and >= G * mult row sum (spec(D^-1 A) in (0,2])");
}

// Direct-from-fine cross-check on level L: compose parent chains to map every FINE unknown to
// its level-L aggregate, then verify diag_L == sum(fine diag_0 in aggregate)
// − 2G·(level-0 edges internal to the aggregate). Catches recursion/definition divergence at
// depth ≥ 2 that per-step checks could miss if they shared a wrong definition.
void checkDirectFromFine(const MgHierarchy& h, size_t L, const AssembledSystem& A,
                         const std::vector<double>& diagL, const std::string& name) {
  std::vector<int32_t> agg(static_cast<size_t>(A.n));
  for (int64_t m = 0; m < A.n; m++) agg[static_cast<size_t>(m)] = static_cast<int32_t>(m);
  for (size_t l = 0; l < L; l++)
    for (int64_t m = 0; m < A.n; m++)
      agg[static_cast<size_t>(m)] =
          h.levels[l].parent[static_cast<size_t>(agg[static_cast<size_t>(m)])];

  const MgLevel& lev = h.levels[L];
  std::vector<double> direct(static_cast<size_t>(lev.n), 0.0);
  for (int64_t m = 0; m < A.n; m++)
    direct[static_cast<size_t>(agg[static_cast<size_t>(m)])] += A.diag[static_cast<size_t>(m)];
  for (int64_t m = 0; m < A.n; m++)
    for (int d = 0; d < 6; d++) {
      const int32_t m2 = (*A.nbTable)[static_cast<size_t>(m * 6 + d)];
      if (m2 >= 0 && agg[static_cast<size_t>(m2)] == agg[static_cast<size_t>(m)])
        direct[static_cast<size_t>(agg[static_cast<size_t>(m)])] -= A.G;  // each edge twice
    }
  double scale = 0.0;
  for (double v : direct) scale = std::max(scale, std::abs(v));
  bool ok = true;
  for (int64_t M = 0; M < lev.n && ok; M++)
    ok = nearlyEqual(direct[static_cast<size_t>(M)], diagL[static_cast<size_t>(M)], scale);
  check(ok, name + " L" + std::to_string(L) +
                ": recursion diag == direct-from-fine Galerkin diag (aggregate composition)");
}

void checkStructure(const MgHierarchy& h, const std::string& name) {
  for (size_t l = 0; l + 1 < h.levels.size(); l++) {
    const MgLevel& fine = h.levels[l];
    const MgLevel& co = h.levels[l + 1];
    const std::string tag = name + " L" + std::to_string(l);

    bool parentOk = static_cast<int64_t>(fine.parent.size()) == fine.n;
    std::vector<int> seen(static_cast<size_t>(fine.n), 0);
    for (int64_t M = 0; M < co.n; M++)
      for (int64_t slot = 0; slot < 8; slot++) {
        const int32_t c = co.childTable[static_cast<size_t>(M * 8 + slot)];
        if (c < 0) continue;
        seen[static_cast<size_t>(c)]++;
        parentOk = parentOk && fine.parent[static_cast<size_t>(c)] == static_cast<int32_t>(M);
      }
    for (int64_t m = 0; m < fine.n; m++) parentOk = parentOk && seen[static_cast<size_t>(m)] == 1;
    check(parentOk, tag + ": parent/childTable bijection over actives");

    bool sym = true;
    for (int64_t M = 0; M < co.n && sym; M++)
      for (int d = 0; d < 6 && sym; d++) {
        const int32_t P2 = co.nbTable[static_cast<size_t>(M * 6 + d)];
        const double w = co.mult[static_cast<size_t>(M * 6 + d)];
        if (P2 < 0) {
          sym = w == 0.0;
          continue;
        }
        const int od = (d % 2 == 0) ? d + 1 : d - 1;
        sym = w > 0.0 && co.nbTable[static_cast<size_t>(P2 * 6 + od)] == static_cast<int32_t>(M) &&
              co.mult[static_cast<size_t>(P2 * 6 + od)] == w;
      }
    check(sym, tag + ": coarse adjacency symmetric, multiplicities matched");
  }
}

bool levelsEqual(const MgHierarchy& a, const MgHierarchy& b) {
  if (a.levels.size() != b.levels.size()) return false;
  for (size_t l = 0; l < a.levels.size(); l++) {
    const MgLevel& x = a.levels[l];
    const MgLevel& y = b.levels[l];
    if (x.n != y.n || x.nx != y.nx || x.ny != y.ny || x.nz != y.nz) return false;
    if (x.nbTable != y.nbTable || x.childTable != y.childTable || x.parent != y.parent)
      return false;
    if (x.mult.size() != y.mult.size() || x.intMult.size() != y.intMult.size()) return false;
    if (!x.mult.empty() &&
        std::memcmp(x.mult.data(), y.mult.data(), x.mult.size() * sizeof(double)) != 0)
      return false;
    if (!x.intMult.empty() &&
        std::memcmp(x.intMult.data(), y.intMult.data(), x.intMult.size() * sizeof(double)) != 0)
      return false;
  }
  return true;
}

void runCase(const ConductionProblem& prob, const std::string& name, int64_t minCoarseN,
             int maxLevels, size_t expectMinLevels) {
  const AssembledSystem A = assemble(prob);
  check(!A.earlyOut, name + ": assembles");
  const MgHierarchy h = buildMgHierarchy(prob.nx, prob.ny, prob.nz, *A.active, *A.nbTable, A.n,
                                         minCoarseN, maxLevels);
  check(h.levels.size() >= expectMinLevels, name + ": expected hierarchy depth",
        "levels=" + std::to_string(h.levels.size()));

  checkStructure(h, name);

  std::vector<double> diag = A.diag;
  std::vector<double> dense = denseOperator(A.n, diag, A.G, *A.nbTable, nullptr);
  for (size_t l = 0; l + 1 < h.levels.size(); l++) {
    std::vector<double> coarseDiag, coarseDense;
    checkLevelAgainstDense(h, l, diag, dense, A.G, name, coarseDiag, coarseDense);
    diag = std::move(coarseDiag);
    dense = std::move(coarseDense);
  }
  if (h.levels.size() >= 2)
    checkDirectFromFine(h, h.levels.size() - 1, A, diag, name);

  const MgHierarchy h2 = buildMgHierarchy(prob.nx, prob.ny, prob.nz, *A.active, *A.nbTable, A.n,
                                          minCoarseN, maxLevels);
  check(levelsEqual(h, h2), name + ": rebuild byte-identical");
}

}  // namespace

int main() {
  try {
    runCase(smallProblem(), "small-void-excluded", /*minCoarseN=*/2, /*maxLevels=*/4,
            /*expectMinLevels=*/3);
    runCase(deepProblem(), "deep-16x12x8", /*minCoarseN=*/4, /*maxLevels=*/4,
            /*expectMinLevels=*/4);

    {
      ConductionProblem prob;  // odd dims + partial boundary blocks in every axis
      prob.nx = 7;
      prob.ny = 5;
      prob.nz = 3;
      prob.dx = 1e-3;
      prob.k = 390.0;
      prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(7 * 5 * 3), 1);
      for (int64_t j = 0; j < 5; j++)
        for (int64_t i = 0; i < 7; i++) prob.robin.push_back({i + 7 * j + 35 * 2, 4200.0, 250.0});
      prob.neumann.push_back({3 + 7 * 2, 2.0});
      runCase(prob, "odd-dims", /*minCoarseN=*/2, /*maxLevels=*/3, /*expectMinLevels=*/3);
    }

    {
      ConductionProblem prob = smallProblem();  // E9 mass term rides inside diag
      prob.rhoCp = 3.4e6;
      prob.dt = 0.05;
      prob.prevT = std::make_shared<const std::vector<double>>(
          static_cast<size_t>(prob.nx * prob.ny * prob.nz), 300.0);
      runCase(prob, "transient-mass", /*minCoarseN=*/2, /*maxLevels=*/4, /*expectMinLevels=*/3);
    }

    {
      const ConductionProblem prob = smallProblem();  // degenerate: production thresholds
      const AssembledSystem A = assemble(prob);
      const MgHierarchy h =
          buildMgHierarchy(prob.nx, prob.ny, prob.nz, *A.active, *A.nbTable, A.n);
      check(h.levels.size() == 1, "no-coarsen: single level under production thresholds");
      check(h.levels[0].parent.empty() && h.levels[0].nbTable.empty(),
            "no-coarsen: level 0 carries no arrays");
    }
  } catch (const std::exception& ex) {
    cryo::testing::fail("conduction_mg_hierarchy_test threw", ex.what());
  }
  return exitCode();
}
