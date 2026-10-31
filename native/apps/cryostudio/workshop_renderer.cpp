// ============================================================================================
// workshop_renderer.cpp — N8 V1: the FIRST native graphics pipeline. Offscreen instanced-
// Lambert renderer per the workshop_renderer.hpp contract.
//
// Implementation notes (V1 decisions, recorded):
//   * Clip-space adaptation: NEGATIVE-VIEWPORT-HEIGHT trick for the Y flip (core since
//     Vulkan 1.1 / maintenance1; instance targets 1.2) + a depth-range fixup matrix
//     (z' = 0.5 z + 0.5 w) premultiplied into viewProj on the CPU. The three.js-exact Mat4
//     numbers stay untouched upstream (vec_math contract).
//   * Batching: CONCATENATE per DrawItem — one shared vertex/index/instance buffer triplet,
//     one vkCmdDrawIndexed(instanceCount=1, firstInstance=i) per item (no mesh dedupe yet;
//     the instanced pipeline LAYOUT is contract-required and in place, so dedupe is a pure
//     optimization for a later lane). Draw order = DisplayList order (the determinism seam).
//   * Vertex color stream: the DisplayList carries per-instance rgba only, so the per-vertex
//     color attribute is filled with 1,1,1 (the shader multiplies vertexColor × instanceRGBA;
//     renderer-only chrome may use real vertex colors later).
//   * Lighting: key light dir from position [2.5, 4, 1.5] (target origin ⇒ dir = −position,
//     normalized). GATE-RATIFIED DEVIATION (review corrected the original claim): the
//     contract authorized folding only the FILL into ambient; the implementation ALSO drops
//     the key intensity 1.6 (diffuse weight = 1−ambient = 0.45, no tonemapper/sRGB output),
//     so lit faces are dimmer than the web's ACES-tonemapped look. Judged acceptable at the
//     PrintWindow review (readable, tints correct); a tonemap/light-scale pass is polish.
//     Culling: NONE (winding-proof first-correct; three.js FrontSide culling is a polish
//     item). Depth: LESS_OR_EQUAL (three.js default).
//   * Buffers: raw vkAllocateMemory host-visible|coherent (the field_texture.cpp idiom); the
//     app stays VMA-free (VMA lives PRIVATE inside cryo_conduction — recorded deviation from
//     the conduction context's VMA plumbing). Geometry buffers are rebuilt when the frame's
//     byte size grows and rewritten in place otherwise; every render is fence-waited
//     (submit-and-wait, field_texture.cpp:181-190), so in-place rewrites are hazard-free.
//   * Descriptor pool: OWN one-set pool for the UBO — GpuWindow's shared pool carries only
//     image/sampler sizes (its ImGui purpose); ImGui_ImplVulkan_AddTexture still allocates
//     from the shared pool via the backend, which is the sharing the contract pins.
//   * Bench plane/grid chrome: deferred to U1b polish (scope valve, recorded).
// ============================================================================================
#include "workshop_renderer.hpp"

#include <volk.h>

#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

#include "cryo/app/vec_math.hpp"
#include "gpu_window.hpp"

namespace cryostudio {

namespace {

using cryo::app::Mat4;
using cryo::app::Vec3;
using cryo::app::workshop::DisplayList;
using cryo::app::workshop::WorkshopCamera;

// ---- constants (workshop_renderer.hpp architecture block) -----------------------------------

constexpr VkFormat kColorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
// --bg 0x0b0f14 opaque.
constexpr float kClearR = static_cast<float>(0x0b) / 255.0f;
constexpr float kClearG = static_cast<float>(0x0f) / 255.0f;
constexpr float kClearB = static_cast<float>(0x14) / 255.0f;
// Ambient 0.55 with the fill light folded in (recorded deviation per the contract).
constexpr float kAmbient = 0.55f;

// Per-vertex stride: pos(3) + normal(3) + color(3) f32. Per-instance: mat4(16) + rgba(4) f32.
constexpr uint32_t kVertexFloats = 9;
constexpr uint32_t kInstanceFloats = 20;

// UBO block (std140: mat4 + vec4 + vec4 pack naturally).
struct SceneUbo {
  float viewProj[16];
  float lightDir[4];
  float params[4];
};

// ---- SPIR-V loading (conduction vk/context.cpp idiom) ---------------------------------------

std::string resolveSpvDir() {
  if (const char* env = std::getenv("CRYO_SPV_DIR"); env && env[0]) return env;
#ifdef CRYO_SPV_DIR_DEFAULT
  return CRYO_SPV_DIR_DEFAULT;
#else
  return "shaders/compiled";
#endif
}

std::vector<uint32_t> readSpv(const std::string& path, std::string& err) {
  std::ifstream f(path, std::ios::binary | std::ios::ate);
  if (!f.is_open()) {
    err = "cannot open committed SPIR-V: " + path;
    return {};
  }
  const std::streamoff size = f.tellg();
  if (size <= 0 || (size % 4) != 0) {
    err = "bad SPIR-V size (" + std::to_string(static_cast<long long>(size)) + " bytes): " + path;
    return {};
  }
  std::vector<uint32_t> code(static_cast<size_t>(size) / 4);
  f.seekg(0);
  f.read(reinterpret_cast<char*>(code.data()), size);
  if (!f.good()) {
    err = "short SPIR-V read: " + path;
    return {};
  }
  return code;
}

// ---- memory helpers (field_texture.cpp idiom) ------------------------------------------------

uint32_t findMemoryType(VkPhysicalDevice phys, uint32_t typeBits, VkMemoryPropertyFlags props) {
  VkPhysicalDeviceMemoryProperties mp{};
  vkGetPhysicalDeviceMemoryProperties(phys, &mp);
  for (uint32_t i = 0; i < mp.memoryTypeCount; ++i) {
    if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
  }
  return UINT32_MAX;
}

// A host-visible|coherent buffer that stays mapped for its lifetime (geometry/UBO/readback).
struct HostBuffer {
  VkBuffer buffer{VK_NULL_HANDLE};
  VkDeviceMemory memory{VK_NULL_HANDLE};
  VkDeviceSize size{0};
  void* mapped{nullptr};

  void destroy(VkDevice device) {
    if (mapped != nullptr && memory != VK_NULL_HANDLE) vkUnmapMemory(device, memory);
    if (buffer != VK_NULL_HANDLE) vkDestroyBuffer(device, buffer, nullptr);
    if (memory != VK_NULL_HANDLE) vkFreeMemory(device, memory, nullptr);
    *this = HostBuffer{};
  }
};

// Immutable surface geometry lives in device-local memory. Only a changed scene stages a copy.
bool createDeviceBuffer(VkPhysicalDevice phys, VkDevice device, VkBufferUsageFlags usage,
                         VkDeviceSize size, HostBuffer& out, std::string& err) {
  out.destroy(device);
  VkBufferCreateInfo ci{};
  ci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  ci.size = size;
  ci.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device, &ci, nullptr, &out.buffer) != VK_SUCCESS) {
    err = "surface geometry buffer creation failed";
    return false;
  }
  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements(device, out.buffer, &requirements);
  VkMemoryAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex = findMemoryType(phys, requirements.memoryTypeBits,
                                               VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (allocation.memoryTypeIndex == UINT32_MAX ||
      vkAllocateMemory(device, &allocation, nullptr, &out.memory) != VK_SUCCESS ||
      vkBindBufferMemory(device, out.buffer, out.memory, 0) != VK_SUCCESS) {
    err = "surface device-local geometry allocation failed (" + std::to_string(size) + " bytes)";
    out.destroy(device);
    return false;
  }
  out.size = size;
  return true;
}

bool createHostBuffer(VkPhysicalDevice phys, VkDevice device, VkBufferUsageFlags usage,
                      VkDeviceSize size, HostBuffer& out, std::string& err) {
  out.destroy(device);
  VkBufferCreateInfo bci{};
  bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bci.size = size;
  bci.usage = usage;
  bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device, &bci, nullptr, &out.buffer) != VK_SUCCESS) {
    err = "vkCreateBuffer failed (" + std::to_string(static_cast<long long>(size)) + " bytes)";
    return false;
  }
  VkMemoryRequirements mr{};
  vkGetBufferMemoryRequirements(device, out.buffer, &mr);
  VkMemoryAllocateInfo mai{};
  mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  mai.allocationSize = mr.size;
  mai.memoryTypeIndex = findMemoryType(
      phys, mr.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  if (mai.memoryTypeIndex == UINT32_MAX ||
      vkAllocateMemory(device, &mai, nullptr, &out.memory) != VK_SUCCESS) {
    err = "host buffer allocation failed (" + std::to_string(static_cast<long long>(size)) +
          " bytes)";
    out.destroy(device);
    return false;
  }
  if (vkBindBufferMemory(device, out.buffer, out.memory, 0) != VK_SUCCESS) {
    err = "host buffer memory binding failed (" + std::to_string(static_cast<long long>(size)) +
          " bytes)";
    out.destroy(device);
    return false;
  }
  if (vkMapMemory(device, out.memory, 0, VK_WHOLE_SIZE, 0, &out.mapped) != VK_SUCCESS) {
    err = "vkMapMemory failed";
    out.destroy(device);
    return false;
  }
  out.size = size;
  return true;
}

// ---- the renderer ----------------------------------------------------------------------------

class WorkshopRendererImpl final : public WorkshopRenderer {
 public:
  ~WorkshopRendererImpl() override;

  static std::unique_ptr<WorkshopRendererImpl> makeShared(GpuWindow& gpu, std::string& err);
  static std::unique_ptr<WorkshopRendererImpl> makeSurfaceless(std::string& err);

  bool resize(int width, int height, std::string& err) override;
  bool render(const DisplayList& list, const WorkshopCamera& camera, std::string& err) override;
  bool renderSurfaceScene(std::shared_ptr<const SurfaceScene> scene, const OrbitCamera& camera,
                           std::string& err) override;
  SurfaceRenderStats surfaceStats() const override { return surfaceStats_; }
  ImTextureID textureId() const override { return reinterpret_cast<ImTextureID>(texId_); }
  bool readback(std::vector<std::array<uint8_t, 4>>& rgba, int& width, int& height,
                std::string& err) override;

 private:
  WorkshopRendererImpl() = default;

  bool initSurfacelessDevice(std::string& err);
  bool initCommon(std::string& err);  // cmd pool, sampler, render pass, layouts, pipeline
  bool createRenderPass(std::string& err, bool surface = false);
  bool createPipeline(std::string& err);  // descriptors, pipeline layout, graphics pipeline, UBO
  void destroyTargets();
  bool submitAndWait(VkCommandBuffer cb, std::string& err);
  bool initSurfaceSlots(std::string& err);
  bool waitSurfaceFrames(std::string& err);
  bool uploadSurfaceScene(std::shared_ptr<const SurfaceScene> scene, std::string& err);

