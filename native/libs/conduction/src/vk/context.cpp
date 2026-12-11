// ============================================================================================
// vk/context.cpp — CgContext implementation. Loader + instance + deterministic device pick +
// VMA + descriptor layout + one pipeline per committed CG/MG kernel, all from the COMMITTED
// SPIR-V (kSpvNames below; never recompiled in-engine).
//
// Structure and API surface follow the N0.1 probe (tools/vulkan-probe-n01/probe.cpp) — the
// proven plumbing on this driver. No validation layers exist on the target box, so we stay
// strictly inside the probe-proven API surface.
//
// PER-CONTEXT DISPATCH (see context.hpp): no volk anywhere in this TU. The Vulkan loader
// library is opened once per process; vkGetInstanceProcAddr comes straight from it, and the
// instance/device tables are loaded into the context-owned VkFns. VMA receives the SAME
// per-context vkGetInstanceProcAddr/vkGetDeviceProcAddr pair, so its internal table is
// per-allocator — nothing in this lane touches volk's process-global dispatch.
//
// Determinism (D-N5/D-N6):
//   * Auto ranks eligible devices by type, deviceID, vendorID and enumeration index.
//     An explicit selection matches the physical device UUID within that same eligible set.
//   * Queue-family pick is the FIRST compute-capable family (probe pattern) — deterministic.
//     A dedicated async-compute family (no graphics bit) was tried and REVERTED: it TDR'd the
//     NVIDIA display engine during windowed solves (see the note at the selection loop).
//   * No wall-clock reads, no RNG. Timestamp queries measure but never steer.
// ============================================================================================
#include "context.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>  // LoadLibrary (vulkan-1.dll) + GetModuleFileNameA (exe-relative SPIR-V)
#else
#include <dlfcn.h>  // dlopen/dlsym — the non-Windows loader bootstrap
#endif

namespace cryo::conduction::vk {

namespace {

// SPIR-V file names, indexed by CgKernel (order MUST match the enum — every entry is loaded at
// create(), so a mismatch fails loudly at startup rather than mis-binding a pipeline).
constexpr const char* kSpvNames[kCgKernelCount] = {
    "cg_init_residual.comp.spv", "cg_precond_dot1.comp.spv", "cg_dot2.comp.spv",
    "cg_update_p.comp.spv",      "cg_stencil.comp.spv",      "cg_dot1_pq.comp.spv",
    "cg_scalar.comp.spv",        "cg_update_xr.comp.spv",    "cg_true_residual.comp.spv",
    "cg_cheb_init.comp.spv",     "cg_cheb_step.comp.spv",    "cg_cheb_dot1.comp.spv",
    // multigrid preconditioner (design §5) — built here, dispatched by the recorded V-cycle.
    "mg_residual0.comp.spv",     "mg_cheb_step0.comp.spv",   "mg_cheb_init_w.comp.spv",
    "mg_cheb_step_w.comp.spv",   "mg_residual_w.comp.spv",   "mg_restrict.comp.spv",
    "mg_prolong_add_w.comp.spv", "mg_prolong_add0.comp.spv", "mg_diag_restrict.comp.spv",
    // E13/P1 per-face fine kernels — recorded instead of the scalar siblings when GF is present.
    "cg_stencil_gf.comp.spv",    "cg_init_residual_gf.comp.spv", "cg_true_residual_gf.comp.spv",
    "csr_matvec.comp.spv", "csr_scalar.comp.spv",
};

// Open the OS Vulkan loader once per process and hand out its vkGetInstanceProcAddr. The
// library handle is intentionally leaked (standard practice — the loader must outlive every
// context, and the process is about to exit when it would matter). Never touches volk.
PFN_vkGetInstanceProcAddr loaderGipa(std::string& reason) {
  static PFN_vkGetInstanceProcAddr gipa = []() -> PFN_vkGetInstanceProcAddr {
#ifdef _WIN32
    HMODULE lib = LoadLibraryA("vulkan-1.dll");
    if (lib == nullptr) return nullptr;
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        reinterpret_cast<void*>(GetProcAddress(lib, "vkGetInstanceProcAddr")));
#else
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (lib == nullptr) lib = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (lib == nullptr) lib = dlopen("libvulkan.dylib", RTLD_NOW | RTLD_LOCAL);
    if (lib == nullptr) return nullptr;
    return reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(lib, "vkGetInstanceProcAddr"));
#endif
  }();
  if (gipa == nullptr) {
    reason = "no loadable Vulkan runtime (vulkan loader library / vkGetInstanceProcAddr missing)";
  }
  return gipa;
}

