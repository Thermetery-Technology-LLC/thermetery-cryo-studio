// ============================================================================================
// gpu_cg_buffer_guard_test.cpp (label gpu) — E19 no-cap: the Uniform GPU buffer guard.
//
// GpuBackend::ensureArena() checks the planned arena (cryo/conduction_memory.hpp) against the
// device limits and the host headroom BEFORE it allocates, and the multigrid pools again once
// the hierarchy is known. A miss never refuses: the solve finishes on the CPU, fallbackReason()
// names the buffer and the limit, and T is the CPU engine's, bit for bit. The device limits are
// lowered through setDeviceLimitsForTesting (element-wise min with the real ones), so the cases
// run the same on the GB10, the TITAN RTX and llvmpipe. Gates:
//   1. per-face slab (n = 102,400): range 48n passes on the GPU; 48n - 1 names GF and
//      maxStorageBufferRange, allocates no buffer, and gives the CpuBackend's T bitwise;
//   2. the scalar slab at range 24n - 1 names NB (24n passes);
//   3. maxMemoryAllocationSize 104n + 383 names upStaging (104n + 384 passes);
//   4. host headroom: 0 names host memory; need - 1 falls back, need passes; nullopt passes;
//   5. a discrete view of the device with a 1 MiB heap names the 90% heap check;
//   2b. the topology upload staging is checked only at its real size: an allocation limit under
//      its n/2 guess does not stop the scalar slab;
//   6. a thin line (poolN > n/2): the post-hierarchy check, before any pool is allocated, names
//      MG_MULT (range), MG_TOPO_STAGING (allocation) and the 90% heap check (device total), and
//      the hierarchy cache is released on that path (the next solve builds it again);
//   7. retainedHostBytes / releaseRetained;
//   8. a later solve with the default limits on a fresh backend does not fall back.
// Exits 125 (SKIP) without a shaderFloat64 device (gpu_test_util.hpp).
// ============================================================================================
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/conduction.hpp"
#include "cryo/conduction_memory.hpp"
#include "golden.hpp"
#include "gpu_test_util.hpp"
#include "vk/cg_gpu.hpp"

using namespace cryo::conduction;
namespace mem = cryo::conduction::memory;
using cryo::testing::acquireGpuBackendOrSkip;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();

bool bytesEqual(const std::vector<double>& a, const std::vector<double>& b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0);
}

bool contains(const std::string& s, const std::string& needle) {
  return s.find(needle) != std::string::npos;
}

// 64 x 64 x 25 copper slab (102,400 unknowns, all solid), top faces wetted, 100 W over the
// bottom. With a TIM plane between z 1 and 2 the operator is per-face (GF on the device).
ConductionProblem slab(bool timPlane) {
  const int64_t nx = 64, ny = 64, nz = 25;
  ConductionProblem p;
  p.nx = nx;
  p.ny = ny;
  p.nz = nz;
  p.dx = 1e-3;
  p.k = 390.0;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx * ny * nz), 1);
  const double perCell = 100.0 / static_cast<double>(nx * ny);
  for (int64_t j = 0; j < ny; ++j)
    for (int64_t i = 0; i < nx; ++i) {
      p.robin.push_back({i + nx * j + nx * ny * (nz - 1), 5000.0, 250.0});
      p.neumann.push_back({i + nx * j, perCell});
      if (timPlane) p.interfaces.push_back({i + nx * j + nx * ny * 1, i + nx * j + nx * ny * 2, 10.0});
    }
  p.tolerance = 1e-8;
  p.maxIterations = 20000;
  return p;
}

// A 240,000-cell line along x: full 2x2x2 coarsening halves only x, so the multigrid pools hold
// more than n/2 unknowns (the pre-hierarchy plan's bound). Few iterations: only the arena and
// the fallback matter here, not convergence.
ConductionProblem line() {
  const int64_t nx = 240000;
  ConductionProblem p;
  p.nx = nx;
  p.ny = 1;
  p.nz = 1;
  p.dx = 1e-3;
  p.k = 390.0;
  p.solid = std::make_shared<const std::vector<uint8_t>>(static_cast<size_t>(nx), 1);
  p.robin.push_back({nx - 1, 5000.0, 250.0});
  p.neumann.push_back({0, 1.0});
  p.tolerance = 1e-12;
  p.maxIterations = 40;
  return p;
}

