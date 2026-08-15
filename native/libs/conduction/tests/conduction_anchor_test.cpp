// ============================================================================================
// conduction_anchor_test.cpp (label cpu) — analytic anchors for the CPU-f64 conduction solver.
//
// Ported from the fdm.ts test file (src/engine/plate/fdm.test.ts): the exact same slab
// construction and the exact same isolated-island construction, plus a pure 1-D column whose
// DISCRETE steady solution has a closed form (the FDM reproduces it to solver tolerance).
//
// The 1-D column and the isolated cell are resolved by the cell-centered FDM to machine
// precision, so they are gated to 1e-3 K against their exact discrete/analytic value. The slab
// carries the documented ~3% cell-centered discretization error vs the CONTINUOUS analytic
// resistance, so — exactly like fdm.test.ts — its <3% band is the gate on the discretization
// while the analytic constant itself is checked to 1e-3 K.
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// ---- 1-D column: N cells stacked in z, cross-section dx². Flux Q into cell 0, Robin (h,Tf)
// on the top face of cell N-1. Exact discrete steady solution (series of resistances):
//   T[N-1] = Tf + Q/(h·dx²);   T[m] - T[m+1] = Q/(k·dx)  (each of the N-1 links).
void column1D() {
  const int64_t N = 20;
  const double dx = 1e-3;
  const double k = 390.0;
  const double h = 5000.0;
  const double Tf = 250.0;
  const double Q = 3.0;  // W into cell 0

  ConductionProblem prob;
  prob.nx = 1;
  prob.ny = 1;
  prob.nz = N;
  prob.dx = dx;
  prob.k = k;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(N), 1);
  prob.robin.push_back({N - 1, h, Tf});     // top face of the top cell
  prob.neumann.push_back({0, Q});           // flux into the bottom cell
  prob.tolerance = 1e-10;
  prob.maxIterations = 5000;

  ConductionSolution sol = solveConduction(prob, 1);
  check(sol.ok, "column1D solve ok", sol.error);
  check(sol.excludedSolidCells == 0, "column1D no excluded cells");

  const double G = k * dx;                  // link conductance
  const double Ttop = Tf + Q / (h * dx * dx);
  for (int64_t m = 0; m < N; ++m) {
    // exact: T[m] = Ttop + (N-1-m)·Q/G
    const double expected = Ttop + static_cast<double>(N - 1 - m) * (Q / G);
    const double got = sol.T[static_cast<size_t>(m)];
    check(std::fabs(got - expected) <= 1e-3,
          "column1D T[" + std::to_string(m) + "] within 1e-3 K of exact discrete value",
          "expected " + std::to_string(expected) + " got " + std::to_string(got));
  }
}

// ---- slab: the fdm.test.ts construction, verbatim. 40×40×5 mm, k=390, top-only wetted
// h=5000/Tf=250, 100 W spread over the bottom face. Continuous analytic dT = 13.3013 K.
void slab() {
  const int64_t nx = 40, ny = 40, nz = 5;
  const double dx = 1e-3;
  const double k = 390.0;
  const double h = 5000.0;
  const double Tf = 250.0;
  const double Q = 100.0;
  const double A = static_cast<double>(nx) * static_cast<double>(ny) * dx * dx;  // 1.6e-3 m²

  ConductionProblem prob;
  prob.nx = nx;
  prob.ny = ny;
  prob.nz = nz;
  prob.dx = dx;
  prob.k = k;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = Q / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      prob.robin.push_back({i + nx * j + nx * ny * (nz - 1), h, Tf});  // top faces
      prob.neumann.push_back({i + nx * j, perCell});                    // bottom flux
    }
  }
  prob.tolerance = 1e-8;

  ConductionSolution sol = solveConduction(prob, 1);
  check(sol.ok, "slab solve ok", sol.error);
  check(sol.excludedSolidCells == 0, "slab no excluded cells");

  double sum = 0;
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i) sum += sol.T[static_cast<size_t>(i + nx * j)];
  const double TbaseAvg = sum / static_cast<double>(nx * ny);
  const double dT = TbaseAvg - Tf;
  const double analytic = Q * ((static_cast<double>(nz) * dx) / (k * A) + 1.0 / (h * A));  // 13.3013 K

  // analytic constant exact to 1e-3 (matches fdm.test.ts `toBeCloseTo(13.3013, 3)`).
  check(std::fabs(analytic - 13.3013) <= 5e-4, "slab analytic constant == 13.3013",
        "analytic=" + std::to_string(analytic));
  // discretization band: < 3% (matches fdm.test.ts).
  check(std::fabs(dT - analytic) / analytic < 0.03, "slab dT within 3% of analytic",
        "dT=" + std::to_string(dT) + " analytic=" + std::to_string(analytic));

  // energy balance closes to < 0.5% (matches fdm.test.ts).
  double Qout = 0;
  for (const auto& f : prob.robin)
    Qout += f.h * dx * dx * (sol.T[static_cast<size_t>(f.cell)] - f.Tf);
  check(std::fabs(Q - Qout) / Q < 0.005, "slab energy balance < 0.5%",
        "Qout=" + std::to_string(Qout));
}