// Load the loader- and instance-level halves of VkFns. Each pointer is checked; a missing
// symbol fails create() with a reason (never a call-time crash). The device half loads after
// vkCreateDevice via loadDeviceFns below.
#define CRYO_VK_LOAD(field, getter, handle)                                            \
  do {                                                                                 \
    f.field = reinterpret_cast<PFN_##field>(                                           \
        reinterpret_cast<void*>(f.getter(handle, #field)));                            \
    if (f.field == nullptr) {                                                          \
      reason = "Vulkan loader returned null for " #field;                              \
      return false;                                                                    \
    }                                                                                  \
  } while (0)

bool loadLoaderFns(VkFns& f, std::string& reason) {
  f.vkGetInstanceProcAddr = loaderGipa(reason);
  if (f.vkGetInstanceProcAddr == nullptr) return false;
  CRYO_VK_LOAD(vkCreateInstance, vkGetInstanceProcAddr, nullptr);
  return true;
}

bool loadInstanceFns(VkFns& f, VkInstance inst, std::string& reason) {
  CRYO_VK_LOAD(vkDestroyInstance, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkEnumeratePhysicalDevices, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkGetPhysicalDeviceFeatures, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkGetPhysicalDeviceQueueFamilyProperties, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkGetPhysicalDeviceProperties2, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkCreateDevice, vkGetInstanceProcAddr, inst);
  CRYO_VK_LOAD(vkGetDeviceProcAddr, vkGetInstanceProcAddr, inst);
  return true;
}

bool loadDeviceFns(VkFns& f, VkDevice dev, std::string& reason) {
  CRYO_VK_LOAD(vkGetDeviceQueue, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyDevice, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDeviceWaitIdle, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateDescriptorSetLayout, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyDescriptorSetLayout, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreatePipelineLayout, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyPipelineLayout, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateShaderModule, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyShaderModule, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateComputePipelines, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyPipeline, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateDescriptorPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyDescriptorPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkAllocateDescriptorSets, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkUpdateDescriptorSets, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateCommandPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyCommandPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkAllocateCommandBuffers, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkFreeCommandBuffers, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkBeginCommandBuffer, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkEndCommandBuffer, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateFence, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyFence, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkQueueSubmit, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkWaitForFences, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkQueueWaitIdle, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCreateQueryPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkDestroyQueryPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkGetQueryPoolResults, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdBindPipeline, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdBindDescriptorSets, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdPushConstants, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdDispatch, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdPipelineBarrier, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdCopyBuffer, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdFillBuffer, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdResetQueryPool, vkGetDeviceProcAddr, dev);
  CRYO_VK_LOAD(vkCmdWriteTimestamp, vkGetDeviceProcAddr, dev);
  return true;
}

#undef CRYO_VK_LOAD

// Read a whole SPIR-V file. Empty vector = failure (reason set).
std::vector<uint32_t> readSpv(const std::string& path, std::string& reason) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f.is_open()) {
    reason = "cannot open committed SPIR-V: " + path;
    return {};
  }
  const std::streamoff size = f.tellg();
  if (size <= 0 || (size % 4) != 0) {
    reason = "bad SPIR-V size (" + std::to_string(static_cast<long long>(size)) +
             " bytes): " + path;
    return {};
  }
  std::vector<uint32_t> code(static_cast<size_t>(size) / 4);
  f.seekg(0);
  f.read(reinterpret_cast<char*>(code.data()), size);
  if (!f.good()) {
    reason = "short SPIR-V read: " + path;
    return {};
  }
  return code;
}

