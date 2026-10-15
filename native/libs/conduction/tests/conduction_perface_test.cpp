// ============================================================================================
// conduction_perface_test.cpp (label cpu) — E13/P1 per-face operator (D-E13-4/6/7): per-cell k
// (harmonic-mean face conductances) and in-matrix interface faces (series R″), CPU-f64 engine.
//
// Gates:
//   1. Two-material 1-D column (Si | Cu) with ONE TIM face: the discrete steady solution is a
//      series of resistances with closed-form link drops — Q/(dx·k) inside a material,
//      Q/(dx·harmonic(k_a,k_b)) across the material face, and Q/G_f with 1/G_f = 1/G_cond +
//      R″·1e-6/dx² across the TIM face. Checked cell-by-cell to 1e-6 K.
//   2. A uniform per-cell k reproduces the scalar-G solve to 1e-6 K (the harmonic mean of equal
//      k is exact; only the diagonal's summation order differs — the P1 tolerance tier).
//   3. "interfaces only" and "uniform cellK + the same interfaces" are BIT-identical (same Gf).
//   4. D-N5: a per-face solve is byte-identical across thread counts (T + residualHistory).
//   5. The AssemblyCache topology reuse rebuilds Gf from the VALUES: same problem twice on one
//      backend is bit-identical; a changed R″ on the same topology changes the answer.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

// 1-D column, N cells in z: cells [0, nSi) at kSi, the rest at kCu; a TIM face between cells
// (nSi−1, nSi) with R″ (K·mm²/W); Q into cell 0; Robin (h, Tf) on the top face of cell N−1.
ConductionProblem column(int64_t N, int64_t nSi, double kSi, double kCu, double dx,
                         std::optional<double> timR, double Q, double h, double Tf, bool withCellK) {
  ConductionProblem p;
  p.nx = 1;
  p.ny = 1;
  p.nz = N;
  p.dx = dx;
  p.k = kCu;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(N), 1);
  if (withCellK) {
    std::vector<double> kc(static_cast<size_t>(N), kCu);
    for (int64_t m = 0; m < nSi; ++m) kc[static_cast<size_t>(m)] = kSi;
    p.cellK = freezeField(std::move(kc));
  }
  if (timR.has_value()) p.interfaces.push_back({nSi - 1, nSi, *timR});
  p.robin.push_back({N - 1, h, Tf});
  p.neumann.push_back({0, Q});
  p.tolerance = 1e-12;
  p.maxIterations = 20000;
  return p;
}

void seriesColumnAnalytic() {
  const int64_t N = 20, nSi = 5;
  const double dx = 1e-3, kSi = 150.0, kCu = 390.0, R = 20.0, Q = 3.0, h = 5000.0, Tf = 250.0;
  const ConductionProblem prob = column(N, nSi, kSi, kCu, dx, R, Q, h, Tf, true);
  const ConductionSolution sol = solveConduction(prob, 1);
  check(sol.ok, "series column: solve ok", sol.error);
  // Link conductances, bottom-up: face (m, m+1).
  auto linkG = [&](int64_t m) {
    const double ka = m < nSi ? kSi : kCu;
    const double kb = (m + 1) < nSi ? kSi : kCu;
    const double kh = (ka == kb) ? ka : (2.0 * ka * kb) / (ka + kb);
    double g = kh * dx;
    if (m == nSi - 1) g = 1.0 / (1.0 / g + R * 1e-6 / (dx * dx));  // the TIM face in series
    return g;
  };
  const double Ttop = Tf + Q / (h * dx * dx);
  double expected = Ttop;
  std::vector<double> exp(static_cast<size_t>(N), 0.0);
  exp[static_cast<size_t>(N - 1)] = Ttop;
  for (int64_t m = N - 2; m >= 0; --m) {
    expected += Q / linkG(m);
    exp[static_cast<size_t>(m)] = expected;
  }
  double worst = 0;
  for (int64_t m = 0; m < N; ++m)
    worst = std::max(worst, std::fabs(sol.T[static_cast<size_t>(m)] - exp[static_cast<size_t>(m)]));
  check(worst <= 1e-6, "series column: every cell within 1e-6 K of the closed form",
        "worst |ΔT| = " + std::to_string(worst));
  // The TIM face drop itself: Q·R″·1e-6/dx² = 3·20e-6/1e-6 = 60 K.
  const double timDrop = sol.T[static_cast<size_t>(nSi - 1)] - sol.T[static_cast<size_t>(nSi)] -
                         Q / (((2.0 * kSi * kCu) / (kSi + kCu)) * dx);
  check(std::fabs(timDrop - Q * R * 1e-6 / (dx * dx)) <= 1e-6,
        "series column: the TIM face carries exactly Q·R″·1e-6/dx²", "got " + std::to_string(timDrop));
}