  // ---- device (borrowed from GpuWindow, or owned on the surfaceless path) -------------------
  bool ownsDevice_{false};
  bool imgui_{false};  // ImGui backend alive (windowed path): AddTexture/RemoveTexture
  VkInstance instance_{VK_NULL_HANDLE};  // surfaceless only
  VkPhysicalDevice phys_{VK_NULL_HANDLE};
  VkDevice device_{VK_NULL_HANDLE};
  uint32_t queueFamily_{0};
  VkQueue queue_{VK_NULL_HANDLE};

  // ---- pipeline objects (size-independent; created once) ------------------------------------
  VkCommandPool cmdPool_{VK_NULL_HANDLE};
  VkSampler sampler_{VK_NULL_HANDLE};
  VkRenderPass renderPass_{VK_NULL_HANDLE};
  VkRenderPass surfaceRenderPass_{VK_NULL_HANDLE};
  VkDescriptorSetLayout setLayout_{VK_NULL_HANDLE};
  VkDescriptorPool descPool_{VK_NULL_HANDLE};  // Workshop UBO + three surface-frame UBOs
  VkDescriptorSet descSet_{VK_NULL_HANDLE};
  VkPipelineLayout pipelineLayout_{VK_NULL_HANDLE};
  VkPipeline pipeline_{VK_NULL_HANDLE};
  VkPipeline translucentBackPipeline_{VK_NULL_HANDLE};
  VkPipeline translucentFrontPipeline_{VK_NULL_HANDLE};
  VkFence fence_{VK_NULL_HANDLE};  // long-lived submit fence (reset per submit; see submitAndWait)

  // ---- offscreen targets (recreated by resize) -----------------------------------------------
  int w_{0};
  int h_{0};
  VkImage colorImage_{VK_NULL_HANDLE};
  VkDeviceMemory colorMemory_{VK_NULL_HANDLE};
  VkImageView colorView_{VK_NULL_HANDLE};
  VkImage depthImage_{VK_NULL_HANDLE};
  VkDeviceMemory depthMemory_{VK_NULL_HANDLE};
  VkImageView depthView_{VK_NULL_HANDLE};
  VkFramebuffer framebuffer_{VK_NULL_HANDLE};
  VkDescriptorSet texId_{VK_NULL_HANDLE};  // ImGui texture id (windowed path only)
  bool rendered_{false};  // color target holds a frame (SHADER_READ_ONLY layout)

  // ---- per-frame geometry (rebuilt from the DisplayList) -------------------------------------
  HostBuffer vertexBuf_;
  HostBuffer instanceBuf_;
  HostBuffer indexBuf_;
  HostBuffer uboBuf_;
  static constexpr std::size_t kSurfaceFrames = 3;
  struct SurfaceFrame {
    HostBuffer uniform;
    VkDescriptorSet descriptor{VK_NULL_HANDLE};
    VkCommandBuffer command{VK_NULL_HANDLE};
    VkFence fence{VK_NULL_HANDLE};
    bool submitted{false};
  };
  std::array<SurfaceFrame, kSurfaceFrames> surfaceFrames_{};
  std::size_t nextSurfaceFrame_{0};
  std::shared_ptr<const SurfaceScene> surfaceScene_;
  HostBuffer surfaceVertices_, surfaceIndices_, surfaceInstances_, surfaceStaging_;
  VkDeviceSize surfaceVertexBytes_{0}, surfaceIndexBytes_{0}, surfaceInstanceBytes_{0};
  bool surfaceUploadPending_{false};
  VkFence surfaceStagingFence_{VK_NULL_HANDLE};
  std::vector<std::uint32_t> surfaceTransparentOrder_;
  SurfaceRenderStats surfaceStats_;
};

WorkshopRendererImpl::~WorkshopRendererImpl() {
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    destroyTargets();  // RemoveTexture (backend alive) + views/images/framebuffer
    vertexBuf_.destroy(device_);
    instanceBuf_.destroy(device_);
    indexBuf_.destroy(device_);
    uboBuf_.destroy(device_);
    surfaceVertices_.destroy(device_);
    surfaceIndices_.destroy(device_);
    surfaceInstances_.destroy(device_);
    surfaceStaging_.destroy(device_);
    for (auto& frame : surfaceFrames_) {
      frame.uniform.destroy(device_);
      if (frame.fence != VK_NULL_HANDLE) vkDestroyFence(device_, frame.fence, nullptr);
    }
    if (fence_ != VK_NULL_HANDLE) vkDestroyFence(device_, fence_, nullptr);
    if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, pipeline_, nullptr);
    if (translucentBackPipeline_ != VK_NULL_HANDLE)
      vkDestroyPipeline(device_, translucentBackPipeline_, nullptr);
    if (translucentFrontPipeline_ != VK_NULL_HANDLE)
      vkDestroyPipeline(device_, translucentFrontPipeline_, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    if (descPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, descPool_, nullptr);
    if (setLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
    if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, renderPass_, nullptr);
    if (surfaceRenderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, surfaceRenderPass_, nullptr);
    if (sampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, sampler_, nullptr);
    if (cmdPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, cmdPool_, nullptr);
    if (ownsDevice_) vkDestroyDevice(device_, nullptr);
  }
  if (ownsDevice_ && instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
}

// ---- factories --------------------------------------------------------------------------------

std::unique_ptr<WorkshopRendererImpl> WorkshopRendererImpl::makeShared(GpuWindow& gpu,
                                                                       std::string& err) {
  std::unique_ptr<WorkshopRendererImpl> r(new WorkshopRendererImpl());
  r->ownsDevice_ = false;
  r->imgui_ = true;
  r->phys_ = gpu.physicalDevice();
  r->device_ = gpu.device();
  r->queueFamily_ = gpu.queueFamily();
  r->queue_ = gpu.queue();
  if (!r->initCommon(err)) return nullptr;
  return r;
}

std::unique_ptr<WorkshopRendererImpl> WorkshopRendererImpl::makeSurfaceless(std::string& err) {
  std::unique_ptr<WorkshopRendererImpl> r(new WorkshopRendererImpl());
  r->ownsDevice_ = true;
  r->imgui_ = false;
  if (!r->initSurfacelessDevice(err)) return nullptr;
  if (!r->initCommon(err)) return nullptr;
  return r;
}

// Surfaceless instance + deterministic GRAPHICS device pick (conduction vk/context.cpp:89-214
// transliterated: same volk ensure-init, apiVersion 1.2, no extensions, stable sort — with the
// compute/shaderFloat64 filter swapped for a graphics-capable queue family and no features).
bool WorkshopRendererImpl::initSurfacelessDevice(std::string& err) {
  static VkResult volkInit = volkInitialize();  // idempotent; once per process
  if (volkInit != VK_SUCCESS) {
    err = "volkInitialize failed (no loadable Vulkan runtime/ICD)";
    return false;
  }

  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "cryo-workshop-renderer";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  VkResult vr = vkCreateInstance(&ici, nullptr, &instance_);
  if (vr != VK_SUCCESS) {
    err = "vkCreateInstance failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    instance_ = VK_NULL_HANDLE;
    return false;
  }
  volkLoadInstance(instance_);

  uint32_t nPhys = 0;
  vkEnumeratePhysicalDevices(instance_, &nPhys, nullptr);
  if (nPhys == 0) {
    err = "no Vulkan physical devices";
    return false;
  }
  std::vector<VkPhysicalDevice> phys(nPhys);
  vkEnumeratePhysicalDevices(instance_, &nPhys, phys.data());

  struct Candidate {
    VkPhysicalDevice handle{VK_NULL_HANDLE};
    VkPhysicalDeviceProperties props{};
    uint32_t queueFamily{0};
    uint32_t enumIndex{0};
  };
  std::vector<Candidate> candidates;
  for (uint32_t i = 0; i < nPhys; i++) {
    uint32_t nqf = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, nullptr);
    std::vector<VkQueueFamilyProperties> qf(nqf);
    vkGetPhysicalDeviceQueueFamilyProperties(phys[i], &nqf, qf.data());
    int family = -1;
    for (uint32_t q = 0; q < nqf; q++) {
      if (qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) {  // first graphics family
        family = static_cast<int>(q);
        break;
      }
    }
    if (family < 0) continue;
    Candidate c;
    c.handle = phys[i];
    vkGetPhysicalDeviceProperties(phys[i], &c.props);
    // Gate-review fix: the pipeline's negative-viewport-height Y flip requires Vulkan 1.1
    // (maintenance1) on the DEVICE; a 1.0-only ICD would be invalid API usage (undefined
    // rendering) rather than a clean skip, so filter it out here (⇒ exit-125 SKIP path when
    // nothing remains).
    if (c.props.apiVersion < VK_API_VERSION_1_1) continue;
    c.queueFamily = static_cast<uint32_t>(family);
    c.enumIndex = i;
    candidates.push_back(c);
  }
  if (candidates.empty()) {
    err = "no Vulkan 1.1+ device with a graphics queue";
    return false;
  }
  std::stable_sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
    const bool da = a.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    const bool db = b.props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    if (da != db) return da;
    if (a.props.deviceID != b.props.deviceID) return a.props.deviceID < b.props.deviceID;
    if (a.props.vendorID != b.props.vendorID) return a.props.vendorID < b.props.vendorID;
    return a.enumIndex < b.enumIndex;
  });
  const Candidate& pick = candidates.front();
  phys_ = pick.handle;
  queueFamily_ = pick.queueFamily;

  float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{};
  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = queueFamily_;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  VkDeviceCreateInfo dci{};
  dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  vr = vkCreateDevice(phys_, &dci, nullptr, &device_);
  if (vr != VK_SUCCESS) {
    err = "vkCreateDevice failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    device_ = VK_NULL_HANDLE;
    return false;
  }
  volkLoadDevice(device_);
  vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
  return true;
}