// Resolve the committed-SPIR-V directory:
//   explicit arg > $CRYO_SPV_DIR > shaders/compiled NEXT TO THE EXECUTABLE > build-baked default.
// The exe-relative step is what makes a packaged release portable (the release lane ships
// cryostudio.exe with shaders/compiled beside it; the baked default is an ABSOLUTE source-tree
// path that only exists on the build box). Build-tree binaries have no shaders/compiled next
// to them, so tests/dev fall through to the baked default exactly as before. Resolution is a
// pure function of process environment + filesystem — no wall clock, no RNG (grep-guard-clean).
std::string resolveSpvDir(const std::string& override_) {
  if (!override_.empty()) return override_;
  if (const char* env = std::getenv("CRYO_SPV_DIR"); env && env[0]) return env;
#ifdef _WIN32
  {
    char exePath[MAX_PATH]{};
    const DWORD n = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
      std::string dir(exePath, n);
      const std::size_t slash = dir.find_last_of("\\/");
      if (slash != std::string::npos) {
        dir.resize(slash);
        const std::string candidate = dir + "\\shaders\\compiled";
        const DWORD attrs = GetFileAttributesA(candidate.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0)
          return candidate;
      }
    }
  }
#endif
#ifdef CRYO_SPV_DIR_DEFAULT
  return CRYO_SPV_DIR_DEFAULT;
#else
  return "shaders/compiled";
#endif
}

std::vector<DeviceCandidate> eligibleDevices(const VkFns& f, VkInstance instance, std::string& reason) {
  std::vector<VkPhysicalDevice> phys;
  VkResult status;
  do {
    uint32_t count = 0;
    status = f.vkEnumeratePhysicalDevices(instance, &count, nullptr);
    if (status != VK_SUCCESS) break;
    phys.resize(count);
    if (!count) break;
    status = f.vkEnumeratePhysicalDevices(instance, &count, phys.data());
    phys.resize(count);
  } while (status == VK_INCOMPLETE);
  if (status != VK_SUCCESS) {
    reason = "vkEnumeratePhysicalDevices failed (VkResult " + std::to_string(static_cast<int>(status)) + ")";
    return {};
  }
  if (phys.empty()) { reason = "no Vulkan physical devices"; return {}; }
  std::vector<DeviceCandidate> candidates;
  for (uint32_t i = 0; i < phys.size(); i++) {
    VkPhysicalDeviceFeatures feats{};
    f.vkGetPhysicalDeviceFeatures(phys[i], &feats);
    if (feats.shaderFloat64 != VK_TRUE) continue;  // REQUIRED — hard filter.

    uint32_t nqf = 0;
    f.vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, nullptr);
    std::vector<VkQueueFamilyProperties> qf(nqf);
    f.vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, qf.data());
    // FIRST compute-capable family — the probe pattern, deliberately retained. A dedicated
    // async-compute family (compute-without-graphics) was tried for the in-app lane and
    // REVERTED: on the TITAN RTX dev box it TDR'd the display engine (nvlddmkm 4101 →
    // VK_ERROR_DEVICE_LOST in the render loop) the moment a windowed solve ran, even with
    // ~5 ms dispatch bursts, while the same solves on the graphics-capable family are clean —
    // the driver serializes them with presents instead of racing its async-compute engine.
    int family = -1;
    bool ts = false;
    for (uint32_t q = 0; q < nqf; q++) {
      if (qf[q].queueCount && (qf[q].queueFlags & VK_QUEUE_COMPUTE_BIT)) {
        family = static_cast<int>(q);
        ts = qf[q].timestampValidBits > 0;
        break;
      }
    }
    if (family < 0) continue;

    DeviceCandidate c;
    c.handle = phys[i];
    VkPhysicalDeviceMaintenance3Properties maintenance3{};
    maintenance3.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
    VkPhysicalDeviceIDProperties identity{};
    identity.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
    identity.pNext = &maintenance3;
    VkPhysicalDeviceProperties2 properties{};
    properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    properties.pNext = &identity;
    f.vkGetPhysicalDeviceProperties2(phys[i], &properties);
    c.props = properties.properties;
    c.maxMemoryAllocationSize = maintenance3.maxMemoryAllocationSize;
    // VMA uses the Vulkan 1.2 API. The fixed CG kernels use 256 invocations and our
    // pipeline layout binds kNumBindings storage buffers in one compute-stage set.
    const auto& limits = c.props.limits;
    if (c.props.apiVersion < VK_API_VERSION_1_2 || limits.maxComputeWorkGroupInvocations < kWorkgroupSize ||
        limits.maxComputeWorkGroupSize[0] < kWorkgroupSize ||
        limits.maxPerStageDescriptorStorageBuffers < kNumBindings || limits.maxDescriptorSetStorageBuffers < kNumBindings)
      continue;
    constexpr char hex[] = "0123456789abcdef";
    for (const auto byte : identity.deviceUUID) {
      c.uuid.push_back(hex[byte >> 4]);
      c.uuid.push_back(hex[byte & 15]);
    }
    c.queueFamily = static_cast<uint32_t>(family);
    c.timestamps = ts;
    c.int64 = feats.shaderInt64 == VK_TRUE;  // optional — enabled when present.
    c.enumIndex = i;
    candidates.push_back(c);
  }
  if (candidates.empty()) {
    reason = "no eligible Vulkan 1.2 device with shaderFloat64, a compute queue and the required compute limits";
    return {};
  }
  // Prefer discrete, then any real GPU over a CPU software rasterizer (llvmpipe/lavapipe), then
  // tie-break by deviceID, vendorID, enumeration index. The CPU tier matters on unified-memory
  // parts (e.g. NVIDIA GB10) that enumerate as INTEGRATED, not DISCRETE: without it the deviceID
  // tie-break can pick llvmpipe (deviceID 0x0000) over the real GPU. Still a deterministic function
  // of the installed hardware (byte-identical reruns).
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const DeviceCandidate& a, const DeviceCandidate& b) {
                     const bool da = a.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
                     const bool db = b.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
                     if (da != db) return da;
                     const bool ca = a.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
                     const bool cb = b.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
                     if (ca != cb) return cb;  // prefer non-CPU (a real GPU) over the software device
                     if (a.props.deviceID != b.props.deviceID) return a.props.deviceID < b.props.deviceID;
                     if (a.props.vendorID != b.props.vendorID) return a.props.vendorID < b.props.vendorID;
                     return a.enumIndex < b.enumIndex;
                   });
  return candidates;
}

}  // namespace

