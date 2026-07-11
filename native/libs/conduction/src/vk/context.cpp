// ============================================================================================
// vk/context.cpp — CgContext implementation. Volk + instance + deterministic device pick +
// VMA + descriptor layout + the nine CG pipelines from the COMMITTED SPIR-V.
//
// Structure and API surface follow the N0.1 probe (tools/vulkan-probe-n01/probe.cpp) — the
// proven plumbing on this driver — transliterated to volk + VMA. No validation layers exist
// on the target box, so we stay strictly inside the probe-proven API surface.
//
// Determinism (D-N5/D-N6):
//   * Device pick is a pure function of the enumerated device set: filter (shaderFloat64 +
//     compute queue) → stable sort by (discrete-first, deviceID, vendorID, enumeration index)
//     → first. Reruns on the same box always select the same device.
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
#include <windows.h>  // GetModuleFileNameA — the exe-relative SPIR-V lookup (release lane)
#endif

namespace cryo::conduction::vk {

namespace {

// SPIR-V file names, indexed by CgKernel.
constexpr const char* kSpvNames[kCgKernelCount] = {
    "cg_init_residual.comp.spv", "cg_precond_dot1.comp.spv", "cg_dot2.comp.spv",
    "cg_update_p.comp.spv",      "cg_stencil.comp.spv",      "cg_dot1_pq.comp.spv",
    "cg_scalar.comp.spv",        "cg_update_xr.comp.spv",    "cg_true_residual.comp.spv",
};

// volkInitialize is idempotent but only needs to run once per process.
bool ensureVolk(std::string& reason) {
  static VkResult initResult = volkInitialize();
  if (initResult != VK_SUCCESS) {
    reason = "volkInitialize failed (no loadable Vulkan runtime/ICD)";
    return false;
  }
  return true;
}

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

struct DeviceCandidate {
  VkPhysicalDevice handle{VK_NULL_HANDLE};
  VkPhysicalDeviceProperties props{};
  uint32_t queueFamily{0};
  bool timestamps{false};
  bool int64{false};
  uint32_t enumIndex{0};
};

}  // namespace

std::unique_ptr<CgContext> CgContext::create(std::string& reason, const std::string& spvDir) {
  reason.clear();
  if (!ensureVolk(reason)) return nullptr;

  std::unique_ptr<CgContext> ctx(new CgContext());

  // ---- instance (apiVersion 1.2 — probe/smoke/shader target) ------------------------------
  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "cryo-conduction-gpu";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  VkResult vr = vkCreateInstance(&ici, nullptr, &ctx->instance_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateInstance failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    ctx->instance_ = VK_NULL_HANDLE;
    return nullptr;
  }
  volkLoadInstance(ctx->instance_);

  // ---- deterministic physical-device pick ---------------------------------------------------
  uint32_t nPhys = 0;
  vkEnumeratePhysicalDevices(ctx->instance_, &nPhys, nullptr);
  if (nPhys == 0) {
    reason = "no Vulkan physical devices";
    return nullptr;
  }
  std::vector<VkPhysicalDevice> phys(nPhys);
  vkEnumeratePhysicalDevices(ctx->instance_, &nPhys, phys.data());

  std::vector<DeviceCandidate> candidates;
  for (uint32_t i = 0; i < nPhys; i++) {
    VkPhysicalDeviceFeatures feats{};
    vkGetPhysicalDeviceFeatures(phys[i], &feats);
    if (feats.shaderFloat64 != VK_TRUE) continue;  // REQUIRED — hard filter.

    uint32_t nqf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, nullptr);
    std::vector<VkQueueFamilyProperties> qf(nqf);
    vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, qf.data());
    int family = -1;
    bool ts = false;
    for (uint32_t q = 0; q < nqf; q++) {
      if (qf[q].queueFlags & VK_QUEUE_COMPUTE_BIT) {  // first compute family (probe pattern)
        family = static_cast<int>(q);
        ts = qf[q].timestampValidBits > 0;
        break;
      }
    }
    if (family < 0) continue;