// 20×20×5 slab, top faces wetted, 100 W over the bottom faces (the anchor-test construction).
ConductionProblem slab(bool uniformCellK, std::optional<double> planeR) {
  const int64_t nx = 20, ny = 20, nz = 5;
  const double dx = 1e-3, k = 390.0;
  ConductionProblem p;
  p.nx = nx;
  p.ny = ny;
  p.nz = nz;
  p.dx = dx;
  p.k = k;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 100.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i) {
      p.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      p.neumann.push_back({i + nx * j, perCell});
    }
  if (uniformCellK) p.cellK = freezeField(std::vector<double>(static_cast<size_t>(nx * ny * nz), k));
  if (planeR.has_value())  // an interface plane between z-layers 1 and 2, every column
    for (int64_t j = 0; j < ny; ++j)
      for (int64_t i = 0; i < nx; ++i)
        p.interfaces.push_back({i + nx * j + nx * ny * 1, i + nx * j + nx * ny * 2, *planeR});
  p.tolerance = 1e-10;
  p.maxIterations = 20000;
  return p;
}

void uniformCellKMatchesScalar() {
  const ConductionSolution a = solveConduction(slab(false, std::nullopt), 1);
  const ConductionSolution b = solveConduction(slab(true, std::nullopt), 1);
  check(a.ok && b.ok, "uniform cellK: both solves ok");
  double worst = 0;
  for (size_t i = 0; i < a.T.size(); ++i) worst = std::max(worst, std::fabs(a.T[i] - b.T[i]));
  check(worst <= 1e-6, "uniform cellK: matches the scalar-G solve to 1e-6 K",
        "worst |ΔT| = " + std::to_string(worst));
}

void interfacesOnlyBitEqualsCellKPlusInterfaces() {
  const ConductionSolution a = solveConduction(slab(false, 10.0), 1);
  const ConductionSolution b = solveConduction(slab(true, 10.0), 1);
  check(a.ok && b.ok, "interfaces: both solves ok");
  check(bytesEqual(a.T, b.T) && bytesEqual(a.residualHistory, b.residualHistory),
        "interfaces-only and uniform-cellK+interfaces are BIT-identical (same Gf)");
  // The plane carries the whole 100 W, 0.25 W per face. The CENTER-TO-CENTER ΔT across it is
  // q_f·(1/G_cond + R″·1e-6/dx²) = 0.25·(1/(390·1e-3) + 10) = 3.141026 K — the half-cell
  // conduction term PLUS the TIM; the TIM-only part is q″·R″·1e-6 = (100/4e-4)·10e-6 = 2.5 K.
  const int64_t nx = 20, ny = 20;
  double dsum = 0;
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i)
      dsum += a.T[static_cast<size_t>(i + nx * j + nx * ny * 1)] -
              a.T[static_cast<size_t>(i + nx * j + nx * ny * 2)];
  const double meanDrop = dsum / static_cast<double>(nx * ny);
  const double qFace = 100.0 / static_cast<double>(nx * ny);
  const double expectedRaw = qFace * (1.0 / (390.0 * 1e-3) + 10.0 * 1e-6 / (1e-3 * 1e-3));
  check(std::fabs(meanDrop - expectedRaw) <= 1e-6,
        "interface plane: mean center-to-center drop = q_f·(1/G_cond + R″·1e-6/dx²) = 3.141 K",
        "got " + std::to_string(meanDrop) + " expected " + std::to_string(expectedRaw));
  check(std::fabs((meanDrop - qFace / (390.0 * 1e-3)) - 2.5) <= 1e-6,
        "interface plane: TIM-only part = q″·R″·1e-6 = 2.5 K",
        "got " + std::to_string(meanDrop - qFace / (390.0 * 1e-3)));
}

void threadCountByteReplay() {
  const ConductionProblem problem = slab(true, 10.0);
  const ConductionSolution t1 = solveConduction(problem, 1);
  check(t1.ok, "byte-replay: threads=1 ok", t1.error);
  for (int width : {8, 16, 32, 64}) {
    const ConductionSolution threaded = solveConduction(problem, width);
    const std::string label = "byte-replay: threads=1 vs " + std::to_string(width);
    check(threaded.ok, label + " solve ok", threaded.error);
    check(bytesEqual(t1.T, threaded.T), label + " T identical");
    check(bytesEqual(t1.residualHistory, threaded.residualHistory),
          label + " residualHistory identical");
    check(t1.iterations == threaded.iterations && t1.residual == threaded.residual,
          label + " iterations and final residual identical");
  }
}

void assemblyCacheRebuildsValues() {
  std::unique_ptr<ConductionBackend> be = makeConductionBackend(BackendPreference::Cpu);
  const ConductionProblem p10 = slab(true, 10.0);
  const ConductionSolution first = be->solve(p10);
  const ConductionSolution again = be->solve(p10);  // topology cache hit; Gf rebuilt from values
  check(first.ok && again.ok, "cache: both solves ok");
  check(bytesEqual(first.T, again.T), "cache: same per-face problem twice is bit-identical");
  ConductionProblem p40 = slab(true, 40.0);
  p40.solid = p10.solid;  // same frozen mask ⇒ identity-keyed topology hit
  const ConductionSolution changed = be->solve(p40);
  check(changed.ok && !bytesEqual(first.T, changed.T),
        "cache: a changed R″ on the same topology changes the answer (Gf is a value, not topology)");
}

}  // namespace

int main() {
  seriesColumnAnalytic();
  uniformCellKMatchesScalar();
  interfacesOnlyBitEqualsCellKPlusInterfaces();
  threadCountByteReplay();
  assemblyCacheRebuildsValues();
  return exitCode();
}