const DeviceCandidate* chooseConductionDevice(const std::vector<DeviceCandidate>& ordered,
                                             const std::string& preferredDeviceId) {
  if (ordered.empty()) return nullptr;
  if (preferredDeviceId.empty()) return &ordered.front();
  const auto selected = std::find_if(ordered.begin(), ordered.end(), [&](const auto& candidate) {
    return candidate.uuid == preferredDeviceId;
  });
  return selected == ordered.end() ? nullptr : &*selected;
}

std::unique_ptr<CgContext> CgContext::createInstance(std::string& reason) {
  reason.clear();

  std::unique_ptr<CgContext> ctx(new CgContext());
  VkFns& f = ctx->fns_;
  if (!loadLoaderFns(f, reason)) return nullptr;

  // ---- instance (apiVersion 1.2 — probe/smoke/shader target) ------------------------------
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "cryo-conduction-gpu";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  VkResult vr = f.vkCreateInstance(&ici, nullptr, &ctx->instance_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateInstance failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    ctx->instance_ = VK_NULL_HANDLE;
    return nullptr;
  }
  if (!loadInstanceFns(f, ctx->instance_, reason)) return nullptr;

  return ctx;
}

std::vector<ConductionDevice> CgContext::listDevices() {
  std::string reason;
  auto instance = createInstance(reason);
  if (!instance) return {};
  std::vector<ConductionDevice> out;
  for (const auto& device : eligibleDevices(instance->fns_, instance->instance_, reason)) {
    // Two ICDs can expose the same physical board. Its device UUID identifies one choice.
    if (std::none_of(out.begin(), out.end(), [&](const auto& known) { return known.id == device.uuid; }))
      out.push_back({device.uuid, device.props.deviceName});
  }
  return out;
}

