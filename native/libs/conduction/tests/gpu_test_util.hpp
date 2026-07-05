// ============================================================================================
// tests/gpu_test_util.hpp — shared helper for the gpu-labeled ctests (N1.3).
//
// The gpu suites COMPILE on the whole portability matrix but EXECUTE only where a
// shaderFloat64 Vulkan device exists: acquireGpuBackendOrSkip() exits 125 — the ctest
// SKIP_RETURN_CODE — when the GPU backend cannot stand up, so CI runners without a discrete
// GPU report SKIPPED, never FAILED.
//
// The "[gpu] device=" line is parsed by scripts/native/run-gpu-gates.ps1 for the gate report.
// ============================================================================================
#pragma once

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "vk/cg_gpu.hpp"

namespace cryo::testing {

inline std::unique_ptr<cryo::conduction::vk::GpuBackend> acquireGpuBackendOrSkip() {
  std::string reason;
  std::unique_ptr<cryo::conduction::vk::GpuBackend> gpu =
      cryo::conduction::vk::makeGpuBackend(reason);
  if (!gpu) {
    std::printf("[gpu] SKIP: %s\n", reason.c_str());
    std::fflush(stdout);
    std::exit(125);  // ctest SKIP_RETURN_CODE — device absent is a skip, not a failure.
  }
  std::printf("[gpu] device=%s (vendorID 0x%04x, deviceID 0x%04x, timestamps %s)\n",
              gpu->context().deviceName().c_str(), gpu->context().vendorID(),
              gpu->context().deviceID(), gpu->context().timestampsValid() ? "yes" : "no");
  std::fflush(stdout);
  return gpu;
}

}  // namespace cryo::testing
