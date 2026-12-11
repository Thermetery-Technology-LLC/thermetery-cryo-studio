// ============================================================================================
// cryo/conduction_memory.hpp — the memory model of a Uniform (voxel) conduction run.
//
// Pure and header-only: saturating std::uint64_t arithmetic, no machine query, no clock. It is
// the ONE home of the byte constants below; plate (the admission in simprep::preparePlate), app
// (the Plate Lab notes) and the vk backend (the arena guard) call these functions and never
// repeat a constant.
//
// The host estimate of a steady Uniform run (T = grid total cells, S = solid cells after
// augmentation):
//
//   H  = kBaseBytes + kBytesPerTotalCell * T + kBytesPerSolidCell * S
//   HA = kBaseBytes + kBytesPerTotalCell * T                     (lower bound before the mask)
//
// A transient adds kTransientBytesPerTotalCell * T plus its keyframe budget. The GPU path needs
// kGpuHostBaseBytes + kGpuHostBytesPerUnknown * n of host memory beyond the CPU path (n = active
// unknowns), plus, on a unified device, the device bytes of its arena (uniformGpuBuffers).
//
// The constants bound every measured run (18 CPU peaks, 8 GPU host peaks, up to 7,908,832 total
// and 5,027,506 solid cells); cpu::memory_model holds that evidence table. Above that size the
// model is an extrapolation.
// ============================================================================================
#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace cryo::conduction::memory {

inline constexpr std::uint64_t kBaseBytes = 64ull * 1024 * 1024;
inline constexpr std::uint64_t kBytesPerTotalCell = 24;
inline constexpr std::uint64_t kBytesPerSolidCell = 256;
inline constexpr std::uint64_t kTransientBytesPerTotalCell = 48;
inline constexpr std::uint64_t kGpuHostBaseBytes = 512ull * 1024 * 1024;
inline constexpr std::uint64_t kGpuHostBytesPerUnknown = 128;

inline constexpr std::uint64_t saturatingAdd(std::uint64_t a, std::uint64_t b) {
  return a > std::numeric_limits<std::uint64_t>::max() - b
             ? std::numeric_limits<std::uint64_t>::max()
             : a + b;
}

inline constexpr std::uint64_t saturatingMul(std::uint64_t a, std::uint64_t b) {
  return (a != 0 && b > std::numeric_limits<std::uint64_t>::max() / a)
             ? std::numeric_limits<std::uint64_t>::max()
             : a * b;
}

/// Host bytes of a steady Uniform run with T grid cells and S solid cells.
inline constexpr std::uint64_t uniformHostBytes(std::uint64_t totalCells,
                                                std::uint64_t solidCells) {
  return saturatingAdd(saturatingAdd(kBaseBytes, saturatingMul(kBytesPerTotalCell, totalCells)),
                       saturatingMul(kBytesPerSolidCell, solidCells));
}

/// The estimate with no solid cell: what is known before the voxel mask exists.
inline constexpr std::uint64_t uniformHostLowerBound(std::uint64_t totalCells) {
  return saturatingAdd(kBaseBytes, saturatingMul(kBytesPerTotalCell, totalCells));
}

/// What a transient march adds to the steady estimate: its per-cell fields and its keyframes.
inline constexpr std::uint64_t transientExtraBytes(std::uint64_t totalCells,
                                                   std::uint64_t frameBudgetBytes) {
  return saturatingAdd(saturatingMul(kTransientBytesPerTotalCell, totalCells), frameBudgetBytes);
}

/// Host bytes the Uniform GPU path needs beyond the CPU path, for n active unknowns.
inline constexpr std::uint64_t gpuHostExtraBytes(std::uint64_t unknowns) {
  return saturatingAdd(kGpuHostBaseBytes, saturatingMul(kGpuHostBytesPerUnknown, unknowns));
}

/// One buffer of the Uniform GPU arena (src/vk/cg_gpu.cpp ensureArena and the field handle).
/// isStorage: bound as a storage buffer (checked against maxStorageBufferRange).
/// onDevice: device memory (counted in the device total); false is host-visible staging.
struct GpuBufferPlan {
  const char* name = "";
  std::uint64_t bytes = 0;
  bool isStorage = false;
  bool onDevice = false;
};