std::unique_ptr<CgContext> CgContext::create(std::string& reason, const std::string& spvDir,
                                             const std::string& preferredDeviceId) {
  return createImpl(reason, spvDir, false, preferredDeviceId);
}
std::unique_ptr<CgContext> CgContext::createCsr(std::string& reason, const std::string& spvDir,
                                                const std::string& preferredDeviceId) {
  return createImpl(reason, spvDir, true, preferredDeviceId);
}
std::unique_ptr<CgContext> CgContext::createImpl(std::string& reason, const std::string& spvDir,
                                                 bool csr, const std::string& preferredDeviceId) {
  auto ctx = createInstance(reason);
  if (!ctx) return nullptr;
  VkFns& f = ctx->fns_;
  const auto candidates = eligibleDevices(f, ctx->instance_, reason);
  if (candidates.empty()) return nullptr;
  const auto* selected = chooseConductionDevice(candidates, preferredDeviceId);
  if (!selected) {
    reason = "requested Vulkan device is missing or no longer eligible";
    return nullptr;
  }
  const auto& pick = *selected;
  ctx->deviceUuid_ = pick.uuid;
  ctx->physical_ = pick.handle;
  ctx->queueFamily_ = pick.queueFamily;
  ctx->maxStorageBufferRange_=pick.props.limits.maxStorageBufferRange;
  ctx->maxMemoryAllocationSize_ = pick.maxMemoryAllocationSize;
  ctx->unifiedMemory_ = pick.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ||
                        pick.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
  ctx->deviceName_ = pick.props.deviceName;
  ctx->vendorID_ = pick.props.vendorID;
  ctx->deviceID_ = pick.props.deviceID;
  ctx->timestampsValid_ = pick.timestamps;
  ctx->timestampPeriod_ = pick.props.limits.timestampPeriod;

  // ---- logical device + one compute queue ---------------------------------------------------
  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{};
  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = ctx->queueFamily_;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  VkPhysicalDeviceFeatures enable{};
  enable.shaderFloat64 = VK_TRUE;
  if (pick.int64) enable.shaderInt64 = VK_TRUE;
  VkDeviceCreateInfo dci{};
  dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  dci.pEnabledFeatures = &enable;
  VkResult vr = f.vkCreateDevice(ctx->physical_, &dci, nullptr, &ctx->device_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDevice failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    ctx->device_ = VK_NULL_HANDLE;
    return nullptr;
  }
  if (!loadDeviceFns(f, ctx->device_, reason)) return nullptr;
  f.vkGetDeviceQueue(ctx->device_, ctx->queueFamily_, 0, &ctx->queue_);

  // ---- VMA (per-context function pointers; VK_NO_PROTOTYPES build) --------------------------
  // VMA fetches its whole internal table through THIS pair, so the allocator's dispatch is
  // per-context too — never volk's globals.
  VmaVulkanFunctions vmaFns{};
  vmaFns.vkGetInstanceProcAddr = f.vkGetInstanceProcAddr;
  vmaFns.vkGetDeviceProcAddr = f.vkGetDeviceProcAddr;
  VmaAllocatorCreateInfo aci{};
  aci.physicalDevice = ctx->physical_;
  aci.device = ctx->device_;
  aci.instance = ctx->instance_;
  aci.vulkanApiVersion = VK_API_VERSION_1_2;
  aci.pVulkanFunctions = &vmaFns;
  vr = vmaCreateAllocator(&aci, &ctx->allocator_);
  if (vr != VK_SUCCESS) {
    reason = "vmaCreateAllocator failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    ctx->allocator_ = VK_NULL_HANDLE;
    return nullptr;
  }
  // E19 no-cap: the largest DEVICE_LOCAL heap, read from the properties VMA already fetched.
  {
    const VkPhysicalDeviceMemoryProperties* memProps = nullptr;
    vmaGetMemoryProperties(ctx->allocator_, &memProps);
    for (uint32_t h = 0; memProps != nullptr && h < memProps->memoryHeapCount; h++)
      if ((memProps->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0 &&
          memProps->memoryHeaps[h].size > ctx->deviceLocalHeapBytes_)
        ctx->deviceLocalHeapBytes_ = memProps->memoryHeaps[h].size;
  }

  // ---- descriptor set layout: CG_KERNELS.md (0..9) + CHEB (10) + the MG pools (11..20) ------
  // Uniform storage-buffer bindings; see kNumBindings in context.hpp for the role list. Every
  // binding exists in the layout whether or not the arena backs it — a pipeline that never
  // gets DISPATCHED may leave its bindings unwritten.
  std::array<VkDescriptorSetLayoutBinding, kNumBindings> bindings{};
  for (uint32_t i = 0; i < bindings.size(); i++) {
    bindings[i].binding = i;
    bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[i].descriptorCount = 1;
    bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
  }
  VkDescriptorSetLayoutCreateInfo dslci{};
  dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dslci.bindingCount = static_cast<uint32_t>(bindings.size());
  dslci.pBindings = bindings.data();
  vr = f.vkCreateDescriptorSetLayout(ctx->device_, &dslci, nullptr, &ctx->descriptorSetLayout_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDescriptorSetLayout failed";
    return nullptr;
  }

  // ---- shared pipeline layout (the CgPush block) ---------------------------------------------
  // The range is derived from sizeof(CgPush), so appending words to that struct grows it
  // automatically. Words 0–3 are frozen (see context.hpp): a module declaring only the 16-byte
  // prefix stays spec-valid against the wider range, which is why the twelve pre-multigrid
  // `.spv` files are byte-unchanged.
  VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CgPush)};
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &ctx->descriptorSetLayout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &pcr;
  vr = f.vkCreatePipelineLayout(ctx->device_, &plci, nullptr, &ctx->pipelineLayout_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreatePipelineLayout failed";
    return nullptr;
  }

  // ---- one pipeline per kSpvNames entry, from the COMMITTED SPIR-V ---------------------------
  const std::string dir = resolveSpvDir(spvDir);
  for (int k = 0; k < (csr?kCgKernelCount:static_cast<int>(CgKernel::CsrMatvec)); k++) {
    const std::string path = dir + "/" + kSpvNames[k];
    const std::vector<uint32_t> code = readSpv(path, reason);
    if (code.empty()) return nullptr;

    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = code.size() * 4;
    smci.pCode = code.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    vr = f.vkCreateShaderModule(ctx->device_, &smci, nullptr, &mod);
    if (vr != VK_SUCCESS) {
      reason = "vkCreateShaderModule failed for " + path;
      return nullptr;
    }
    VkComputePipelineCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    cpci.stage.module = mod;
    cpci.stage.pName = "main";
    cpci.layout = ctx->pipelineLayout_;
    vr = f.vkCreateComputePipelines(ctx->device_, VK_NULL_HANDLE, 1, &cpci, nullptr,
                                  &ctx->pipelines_[static_cast<size_t>(k)]);
    f.vkDestroyShaderModule(ctx->device_, mod, nullptr);  // module not needed past pipeline creation
    if (vr != VK_SUCCESS) {
      reason = "vkCreateComputePipelines failed for " + path;
      ctx->pipelines_[static_cast<size_t>(k)] = VK_NULL_HANDLE;
      return nullptr;
    }
  }

  // ---- descriptor pool (one set, kNumBindings storage buffers) -------------------------------
  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kNumBindings};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 1;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &poolSize;
  vr = f.vkCreateDescriptorPool(ctx->device_, &dpci, nullptr, &ctx->descriptorPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDescriptorPool failed";
    return nullptr;
  }

  // ---- command pool + timestamp query pool ---------------------------------------------------
  VkCommandPoolCreateInfo cpi{};
  cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpi.queueFamilyIndex = ctx->queueFamily_;
  vr = f.vkCreateCommandPool(ctx->device_, &cpi, nullptr, &ctx->commandPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateCommandPool failed";
    return nullptr;
  }
  VkQueryPoolCreateInfo qpci{};
  qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
  qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
  qpci.queryCount = 2;
  vr = f.vkCreateQueryPool(ctx->device_, &qpci, nullptr, &ctx->queryPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateQueryPool failed";
    return nullptr;
  }

  return ctx;
}