bool WorkshopRendererImpl::initCommon(std::string& err) {
  // ---- transient command pool + linear sampler (field_texture ctor idiom) -------------------
  VkCommandPoolCreateInfo pci{};
  pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pci.flags =
      VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pci.queueFamilyIndex = queueFamily_;
  if (vkCreateCommandPool(device_, &pci, nullptr, &cmdPool_) != VK_SUCCESS) {
    err = "vkCreateCommandPool failed";
    return false;
  }

  VkSamplerCreateInfo sci{};
  sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sci.magFilter = VK_FILTER_LINEAR;  // a 3D viewport image, not a voxel field — smooth is right
  sci.minFilter = VK_FILTER_LINEAR;
  sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sci.maxLod = 1.0f;
  if (vkCreateSampler(device_, &sci, nullptr, &sampler_) != VK_SUCCESS) {
    err = "vkCreateSampler failed";
    return false;
  }

  return createRenderPass(err) && createRenderPass(err, true) &&
         createPipeline(err) && initSurfaceSlots(err);
}

// ---- classic render pass: RGBA8 color (clear→store) + D32 depth (clear→don't-care) ----------
bool WorkshopRendererImpl::createRenderPass(std::string& err, bool surface) {
  VkAttachmentDescription atts[2]{};
  atts[0].format = kColorFormat;
  atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[0].initialLayout = surface ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                                  : VK_IMAGE_LAYOUT_UNDEFINED;
  atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // explicit barrier follows
  atts[1].format = kDepthFormat;
  atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].initialLayout = surface ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                                  : VK_IMAGE_LAYOUT_UNDEFINED;
  atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

  VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &colorRef;
  sub.pDepthStencilAttachment = &depthRef;

  // EXTERNAL→0: order this pass's attachment writes after any prior-frame sampling of the
  // color target (the ImGui main pass) and prior depth use — same-queue, fence-backed, but
  // the transitions still need correctly scoped stages.
  VkSubpassDependency deps[2]{};
  deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
  deps[0].dstSubpass = 0;
  deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
  deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  deps[1].srcSubpass = VK_SUBPASS_EXTERNAL;
  deps[1].dstSubpass = 0;
  deps[1].srcStageMask =
      VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  deps[1].dstStageMask =
      VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  deps[1].dstAccessMask =
      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

  VkRenderPassCreateInfo rpci{};
  rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  rpci.attachmentCount = 2;
  rpci.pAttachments = atts;
  rpci.subpassCount = 1;
  rpci.pSubpasses = &sub;
  rpci.dependencyCount = 2;
  rpci.pDependencies = deps;
  VkRenderPass& output = surface ? surfaceRenderPass_ : renderPass_;
  if (vkCreateRenderPass(device_, &rpci, nullptr, &output) != VK_SUCCESS) {
    err = "vkCreateRenderPass failed";
    return false;
  }
  return true;
}

// ---- descriptors, pipeline layout, graphics pipeline, UBO + descriptor write, submit fence ---
bool WorkshopRendererImpl::createPipeline(std::string& err) {
  // ---- descriptor set: one UBO, vertex+fragment ----------------------------------------------
  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo dslci{};
  dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  dslci.bindingCount = 1;
  dslci.pBindings = &binding;
  if (vkCreateDescriptorSetLayout(device_, &dslci, nullptr, &setLayout_) != VK_SUCCESS) {
    err = "vkCreateDescriptorSetLayout failed";
    return false;
  }

  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1 + kSurfaceFrames};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 1 + kSurfaceFrames;
  dpci.poolSizeCount = 1;
  dpci.pPoolSizes = &poolSize;
  if (vkCreateDescriptorPool(device_, &dpci, nullptr, &descPool_) != VK_SUCCESS) {
    err = "vkCreateDescriptorPool failed";
    return false;
  }
  VkDescriptorSetAllocateInfo dsai{};
  dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  dsai.descriptorPool = descPool_;
  dsai.descriptorSetCount = 1;
  dsai.pSetLayouts = &setLayout_;
  if (vkAllocateDescriptorSets(device_, &dsai, &descSet_) != VK_SUCCESS) {
    err = "vkAllocateDescriptorSets failed";
    return false;
  }

  VkPipelineLayoutCreateInfo plci{};
  plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  plci.setLayoutCount = 1;
  plci.pSetLayouts = &setLayout_;
  if (vkCreatePipelineLayout(device_, &plci, nullptr, &pipelineLayout_) != VK_SUCCESS) {
    err = "vkCreatePipelineLayout failed";
    return false;
  }

  // ---- graphics pipeline from the COMMITTED SPIR-V -------------------------------------------
  const std::string dir = resolveSpvDir();
  const std::vector<uint32_t> vertCode = readSpv(dir + "/workshop_lambert.vert.spv", err);
  if (vertCode.empty()) return false;
  const std::vector<uint32_t> fragCode = readSpv(dir + "/workshop_lambert.frag.spv", err);
  if (fragCode.empty()) return false;

  auto makeModule = [&](const std::vector<uint32_t>& code, VkShaderModule& mod) -> bool {
    VkShaderModuleCreateInfo smci{};
    smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smci.codeSize = code.size() * 4;
    smci.pCode = code.data();
    return vkCreateShaderModule(device_, &smci, nullptr, &mod) == VK_SUCCESS;
  };
  VkShaderModule vertMod = VK_NULL_HANDLE;
  VkShaderModule fragMod = VK_NULL_HANDLE;
  if (!makeModule(vertCode, vertMod)) {
    err = "vkCreateShaderModule failed for workshop_lambert.vert.spv";
    return false;
  }
  if (!makeModule(fragCode, fragMod)) {
    vkDestroyShaderModule(device_, vertMod, nullptr);
    err = "vkCreateShaderModule failed for workshop_lambert.frag.spv";
    return false;
  }

  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = vertMod;
  stages[0].pName = "main";
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = fragMod;
  stages[1].pName = "main";

  // Binding 0: per-vertex pos/normal/color. Binding 1: per-instance mat4 (locations 3-6) + rgba.
  VkVertexInputBindingDescription bindings[2]{};
  bindings[0].binding = 0;
  bindings[0].stride = kVertexFloats * sizeof(float);
  bindings[0].inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
  bindings[1].binding = 1;
  bindings[1].stride = kInstanceFloats * sizeof(float);
  bindings[1].inputRate = VK_VERTEX_INPUT_RATE_INSTANCE;

  VkVertexInputAttributeDescription attrs[8]{};
  attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0};                      // pos
  attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 3 * sizeof(float)};      // normal
  attrs[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT, 6 * sizeof(float)};      // color
  attrs[3] = {3, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 0};                   // model col 0
  attrs[4] = {4, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 4 * sizeof(float)};   // model col 1
  attrs[5] = {5, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 8 * sizeof(float)};   // model col 2
  attrs[6] = {6, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 12 * sizeof(float)};  // model col 3
  attrs[7] = {7, 1, VK_FORMAT_R32G32B32A32_SFLOAT, 16 * sizeof(float)};  // instance rgba

  VkPipelineVertexInputStateCreateInfo vin{};
  vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vin.vertexBindingDescriptionCount = 2;
  vin.pVertexBindingDescriptions = bindings;
  vin.vertexAttributeDescriptionCount = 8;
  vin.pVertexAttributeDescriptions = attrs;

  VkPipelineInputAssemblyStateCreateInfo ia{};
  ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp{};
  vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs{};
  rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;  // winding-proof first-correct (recorded; U1b may tighten)
  rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
  rs.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo ms{};
  ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineDepthStencilStateCreateInfo ds{};
  ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  ds.depthTestEnable = VK_TRUE;
  ds.depthWriteEnable = VK_TRUE;
  ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;  // three.js LessEqualDepth default

  // Standard alpha blend (three.js NormalBlending): instance alpha drives transparency.
  VkPipelineColorBlendAttachmentState blend{};
  blend.blendEnable = VK_TRUE;
  blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
  blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.colorBlendOp = VK_BLEND_OP_ADD;
  blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
  blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  blend.alphaBlendOp = VK_BLEND_OP_ADD;
  blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo cb{};
  cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  cb.attachmentCount = 1;
  cb.pAttachments = &blend;

  const VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dyn{};
  dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dyn.dynamicStateCount = 2;
  dyn.pDynamicStates = dynStates;

  VkGraphicsPipelineCreateInfo gpci{};
  gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  gpci.stageCount = 2;
  gpci.pStages = stages;
  gpci.pVertexInputState = &vin;
  gpci.pInputAssemblyState = &ia;
  gpci.pViewportState = &vp;
  gpci.pRasterizationState = &rs;
  gpci.pMultisampleState = &ms;
  gpci.pDepthStencilState = &ds;
  gpci.pColorBlendState = &cb;
  gpci.pDynamicState = &dyn;
  gpci.layout = pipelineLayout_;
  gpci.renderPass = renderPass_;
  gpci.subpass = 0;
  const VkResult vr =
      vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpci, nullptr, &pipeline_);
  VkResult translucentResult = VK_SUCCESS;
  if (vr == VK_SUCCESS) {
    // Render each translucent shell's back faces before its front faces. For a consistently
    // wound convex shell this is independent of STL triangle order, without sorting/reuploading
    // triangles on camera frames. Both passes test opaque depth and leave it untouched.
    // Negative viewport height preserves OpenGL CCW outward winding under Vulkan's signed-area
    // convention. The opaque Workshop pipeline above remains winding-independent and unchanged.
    ds.depthWriteEnable = VK_FALSE;
    rs.cullMode = VK_CULL_MODE_FRONT_BIT;
    translucentResult = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpci, nullptr,
                                                   &translucentBackPipeline_);
    if (translucentResult == VK_SUCCESS) {
      rs.cullMode = VK_CULL_MODE_BACK_BIT;
      translucentResult = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &gpci, nullptr,
                                                     &translucentFrontPipeline_);
    }
  }
  vkDestroyShaderModule(device_, vertMod, nullptr);  // modules not needed past pipeline creation
  vkDestroyShaderModule(device_, fragMod, nullptr);
  if (vr != VK_SUCCESS) {
    err = "vkCreateGraphicsPipelines failed (workshop_lambert)";
    pipeline_ = VK_NULL_HANDLE;
    return false;
  }
  if (translucentResult != VK_SUCCESS) {
    err = "vkCreateGraphicsPipelines failed (surface transparency)";
    return false;
  }

  // UBO buffer + descriptor write (fixed size; created once).
  if (!createHostBuffer(phys_, device_, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(SceneUbo),
                        uboBuf_, err))
    return false;
  VkDescriptorBufferInfo dbi{uboBuf_.buffer, 0, sizeof(SceneUbo)};
  VkWriteDescriptorSet write{};
  write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet = descSet_;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
  write.pBufferInfo = &dbi;
  vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);

  // Long-lived submit fence: created once, reset + reused every submit (render/readback are
  // submit-and-wait, so a single fence is hazard-free — was created/destroyed per submit).
  VkFenceCreateInfo fenceCi{};
  fenceCi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if (vkCreateFence(device_, &fenceCi, nullptr, &fence_) != VK_SUCCESS) {
    err = "vkCreateFence failed";
    return false;
  }
  return true;
}

