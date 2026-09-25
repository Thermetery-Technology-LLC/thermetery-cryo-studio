// ============================================================================================
// gpu_cg_perface_test.cpp (label gpu) — E13/P1 per-face operator on the GPU lane (D-E13-6).
//
// The three FINE kernels (stencil / init residual / true residual) run their `_gf` siblings when
// the arena carries GF; the MG/Chebyshev/Jacobi preconditioner stays on the scalar family
// (DIAG = scalar-family diagonal, SCAL[6] = G). Gates:
//   1. GPU vs CPU ≤ 1e-3 K on the two-material + TIM column and on a slab with a TIM plane.
//   2. GPU byte-rerun: the same per-face solve twice is memcmp-identical (T + residualHistory).
//   3. Arena switching on ONE backend: scalar → per-face → scalar, each vs CPU — proves the
//      arena is rebuilt in both directions (a scalar arena never serves a per-face problem).
// Exits 125 (SKIP) without a shaderFloat64 device (gpu_test_util.hpp).
// ============================================================================================
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
using cryo::testing::acquireGpuBackendOrSkip;
using cryo::testing::check;
using cryo::testing::compareF64Arrays;
using cryo::testing::exitCode;

namespace {

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

ConductionProblem column(int64_t N, int64_t nSi, double kSi, double kCu, double dx, double timR,
                         double Q, double h, double Tf) {
  ConductionProblem p;
  p.nx = 1;
  p.ny = 1;
  p.nz = N;
  p.dx = dx;
  p.k = kCu;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(N), 1);
  std::vector<double> kc(static_cast<size_t>(N), kCu);
  for (int64_t m = 0; m < nSi; ++m) kc[static_cast<size_t>(m)] = kSi;
  p.cellK = freezeField(std::move(kc));
  p.interfaces.push_back({nSi - 1, nSi, timR});
  p.robin.push_back({N - 1, h, Tf});
  p.neumann.push_back({0, Q});
  p.tolerance = 1e-10;
  p.maxIterations = 20000;
  return p;
}

// 20×20×5 slab, top faces wetted, 100 W over the bottom; optional TIM plane between z 1 and 2.
ConductionProblem slab(std::optional<double> planeR) {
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
  if (planeR.has_value())
    for (int64_t j = 0; j < ny; ++j)
      for (int64_t i = 0; i < nx; ++i)
        p.interfaces.push_back({i + nx * j + nx * ny * 1, i + nx * j + nx * ny * 2, *planeR});
  p.tolerance = 1e-8;
  p.maxIterations = 20000;
  return p;
}

void parity(vk::GpuBackend& gpu, const ConductionProblem& prob, const std::string& what) {
  const ConductionSolution cpu = solveConduction(prob, 1);
  const ConductionSolution g = gpu.solve(prob);
  check(cpu.ok, what + ": CPU solve ok", cpu.error);
  check(g.ok, what + ": GPU solve ok", g.error);
  const cryo::testing::ArrayCompareReport rep = compareF64Arrays(cpu.T, g.T, 0.0, 1e-3);
  check(rep.pass, what + ": GPU vs CPU |ΔT|∞ ≤ 1e-3 K", rep.describe());
}

}  // namespace

int main() {
  std::unique_ptr<vk::GpuBackend> gpuPtr = acquireGpuBackendOrSkip();
  vk::GpuBackend& gpu = *gpuPtr;

  // 1. parity on the two-material + TIM column and the TIM-plane slab.
  parity(gpu, column(20, 5, 150.0, 390.0, 1e-3, 20.0, 3.0, 5000.0, 250.0), "column");
  parity(gpu, slab(10.0), "tim-plane slab");

  // 2. byte-rerun of a per-face solve.
  {
    const ConductionProblem p = slab(10.0);
    const ConductionSolution a = gpu.solve(p);
    const ConductionSolution b = gpu.solve(p);
    check(a.ok && b.ok, "rerun: both GPU solves ok");
    check(bytesEqual(a.T, b.T) && bytesEqual(a.residualHistory, b.residualHistory),
          "rerun: per-face GPU solve is byte-identical on rerun");
  }

  // 3. arena switching on one backend: scalar → per-face → scalar.
  parity(gpu, slab(std::nullopt), "switch: scalar (1)");
  parity(gpu, slab(10.0), "switch: per-face");
  parity(gpu, slab(std::nullopt), "switch: scalar (2)");

  std::printf("[gpu] per-face: %s\n", gpu.describe().c_str());
  return exitCode();
}