CgContext::~CgContext() {
  // Null guards: create() can fail BETWEEN vkCreateDevice/vkCreateInstance succeeding and the
  // corresponding VkFns half loading (a shimmed loader returning null for a core proc) — the
  // error-return path then destroys a context whose destroy/wait pointers are still null.
  // Leaking the handle in that pathological case beats calling a null function pointer.
  if (device_ != VK_NULL_HANDLE && fns_.vkDeviceWaitIdle != nullptr &&
      fns_.vkDestroyDevice != nullptr) {
    fns_.vkDeviceWaitIdle(device_);
    if (queryPool_ != VK_NULL_HANDLE) fns_.vkDestroyQueryPool(device_, queryPool_, nullptr);
    if (commandPool_ != VK_NULL_HANDLE) fns_.vkDestroyCommandPool(device_, commandPool_, nullptr);
    if (descriptorPool_ != VK_NULL_HANDLE) fns_.vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    for (VkPipeline p : pipelines_)
      if (p != VK_NULL_HANDLE) fns_.vkDestroyPipeline(device_, p, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) fns_.vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    if (descriptorSetLayout_ != VK_NULL_HANDLE)
      fns_.vkDestroyDescriptorSetLayout(device_, descriptorSetLayout_, nullptr);
    if (allocator_ != VK_NULL_HANDLE) vmaDestroyAllocator(allocator_);
    fns_.vkDestroyDevice(device_, nullptr);
  } else if (allocator_ != VK_NULL_HANDLE) {
    vmaDestroyAllocator(allocator_);
  }
  if (instance_ != VK_NULL_HANDLE && fns_.vkDestroyInstance != nullptr)
    fns_.vkDestroyInstance(instance_, nullptr);
}