bool WorkshopRendererImpl::initSurfaceSlots(std::string& err) {
  for (auto& frame : surfaceFrames_) {
    if (!createHostBuffer(phys_, device_, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, sizeof(SceneUbo),
                          frame.uniform, err)) return false;
    VkDescriptorSetAllocateInfo set{};
    set.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    set.descriptorPool = descPool_;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &setLayout_;
    if (vkAllocateDescriptorSets(device_, &set, &frame.descriptor) != VK_SUCCESS) {
      err = "surface uniform descriptor allocation failed";
      return false;
    }
    VkDescriptorBufferInfo buffer{frame.uniform.buffer, 0, sizeof(SceneUbo)};
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = frame.descriptor;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &buffer;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    VkCommandBufferAllocateInfo command{};
    command.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    command.commandPool = cmdPool_;
    command.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    command.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(device_, &command, &frame.command) != VK_SUCCESS) {
      err = "surface frame command allocation failed";
      return false;
    }
    VkFenceCreateInfo fence{};
    fence.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    if (vkCreateFence(device_, &fence, nullptr, &frame.fence) != VK_SUCCESS) {
      err = "surface frame fence creation failed";
      return false;
    }
  }
  return true;
}

bool WorkshopRendererImpl::waitSurfaceFrames(std::string& err) {
  for (auto& frame : surfaceFrames_) if (frame.submitted) {
    VkResult result = vkGetFenceStatus(device_, frame.fence);
    if (result == VK_NOT_READY) {
      ++surfaceStats_.slotWaits;
      result = vkWaitForFences(device_, 1, &frame.fence, VK_TRUE, UINT64_MAX);
    }
    if (result != VK_SUCCESS) {
      err = "surface frame completion failed (VkResult " + std::to_string(result) + ")";
      return false;
    }
    frame.submitted = false;
  }
  return true;
}

bool WorkshopRendererImpl::uploadSurfaceScene(std::shared_ptr<const SurfaceScene> scene,
                                               std::string& err) {
  if (!scene) { err = "surface render needs an immutable scene owner"; return false; }
  if (scene->vertices.size() > UINT32_MAX || scene->indices.size() > UINT32_MAX ||
      scene->draws.size() > UINT32_MAX) {
    err = "surface geometry exceeds the indexed draw range";
    return false;
  }
  for (const auto& vertex : scene->vertices) {
    for (int a = 0; a < 3; ++a)
      if (!std::isfinite(vertex.position[a]) || !std::isfinite(vertex.normal[a]) ||
          !std::isfinite(vertex.color[a])) {
        err = "surface vertex contains a non-finite coordinate";
        return false;
      }
  }
  for (auto index : scene->indices) if (index >= scene->vertices.size()) {
    err = "surface index lies outside the immutable vertex array";
    return false;
  }
  for (const auto& draw : scene->draws) {
    if (draw.indexCount % 3 != 0 ||
        static_cast<std::uint64_t>(draw.firstIndex) + draw.indexCount > scene->indices.size()) {
      err = "surface draw lies outside the immutable index array";
      return false;
    }
    for (auto value : draw.rgba) if (!std::isfinite(value) || value < 0 || value > 1) {
      err = "surface tint must be finite and within zero to one";
      return false;
    }
    for (auto value : draw.center) if (!std::isfinite(value)) {
      err = "surface draw center must be finite";
      return false;
    }
  }
  if (!std::isfinite(scene->ambient) ||
      std::any_of(scene->clearColor.begin(), scene->clearColor.end(),
                    [](float value) { return !std::isfinite(value); })) {
    err = "surface scene background and lighting must be finite";
    return false;
  }
  // Only scene replacement waits all geometry readers; camera changes never enter this path.
  if (!waitSurfaceFrames(err)) return false;
  surfaceScene_.reset();
  surfaceUploadPending_ = false;
  surfaceStagingFence_ = VK_NULL_HANDLE;
  surfaceStaging_.destroy(device_);
  surfaceVertices_.destroy(device_);
  surfaceIndices_.destroy(device_);
  surfaceInstances_.destroy(device_);
  surfaceVertexBytes_ = scene->vertices.size() * sizeof(SurfaceVertex);
  surfaceIndexBytes_ = scene->indices.size() * sizeof(std::uint32_t);
  surfaceInstanceBytes_ = scene->draws.size() * kInstanceFloats * sizeof(float);
  const VkDeviceSize total = surfaceVertexBytes_ + surfaceIndexBytes_ + surfaceInstanceBytes_;
  if ((surfaceVertexBytes_ && !createDeviceBuffer(phys_, device_, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
      surfaceVertexBytes_, surfaceVertices_, err)) ||
      (surfaceIndexBytes_ && !createDeviceBuffer(phys_, device_, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
      surfaceIndexBytes_, surfaceIndices_, err)) ||
      (surfaceInstanceBytes_ && !createDeviceBuffer(phys_, device_, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
      surfaceInstanceBytes_, surfaceInstances_, err))) return false;
  if (total) {
    if (!createHostBuffer(phys_, device_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, total,
                          surfaceStaging_, err)) return false;
    auto* destination = static_cast<unsigned char*>(surfaceStaging_.mapped);
    if (surfaceVertexBytes_) std::memcpy(destination, scene->vertices.data(), surfaceVertexBytes_);
    if (surfaceIndexBytes_)
      std::memcpy(destination + surfaceVertexBytes_, scene->indices.data(), surfaceIndexBytes_);
    auto* instances = reinterpret_cast<float*>(destination + surfaceVertexBytes_ + surfaceIndexBytes_);
    for (std::size_t i = 0; i < scene->draws.size(); ++i) {
      auto* instance = instances + i * kInstanceFloats;
      std::fill(instance, instance + kInstanceFloats, 0.0f);
      instance[0] = instance[5] = instance[10] = instance[15] = 1.0f;
      std::copy(scene->draws[i].rgba.begin(), scene->draws[i].rgba.end(), instance + 16);
    }
  }
  surfaceScene_ = std::move(scene);
  surfaceUploadPending_ = total > 0;
  ++surfaceStats_.geometryUploads;
  surfaceStats_.geometryBytesUploaded += total;
  return true;
}

// ---- targets -----------------------------------------------------------------------------------

void WorkshopRendererImpl::destroyTargets() {
  if (texId_ != VK_NULL_HANDLE) {
    ImGui_ImplVulkan_RemoveTexture(texId_);  // backend alive (field_texture teardown ordering)
    texId_ = VK_NULL_HANDLE;
  }
  if (framebuffer_ != VK_NULL_HANDLE) { vkDestroyFramebuffer(device_, framebuffer_, nullptr); framebuffer_ = VK_NULL_HANDLE; }
  if (colorView_ != VK_NULL_HANDLE) { vkDestroyImageView(device_, colorView_, nullptr); colorView_ = VK_NULL_HANDLE; }
  if (colorImage_ != VK_NULL_HANDLE) { vkDestroyImage(device_, colorImage_, nullptr); colorImage_ = VK_NULL_HANDLE; }
  if (colorMemory_ != VK_NULL_HANDLE) { vkFreeMemory(device_, colorMemory_, nullptr); colorMemory_ = VK_NULL_HANDLE; }
  if (depthView_ != VK_NULL_HANDLE) { vkDestroyImageView(device_, depthView_, nullptr); depthView_ = VK_NULL_HANDLE; }
  if (depthImage_ != VK_NULL_HANDLE) { vkDestroyImage(device_, depthImage_, nullptr); depthImage_ = VK_NULL_HANDLE; }
  if (depthMemory_ != VK_NULL_HANDLE) { vkFreeMemory(device_, depthMemory_, nullptr); depthMemory_ = VK_NULL_HANDLE; }
  w_ = h_ = 0;
  rendered_ = false;
}

