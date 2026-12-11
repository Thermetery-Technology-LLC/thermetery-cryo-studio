// ============================================================================================
// vk/context.hpp — the N1.3 Vulkan compute context for the GPU CG engine (D-N6).
//
// One swappable module owning ALL instance/device plumbing (design request R4): loader
// bootstrap, instance, deterministic physical-device pick (shaderFloat64 REQUIRED, discrete
// preferred, deviceID tie-break so reruns always pick the same device), logical device + one
// compute queue, VMA allocator, the kNumBindings-binding descriptor set layout (CG_KERNELS.md
// bindings 0..10 + the multigrid pool roles 11..20), one pipeline per committed CG/MG kernel
// (SPIR-V loaded from shaders/compiled/ at runtime — NEVER recompiled in-engine), a command
// pool, and a 2-slot timestamp query pool.
//
// PER-CONTEXT DISPATCH (the in-app coexistence fix): this module does NOT use volk. Every
// Vulkan entry point it calls lives in the context-owned VkFns table below, loaded privately
// from the OS Vulkan loader (vkGetInstanceProcAddr fetched from vulkan-1.dll / libvulkan
// directly). volk's process-GLOBAL tables — which the app's GpuWindow render loop owns via
// volkLoadInstance/volkLoadDevice — are never read and never written, so a conduction context
// can be created and used WHILE the windowed device is alive (any thread). The old
// "single-context-at-a-time / never while GpuWindow is alive" constraint is retired; these
// sources compile without <volk.h> so a stray global vk* call is a COMPILE error, not a
// latent dispatch-table clobber.
//
// Failure policy (D-N6 degradation): CgContext::create() returns nullptr + a reason string.
// It NEVER throws for missing runtime/device/feature — makeConductionBackend() maps a null
// context to the CPU fallback.
// ============================================================================================
#pragma once

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#include <vk_mem_alloc.h>
#include "cryo/conduction.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>

namespace cryo::conduction::vk {

// The CG kernels, in a fixed order (indexes pipelines[] and the SPIR-V name table).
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
  ChebInit,          // cg_cheb_init.comp     — z1 = cInit·r/diag (stencil-free first step)
  ChebStep,          // cg_cheb_step.comp     — fused stencil + three-term Chebyshev update
  ChebDot1,          // cg_cheb_dot1.comp     — PART ← {r·z, r·r} over an existing z
  // ---- geometric-multigrid preconditioner (docs/design/gpu-multigrid-preconditioner.md §5).
  // Registered here (pipelines built at context creation) and INERT until the V-cycle is
  // recorded: nothing dispatches them yet, and no MG binding is written, which is legal
  // exactly because no RECORDED pipeline statically uses those bindings.
  MgResidual0,       // mg_residual0.comp     — uniform-G defect s = r − A₀z at level 0
  MgChebStep0,       // mg_cheb_step0.comp    — carried-x0 Chebyshev step at level 0 (run coeffs)
  MgChebInitW,       // mg_cheb_init_w.comp   — z1 = cInit·r/diag on a pooled level ≥ 1
  MgChebStepW,       // mg_cheb_step_w.comp   — weighted (G·mult) three-term step, level ≥ 1
  MgResidualW,       // mg_residual_w.comp    — weighted defect at level ≥ 1 → MG_S
  MgRestrict,        // mg_restrict.comp      — r_{l+1}[I] = Σ_children s_l (≤ 8, slot order)
  MgProlongAddW,     // mg_prolong_add_w.comp — z_l[i] += z_{l+1}[parent[i]], level ≥ 1
  MgProlongAdd0,     // mg_prolong_add0.comp  — the level-1 correction into the classic Z/CHEB
  MgDiagRestrict,    // mg_diag_restrict.comp — per-solve diag recursion (Σ children − 2G·intM)
  // ---- E13/P1 per-face fine operator (D-E13-6): the three FINE kernels with GF[6n] (binding
  // 21) + DIAGT (binding 22, the true diagonal). Recorded INSTEAD of their scalar siblings when
  // the arena carries per-face conductances; every preconditioner kernel above keeps the scalar
  // family (DIAG = scalar-family diagonal, SCAL[6] = G), so MG/Chebyshev are byte-unchanged.
  StencilGf,         // cg_stencil_gf.comp        — q = A·p, per-face
  InitResidualGf,    // cg_init_residual_gf.comp  — r = b − A·x, per-face
  TrueResidualGf,    // cg_true_residual_gf.comp  — (b − A·x)² partials, per-face
  CsrMatvec,         // generic SPD CSR matvec / honest residual (no uniform stencil or MG)
  CsrScalar,         // guarded PCG scalars / deterministic residual restart
  Count
};
inline constexpr int kCgKernelCount = static_cast<int>(CgKernel::Count);