bool CgContext::createDeviceBuffer(VkDeviceSize size, GpuBuffer& out, std::string& reason) const {
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = size;
  bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
              VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VmaAllocationCreateInfo vci{};
  vci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  const VkResult vr =
      vmaCreateBuffer(allocator_, &bci, &vci, &out.buffer, &out.allocation, nullptr);
  if (vr != VK_SUCCESS) {
    reason = "device buffer allocation failed (" + std::to_string(size) + " bytes, VkResult " +
             std::to_string(static_cast<int>(vr)) + ")";
    out = GpuBuffer{};
    return false;
  }
  out.size = size;
  out.mapped = nullptr;
  return true;
}

bool CgContext::createHostBuffer(VkDeviceSize size, bool forReadback, GpuBuffer& out,
                                 std::string& reason) const {
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = size;
  bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  VmaAllocationCreateInfo vci{};
  vci.usage = VMA_MEMORY_USAGE_AUTO_PREFER_HOST;
  vci.flags = (forReadback ? VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT
                           : VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT) |
              VMA_ALLOCATION_CREATE_MAPPED_BIT;
  VmaAllocationInfo info{};
  const VkResult vr = vmaCreateBuffer(allocator_, &bci, &vci, &out.buffer, &out.allocation, &info);
  if (vr != VK_SUCCESS) {
    reason = "host buffer allocation failed (" + std::to_string(size) + " bytes, VkResult " +
             std::to_string(static_cast<int>(vr)) + ")";
    out = GpuBuffer{};
    return false;
  }
  out.size = size;
  out.mapped = info.pMappedData;
  return true;
}

void CgContext::destroyBuffer(GpuBuffer& b) const {
  if (b.buffer != VK_NULL_HANDLE) vmaDestroyBuffer(allocator_, b.buffer, b.allocation);
  b = GpuBuffer{};
}

VkCommandBuffer CgContext::allocCommandBuffer() const {
  VkCommandBufferAllocateInfo ai{};
  ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  ai.commandPool = commandPool_;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = 1;
  VkCommandBuffer cb = VK_NULL_HANDLE;
  if (fns_.vkAllocateCommandBuffers(device_, &ai, &cb) != VK_SUCCESS) return VK_NULL_HANDLE;
  return cb;
}

VkResult CgContext::submitAndWait(VkCommandBuffer cb) const {
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb;
  VkFence fence = VK_NULL_HANDLE;
  VkFenceCreateInfo fci{};
  fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  VkResult vr = fns_.vkCreateFence(device_, &fci, nullptr, &fence);
  if (vr != VK_SUCCESS) return vr;
  vr = fns_.vkQueueSubmit(queue_, 1, &si, fence);
  if (vr == VK_SUCCESS) vr = fns_.vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
  fns_.vkDestroyFence(device_, fence, nullptr);
  return vr;
}

}  // namespace cryo::conduction::vk