mem::DeviceLimits lowered(std::uint64_t range, std::uint64_t allocation, std::uint64_t heap,
                          bool unified) {
  mem::DeviceLimits l;
  l.maxStorageBufferRange = range;
  l.maxMemoryAllocationSize = allocation;
  l.deviceLocalHeapBytes = heap;
  l.unified = unified;
  return l;
}
// The device's own limits again (the min with "no limit" and unified = true).
mem::DeviceLimits real() { return lowered(kMax, kMax, kMax, true); }

ConductionSolution cpuSolve(const ConductionProblem& p) {
  return makeConductionBackend(BackendPreference::Cpu)->solve(p, 0);
}

}  // namespace

int main() {
  std::unique_ptr<vk::GpuBackend> gpuPtr = acquireGpuBackendOrSkip();
  vk::GpuBackend& gpu = *gpuPtr;
  const mem::DeviceLimits deviceOwn = gpu.deviceLimits();
  std::printf("[gpu] limits: maxStorageBufferRange %llu, maxMemoryAllocationSize %llu, "
              "largest device-local heap %llu, unified %d\n",
              static_cast<unsigned long long>(deviceOwn.maxStorageBufferRange),
              static_cast<unsigned long long>(deviceOwn.maxMemoryAllocationSize),
              static_cast<unsigned long long>(deviceOwn.deviceLocalHeapBytes),
              deviceOwn.unified ? 1 : 0);
  check(deviceOwn.maxStorageBufferRange > 0 && deviceOwn.maxMemoryAllocationSize > 0 &&
            deviceOwn.deviceLocalHeapBytes > 0,
        "the context reports a storage range, an allocation size and a device-local heap");
  // Only the heap can show here that the limits were read from the device: a driver may report
  // UINT64_MAX as its maxMemoryAllocationSize (an NVIDIA TITAN RTX under Windows does), and that
  // is also DeviceLimits' "no limit" default.
  check(deviceOwn.deviceLocalHeapBytes != kMax,
        "the heap is read from the device, not left at 'no limit'");

  const ConductionProblem perFace = slab(true);
  const ConductionProblem scalar = slab(false);
  const std::uint64_t n = 64ull * 64ull * 25ull;
  const ConductionSolution cpuPerFace = cpuSolve(perFace);
  check(cpuPerFace.ok, "cpu: the per-face slab solves", cpuPerFace.error);

  // ---- 1. per-face: range 48n passes, 48n - 1 names GF --------------------------------------
  {
    std::string reason;
    std::unique_ptr<vk::GpuBackend> b = vk::makeGpuBackend(reason);
    b->setDeviceLimitsForTesting(lowered(48 * n, kMax, kMax, true));
    const ConductionSolution s = b->solve(perFace);
    check(s.ok && b->fallbackReason().empty(), "range 48n: the per-face slab solves on the GPU",
          b->fallbackReason());
    check(b->arenaBufferCreateCount() > 0, "range 48n: the arena was allocated");
  }
  {
    std::string reason;
    std::unique_ptr<vk::GpuBackend> b = vk::makeGpuBackend(reason);
    b->setDeviceLimitsForTesting(lowered(48 * n - 1, kMax, kMax, true));
    const ConductionSolution s = b->solve(perFace);
    const std::string& why = b->fallbackReason();
    check(contains(why, "gpu solve fell back to cpu: Uniform GPU buffer GF needs " +
                            std::to_string(48 * n) + " bytes") &&
              contains(why, "(maxStorageBufferRange)"),
          "range 48n - 1: the fallback names GF and maxStorageBufferRange", why);
    check(b->arenaBufferCreateCount() == 0, "range 48n - 1: no buffer was created before the miss",
          std::to_string(b->arenaBufferCreateCount()));
    check(s.ok && bytesEqual(s.T, cpuPerFace.T),
          "range 48n - 1: T is bitwise the CpuBackend's", s.error);
    check(b->lastField() == nullptr, "range 48n - 1: no device field is published");
    check(contains(b->describe(), "cpu (degraded from gpu"), "range 48n - 1: describe() says cpu",
          b->describe());
  }

  // ---- 2. scalar: range 24n - 1 names NB -----------------------------------------------------
  {
    gpu.setDeviceLimitsForTesting(lowered(24 * n, kMax, kMax, true));
    const ConductionSolution ok = gpu.solve(scalar);
    check(ok.ok && gpu.fallbackReason().empty(), "scalar, range 24n: solves on the GPU",
          gpu.fallbackReason());
    gpu.setDeviceLimitsForTesting(lowered(24 * n - 1, kMax, kMax, true));
    const ConductionSolution s = gpu.solve(scalar);
    check(contains(gpu.fallbackReason(), "Uniform GPU buffer NB needs " + std::to_string(24 * n) +
                                             " bytes; the device allows " +
                                             std::to_string(24 * n - 1) +
                                             " bytes per storage buffer (maxStorageBufferRange)"),
          "scalar, range 24n - 1: the fallback names NB", gpu.fallbackReason());
    check(s.ok, "scalar, range 24n - 1: the CPU finishes the solve", s.error);
  }

  // ---- 2b. the topology staging is not held to its pre-hierarchy guess ------------------------
  // At poolN = n/2, parentN = 3n/2 the staging would be 6,348,800 B, more than the scalar
  // upStaging (48n + 384); its real size (the slab's pools are far below n/2) is a fraction of
  // that. An allocation limit one byte under the guess must not send the slab to the CPU.
  {
    const std::uint64_t guess = vk::mgTopoStagingBytes(n / 2, n + n / 2);
    check(guess == 6348800 && guess > 48 * n + 384, "staging guess at n/2 is 6,348,800 B",
          std::to_string(guess));
    gpu.setDeviceLimitsForTesting(lowered(kMax, guess - 1, kMax, true));
    const ConductionSolution s = gpu.solve(scalar);
    check(s.ok && gpu.fallbackReason().empty(),
          "scalar, allocation under the staging's n/2 guess: solves on the GPU",
          gpu.fallbackReason());
    gpu.setDeviceLimitsForTesting(real());
  }

  // ---- 3. maxMemoryAllocationSize 104n + 383 names upStaging ----------------------------------
  {
    gpu.setDeviceLimitsForTesting(lowered(kMax, 104 * n + 384, kMax, true));
    const ConductionSolution ok = gpu.solve(perFace);
    check(ok.ok && gpu.fallbackReason().empty(), "allocation 104n + 384: solves on the GPU",
          gpu.fallbackReason());
    gpu.setDeviceLimitsForTesting(lowered(kMax, 104 * n + 383, kMax, true));
    const ConductionSolution s = gpu.solve(perFace);
    check(contains(gpu.fallbackReason(),
                   "Uniform GPU buffer upStaging needs " + std::to_string(104 * n + 384) +
                       " bytes; the device allows " + std::to_string(104 * n + 383) +
                       " bytes per allocation (maxMemoryAllocationSize)"),
          "allocation 104n + 383: the fallback names upStaging", gpu.fallbackReason());
    check(s.ok && bytesEqual(s.T, cpuPerFace.T), "allocation 104n + 383: T is the CPU's", s.error);
  }

  // ---- 4. host headroom ------------------------------------------------------------------------
  {
    gpu.setDeviceLimitsForTesting(real());
    const bool unified = gpu.deviceLimits().unified;
    const std::vector<mem::GpuBufferPlan> plan = mem::uniformGpuBuffers(n, true, n / 2, n + n / 2);
    const std::uint64_t need =
        mem::gpuHostExtraBytes(n) + (unified ? mem::uniformGpuDeviceBytes(plan) : 0);

    gpu.setHostHeadroom(std::uint64_t{0});
    gpu.forceArenaTeardownForTest();
    const ConductionSolution s0 = gpu.solve(perFace);
    check(contains(gpu.fallbackReason(), "the GPU path needs " + std::to_string(need) +
                                             " bytes of host memory beyond the CPU path; 0 bytes "
                                             "are left for this run"),
          "headroom 0: the fallback names host memory", gpu.fallbackReason());
    check(s0.ok && bytesEqual(s0.T, cpuPerFace.T), "headroom 0: T is the CPU's", s0.error);

    gpu.setHostHeadroom(need - 1);
    (void)gpu.solve(perFace);
    check(contains(gpu.fallbackReason(), "bytes of host memory beyond the CPU path"),
          "headroom need - 1: falls back", gpu.fallbackReason());
    gpu.setHostHeadroom(need);
    const ConductionSolution sNeed = gpu.solve(perFace);
    check(sNeed.ok && gpu.fallbackReason().empty(), "headroom = need: solves on the GPU",
          gpu.fallbackReason());
    gpu.setHostHeadroom(std::nullopt);
    gpu.forceArenaTeardownForTest();
    const ConductionSolution sNone = gpu.solve(perFace);
    check(sNone.ok && gpu.fallbackReason().empty(), "no headroom set: solves on the GPU",
          gpu.fallbackReason());
  }

  // ---- 5. the device-local heap (a discrete view of this device) -------------------------------
  {
    const mem::DeviceLimits back = gpu.deviceLimits();
    check(back.maxStorageBufferRange == deviceOwn.maxStorageBufferRange &&
              back.maxMemoryAllocationSize == deviceOwn.maxMemoryAllocationSize &&
              back.deviceLocalHeapBytes == deviceOwn.deviceLocalHeapBytes &&
              back.unified == deviceOwn.unified,
          "setDeviceLimitsForTesting takes the min with the real limits (never raises one)");
    gpu.setDeviceLimitsForTesting(lowered(kMax, kMax, 1024 * 1024, false));
    (void)gpu.solve(perFace);
    check(contains(gpu.fallbackReason(), "bytes of device memory; 90% of the largest device-local "
                                         "heap is 943718 bytes"),
          "heap 1 MiB, discrete: the fallback names the 90% heap check", gpu.fallbackReason());
    gpu.setDeviceLimitsForTesting(real());
  }

  // ---- 6. the post-hierarchy check (thin line, poolN > n/2) -----------------------------------
  {
    std::string reason;
    std::unique_ptr<vk::GpuBackend> b = vk::makeGpuBackend(reason);
    const ConductionProblem p = line();
    const std::uint64_t ln = 240000;
    (void)b->solve(p);
    check(b->fallbackReason().empty(), "line: solves on the GPU with the device's limits",
          b->fallbackReason());
    std::uint64_t poolN = 0;
    std::uint64_t parentN = 0;
    const std::vector<int64_t> levels = b->lastStats().mgLevelN;
    for (size_t l = 1; l < levels.size(); ++l) poolN += static_cast<std::uint64_t>(levels[l]);
    for (size_t l = 0; l + 1 < levels.size(); ++l) parentN += static_cast<std::uint64_t>(levels[l]);
    check(levels.size() >= 2 && poolN > ln / 2, "line: the hierarchy pools hold more than n/2",
          "poolN " + std::to_string(poolN));
    check(b->mgHierarchyBuildCount() == 1, "line: one hierarchy built");

    // Range 24n: NB (24n) and the pre-hierarchy MG_MULT (48 * n/2 = 24n) fit; the real MG_MULT
    // (48 poolN) does not.
    b->setDeviceLimitsForTesting(lowered(24 * ln, kMax, kMax, true));
    const std::int64_t before = b->arenaBufferCreateCount();
    const ConductionSolution s = b->solve(p);
    // The scalar base arena (X, R, Z, P, Q, DIAG, B, CHEB, NB, PART, SCAL on the device;
    // upStaging, rrStaging, xStaging on the host) and nothing of the hierarchy.
    check(b->arenaBufferCreateCount() - before == 14,
          "line, range 24n: the post-hierarchy check comes before any pool is allocated",
          std::to_string(b->arenaBufferCreateCount() - before));
    check(contains(b->fallbackReason(), "Uniform GPU buffer MG_MULT needs " +
                                            std::to_string(48 * poolN) + " bytes") &&
              contains(b->fallbackReason(), "(maxStorageBufferRange)"),
          "line, range 24n: the post-hierarchy check names MG_MULT", b->fallbackReason());
    check(bytesEqual(s.T, cpuSolve(p).T), "line, range 24n: T is the CPU's");
    check(b->mgHierarchyBuildCount() == 1,
          "line, range 24n: the check read the cached hierarchy (no rebuild before it)",
          std::to_string(b->mgHierarchyBuildCount()));
    b->setDeviceLimitsForTesting(real());
    (void)b->solve(p);
    check(b->fallbackReason().empty() && b->mgHierarchyBuildCount() == 2,
          "line: after a guard fallback the hierarchy cache was released (built again)",
          std::to_string(b->mgHierarchyBuildCount()));

    // The topology upload staging at its real size, one byte over the allocation limit. Every
    // other buffer is smaller (the largest, the staging guess aside, is upStaging 48n + 384).
    const std::uint64_t staging = vk::mgTopoStagingBytes(poolN, parentN);
    check(staging > 48 * ln + 384 && staging > 48 * poolN, "line: the staging is the largest allocation",
          std::to_string(staging));
    b->setDeviceLimitsForTesting(lowered(kMax, staging - 1, kMax, true));
    (void)b->solve(p);
    check(contains(b->fallbackReason(), "Uniform GPU buffer MG_TOPO_STAGING needs " +
                                            std::to_string(staging) + " bytes") &&
              contains(b->fallbackReason(), "(maxMemoryAllocationSize)"),
          "line, allocation staging - 1: the post-hierarchy check names MG_TOPO_STAGING",
          b->fallbackReason());

    // The device total with the real pools, against 90% of the heap (a discrete view): the
    // pre-hierarchy total (pools at n/2) fits, the real one does not.
    const std::uint64_t pre =
        mem::uniformGpuDeviceBytes(mem::uniformGpuBuffers(ln, false, ln / 2, ln + ln / 2));
    const std::uint64_t exact = mem::uniformGpuDeviceBytes(mem::uniformGpuBuffers(ln, false, poolN, parentN));
    const std::uint64_t heap = pre * 10 / 9 + 1;
    const std::uint64_t ninety = heap / 10 * 9 + heap % 10 * 9 / 10;
    check(ninety >= pre && ninety < exact, "line: 90% of the chosen heap lies in [pre, exact)",
          std::to_string(pre) + " " + std::to_string(ninety) + " " + std::to_string(exact));
    b->setDeviceLimitsForTesting(lowered(kMax, kMax, heap, false));
    const ConductionSolution sh = b->solve(p);
    check(contains(b->fallbackReason(), "the GPU arena needs " + std::to_string(exact) +
                                            " bytes of device memory; 90% of the largest "
                                            "device-local heap is " + std::to_string(ninety) +
                                            " bytes"),
          "line, heap between the guessed and the real total: the post-hierarchy check falls back",
          b->fallbackReason());
    check(bytesEqual(sh.T, cpuSolve(p).T), "line, heap: T is the CPU's");
  }

  // ---- 7. retainedHostBytes / releaseRetained ---------------------------------------------------
  {
    std::string reason;
    std::unique_ptr<vk::GpuBackend> b = vk::makeGpuBackend(reason);
    check(b->retainedHostBytes() == 0, "retained: nothing before the first solve",
          std::to_string(b->retainedHostBytes()));
    const ConductionSolution first = b->solve(perFace);
    check(first.ok && b->fallbackReason().empty(), "retained: the first solve runs on the GPU",
          b->fallbackReason());
    // At least the host staging (upStaging 104n + 384, rrStaging 8, xStaging 8n) and, on a
    // unified device, the arena's device buffers and the published field.
    std::uint64_t floor = (104 * n + 384) + 8 + 8 * n;
    if (b->deviceLimits().unified)
      floor += mem::uniformGpuDeviceBytes(mem::uniformGpuBuffers(n, true, 0, 0));
    const std::uint64_t held = b->retainedHostBytes();
    check(held >= floor, "retained: counts the staging (and the device arena when unified)",
          std::to_string(held) + " < " + std::to_string(floor));
    b->releaseRetained();
    check(b->retainedHostBytes() == 0, "retained: releaseRetained frees all of it",
          std::to_string(b->retainedHostBytes()));
    check(b->lastField() == nullptr, "retained: the published field is released");
    const std::int64_t builds = b->mgHierarchyBuildCount();
    const ConductionSolution again = b->solve(perFace);
    check(again.ok && bytesEqual(again.T, first.T),
          "retained: the solve after a release is byte-identical");
    check(b->mgHierarchyBuildCount() == builds + 1,
          "retained: the hierarchy cache was released (built again)",
          std::to_string(b->mgHierarchyBuildCount()));
  }

  // ---- 8. a fresh backend with the device's own limits -----------------------------------------
  {
    std::string reason;
    std::unique_ptr<vk::GpuBackend> b = vk::makeGpuBackend(reason);
    const ConductionSolution s = b->solve(perFace);
    check(s.ok && b->fallbackReason().empty(),
          "fresh backend, default limits: the per-face slab solves on the GPU",
          b->fallbackReason());
  }

  std::printf("[gpu] buffer guard: %s\n", gpu.describe().c_str());
  return exitCode();
}