// ---- isolated-island exclusion + exact wetted-cell temperature (fdm.test.ts verbatim).
void isolatedIsland() {
  ConductionProblem prob;
  prob.nx = 3;
  prob.ny = 1;
  prob.nz = 1;
  prob.dx = 1e-3;
  prob.k = 390.0;
  // middle void; two isolated blocks
  prob.solid = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1, 0, 1});
  prob.robin.push_back({0, 1000.0, 300.0});
  prob.neumann.push_back({0, 1.0});
  prob.neumann.push_back({2, 5.0});

  ConductionSolution sol = solveConduction(prob, 1);
  check(sol.ok, "isolated solve ok", sol.error);
  check(sol.excludedSolidCells == 1, "isolated excludedSolidCells == 1");
  check(std::fabs(sol.excludedPower - 5.0) <= 1e-9, "isolated excludedPower == 5 W",
        "excludedPower=" + std::to_string(sol.excludedPower));
  check(std::isnan(sol.T[2]), "isolated island T[2] is NaN");
  check(std::isnan(sol.T[1]), "void T[1] is NaN");
  // wetted cell: T = Tf + Q/(hA) = 300 + 1/(1000·1e-6) = 1300 K
  check(std::fabs(sol.T[0] - 1300.0) <= 1e-3, "isolated wetted T[0] == 1300 K",
        "T[0]=" + std::to_string(sol.T[0]));
}

// ---- singular system: no Robin faces ⇒ ok=false, excludedPower accounts the load.
void singular() {
  ConductionProblem prob;
  prob.nx = 40;
  prob.ny = 40;
  prob.nz = 5;
  prob.dx = 1e-3;
  prob.k = 390.0;
  prob.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(40 * 40 * 5), 1);
  for (int64_t j = 0; j < 40; ++j)
    for (int64_t i = 0; i < 40; ++i) prob.neumann.push_back({i + 40 * j, 100.0 / 1600.0});
  // no robin faces
  ConductionSolution sol = solveConduction(prob, 1);
  check(!sol.ok, "singular solve reports failure");
  check(!sol.error.empty(), "singular has error message");
  check(std::fabs(sol.excludedPower - 100.0) <= 1e-6, "singular excludedPower == total load",
        "excludedPower=" + std::to_string(sol.excludedPower));
}

// ---- degenerate solid mask: conduction.hpp documents a NULL mask as the "no solid cells"
// input, so it must reach the all-excluded early-out rather than reading past the end of an
// empty vector. Same for any mask shorter than nx·ny·nz. Both forms must agree, byte for byte,
// with an all-void mask OF THE RIGHT LENGTH, and none of the three may crash.
void degenerateMask() {
  const int64_t nx = 8, ny = 6, nz = 4;
  const auto total = static_cast<size_t>(nx * ny * nz);
  ConductionProblem base;
  base.nx = nx;
  base.ny = ny;
  base.nz = nz;
  base.dx = 1e-3;
  base.k = 390.0;
  // Robin faces AND a load, so the no-Robin early-out is NOT what answers this.
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i) base.robin.push_back({i + nx * j, 5000.0, 250.0});
  base.neumann.push_back({0, 7.0});

  ConductionProblem allVoid = base;  // the reference shape: right length, every cell void
  allVoid.solid = std::make_shared<const std::vector<uint8_t>>(total, 0);
  ConductionProblem nullMask = base;  // solid stays default-constructed => NULL
  ConductionProblem shortMask = base;
  shortMask.solid = std::make_shared<const std::vector<uint8_t>>(total / 2, 1);

  const ConductionSolution ref = solveConduction(allVoid, 1);
  check(!ref.ok && !ref.error.empty(), "degenerate: all-void mask reports the excluded failure");
  check(ref.T.size() == total, "degenerate: all-void T is full-grid length");
  for (const auto& [label, prob] :
       {std::pair<const char*, const ConductionProblem*>{"null mask", &nullMask},
        std::pair<const char*, const ConductionProblem*>{"short mask", &shortMask}}) {
    const ConductionSolution s = solveConduction(*prob, 1);  // must not read out of bounds
    check(s.ok == ref.ok && s.error == ref.error,
          std::string("degenerate: ") + label + " matches the all-void verdict");
    check(s.T.size() == ref.T.size(), std::string("degenerate: ") + label + " T length");
    check(s.excludedSolidCells == ref.excludedSolidCells,
          std::string("degenerate: ") + label + " excludedSolidCells");
    check(s.excludedPower == ref.excludedPower,
          std::string("degenerate: ") + label + " excludedPower (the dropped load)");
  }
}

}  // namespace

int main() {
  try {
    column1D();
    slab();
    isolatedIsland();
    singular();
    degenerateMask();
  } catch (const std::exception& e) {
    fail("conduction_anchor_test threw", e.what());
  }
  return exitCode();
}
