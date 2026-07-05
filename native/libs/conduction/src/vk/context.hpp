// ============================================================================================
// vk/context.hpp — the N1.3 Vulkan compute context for the GPU CG engine (D-N6).
//
// One swappable module owning ALL instance/device plumbing (design request R4): volk init,
// instance, deterministic physical-device pick (shaderFloat64 REQUIRED, discrete preferred,
// deviceID tie-break so reruns always pick the same device), logical device + one compute
// queue, VMA allocator, the 10-binding descriptor set layout of CG_KERNELS.md, one pipeline
// per committed CG kernel (SPIR-V loaded from shaders/compiled/ at runtime — NEVER recompiled
// in-engine), a command pool, and a 2-slot timestamp query pool.
//
// Failure policy (D-N6 degradation): CgContext::create() returns nullptr + a reason string.
// It NEVER throws for missing runtime/device/feature — makeConductionBackend() maps a null
// context to the CPU fallback. The ONLY hard assumption is single-context-at-a-time per
// process (volk's global function pointers are process-wide; the CG engine and its tests
// create contexts strictly sequentially).
// ============================================================================================
#pragma once

#include <volk.h>

#include <vk_mem_alloc.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace cryo::conduction::vk {

// The nine CG kernels, in a fixed order (indexes pipelines[] and the SPIR-V name table).
enum class CgKernel : int {
  InitResidual = 0,  // cg_init_residual.comp — r = b − A·x
  PrecondDot1,       // cg_precond_dot1.comp  — z = r/diag; PART ← {r·z, r·r}
  Dot2,              // cg_dot2.comp          — SCAL[dst] ← tree(PART)
  UpdateP,           // cg_update_p.comp      — p = z + β·p
  Stencil,           // cg_stencil.comp       — q = A·p
  Dot1Pq,            // cg_dot1_pq.comp       — PART ← p·q partials
  Scalar,            // cg_scalar.comp        — α/β/rotate (modes 0/1/2)
  UpdateXr,          // cg_update_xr.comp     — x += α·p; r −= α·q
  TrueResidual,      // cg_true_residual.comp — PART ← (b − A·x)² partials
  Count
};
inline constexpr int kCgKernelCount = static_cast<int>(CgKernel::Count);

// Fixed dispatch shape (CG_KERNELS.md determinism invariant 1). Never derived from n.
inline constexpr uint32_t kNGroups = 1024;    // elementwise/partial kernels: 1024 workgroups
inline constexpr uint32_t kWorkgroupSize = 256;

// Push-constant block shared by every kernel ({ n, mode, dstA, dstB } — 16 bytes).
struct CgPush {
  uint32_t n{0};
  uint32_t mode{0};
  uint32_t dstA{0};
  uint32_t dstB{0};
};

// A VMA-backed buffer (storage | transfer src/dst). `mapped` is non-null for host-visible
// allocations created with the mapped flag.
struct GpuBuffer {
  VkBuffer buffer{VK_NULL_HANDLE};
  VmaAllocation allocation{VK_NULL_HANDLE};
  VkDeviceSize size{0};
  void* mapped{nullptr};
};

class CgContext {
 public:
  // Create the full context. On any failure returns nullptr and sets `reason` to a
  // human-readable message (the factory surfaces it as the CPU-fallback provenance).
  // `spvDir` overrides the committed-SPIR-V directory; empty ⇒ $CRYO_SPV_DIR, else the
  // build-baked default (CRYO_SPV_DIR_DEFAULT).
  static std::unique_ptr<CgContext> create(std::string& reason, const std::string& spvDir = {});

  ~CgContext();
  CgContext(const CgContext&) = delete;
  CgContext& operator=(const CgContext&) = delete;

  // ---- device facts ------------------------------------------------------------------------
  const std::string& deviceName() const { return deviceName_; }
  uint32_t vendorID() const { return vendorID_; }
  uint32_t deviceID() const { return deviceID_; }
  bool timestampsValid() const { return timestampsValid_; }
  float timestampPeriodNs() const { return timestampPeriod_; }

  // ---- raw handles the engine drives -------------------------------------------------------
  VkDevice device() const { return device_; }
  VkQueue queue() const { return queue_; }
  VkCommandPool commandPool() const { return commandPool_; }
  VkQueryPool queryPool() const { return queryPool_; }
  VkPipelineLayout pipelineLayout() const { return pipelineLayout_; }
  VkPipeline pipeline(CgKernel k) const { return pipelines_[static_cast<size_t>(k)]; }
  VkDescriptorSetLayout descriptorSetLayout() const { return descriptorSetLayout_; }
  VkDescriptorPool descriptorPool() const { return descriptorPool_; }
  VmaAllocator allocator() const { return allocator_; }

  // ---- buffer helpers (VMA) ----------------------------------------------------------------
  // Device-local storage buffer. false on allocation failure (reason set).
  bool createDeviceBuffer(VkDeviceSize size, GpuBuffer& out, std::string& reason) const;
  // Host-visible mapped buffer (upload: sequential-write; readback: random access).
  bool createHostBuffer(VkDeviceSize size, bool forReadback, GpuBuffer& out,
                        std::string& reason) const;
  void destroyBuffer(GpuBuffer& b) const;

  // Allocate a primary command buffer from the pool (VK_NULL_HANDLE on failure).
  VkCommandBuffer allocCommandBuffer() const;

  // Submit one command buffer and wait on a fence (the probe's proven submit/fence pattern).
  // Returns VK_SUCCESS or the failing VkResult.
  VkResult submitAndWait(VkCommandBuffer cb) const;

 private:
  CgContext() = default;

  VkInstance instance_{VK_NULL_HANDLE};
  VkPhysicalDevice physical_{VK_NULL_HANDLE};
  VkDevice device_{VK_NULL_HANDLE};
  VkQueue queue_{VK_NULL_HANDLE};
  uint32_t queueFamily_{0};
  VmaAllocator allocator_{VK_NULL_HANDLE};
  VkDescriptorSetLayout descriptorSetLayout_{VK_NULL_HANDLE};
  VkPipelineLayout pipelineLayout_{VK_NULL_HANDLE};
  VkDescriptorPool descriptorPool_{VK_NULL_HANDLE};
  VkCommandPool commandPool_{VK_NULL_HANDLE};
  VkQueryPool queryPool_{VK_NULL_HANDLE};
  std::array<VkPipeline, kCgKernelCount> pipelines_{};

  std::string deviceName_;
  uint32_t vendorID_{0};
  uint32_t deviceID_{0};
  bool timestampsValid_{false};
  float timestampPeriod_{1.0f};
};

}  // namespace cryo::conduction::vk