    DeviceCandidate c;
    c.handle = phys[i];
    vkGetPhysicalDeviceProperties(phys[i], &c.props);
    c.queueFamily = static_cast<uint32_t>(family);
    c.timestamps = ts;
    c.int64 = feats.shaderInt64 == VK_TRUE;  // optional — enabled when present.
    c.enumIndex = i;
    candidates.push_back(c);
  }
  if (candidates.empty()) {
    reason = "no Vulkan device with shaderFloat64 + a compute queue";
    return nullptr;
  }
  // Prefer discrete; tie-break by deviceID, then vendorID, then enumeration index. This makes
  // the pick a deterministic function of the installed hardware (byte-identical reruns).
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const DeviceCandidate& a, const DeviceCandidate& b) {
                     const bool da = a.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
                     const bool db = b.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
                     if (da != db) return da;
                     if (a.props.deviceID != b.props.deviceID) return a.props.deviceID < b.props.deviceID;
                     if (a.props.vendorID != b.props.vendorID) return a.props.vendorID < b.props.vendorID;
                     return a.enumIndex < b.enumIndex;
                   });
  const DeviceCandidate& pick = candidates.front();
  ctx->physical_ = pick.handle;
  ctx->queueFamily_ = pick.queueFamily;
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
  vr = vkCreateDevice(ctx->physical_, &dci, nullptr, &ctx->device_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDevice failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    ctx->device_ = VK_NULL_HANDLE;
    return nullptr;
  }
  volkLoadDevice(ctx->device_);
  vkGetDeviceQueue(ctx->device_, ctx->queueFamily_, 0, &ctx->queue_);

  // ---- VMA (volk-fed function pointers; VK_NO_PROTOTYPES build) -----------------------------
  VmaVulkanFunctions vmaFns{};
  vmaFns.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
  vmaFns.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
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

  // ---- descriptor set layout: the 10-binding CG_KERNELS.md table ----------------------------
  std::array<VkDescriptorSetLayoutBinding, 10> bindings{};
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
  vr = vkCreateDescriptorSetLayout(ctx->device_, &dslci, nullptr, &ctx->descriptorSetLayout_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDescriptorSetLayout failed";
    return nullptr;
  }

  // ---- shared pipeline layout ({n,mode,dstA,dstB} push block) --------------------------------
  VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CgPush)};
  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &ctx->descriptorSetLayout_;
  plci.pushConstantRangeCount = 1;
  plci.pPushConstantRanges = &pcr;
  vr = vkCreatePipelineLayout(ctx->device_, &plci, nullptr, &ctx->pipelineLayout_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreatePipelineLayout failed";
    return nullptr;
  }

  // ---- the nine pipelines from the COMMITTED SPIR-V -----------------------------------------
  const std::string dir = resolveSpvDir(spvDir);
  for (int k = 0; k < kCgKernelCount; k++) {
    const std::string path = dir + "/" + kSpvNames[k];
    const std::vector<uint32_t> code = readSpv(path, reason);
    if (code.empty()) return nullptr;

    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = code.size() * 4;
    smci.pCode = code.data();
    VkShaderModule mod = VK_NULL_HANDLE;
    vr = vkCreateShaderModule(ctx->device_, &smci, nullptr, &mod);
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
    vr = vkCreateComputePipelines(ctx->device_, VK_NULL_HANDLE, 1, &cpci, nullptr,
                                  &ctx->pipelines_[static_cast<size_t>(k)]);
    vkDestroyShaderModule(ctx->device_, mod, nullptr);  // module not needed past pipeline creation
    if (vr != VK_SUCCESS) {
      reason = "vkCreateComputePipelines failed for " + path;
      ctx->pipelines_[static_cast<size_t>(k)] = VK_NULL_HANDLE;
      return nullptr;
    }
  }

  // ---- descriptor pool (one set, 10 storage buffers) -----------------------------------------
  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 10};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 1;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &poolSize;
  vr = vkCreateDescriptorPool(ctx->device_, &dpci, nullptr, &ctx->descriptorPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateDescriptorPool failed";
    return nullptr;
  }

  // ---- command pool + timestamp query pool ---------------------------------------------------
  VkCommandPoolCreateInfo cpi{};
  cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  cpi.queueFamilyIndex = ctx->queueFamily_;
  vr = vkCreateCommandPool(ctx->device_, &cpi, nullptr, &ctx->commandPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateCommandPool failed";
    return nullptr;
  }
  VkQueryPoolCreateInfo qpci{};
  qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
  qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
  qpci.queryCount = 2;
  vr = vkCreateQueryPool(ctx->device_, &qpci, nullptr, &ctx->queryPool_);
  if (vr != VK_SUCCESS) {
    reason = "vkCreateQueryPool failed";
    return nullptr;
  }

  return ctx;
}

CgContext::~CgContext() {
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    if (queryPool_ != VK_NULL_HANDLE) vkDestroyQueryPool(device_, queryPool_, nullptr);
    if (commandPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, commandPool_, nullptr);
    if (descriptorPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    for (VkPipeline p : pipelines_)
      if (p != VK_NULL_HANDLE) vkDestroyPipeline(device_, p, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    if (descriptorSetLayout_ != VK_NULL_HANDLE)
      vkDestroyDescriptorSetLayout(device_, descriptorSetLayout_, nullptr);
    if (allocator_ != VK_NULL_HANDLE) vmaDestroyAllocator(allocator_);
    vkDestroyDevice(device_, nullptr);
  } else if (allocator_ != VK_NULL_HANDLE) {
    vmaDestroyAllocator(allocator_);
  }
  if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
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
  if (vkAllocateCommandBuffers(device_, &ai, &cb) != VK_SUCCESS) return VK_NULL_HANDLE;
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
  VkResult vr = vkCreateFence(device_, &fci, nullptr, &fence);
  if (vr != VK_SUCCESS) return vr;
  vr = vkQueueSubmit(queue_, 1, &si, fence);
  if (vr == VK_SUCCESS) vr = vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
  vkDestroyFence(device_, fence, nullptr);
  return vr;
}

}  // namespace cryo::conduction::vk