bool WorkshopRendererImpl::resize(int width, int height, std::string& err) {
  if (width <= 0 || height <= 0) {
    err = "resize: non-positive size";
    return false;
  }
  if (width == w_ && height == h_ && framebuffer_ != VK_NULL_HANDLE) return true;
  vkDeviceWaitIdle(device_);  // targets may be referenced by an in-flight ImGui frame
  destroyTargets();

  auto makeImage = [&](VkFormat format, VkImageUsageFlags usage, VkImageAspectFlags aspect,
                       VkImage& image, VkDeviceMemory& memory, VkImageView& view) -> bool {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = format;
    ici.extent = {static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1};
    ici.mipLevels = 1;
    ici.arrayLayers = 1;
    ici.samples = VK_SAMPLE_COUNT_1_BIT;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(device_, &ici, nullptr, &image) != VK_SUCCESS) return false;
    VkMemoryRequirements mr{};
    vkGetImageMemoryRequirements(device_, image, &mr);
    VkMemoryAllocateInfo mai{};
    mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mai.allocationSize = mr.size;
    mai.memoryTypeIndex =
        findMemoryType(phys_, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (mai.memoryTypeIndex == UINT32_MAX ||
        vkAllocateMemory(device_, &mai, nullptr, &memory) != VK_SUCCESS)
      return false;
    if (vkBindImageMemory(device_, image, memory, 0) != VK_SUCCESS) return false;
    VkImageViewCreateInfo vci{};
    vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vci.image = image;
    vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vci.format = format;
    vci.subresourceRange = {aspect, 0, 1, 0, 1};
    return vkCreateImageView(device_, &vci, nullptr, &view) == VK_SUCCESS;
  };

  if (!makeImage(kColorFormat,
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                 VK_IMAGE_ASPECT_COLOR_BIT, colorImage_, colorMemory_, colorView_)) {
    err = "offscreen color target creation failed";
    destroyTargets();
    return false;
  }
  if (!makeImage(kDepthFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                 VK_IMAGE_ASPECT_DEPTH_BIT, depthImage_, depthMemory_, depthView_)) {
    err = "offscreen depth target creation failed";
    destroyTargets();
    return false;
  }

  const VkImageView views[2] = {colorView_, depthView_};
  VkFramebufferCreateInfo fci{};
  fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
  fci.renderPass = renderPass_;
  fci.attachmentCount = 2;
  fci.pAttachments = views;
  fci.width = static_cast<uint32_t>(width);
  fci.height = static_cast<uint32_t>(height);
  fci.layers = 1;
  if (vkCreateFramebuffer(device_, &fci, nullptr, &framebuffer_) != VK_SUCCESS) {
    err = "vkCreateFramebuffer failed";
    destroyTargets();
    return false;
  }

  if (imgui_) {
    texId_ = ImGui_ImplVulkan_AddTexture(sampler_, colorView_,
                                         VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (texId_ == VK_NULL_HANDLE) {
      err = "ImGui_ImplVulkan_AddTexture failed";
      destroyTargets();
      return false;
    }
  }
  w_ = width;
  h_ = height;
  return true;
}

// ---- render ------------------------------------------------------------------------------------

bool WorkshopRendererImpl::submitAndWait(VkCommandBuffer cb, std::string& err) {
  vkResetFences(device_, 1, &fence_);  // reuse the long-lived fence (unsignaled after the wait)
  VkSubmitInfo si{};
  si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  si.commandBufferCount = 1;
  si.pCommandBuffers = &cb;
  VkResult vr = vkQueueSubmit(queue_, 1, &si, fence_);
  if (vr == VK_SUCCESS) vr = vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
  if (vr != VK_SUCCESS) {
    err = "queue submit/fence wait failed (VkResult " + std::to_string(static_cast<int>(vr)) + ")";
    return false;
  }
  return true;
}

namespace {

/// Bench plane + grid chrome — the workshop_renderer.hpp contract pins them as RENDERER-OWNED
/// (never in the DisplayList; the dump surface excludes them). The Gate N8 review caught the
/// V1→U1b handoff dropping them; restored here [F]. Web reference (WorkshopScene.tsx): 2×1 m
/// bench plane at y=0, --panel #111823, roughness 0.85; drei Grid at y=0.001, cellSize 0.05
/// (#1a222c, thickness 0.5) / section 0.5 (#2a3644, thickness 1). Native mirror: thin Lambert
/// boxes (the pipeline has no line primitive) — bench top face AT y=0, grid lines as 2 mm
/// ribbons (sections 4 mm) whose tops sit ≈y=0.0014 (the web's 0.001 layer intent). Built
/// once, function-local static ⇒ deterministic (the BMP double-run gate still holds).
const cryo::app::workshop::DisplayList& benchChrome() {
  using cryo::app::workshop::DisplayList;
  using cryo::app::workshop::DrawItem;
  using cryo::app::workshop::PrimitiveSpec;
  static const DisplayList kChrome = [] {
    DisplayList out;
    const auto boxItem = [](double w, double h, double d, double x, double y, double z,
                            uint32_t rgb, int sub) {
      PrimitiveSpec spec;
      spec.geom = PrimitiveSpec::Geom::Box;
      spec.p0 = w;
      spec.p1 = h;
      spec.p2 = d;
      DrawItem item;
      item.kind = DrawItem::Kind::PartPrimitive;  // kind unused by the renderer path
      item.id = "__bench";
      item.sub = sub;
      item.mesh = cryo::app::workshop::tessellate(spec);
      item.transform.setPosition(x, y, z);
      item.rgba = {static_cast<double>((rgb >> 16) & 0xffu) / 255.0,
                   static_cast<double>((rgb >> 8) & 0xffu) / 255.0,
                   static_cast<double>(rgb & 0xffu) / 255.0, 1.0};
      return item;
    };
    int sub = 0;
    // Bench slab: top face exactly at y = 0 (parts sit on it).
    out.items.push_back(boxItem(2.0, 0.012, 1.0, 0, -0.006, 0, 0x111823, sub++));
    // Grid ribbons at the web's 0.001 grid layer; sections every 0.5 m (every 10th cell).
    for (int i = 0; i <= 40; i++) {
      const bool section = (i % 10) == 0;
      out.items.push_back(boxItem(section ? 0.004 : 0.002, 0.0008, 1.0, -1.0 + i * 0.05,
                                  0.001, 0, section ? 0x2a3644 : 0x1a222c, sub++));
    }
    for (int j = 0; j <= 20; j++) {
      const bool section = (j % 10) == 0;
      out.items.push_back(boxItem(2.0, 0.0008, section ? 0.004 : 0.002, 0, 0.001,
                                  -0.5 + j * 0.05, section ? 0x2a3644 : 0x1a222c, sub++));
    }
    return out;
  }();
  return kChrome;
}

// One item's sub-draw into the concatenated vertex/index/instance buffers.
struct SubDraw {
  uint32_t indexCount{0};
  uint32_t firstIndex{0};
  int32_t vertexOffset{0};
};

// Flattened, upload-ready geometry for a DisplayList (or a cached prefix of one).
struct FlatGeometry {
  std::vector<float> vertices;
  std::vector<uint32_t> indices;
  std::vector<float> instances;
  std::vector<SubDraw> draws;
};

// Append one DisplayList's items to the concatenated geometry arrays, preserving the exact
// push order/values of the original per-item build (offsets are relative to the current array
// sizes, so this composes: cached chrome prefix + the per-frame list). A single up-front
// reserve per array replaces the old per-item reserve (which reallocated O(n^2)).
void appendList(const cryo::app::workshop::DisplayList& src, std::vector<float>& vertices,
                std::vector<uint32_t>& indices, std::vector<float>& instances,
                std::vector<SubDraw>& draws) {
  std::size_t addVerts = 0;
  std::size_t addIndices = 0;
  std::size_t addItems = 0;
  for (const auto& item : src.items) {
    const auto& mesh = item.mesh;
    const std::size_t nVerts = mesh.positions.size() / 3;
    if (nVerts == 0 || mesh.indices.empty() || mesh.normals.size() != mesh.positions.size())
      continue;
    addVerts += nVerts;
    addIndices += mesh.indices.size();
    ++addItems;
  }
  vertices.reserve(vertices.size() + addVerts * kVertexFloats);
  indices.reserve(indices.size() + addIndices);
  instances.reserve(instances.size() + addItems * kInstanceFloats);
  draws.reserve(draws.size() + addItems);

  for (const auto& item : src.items) {
    const auto& mesh = item.mesh;
    const std::size_t nVerts = mesh.positions.size() / 3;
    if (nVerts == 0 || mesh.indices.empty() || mesh.normals.size() != mesh.positions.size())
      continue;  // skip degenerate items (never expected from buildSceneList)
    SubDraw d;
    d.indexCount = static_cast<uint32_t>(mesh.indices.size());
    d.firstIndex = static_cast<uint32_t>(indices.size());
    d.vertexOffset = static_cast<int32_t>(vertices.size() / kVertexFloats);
    // firstInstance for this item's sub-draw = draws.size() (one instance record per item).
    draws.push_back(d);

    for (std::size_t v = 0; v < nVerts; ++v) {
      vertices.push_back(mesh.positions[v * 3 + 0]);
      vertices.push_back(mesh.positions[v * 3 + 1]);
      vertices.push_back(mesh.positions[v * 3 + 2]);
      vertices.push_back(mesh.normals[v * 3 + 0]);
      vertices.push_back(mesh.normals[v * 3 + 1]);
      vertices.push_back(mesh.normals[v * 3 + 2]);
      // Per-vertex color: MeshBuffers.colors when present (tube temperature gradients —
      // the scene.hpp contract), else white; the shader multiplies vertexColor × instanceRGBA.
      if (mesh.colors.size() == mesh.positions.size()) {
        vertices.push_back(mesh.colors[v * 3 + 0]);
        vertices.push_back(mesh.colors[v * 3 + 1]);
        vertices.push_back(mesh.colors[v * 3 + 2]);
      } else {
        vertices.push_back(1.0f);
        vertices.push_back(1.0f);
        vertices.push_back(1.0f);
      }
    }
    indices.insert(indices.end(), mesh.indices.begin(), mesh.indices.end());

    // f32 boundary: doubles → floats HERE and nowhere upstream (vec_math doctrine).
    const std::array<float, 16> m = cryo::app::toFloat(item.transform);
    instances.insert(instances.end(), m.begin(), m.end());
    for (int c = 0; c < 4; ++c)
      instances.push_back(static_cast<float>(item.rgba[static_cast<std::size_t>(c)]));
  }
}

// The bench plane/grid chrome flattened ONCE (was re-flattened + re-uploaded every frame).
// Function-local static ⇒ deterministic, built on first render (the double-run byte gate holds).
const FlatGeometry& chromeGeometry() {
  static const FlatGeometry kChrome = [] {
    FlatGeometry g;
    appendList(benchChrome(), g.vertices, g.indices, g.instances, g.draws);
    return g;
  }();
  return kChrome;
}

}  // namespace

bool WorkshopRendererImpl::render(const DisplayList& list, const WorkshopCamera& camera,
                                  std::string& err) {
  if (w_ <= 0 || h_ <= 0 || framebuffer_ == VK_NULL_HANDLE) {
    err = "render: no offscreen target (call resize first)";
    return false;
  }

  // ---- CPU-side geometry build: cached static chrome prefix + the per-frame list -------------
  // Draw order (the determinism seam) is unchanged: bench chrome first, then the DisplayList.
  // Chrome geometry is flattened once (chromeGeometry) instead of re-tessellated every frame.
  const FlatGeometry& chrome = chromeGeometry();
  std::vector<float> vertices = chrome.vertices;
  std::vector<uint32_t> indices = chrome.indices;
  std::vector<float> instances = chrome.instances;
  std::vector<SubDraw> draws = chrome.draws;
  appendList(list, vertices, indices, instances, draws);

  // ---- UBO: viewProj (depth-fixup × three.js proj × view), light, ambient --------------------
  const Mat4 view = cryo::app::cameraViewMatrix(camera.position, camera.target);
  const Mat4 proj = cryo::app::perspectiveProjection(
      cryo::app::workshop::kCameraFovDeg, static_cast<double>(w_) / static_cast<double>(h_),
      cryo::app::workshop::kCameraNear, cryo::app::workshop::kCameraFar);
  // Vulkan depth fixup: z' = 0.5 z + 0.5 w maps WebGL [-1,1] clip depth to [0,1]. The Y flip
  // is handled by the negative-viewport-height below (recorded clip-space decision).
  Mat4 fix;
  fix.elements = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.5, 0, 0, 0, 0.5, 1};
  Mat4 viewProj;
  viewProj.multiplyMatrices(proj, view);
  viewProj.premultiply(fix);

  SceneUbo ubo{};
  const std::array<float, 16> vp = cryo::app::toFloat(viewProj);
  std::memcpy(ubo.viewProj, vp.data(), sizeof(ubo.viewProj));
  // Key light: position [2.5, 4, 1.5] aimed at the origin ⇒ direction = −position, normalized.
  Vec3 lightDir(-2.5, -4.0, -1.5);
  lightDir.normalize();
  ubo.lightDir[0] = static_cast<float>(lightDir.x);
  ubo.lightDir[1] = static_cast<float>(lightDir.y);
  ubo.lightDir[2] = static_cast<float>(lightDir.z);
  ubo.lightDir[3] = 0.0f;
  ubo.params[0] = kAmbient;
  std::memcpy(uboBuf_.mapped, &ubo, sizeof(ubo));

  // ---- (re)build geometry buffers (grow-only; safe to rewrite — every frame is fence-waited) --
  auto ensureBuffer = [&](HostBuffer& buf, VkBufferUsageFlags usage, const void* data,
                          std::size_t bytes) -> bool {
    if (bytes == 0) return true;
    if (buf.buffer == VK_NULL_HANDLE || buf.size < bytes) {
      if (!createHostBuffer(phys_, device_, usage, bytes, buf, err)) return false;
    }
    std::memcpy(buf.mapped, data, bytes);
    return true;
  };
  if (!draws.empty()) {
    if (!ensureBuffer(vertexBuf_, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, vertices.data(),
                      vertices.size() * sizeof(float)))
      return false;
    if (!ensureBuffer(indexBuf_, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, indices.data(),
                      indices.size() * sizeof(uint32_t)))
      return false;
    if (!ensureBuffer(instanceBuf_, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, instances.data(),
                      instances.size() * sizeof(float)))
      return false;
  }

  // ---- record + submit + fence-wait one frame -------------------------------------------------
  VkCommandBufferAllocateInfo cbai{};
  cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cbai.commandPool = cmdPool_;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = 1;
  VkCommandBuffer cb = VK_NULL_HANDLE;
  if (vkAllocateCommandBuffers(device_, &cbai, &cb) != VK_SUCCESS) {
    err = "vkAllocateCommandBuffers failed";
    return false;
  }
  VkCommandBufferBeginInfo cbbi{};
  cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cb, &cbbi);

  VkClearValue clears[2]{};
  clears[0].color = {{kClearR, kClearG, kClearB, 1.0f}};
  clears[1].depthStencil = {1.0f, 0};
  VkRenderPassBeginInfo rpbi{};
  rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rpbi.renderPass = renderPass_;
  rpbi.framebuffer = framebuffer_;
  rpbi.renderArea = {{0, 0}, {static_cast<uint32_t>(w_), static_cast<uint32_t>(h_)}};
  rpbi.clearValueCount = 2;
  rpbi.pClearValues = clears;
  vkCmdBeginRenderPass(cb, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

  // Negative-viewport-height Y flip (core 1.1+): NDC +Y lands at framebuffer row 0 (top).
  VkViewport viewport{};
  viewport.x = 0.0f;
  viewport.y = static_cast<float>(h_);
  viewport.width = static_cast<float>(w_);
  viewport.height = -static_cast<float>(h_);
  viewport.minDepth = 0.0f;
  viewport.maxDepth = 1.0f;
  vkCmdSetViewport(cb, 0, 1, &viewport);
  VkRect2D scissor{{0, 0}, {static_cast<uint32_t>(w_), static_cast<uint32_t>(h_)}};
  vkCmdSetScissor(cb, 0, 1, &scissor);

  if (!draws.empty()) {
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &descSet_,
                            0, nullptr);
    const VkBuffer vbs[2] = {vertexBuf_.buffer, instanceBuf_.buffer};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(cb, 0, 2, vbs, offsets);
    vkCmdBindIndexBuffer(cb, indexBuf_.buffer, 0, VK_INDEX_TYPE_UINT32);
    for (std::size_t i = 0; i < draws.size(); ++i) {
      const SubDraw& d = draws[i];
      vkCmdDrawIndexed(cb, d.indexCount, 1, d.firstIndex, d.vertexOffset,
                       static_cast<uint32_t>(i));
    }
  }
  vkCmdEndRenderPass(cb);

  // Color → SHADER_READ_ONLY for the ImGui main pass (field_texture barrier idiom).
  VkImageMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  barrier.image = colorImage_;
  barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                       VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
                       &barrier);

  vkEndCommandBuffer(cb);
  const bool ok = submitAndWait(cb, err);
  vkFreeCommandBuffers(device_, cmdPool_, 1, &cb);
  if (ok) rendered_ = true;
  return ok;
}

