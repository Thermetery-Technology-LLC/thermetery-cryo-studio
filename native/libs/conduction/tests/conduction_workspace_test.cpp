// Retained CPU scratch must reuse equal-size allocations without retaining geometric growth or
// a previous larger grid. Changing the source/coolant on a replay also checks explicit x0 reset.
#include <array>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "assemble.hpp"
#include "cg_cpu.hpp"
#include "cryo/conduction.hpp"
#include "golden.hpp"
#include "thread_pool.hpp"

using namespace cryo::conduction;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

ConductionProblem slab(int64_t nx, int64_t ny, int64_t nz, bool perFace, bool changedValues) {
  ConductionProblem problem;
  problem.nx = nx;
  problem.ny = ny;
  problem.nz = nz;
  problem.dx = 1e-3;
  problem.k = 390.0;
  const int64_t total = nx * ny * nz;
  problem.solid = freezeMask(std::vector<uint8_t>(static_cast<size_t>(total), 1));
  const double power = (changedValues ? 130.0 : 200.0) / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j) {
    for (int64_t i = 0; i < nx; ++i) {
      problem.robin.push_back(
          {i + nx * j + nx * ny * (nz - 1), 5000.0, changedValues ? 260.0 : 250.0});
      problem.neumann.push_back({i + nx * j, power});
    }
  }
  if (perFace) {
    std::vector<double> conductivity(static_cast<size_t>(total), problem.k);
    for (int64_t i = 0; i < total / 2; ++i) conductivity[static_cast<size_t>(i)] = 130.0;
    problem.cellK = freezeField(std::move(conductivity));
  }
  problem.tolerance = 1e-10;
  problem.maxIterations = 2000;
  return problem;
}

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

void checkSameSolution(const ConductionSolution& expected, const ConductionSolution& actual,
                       const std::string& label) {
  check(expected.ok && actual.ok, label + ": both converge", actual.error);
  check(bytesEqual(expected.T, actual.T), label + ": field bytes match cold solve");
  check(bytesEqual(expected.residualHistory, actual.residualHistory),
        label + ": residual history bytes match cold solve");
  check(expected.iterations == actual.iterations &&
            std::memcmp(&expected.residual, &actual.residual, sizeof(double)) == 0,
        label + ": iterations and final residual match cold solve");
}

std::array<const double*, 5> storageAddresses(const CpuWorkspace& workspace) {
  return {workspace.x.data(), workspace.r.data(), workspace.z.data(), workspace.p.data(),
          workspace.q.data()};
}

void checkCurrentCapacity(const CpuWorkspace& workspace, size_t count, const std::string& label) {
  const std::array<const std::vector<double>*, 5> buffers{
      &workspace.x, &workspace.r, &workspace.z, &workspace.p, &workspace.q};
  bool currentSize = true;
  bool currentCapacity = true;
  for (const auto* buffer : buffers) {
    currentSize = currentSize && buffer->size() == count;
    currentCapacity = currentCapacity && buffer->capacity() == count;
  }
  check(currentSize, label + ": all five buffers have the current active size");
  check(currentCapacity, label + ": all five capacities fit the current active size exactly");
}

void changingSizes(bool perFace) {
  CpuWorkspace workspace;
  ThreadPool pool(3);
  const std::string mode = perFace ? "per-face" : "scalar";
  // The modest growth would double resize() capacity; the final grid is smaller than either.
  const std::array<std::array<int64_t, 3>, 4> shapes{
      {{20, 20, 10}, {20, 20, 11}, {10, 10, 10}, {20, 20, 10}}};
  for (const auto& shape : shapes) {
    const int64_t count = shape[0] * shape[1] * shape[2];
    const std::string label = mode + " cells=" + std::to_string(count);
    const auto problem = slab(shape[0], shape[1], shape[2], perFace, false);
    const auto assembled = assemble(problem);
    check(!assembled.earlyOut && assembled.n == count, label + ": fixture is fully active");
    const auto expected = solveConduction(problem, 1);
    const auto actual = solveAssembled(assembled, problem, pool, workspace);
    checkSameSolution(expected, actual, label);
    checkCurrentCapacity(workspace, static_cast<size_t>(count), label);
    const auto addresses = storageAddresses(workspace);

    // Equal-size storage is retained even though the explicit initial guess/BC values change.
    const auto changed = slab(shape[0], shape[1], shape[2], perFace, true);
    const auto changedAssembly = assemble(changed);
    const auto changedExpected = solveConduction(changed, 1);
    const auto changedActual = solveAssembled(changedAssembly, changed, pool, workspace);
    checkSameSolution(changedExpected, changedActual, label + " changed values");
    checkCurrentCapacity(workspace, static_cast<size_t>(count), label + " changed values");
    check(addresses == storageAddresses(workspace), label + ": equal-size solve reuses all buffers");
  }
}

}  // namespace

int main() {
  try {
    changingSizes(false);
    changingSizes(true);
  } catch (const std::exception& error) {
    fail("conduction_workspace_test threw", error.what());
  }
  return exitCode();
}
