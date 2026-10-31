#pragma once
#include "cryo/adaptive_diffusion.hpp"
namespace cryo::conduction::adaptive {
// Owned reusable f64 CSR/Jacobi-PCG executor. Private Vulkan dispatch coexists with GpuWindow.
// Unavailability/resource/device failures are typed results for the caller's explicit CPU fallback;
// cancellation never publishes a partial free-temperature vector.
std::shared_ptr<DiffusionExecutionBackend> makeAdaptiveGpuExecutionBackend();
} // namespace cryo::conduction::adaptive