// Descriptor bindings 0..9 per the CG_KERNELS.md table, plus binding 10 = CHEB (the
// Chebyshev recurrence's ping-pong partner of Z) and 11..20 = the pooled multigrid roles
// (design §6). ONE constant so the layout, pool, descriptor writes, and arena stay in
// lockstep. Full list, in binding order:
//   0 X, 1 R, 2 Z, 3 P, 4 Q, 5 DIAG, 6 B, 7 NB (int), 8 PART, 9 SCAL, 10 CHEB,
//   11 MG_R, 12 MG_Z, 13 MG_T, 14 MG_S, 15 MG_DIAG, 16 MG_NB (int), 17 MG_MULT,
//   18 MG_CHILD (int), 19 MG_PARENT (int), 20 MG_INTM.
// MG_S spans ALL levels (it is the restriction source at level 0 too); MG_R/Z/T/DIAG/NB/
// MULT/INTM span l ≥ 1; MG_CHILD = 8·Σ_{l≥1}; MG_PARENT = Σ_{l<c}. Per-level base offsets are
// host-precomputed and pushed (CgPush::offFine/offCoarse/spare) — the pools are never
// re-bound per level.
// E13/P1: + GF (21) and DIAGT (22), written only when the per-face fine kernels are recorded.
inline constexpr uint32_t kNumBindings = 23;

// Fixed dispatch shape (CG_KERNELS.md determinism invariant 1). Never derived from n.
inline constexpr uint32_t kNGroups = 1024;    // elementwise/partial kernels: 1024 workgroups
inline constexpr uint32_t kWorkgroupSize = 256;

// Push-constant block shared by every kernel — 32 bytes (was 16 before the multigrid kernels).
//
// WORDS 0–3 ARE FROZEN. Twelve committed `.spv` modules (the CG + Chebyshev set) declare
// exactly `{ n, mode, dstA, dstB }` as their push block; a shorter declared block is a valid
// PREFIX of a longer pushed range, so growing the range here changes NONE of their bytes —
// the spirv_current byte-compare gate proves it. New fields are therefore APPEND-ONLY: never
// reorder, never repurpose, never insert. context.cpp builds the VkPushConstantRange from
// `sizeof(CgPush)`, so the growth needs no other edit there.
//
// The appended words carry the multigrid V-cycle's per-dispatch level addressing (design §6):
//   offFine   — the FINE level's base, an ELEMENT offset into the pooled MG buffers (kernels
//               scale it themselves: ×6 for MG_NB/MG_MULT, ×8 for MG_CHILD)
//   offCoarse — the COARSE level's base, same convention
//   coeffBase — the first SCAL slot of this dispatch's Chebyshev coefficient RUN; step j reads
//               the pair (SCAL[coeffBase + 2j], SCAL[coeffBase + 1 + 2j]) with j = dstA, and a
//               run's j = 0 pair is (0.0, cInit)
//   spare     — currently the FINE level's base in the MG_PARENT pool (that pool spans l < c,
//               so its bases do not coincide with offFine); free for the classic kernels
struct CgPush {
  uint32_t n{0};
  uint32_t mode{0};
  uint32_t dstA{0};
  uint32_t dstB{0};
  uint32_t offFine{0};
  uint32_t offCoarse{0};
  uint32_t coeffBase{0};
  uint32_t spare{0};
};