/// The buffers of a Uniform GPU arena for n unknowns. perFace adds GF and DIAGT and their
/// staging. poolN (sum of the coarse level sizes) and parentN (sum of the levels with a parent
/// map) size the multigrid pools; poolN == 0 means no multigrid pools. Before the hierarchy is
/// built the guard plans with poolN = n/2 and parentN = n + n/2.
inline std::vector<GpuBufferPlan> uniformGpuBuffers(std::uint64_t n, bool perFace,
                                                    std::uint64_t poolN, std::uint64_t parentN) {
  const auto m = [](std::uint64_t a, std::uint64_t b) { return saturatingMul(a, b); };
  const auto add = [](std::uint64_t a, std::uint64_t b) { return saturatingAdd(a, b); };
  const std::uint64_t vec = m(n, 8);
  constexpr std::uint64_t kPart = 2 * 1024 * 8;  // cg_gpu.cpp kPartBytes
  constexpr std::uint64_t kScal = 48 * 8;        // cg_gpu.cpp kScalBytes
  std::uint64_t up = add(add(m(3, vec), m(n, 24)), kScal);
  if (perFace) up = add(up, m(n, 56));
  std::vector<GpuBufferPlan> b;
  if (perFace) {
    b.push_back({"GF", m(n, 48), true, true});
    b.push_back({"DIAGT", vec, true, true});
  }
  for (const char* name : {"X", "R", "Z", "P", "Q", "DIAG", "B"}) b.push_back({name, vec, true, true});
  b.push_back({"NB", m(n, 24), true, true});
  b.push_back({"PART", kPart, true, true});
  b.push_back({"SCAL", kScal, true, true});
  b.push_back({"CHEB", vec, true, true});
  b.push_back({"upStaging", up, false, false});
  b.push_back({"rrStaging", 8, false, false});
  b.push_back({"xStaging", vec, false, false});
  if (poolN > 0) {
    const std::uint64_t pool = m(poolN, 8);
    b.push_back({"MG_R", pool, true, true});
    b.push_back({"MG_Z", pool, true, true});
    b.push_back({"MG_T", pool, true, true});
    b.push_back({"MG_S", m(add(n, poolN), 8), true, true});
    b.push_back({"MG_DIAG", pool, true, true});
    b.push_back({"MG_NB", m(poolN, 24), true, true});
    b.push_back({"MG_MULT", m(poolN, 48), true, true});
    b.push_back({"MG_CHILD", m(poolN, 32), true, true});
    b.push_back({"MG_PARENT", m(parentN, 4), true, true});
    b.push_back({"MG_INTM", pool, true, true});
  }
  b.push_back({"FIELD", vec, false, true});
  return b;
}

/// Sum of the device-memory buffers of a plan.
inline std::uint64_t uniformGpuDeviceBytes(const std::vector<GpuBufferPlan>& buffers) {
  std::uint64_t total = 0;
  for (const GpuBufferPlan& b : buffers)
    if (b.onDevice) total = saturatingAdd(total, b.bytes);
  return total;
}

/// The limits of one Vulkan device the guard reads.
struct DeviceLimits {
  std::uint64_t maxStorageBufferRange = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t maxMemoryAllocationSize = std::numeric_limits<std::uint64_t>::max();
  std::uint64_t deviceLocalHeapBytes = std::numeric_limits<std::uint64_t>::max();  ///< largest
  bool unified = false;  ///< integrated GPU or CPU device: device memory is host memory
};

/// The first violation of a Uniform GPU plan, as the text of a fallback reason, or nullopt when
/// the plan fits. In order: a storage buffer over maxStorageBufferRange; any allocation over
/// maxMemoryAllocationSize; on a discrete device, the device total over 90% of the largest
/// device-local heap; when a host headroom is set, gpuHostExtra (plus the device total on a
/// unified device) over that headroom.
inline std::optional<std::string> checkUniformGpuPlan(const std::vector<GpuBufferPlan>& buffers,
                                                      const DeviceLimits& limits,
                                                      std::optional<std::uint64_t> hostHeadroom,
                                                      std::uint64_t gpuHostExtra) {
  for (const GpuBufferPlan& b : buffers)
    if (b.isStorage && b.bytes > limits.maxStorageBufferRange)
      return "Uniform GPU buffer " + std::string(b.name) + " needs " + std::to_string(b.bytes) +
             " bytes; the device allows " + std::to_string(limits.maxStorageBufferRange) +
             " bytes per storage buffer (maxStorageBufferRange)";
  for (const GpuBufferPlan& b : buffers)
    if (b.bytes > limits.maxMemoryAllocationSize)
      return "Uniform GPU buffer " + std::string(b.name) + " needs " + std::to_string(b.bytes) +
             " bytes; the device allows " + std::to_string(limits.maxMemoryAllocationSize) +
             " bytes per allocation (maxMemoryAllocationSize)";
  const std::uint64_t device = uniformGpuDeviceBytes(buffers);
  if (!limits.unified) {
    const std::uint64_t heap = limits.deviceLocalHeapBytes;
    const std::uint64_t ninetyPercent = (heap / 10) * 9 + (heap % 10) * 9 / 10;
    if (device > ninetyPercent)
      return "the GPU arena needs " + std::to_string(device) +
             " bytes of device memory; 90% of the largest device-local heap is " +
             std::to_string(ninetyPercent) + " bytes";
  }
  if (hostHeadroom) {
    const std::uint64_t need = limits.unified ? saturatingAdd(gpuHostExtra, device) : gpuHostExtra;
    if (need > *hostHeadroom)
      return "the GPU path needs " + std::to_string(need) +
             " bytes of host memory beyond the CPU path; " + std::to_string(*hostHeadroom) +
             " bytes are left for this run";
  }
  return std::nullopt;
}

/// bytes / 1e9 to one decimal ("1.6"), rounded half up, in integer arithmetic so the text does
/// not depend on the locale.
inline std::string formatGigabytes(std::uint64_t bytes) {
  const std::uint64_t tenths = saturatingAdd(bytes, 50'000'000) / 100'000'000;
  return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
}

}  // namespace cryo::conduction::memory