// Persistent native Plate Lab path. The target shares the app's graphics queue: a fragment-read
// dependency orders prior ImGui samples before replacement, and the final barrier makes this
// submission visible to the ImGui pass queued after it. Only slot reuse can wait on the CPU.
bool WorkshopRendererImpl::renderSurfaceScene(std::shared_ptr<const SurfaceScene> scene,
    const OrbitCamera& camera, std::string& err) {
  err.clear();
  if (!scene || !framebuffer_ || w_ <= 0 || h_ <= 0) {
    err = "surface render needs a scene and a resized target";
    return false;
  }
  for (auto component : camera.vp) if (!std::isfinite(component) ||
      std::abs(component) > std::numeric_limits<float>::max()) {
    err = "surface camera projection contains a non-finite component";
    return false;
  }
  if (std::any_of(camera.view.begin(), camera.view.end(), [](double value) { return !std::isfinite(value); }) ||
      std::any_of(camera.light.begin(), camera.light.end(), [](double value) {
        return !std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max();
      })) {
    err = "surface camera view and light must be finite";
    return false;
  }
  if (scene != surfaceScene_ && !uploadSurfaceScene(scene, err)) return false;
  auto& frame = surfaceFrames_[nextSurfaceFrame_];
  if (frame.submitted) {
    VkResult completion = vkGetFenceStatus(device_, frame.fence);
    if (completion == VK_NOT_READY) {
      ++surfaceStats_.slotWaits;
      completion = vkWaitForFences(device_, 1, &frame.fence, VK_TRUE, UINT64_MAX);
    }
    if (completion != VK_SUCCESS) {
      err = "surface frame slot wait failed (VkResult " + std::to_string(completion) + ")";
      return false;
    }
    frame.submitted = false;
  }
  if (!surfaceUploadPending_ && surfaceStagingFence_ != VK_NULL_HANDLE &&
      vkGetFenceStatus(device_, surfaceStagingFence_) == VK_SUCCESS) {
    surfaceStaging_.destroy(device_);
    surfaceStagingFence_ = VK_NULL_HANDLE;
  }

  SceneUbo ubo{};
  // OrbitCamera is row-major OpenGL clip space. GLSL consumes column-major matrices; fold
  // Vulkan's zero-to-one depth correction into row two, keeping the shared projection intact.
  for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) {
    const double value = r == 2 ? 0.5 * camera.vp[8 + c] + 0.5 * camera.vp[12 + c]
                                : camera.vp[r * 4 + c];
    ubo.viewProj[c * 4 + r] = static_cast<float>(value);
  }
  for (int a = 0; a < 3; ++a) ubo.lightDir[a] = static_cast<float>(-camera.light[a]);
  ubo.params[0] = std::clamp(scene->ambient, 0.0f, 1.0f);
  std::memcpy(frame.uniform.mapped, &ubo, sizeof(ubo));
  surfaceStats_.uniformBytesUploaded += sizeof(ubo);

  if (vkResetCommandBuffer(frame.command, 0) != VK_SUCCESS) {
    err = "surface command reset failed";
    return false;
  }
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(frame.command, &begin) != VK_SUCCESS) {
    err = "surface command begin failed";
    return false;
  }
  const VkCommandBuffer command = frame.command;
  if (surfaceUploadPending_) {
    VkDeviceSize sourceOffset = 0;
    const auto copy = [&](const HostBuffer& destination, VkDeviceSize bytes) {
      if (bytes) {
        VkBufferCopy region{sourceOffset, 0, bytes};
        vkCmdCopyBuffer(command, surfaceStaging_.buffer, destination.buffer, 1, &region);
      }
      sourceOffset += bytes;
    };
    copy(surfaceVertices_, surfaceVertexBytes_);
    copy(surfaceIndices_, surfaceIndexBytes_);
    copy(surfaceInstances_, surfaceInstanceBytes_);
    VkMemoryBarrier geometry{};
    geometry.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    geometry.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    geometry.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                          0, 1, &geometry, 0, nullptr, 0, nullptr);
  }

  VkImageMemoryBarrier target{};
  target.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  target.srcQueueFamilyIndex = target.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  target.image = colorImage_;
  target.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  target.oldLayout = rendered_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
  target.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  target.srcAccessMask = rendered_ ? VK_ACCESS_SHADER_READ_BIT : 0;
  target.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  vkCmdPipelineBarrier(command, rendered_ ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                           : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
      VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &target);

  VkImageMemoryBarrier depth{};
  depth.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  depth.srcQueueFamilyIndex = depth.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  depth.image = depthImage_;
  depth.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  depth.oldLayout = rendered_ ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
                              : VK_IMAGE_LAYOUT_UNDEFINED;
  depth.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  depth.srcAccessMask = rendered_ ? VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT : 0;
  depth.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  const VkPipelineStageFlags depthStages = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  vkCmdPipelineBarrier(command, rendered_ ? depthStages : VkPipelineStageFlags{VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT},
      depthStages, 0, 0, nullptr, 0, nullptr, 1, &depth);

  VkClearValue clears[2]{};
  std::copy(scene->clearColor.begin(), scene->clearColor.end(), clears[0].color.float32);
  clears[1].depthStencil = {1.0f, 0};
  VkRenderPassBeginInfo render{};
  render.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  // Compatible with the existing framebuffer/pipelines, but initial layouts now name the
  // explicit transitions above instead of discarding an in-flight sampled image implicitly.
  render.renderPass = surfaceRenderPass_;
  render.framebuffer = framebuffer_;
  render.renderArea = {{0, 0}, {static_cast<std::uint32_t>(w_), static_cast<std::uint32_t>(h_)}};
  render.clearValueCount = 2;
  render.pClearValues = clears;
  vkCmdBeginRenderPass(command, &render, VK_SUBPASS_CONTENTS_INLINE);
  const VkViewport viewport{0, static_cast<float>(h_), static_cast<float>(w_),
                             -static_cast<float>(h_), 0, 1};
  vkCmdSetViewport(command, 0, 1, &viewport);
  const VkRect2D scissor{{0, 0}, {static_cast<std::uint32_t>(w_), static_cast<std::uint32_t>(h_)}};
  vkCmdSetScissor(command, 0, 1, &scissor);
  if (!scene->draws.empty() && !scene->indices.empty()) {
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1,
                              &frame.descriptor, 0, nullptr);
    const VkBuffer vertices[2] = {surfaceVertices_.buffer, surfaceInstances_.buffer};
    const VkDeviceSize offsets[2] = {0, 0};
    vkCmdBindVertexBuffers(command, 0, 2, vertices, offsets);
    vkCmdBindIndexBuffer(command, surfaceIndices_.buffer, 0, VK_INDEX_TYPE_UINT32);
    const auto draw = [&](std::size_t index) {
      const auto& batch = scene->draws[index];
      if (batch.indexCount)
        vkCmdDrawIndexed(command, batch.indexCount, 1, batch.firstIndex, 0,
                           static_cast<std::uint32_t>(index));
    };
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    surfaceTransparentOrder_.clear();
    for (std::size_t index = 0; index < scene->draws.size(); ++index) {
      const auto& batch = scene->draws[index];
      if (batch.translucent || batch.rgba[3] < 1)
        surfaceTransparentOrder_.push_back(static_cast<std::uint32_t>(index));
      else draw(index);
    }
    const auto viewDepth = [&](std::uint32_t index) {
      const auto& center = scene->draws[index].center;
      return camera.view[8] * center[0] + camera.view[9] * center[1] +
             camera.view[10] * center[2] + camera.view[11];
    };
    std::sort(surfaceTransparentOrder_.begin(), surfaceTransparentOrder_.end(),
        [&](std::uint32_t a, std::uint32_t b) {
          const double da = viewDepth(a), db = viewDepth(b);
          return da == db ? a < b : da < db;
        });
    if (!surfaceTransparentOrder_.empty()) {
      for (auto index : surfaceTransparentOrder_) {
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, translucentBackPipeline_);
        draw(index);
        vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_GRAPHICS, translucentFrontPipeline_);
        draw(index);
      }
    }
  }
  vkCmdEndRenderPass(command);
  target.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  target.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  target.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  target.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
      VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &target);
  if (vkEndCommandBuffer(command) != VK_SUCCESS ||
      vkResetFences(device_, 1, &frame.fence) != VK_SUCCESS) {
    err = "surface command finalization failed";
    return false;
  }
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &command;
  const VkResult result = vkQueueSubmit(queue_, 1, &submit, frame.fence);
  if (result != VK_SUCCESS) {
    err = "surface queue submission failed (VkResult " + std::to_string(result) + ")";
    return false;
  }
  frame.submitted = true;
  if (surfaceUploadPending_) surfaceStagingFence_ = frame.fence;
  surfaceUploadPending_ = false;
  rendered_ = true;
  ++surfaceStats_.renderSubmissions;
  nextSurfaceFrame_ = (nextSurfaceFrame_ + 1) % kSurfaceFrames;
  return true;
}