// Per-context Vulkan dispatch table (see the header note): every entry point this module and
// cg_gpu.cpp call. Loaded in three stages — loader (vkGetInstanceProcAddr + vkCreateInstance),
// instance level, device level — each pointer checked at load; a missing symbol fails
// CgContext::create() with a reason instead of crashing at call time. Member names equal the
// API names so call sites read `fn().vkCreateFence(...)`.
struct VkFns {
  // loader-level
  PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr{nullptr};
  PFN_vkCreateInstance vkCreateInstance{nullptr};
  // instance-level
  PFN_vkDestroyInstance vkDestroyInstance{nullptr};
  PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices{nullptr};
  PFN_vkGetPhysicalDeviceFeatures vkGetPhysicalDeviceFeatures{nullptr};
  PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties{nullptr};
  PFN_vkGetPhysicalDeviceProperties2 vkGetPhysicalDeviceProperties2{nullptr};
  PFN_vkCreateDevice vkCreateDevice{nullptr};
  PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr{nullptr};
  // device-level
  PFN_vkGetDeviceQueue vkGetDeviceQueue{nullptr};
  PFN_vkDestroyDevice vkDestroyDevice{nullptr};
  PFN_vkDeviceWaitIdle vkDeviceWaitIdle{nullptr};
  PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout{nullptr};
  PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout{nullptr};
  PFN_vkCreatePipelineLayout vkCreatePipelineLayout{nullptr};
  PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout{nullptr};
  PFN_vkCreateShaderModule vkCreateShaderModule{nullptr};
  PFN_vkDestroyShaderModule vkDestroyShaderModule{nullptr};
  PFN_vkCreateComputePipelines vkCreateComputePipelines{nullptr};
  PFN_vkDestroyPipeline vkDestroyPipeline{nullptr};
  PFN_vkCreateDescriptorPool vkCreateDescriptorPool{nullptr};
  PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool{nullptr};
  PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets{nullptr};
  PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets{nullptr};
  PFN_vkCreateCommandPool vkCreateCommandPool{nullptr};
  PFN_vkDestroyCommandPool vkDestroyCommandPool{nullptr};
  PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers{nullptr};
  PFN_vkFreeCommandBuffers vkFreeCommandBuffers{nullptr};
  PFN_vkBeginCommandBuffer vkBeginCommandBuffer{nullptr};
  PFN_vkEndCommandBuffer vkEndCommandBuffer{nullptr};
  PFN_vkCreateFence vkCreateFence{nullptr};
  PFN_vkDestroyFence vkDestroyFence{nullptr};
  PFN_vkQueueSubmit vkQueueSubmit{nullptr};
  PFN_vkWaitForFences vkWaitForFences{nullptr};
  PFN_vkQueueWaitIdle vkQueueWaitIdle{nullptr};
  PFN_vkCreateQueryPool vkCreateQueryPool{nullptr};
  PFN_vkDestroyQueryPool vkDestroyQueryPool{nullptr};
  PFN_vkGetQueryPoolResults vkGetQueryPoolResults{nullptr};
  PFN_vkCmdBindPipeline vkCmdBindPipeline{nullptr};
  PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets{nullptr};
  PFN_vkCmdPushConstants vkCmdPushConstants{nullptr};
  PFN_vkCmdDispatch vkCmdDispatch{nullptr};
  PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier{nullptr};
  PFN_vkCmdCopyBuffer vkCmdCopyBuffer{nullptr};
  PFN_vkCmdFillBuffer vkCmdFillBuffer{nullptr};
  PFN_vkCmdResetQueryPool vkCmdResetQueryPool{nullptr};
  PFN_vkCmdWriteTimestamp vkCmdWriteTimestamp{nullptr};
};

