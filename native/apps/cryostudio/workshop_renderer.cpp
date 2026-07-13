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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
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
  vkBindBufferMemory(device, out.buffer, out.memory, 0);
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
  ImTextureID textureId() const override { return reinterpret_cast<ImTextureID>(texId_); }
  bool readback(std::vector<std::array<uint8_t, 4>>& rgba, int& width, int& height,
                std::string& err) override;

 private:
  WorkshopRendererImpl() = default;

  bool initSurfacelessDevice(std::string& err);
  bool initCommon(std::string& err);  // cmd pool, sampler, render pass, layouts, pipeline
  bool createRenderPass(std::string& err);
  bool createPipeline(std::string& err);  // descriptors, pipeline layout, graphics pipeline, UBO
  void destroyTargets();
  bool submitAndWait(VkCommandBuffer cb, std::string& err);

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
  VkDescriptorSetLayout setLayout_{VK_NULL_HANDLE};
  VkDescriptorPool descPool_{VK_NULL_HANDLE};  // own 1-set UBO pool (see header note)
  VkDescriptorSet descSet_{VK_NULL_HANDLE};
  VkPipelineLayout pipelineLayout_{VK_NULL_HANDLE};
  VkPipeline pipeline_{VK_NULL_HANDLE};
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
};

WorkshopRendererImpl::~WorkshopRendererImpl() {
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    destroyTargets();  // RemoveTexture (backend alive) + views/images/framebuffer
    vertexBuf_.destroy(device_);
    instanceBuf_.destroy(device_);
    indexBuf_.destroy(device_);
    uboBuf_.destroy(device_);
    if (fence_ != VK_NULL_HANDLE) vkDestroyFence(device_, fence_, nullptr);
    if (pipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, pipeline_, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    if (descPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, descPool_, nullptr);
    if (setLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr);
    if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, renderPass_, nullptr);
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

  return createRenderPass(err) && createPipeline(err);
}

// ---- classic render pass: RGBA8 color (clear→store) + D32 depth (clear→don't-care) ----------
bool WorkshopRendererImpl::createRenderPass(std::string& err) {
  VkAttachmentDescription atts[2]{};
  atts[0].format = kColorFormat;
  atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;  // explicit barrier follows
  atts[1].format = kDepthFormat;
  atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
  atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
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
  deps[1].srcAccessMask = 0;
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
  if (vkCreateRenderPass(device_, &rpci, nullptr, &renderPass_) != VK_SUCCESS) {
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

  VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.maxSets = 1;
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
  vkDestroyShaderModule(device_, vertMod, nullptr);  // modules not needed past pipeline creation
  vkDestroyShaderModule(device_, fragMod, nullptr);
  if (vr != VK_SUCCESS) {
    err = "vkCreateGraphicsPipelines failed (workshop_lambert)";
    pipeline_ = VK_NULL_HANDLE;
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
    vkBindImageMemory(device_, image, memory, 0);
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

}  // namespace cryostudio