// ---- readback ----------------------------------------------------------------------------------

bool WorkshopRendererImpl::readback(std::vector<std::array<uint8_t, 4>>& rgba, int& width,
                                    int& height, std::string& err) {
  if (!rendered_) {
    err = "readback: nothing rendered yet";
    return false;
  }
  const std::size_t pixels = static_cast<std::size_t>(w_) * static_cast<std::size_t>(h_);
  const VkDeviceSize bytes = static_cast<VkDeviceSize>(pixels) * 4;
  HostBuffer staging;
  if (!createHostBuffer(phys_, device_, VK_BUFFER_USAGE_TRANSFER_DST_BIT, bytes, staging, err))
    return false;

  VkCommandBufferAllocateInfo cbai{};
  cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  cbai.commandPool = cmdPool_;
  cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  cbai.commandBufferCount = 1;
  VkCommandBuffer cb = VK_NULL_HANDLE;
  if (vkAllocateCommandBuffers(device_, &cbai, &cb) != VK_SUCCESS) {
    err = "vkAllocateCommandBuffers failed";
    staging.destroy(device_);
    return false;
  }
  VkCommandBufferBeginInfo cbbi{};
  cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(cb, &cbbi);

  auto imageBarrier = [&](VkImageLayout oldL, VkImageLayout newL, VkAccessFlags srcA,
                          VkAccessFlags dstA, VkPipelineStageFlags srcS,
                          VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = colorImage_;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    vkCmdPipelineBarrier(cb, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
  };
  // SHADER_READ_ONLY → TRANSFER_SRC, copy (the exact inverse of FieldTexture's upload), back.
  imageBarrier(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT,
               VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
  VkBufferImageCopy region{};
  region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  region.imageExtent = {static_cast<uint32_t>(w_), static_cast<uint32_t>(h_), 1};
  vkCmdCopyImageToBuffer(cb, colorImage_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.buffer, 1,
                         &region);
  imageBarrier(VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
               VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

  vkEndCommandBuffer(cb);
  const bool ok = submitAndWait(cb, err);
  vkFreeCommandBuffers(device_, cmdPool_, 1, &cb);
  if (!ok) {
    staging.destroy(device_);
    return false;
  }

  // Framebuffer row 0 is the visual TOP (the negative viewport put NDC +Y there), so the tight
  // copy is already the contract's top-down row order (writeBmp flips to BMP bottom-up itself).
  rgba.resize(pixels);
  std::memcpy(rgba.data(), staging.mapped, static_cast<std::size_t>(bytes));
  staging.destroy(device_);
  width = w_;
  height = h_;
  ++surfaceStats_.readbacks;
  return true;
}

}  // namespace

// ---- contract factories --------------------------------------------------------------------

std::unique_ptr<WorkshopRenderer> WorkshopRenderer::create(GpuWindow& gpu, std::string& err) {
  err.clear();
  return WorkshopRendererImpl::makeShared(gpu, err);
}

std::unique_ptr<WorkshopRenderer> WorkshopRenderer::createSurfaceless(std::string& err) {
  err.clear();
  return WorkshopRendererImpl::makeSurfaceless(err);
}

// ---- --ws-smoke (gpu::workshop_renderer): determinism tripwire -------------------------------

namespace {

// Hand-rolled 12-triangle axis-aligned box (V1 must not depend on workshop/primitives.cpp
// tessellators — another lane owns them). 24 vertices (4 per face, flat per-face normals).
cryo::app::workshop::MeshBuffers smokeBoxMesh(float hx, float hy, float hz) {
  cryo::app::workshop::MeshBuffers m;
  const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  // Per face: 4 corners in a consistent CCW-from-outside order.
  const float c[6][4][3] = {
      {{1, -1, -1}, {1, 1, -1}, {1, 1, 1}, {1, -1, 1}},      // +X
      {{-1, -1, 1}, {-1, 1, 1}, {-1, 1, -1}, {-1, -1, -1}},  // -X
      {{-1, 1, -1}, {-1, 1, 1}, {1, 1, 1}, {1, 1, -1}},      // +Y
      {{-1, -1, 1}, {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}},  // -Y
      {{-1, -1, 1}, {1, -1, 1}, {1, 1, 1}, {-1, 1, 1}},      // +Z
      {{1, -1, -1}, {-1, -1, -1}, {-1, 1, -1}, {1, 1, -1}},  // -Z
  };
  for (int f = 0; f < 6; ++f) {
    const uint32_t base = static_cast<uint32_t>(m.positions.size() / 3);
    for (int v = 0; v < 4; ++v) {
      m.positions.push_back(c[f][v][0] * hx);
      m.positions.push_back(c[f][v][1] * hy);
      m.positions.push_back(c[f][v][2] * hz);
      m.normals.push_back(n[f][0]);
      m.normals.push_back(n[f][1]);
      m.normals.push_back(n[f][2]);
    }
    const uint32_t quad[6] = {0, 1, 2, 0, 2, 3};
    for (uint32_t idx : quad) m.indices.push_back(base + idx);
  }
  return m;
}

}  // namespace

int smokeWorkshopRenderer() {
  using cryo::app::workshop::DrawItem;

  // One 0.2 m box sitting on the bench origin, at the default camera pose.
  DisplayList list;
  DrawItem item;
  item.kind = DrawItem::Kind::PartPrimitive;
  item.id = "smoke-box";
  item.sub = 0;
  item.mesh = smokeBoxMesh(0.1f, 0.1f, 0.1f);
  item.transform.setPosition(0.0, 0.15, 0.0);
  item.rgba = {0.85, 0.55, 0.30, 1.0};
  list.items.push_back(item);
  const WorkshopCamera camera;  // pinned default pose
  const int kW = 320;
  const int kH = 240;

  auto renderOnce = [&](std::vector<std::array<uint8_t, 4>>& px, std::string& err) -> bool {
    // A FRESH surfaceless renderer per run: fresh instance/device/targets (the tripwire is
    // end-to-end — device pick, pipeline build, render, readback must all reproduce).
    std::unique_ptr<WorkshopRenderer> r = WorkshopRenderer::createSurfaceless(err);
    if (!r) return false;
    int w = 0;
    int h = 0;
    return r->resize(kW, kH, err) && r->render(list, camera, err) && r->readback(px, w, h, err) &&
           w == kW && h == kH;
  };

  std::string err;
  std::vector<std::array<uint8_t, 4>> runA;
  {
    // Probe the device first so "no Vulkan device" exits 125 (ctest SKIP) instead of failing.
    std::unique_ptr<WorkshopRenderer> probe = WorkshopRenderer::createSurfaceless(err);
    if (!probe) {
      std::printf("ws-smoke: SKIP — no usable Vulkan device (%s)\n", err.c_str());
      return 125;
    }
  }
  if (!renderOnce(runA, err)) {
    std::fprintf(stderr, "ws-smoke: FAIL — run 1: %s\n", err.c_str());
    return 1;
  }
  std::vector<std::array<uint8_t, 4>> runB;
  if (!renderOnce(runB, err)) {
    std::fprintf(stderr, "ws-smoke: FAIL — run 2: %s\n", err.c_str());
    return 1;
  }

  const bool identical =
      runA.size() == runB.size() &&
      std::memcmp(runA.data(), runB.data(), runA.size() * 4) == 0;
  // Anything not the clear color proves the pipeline actually rasterized the box.
  const std::array<uint8_t, 4> bg = {0x0b, 0x0f, 0x14, 0xff};
  std::size_t shaded = 0;
  for (const auto& p : runA)
    if (p != bg) ++shaded;

  std::printf("ws-smoke: %dx%d, items=%zu, tris=%zu, shaded px=%zu/%zu, runs identical=%d\n", kW,
              kH, list.items.size(), item.mesh.indices.size() / 3, shaded, runA.size(),
              identical ? 1 : 0);
  if (!identical) {
    std::fprintf(stderr, "ws-smoke: FAIL — the two runs are not byte-identical\n");
    return 1;
  }
  if (shaded == 0) {
    std::fprintf(stderr, "ws-smoke: FAIL — nothing rendered (all pixels are the clear color)\n");
    return 1;
  }
  std::printf("ws-smoke: PASS\n");
  return 0;
}

// GPU regression for the persistent geometry lane. Readback is verification-only: the measured
// camera loop asserts that no host pixels or geometry bytes transfer while the camera changes.
int smokeSurfaceRenderer() {
  std::string error;
  auto renderer = WorkshopRenderer::createSurfaceless(error);
  if (!renderer) {
    std::printf("surface-smoke: SKIP - %s\n", error.c_str());
    return 125;
  }
  const auto fail = [&](const char* message) {
    std::fprintf(stderr, "surface-smoke: FAIL - %s (%s)\n", message, error.c_str());
    return 1;
  };
  auto scene = std::make_shared<SurfaceScene>();
  const auto box = smokeBoxMesh(0.025f, 0.018f, 0.006f);
  for (std::size_t vertex = 0; vertex < box.positions.size() / 3; ++vertex) {
    SurfaceVertex value;
    for (int a = 0; a < 3; ++a) {
      value.position[a] = box.positions[vertex * 3 + a];
      value.normal[a] = box.normals[vertex * 3 + a];
    }
    value.color = {0.85f, 0.35f, 0.12f};
    scene->vertices.push_back(value);
  }
  scene->indices = box.indices;
  scene->draws.push_back({0, static_cast<std::uint32_t>(scene->indices.size()), {1, 1, 1, 1}, false, {}});
  // A translucent surface is a separate depth-read/no-write draw, using the same shader pair.
  const auto firstVertex = static_cast<std::uint32_t>(scene->vertices.size());
  scene->vertices.push_back({{-0.024f, -0.019f, 0.01f}, {0, 0, 1}, {0.15f, 0.65f, 0.95f}});
  scene->vertices.push_back({{0.024f, -0.019f, 0.01f}, {0, 0, 1}, {0.15f, 0.65f, 0.95f}});
  scene->vertices.push_back({{0, 0.018f, 0.01f}, {0, 0, 1}, {0.15f, 0.65f, 0.95f}});
  const auto firstIndex = static_cast<std::uint32_t>(scene->indices.size());
  scene->indices.insert(scene->indices.end(), {firstVertex, firstVertex + 1, firstVertex + 2});
  scene->draws.push_back({firstIndex, 3, {1, 1, 1, 0.35f}, true, {0, 0, 0.01}});
  const std::weak_ptr<const SurfaceScene> sceneOwner = scene;
  const int width = 320, height = 240;
  const OrbitNavigation navigation{1, {}, false, true};
  const auto originalCamera = makeOrbitCamera({0, 0, 0}, 0.05, width, height, 35, 33, navigation);
  if (!renderer->resize(width, height, error) ||
      !renderer->renderSurfaceScene(scene, originalCamera, error)) return fail("first surface frame");
  int actualWidth = 0, actualHeight = 0;
  std::vector<std::array<std::uint8_t, 4>> first, second;
  if (!renderer->readback(first, actualWidth, actualHeight, error) ||
      actualWidth != width || actualHeight != height) return fail("initial readback dimensions");
  const std::array<std::uint8_t, 4> background{28, 28, 34, 255};
  const auto shaded = std::count_if(first.begin(), first.end(),
                                    [&](const auto& pixel) { return pixel != background; });
  if (shaded < 100) return fail("geometry did not rasterize");
  const auto beforeCameraLoop = renderer->surfaceStats();
  for (int frame = 0; frame < 48; ++frame) {
    const bool ortho = frame >= 24;
    const auto camera = makeOrbitCamera({0, 0, 0}, 0.05, width, height, 35 + frame * 3, 33,
                                         OrbitNavigation{1.0 + frame * 0.005, {}, ortho, true});
    if (!renderer->renderSurfaceScene(scene, camera, error)) return fail("camera-only frame");
  }
  const auto afterCameraLoop = renderer->surfaceStats();
  if (afterCameraLoop.geometryUploads != 1 ||
      afterCameraLoop.geometryBytesUploaded != beforeCameraLoop.geometryBytesUploaded ||
      afterCameraLoop.readbacks != beforeCameraLoop.readbacks ||
      afterCameraLoop.renderSubmissions != beforeCameraLoop.renderSubmissions + 48 ||
      afterCameraLoop.uniformBytesUploaded != beforeCameraLoop.uniformBytesUploaded + 48 * sizeof(SceneUbo))
    return fail("camera-only frame rebuilt geometry or copied pixels");
  if (!renderer->renderSurfaceScene(scene, originalCamera, error) ||
      !renderer->readback(second, actualWidth, actualHeight, error) || first != second)
    return fail("same-camera render changed bytes after camera motion");

  // The renderer owns its scene until replacement, so dropping the caller reference is safe.
  scene.reset();
  if (sceneOwner.expired()) return fail("scene owner was not retained");
  auto retained = sceneOwner.lock();
  if (!renderer->resize(640, 360, error) || !renderer->renderSurfaceScene(retained,
      makeOrbitCamera({0, 0, 0}, 0.05, 640, 360, 35, 33, navigation), error))
    return fail("resize with persistent geometry");
  if (renderer->surfaceStats().geometryUploads != 1) return fail("target resize reuploaded geometry");
  auto invalid = std::make_shared<SurfaceScene>(*retained);
  invalid->indices.push_back(UINT32_MAX);
  if (renderer->renderSurfaceScene(invalid, originalCamera, error))
    return fail("invalid immutable geometry was accepted");
  error.clear();
  auto replacement = std::make_shared<SurfaceScene>(*retained);
  if (!renderer->renderSurfaceScene(replacement,
      makeOrbitCamera({0, 0, 0}, 0.05, 640, 360, 35, 33, navigation), error))
    return fail("scene replacement");
  retained.reset();
  if (!sceneOwner.expired()) return fail("replaced scene owner was retained indefinitely");
  if (renderer->surfaceStats().geometryUploads != 2) return fail("replacement did not upload exactly once");
  auto empty = std::make_shared<SurfaceScene>();
  if (!renderer->renderSurfaceScene(empty,
      makeOrbitCamera({0, 0, 0}, 0.05, 640, 360, 35, 33, navigation), error) ||
      !renderer->readback(second, actualWidth, actualHeight, error) ||
      std::any_of(second.begin(), second.end(), [&](const auto& pixel) { return pixel != background; }))
    return fail("empty scene did not clear the target");

  auto invalidCamera = originalCamera;
  invalidCamera.vp[0] = std::numeric_limits<double>::max();
  if (renderer->renderSurfaceScene(empty, invalidCamera, error))
    return fail("finite double projection overflowing the GPU float was accepted");
  error.clear();

  // Distinct opposite-face colors make wrong shell compositing observable. Reverse the entire
  // triangle stream without changing any winding, then compare at several camera poses. A
  // single double-sided alpha draw depends on triangle order and fails this regression.
  auto shell = std::make_shared<SurfaceScene>();
  const std::array<std::array<float,3>,6> faceColors{{
      {0.9f,0.1f,0.1f},{0.1f,0.9f,0.9f},{0.1f,0.9f,0.1f},
      {0.9f,0.1f,0.9f},{0.9f,0.9f,0.1f},{0.1f,0.1f,0.9f}}};
  for (std::size_t v = 0; v < box.positions.size()/3; ++v) {
    SurfaceVertex vertex;
    for (int a = 0; a < 3; ++a) {
      vertex.position[a] = box.positions[v*3+a];
      vertex.normal[a] = box.normals[v*3+a];
    }
    vertex.color = faceColors[v/4];
    shell->vertices.push_back(vertex);
  }
  shell->indices = box.indices;
  shell->draws.push_back({0, static_cast<std::uint32_t>(shell->indices.size()),
                           {1,1,1,0.45f}, true, {}});
  auto reordered = std::make_shared<SurfaceScene>(*shell);
  const std::size_t triangles = shell->indices.size()/3;
  for (std::size_t triangle = 0; triangle < triangles; ++triangle)
    for (std::size_t corner = 0; corner < 3; ++corner)
      reordered->indices[triangle*3+corner] = shell->indices[(triangles-triangle-1)*3+corner];
  const std::array<OrbitCamera,4> shellCameras{
      makeOrbitCamera({0,0,0},0.05,width,height,0,90,navigation),
      originalCamera,
      makeOrbitCamera({0,0,0},0.05,width,height,140,-27,navigation),
      makeOrbitCamera({0,0,0},0.05,width,height,305,22,OrbitNavigation{1,{},true,true})};
  std::array<std::vector<std::array<std::uint8_t,4>>,4> shellImages;
  if (!renderer->resize(width,height,error)) return fail("shell regression target resize");
  for (std::size_t pose = 0; pose < shellCameras.size(); ++pose)
    if (!renderer->renderSurfaceScene(shell,shellCameras[pose],error) ||
        !renderer->readback(shellImages[pose],actualWidth,actualHeight,error))
      return fail("closed shell render");
  for (std::size_t pose = 0; pose < shellCameras.size(); ++pose)
    if (!renderer->renderSurfaceScene(reordered,shellCameras[pose],error) ||
        !renderer->readback(second,actualWidth,actualHeight,error) || second!=shellImages[pose])
      return fail("closed shell compositing depends on STL triangle order");
  // At the exact top view, yellow +Z must blend OVER blue -Z. This also pins which culling
  // variant draws first under the negative-height viewport, rather than accepting reversed faces.
  const auto& topPixel = shellImages[0][static_cast<std::size_t>(height/2)*width+width/2];
  const double frontShade = shell->ambient+(1.0-shell->ambient)*shellCameras[0].light[2];
  for (std::size_t a = 0; a < 3; ++a) {
    const double rear = std::round(faceColors[5][a]*shell->ambient*0.45*255+background[a]*0.55);
    const double expected = std::round(faceColors[4][a]*frontShade*0.45*255+rear*0.55);
    if (std::abs(topPixel[a]-expected)>2) return fail("closed shell front/back blend order is reversed");
  }
  const auto stats = renderer->surfaceStats();
  std::printf("surface-smoke: PASS - camera frames=48, initial shaded=%lld, submissions=%llu, "
      "scene uploads=%llu, geometry bytes=%llu, UBO bytes=%llu, readbacks=%llu, slot waits=%llu\n",
      static_cast<long long>(shaded), static_cast<unsigned long long>(stats.renderSubmissions),
      static_cast<unsigned long long>(stats.geometryUploads),
      static_cast<unsigned long long>(stats.geometryBytesUploaded),
      static_cast<unsigned long long>(stats.uniformBytesUploaded),
      static_cast<unsigned long long>(stats.readbacks), static_cast<unsigned long long>(stats.slotWaits));
  return 0;
}

}  // namespace cryostudio