// A VMA-backed buffer (storage | transfer src/dst). `mapped` is non-null for host-visible
// allocations created with the mapped flag.
struct GpuBuffer {
  VkBuffer buffer{VK_NULL_HANDLE};
  VmaAllocation allocation{VK_NULL_HANDLE};
  VkDeviceSize size{0};
  void* mapped{nullptr};
};

struct DeviceCandidate {
  VkPhysicalDevice handle{VK_NULL_HANDLE};
  VkPhysicalDeviceProperties props{};
  std::string uuid;
  uint32_t queueFamily{0};
  bool timestamps{false};
  bool int64{false};
  uint32_t enumIndex{0};
  /// VkPhysicalDeviceMaintenance3Properties::maxMemoryAllocationSize (chained into the
  /// Properties2 query; core since Vulkan 1.1, and every eligible device is 1.2).
  VkDeviceSize maxMemoryAllocationSize{0};
};

// The ordered candidates have already passed physical-device and queue eligibility checks.
const DeviceCandidate* chooseConductionDevice(const std::vector<DeviceCandidate>& ordered,
                                             const std::string& preferredDeviceId);

class CgContext {
 public:
  static std::vector<ConductionDevice> listDevices();

  // Create the full context. On any failure returns nullptr and sets `reason` to a
  // human-readable message (the factory surfaces it as the CPU-fallback provenance).
  // `spvDir` overrides the committed-SPIR-V directory; empty ⇒ $CRYO_SPV_DIR, else the
  // build-baked default (CRYO_SPV_DIR_DEFAULT).
  static std::unique_ptr<CgContext> create(std::string& reason, const std::string& spvDir = {},
                                           const std::string& preferredDeviceId = {});

  // Builds the additional CSR pipelines; ordinary Uniform creation keeps its existing shader set.
  static std::unique_ptr<CgContext> createCsr(std::string& reason, const std::string& spvDir = {},
                                              const std::string& preferredDeviceId = {});
  VkDeviceSize maxStorageBufferRange() const { return maxStorageBufferRange_; }
  /// E19 no-cap (the Uniform GPU buffer guard): the device's largest single allocation
  /// (VkPhysicalDeviceMaintenance3Properties::maxMemoryAllocationSize).
  VkDeviceSize maxMemoryAllocationSize() const { return maxMemoryAllocationSize_; }
  /// Size of the largest VK_MEMORY_HEAP_DEVICE_LOCAL_BIT heap, from vmaGetMemoryProperties.
  VkDeviceSize deviceLocalHeapBytes() const { return deviceLocalHeapBytes_; }
  /// The device shares host memory: deviceType INTEGRATED_GPU (the GB10) or CPU (llvmpipe).
  bool unifiedMemory() const { return unifiedMemory_; }

  ~CgContext();
  CgContext(const CgContext&) = delete;
  CgContext& operator=(const CgContext&) = delete;

  // ---- device facts ------------------------------------------------------------------------
  const std::string& deviceName() const { return deviceName_; }
  const std::string& deviceUuid() const { return deviceUuid_; }
  uint32_t vendorID() const { return vendorID_; }
  uint32_t deviceID() const { return deviceID_; }
  bool timestampsValid() const { return timestampsValid_; }
  float timestampPeriodNs() const { return timestampPeriod_; }

  // ---- per-context dispatch (cg_gpu.cpp drives the device through this) ---------------------
  const VkFns& fn() const { return fns_; }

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
  static std::unique_ptr<CgContext> createInstance(std::string& reason);
  static std::unique_ptr<CgContext> createImpl(std::string& reason, const std::string& spvDir,
                                               bool csr, const std::string& preferredDeviceId);

  VkDeviceSize maxStorageBufferRange_{0};
  VkDeviceSize maxMemoryAllocationSize_{0};
  VkDeviceSize deviceLocalHeapBytes_{0};
  bool unifiedMemory_{false};
  VkFns fns_{};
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
  std::string deviceUuid_;
  uint32_t vendorID_{0};
  uint32_t deviceID_{0};
  bool timestampsValid_{false};
  float timestampPeriod_{1.0f};
};

}  // namespace cryo::conduction::vk
