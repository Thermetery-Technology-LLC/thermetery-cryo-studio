// ============================================================================================
// gpu_window.cpp — GpuWindow implementation. See gpu_window.hpp for intent.
//
// Init sequence (mirrors conduction/context.cpp, extended for presentation):
//   ensureVolk → glfwInit + GLFW_NO_API window → vkCreateInstance (apiVersion 1.2, GLFW-
//   required + surface/win32 extensions) → volkLoadInstance → glfwCreateWindowSurface →
//   deterministic physical-device pick (discrete-first; a queue family with GRAPHICS+COMPUTE
//   AND vkGetPhysicalDeviceSurfaceSupportKHR == VK_TRUE against OUR surface) → vkCreateDevice
//   (VK_KHR_swapchain) → volkLoadDevice → vkGetDeviceQueue → an ImGui descriptor pool →
//   ImGui_ImplVulkanH select-format/present-mode → createOrResizeSwapchain.
// ============================================================================================
#include "gpu_window.hpp"
#include "png_write.hpp"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

namespace cryostudio {

const char* vkResultString(VkResult r) {
  switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    default: return "VK_ERROR_(other)";
  }
}

namespace {

// volkInitialize is idempotent but only needs to run once per process (context.cpp pattern).
bool ensureVolk(std::string& reason) {
  static VkResult initResult = volkInitialize();
  if (initResult != VK_SUCCESS) {
    reason = "volkInitialize failed (no loadable Vulkan runtime/ICD)";
    return false;
  }
  return true;
}

// A physical device that can present to our surface with a single GRAPHICS+COMPUTE+PRESENT
// queue family (RDNA2 has one universal family — verify PRESENT against the real surface).
struct DeviceCandidate {
  VkPhysicalDevice handle{VK_NULL_HANDLE};
  VkPhysicalDeviceProperties props{};
  uint32_t queueFamily{0};
  uint32_t enumIndex{0};
};

// Find the first queue family that supports GRAPHICS + COMPUTE and can present to `surface`.
// Returns -1 if none. RDNA2's universal family satisfies all three at index 0.
int pickQueueFamily(VkPhysicalDevice dev, VkSurfaceKHR surface) {
  uint32_t nqf = 0;
  vkGetPhysicalDeviceQueueFamilyProperties(dev, &nqf, nullptr);
  std::vector<VkQueueFamilyProperties> qf(nqf);
  vkGetPhysicalDeviceQueueFamilyProperties(dev, &nqf, qf.data());
  for (uint32_t q = 0; q < nqf; ++q) {
    const bool gfx = (qf[q].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
    const bool cmp = (qf[q].queueFlags & VK_QUEUE_COMPUTE_BIT) != 0;
    if (!gfx || !cmp) continue;
    VkBool32 present = VK_FALSE;
    if (vkGetPhysicalDeviceSurfaceSupportKHR(dev, q, surface, &present) != VK_SUCCESS)
      continue;
    if (present == VK_TRUE) return static_cast<int>(q);
  }
  return -1;
}

}  // namespace

std::unique_ptr<GpuWindow> GpuWindow::create(int width, int height, const char* title,
                                             std::string& reason) {
  reason.clear();
  if (!ensureVolk(reason)) return nullptr;

  std::unique_ptr<GpuWindow> w(new GpuWindow());

  // ---- GLFW: no client API (Vulkan surface only) -------------------------------------------
  if (glfwInit() != GLFW_TRUE) {
    reason = "glfwInit failed";
    return nullptr;
  }
  if (glfwVulkanSupported() != GLFW_TRUE) {
    reason = "glfwVulkanSupported == false (no Vulkan loader visible to GLFW)";
    return nullptr;
  }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  // Honor the Windows display scaler: the requested logical size is multiplied by the
  // monitor's content scale at creation (1280×800 ⇒ 1920×1200 at 150%), and GLFW resizes the
  // window when it moves to a monitor with a different scale. The shell reads the same
  // content scale to size fonts/style (applyUiScale in window_app.cpp).
  glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
  w->glfwWindow_ = glfwCreateWindow(width, height, title, nullptr, nullptr);
  if (w->glfwWindow_ == nullptr) {
    reason = "glfwCreateWindow failed";
    return nullptr;
  }
  w->title_ = title != nullptr ? title : "";

  // ---- instance: GLFW-required extensions + surface/win32 ----------------------------------
  uint32_t nGlfwExt = 0;
  const char** glfwExt = glfwGetRequiredInstanceExtensions(&nGlfwExt);
  if (glfwExt == nullptr) {
    reason = "glfwGetRequiredInstanceExtensions returned null (no presentation support)";
    return nullptr;
  }
  std::vector<const char*> extensions(glfwExt, glfwExt + nGlfwExt);
  // Ensure VK_KHR_surface + VK_KHR_win32_surface are present (GLFW already lists them on
  // Win32, but add defensively so a driver that reorders can't drop them). De-dup by name.
  auto ensureExt = [&extensions](const char* name) {
    for (const char* e : extensions)
      if (std::strcmp(e, name) == 0) return;
    extensions.push_back(name);
  };
  ensureExt(VK_KHR_SURFACE_EXTENSION_NAME);
#ifdef VK_USE_PLATFORM_WIN32_KHR
  ensureExt("VK_KHR_win32_surface");
#endif

  VkApplicationInfo app{};
  app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
  app.pApplicationName = "Cryo Studio";
  app.apiVersion = VK_API_VERSION_1_2;  // probe/smoke/shader target

  VkInstanceCreateInfo ici{};
  ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
  ici.pApplicationInfo = &app;
  ici.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
  ici.ppEnabledExtensionNames = extensions.data();
  VkResult vr = vkCreateInstance(&ici, nullptr, &w->instance_);
  if (vr != VK_SUCCESS) {
    reason = std::string("vkCreateInstance failed (") + vkResultString(vr) + ")";
    w->instance_ = VK_NULL_HANDLE;
    return nullptr;
  }
  volkLoadInstance(w->instance_);

  // ---- surface (GLFW owns the platform specifics) ------------------------------------------
  vr = glfwCreateWindowSurface(w->instance_, w->glfwWindow_, nullptr, &w->surface_);
  if (vr != VK_SUCCESS) {
    reason = std::string("glfwCreateWindowSurface failed (") + vkResultString(vr) + ")";
    return nullptr;
  }

  // ---- deterministic physical-device pick (discrete-first, present-capable) ----------------
  uint32_t nPhys = 0;
  vkEnumeratePhysicalDevices(w->instance_, &nPhys, nullptr);
  if (nPhys == 0) {
    reason = "no Vulkan physical devices";
    return nullptr;
  }
  std::vector<VkPhysicalDevice> phys(nPhys);
  vkEnumeratePhysicalDevices(w->instance_, &nPhys, phys.data());

  std::vector<DeviceCandidate> candidates;
  for (uint32_t i = 0; i < nPhys; ++i) {
    const int family = pickQueueFamily(phys[i], w->surface_);
    if (family < 0) continue;  // no graphics+compute+present family
    DeviceCandidate c;
    c.handle = phys[i];
    vkGetPhysicalDeviceProperties(phys[i], &c.props);
    c.queueFamily = static_cast<uint32_t>(family);
    c.enumIndex = i;
    candidates.push_back(c);
  }
  if (candidates.empty()) {
    reason = "no Vulkan device with a graphics+compute+present queue family for this surface";
    return nullptr;
  }
  // Prefer discrete; tie-break by deviceID, vendorID, enumeration index — a deterministic
  // function of installed hardware (byte-identical reruns), matching context.cpp.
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
  w->physical_ = pick.handle;
  w->queueFamily_ = pick.queueFamily;
  w->deviceName_ = pick.props.deviceName;

  // ---- logical device + one universal queue, VK_KHR_swapchain enabled ----------------------
  const float prio = 1.0f;
  VkDeviceQueueCreateInfo qci{};
  qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
  qci.queueFamilyIndex = w->queueFamily_;
  qci.queueCount = 1;
  qci.pQueuePriorities = &prio;
  const char* devExt[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
  VkDeviceCreateInfo dci{};
  dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
  dci.queueCreateInfoCount = 1;
  dci.pQueueCreateInfos = &qci;
  dci.enabledExtensionCount = 1;
  dci.ppEnabledExtensionNames = devExt;
  vr = vkCreateDevice(w->physical_, &dci, nullptr, &w->device_);
  if (vr != VK_SUCCESS) {
    reason = std::string("vkCreateDevice failed (") + vkResultString(vr) + ")";
    w->device_ = VK_NULL_HANDLE;
    return nullptr;
  }
  volkLoadDevice(w->device_);
  vkGetDeviceQueue(w->device_, w->queueFamily_, 0, &w->queue_);

  // ---- descriptor pool for ImGui (font atlas + AddTexture; FREE_DESCRIPTOR_SET required) ----
  // Generous COMBINED_IMAGE_SAMPLER pool: ImGui's font atlas needs a few; viewport textures
  // (N4.4) will need more. This is the size used by the canonical ImGui Vulkan example.
  VkDescriptorPoolSize poolSizes[] = {
      {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64},
      {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 64},
      {VK_DESCRIPTOR_TYPE_SAMPLER, 8},
  };
  VkDescriptorPoolCreateInfo dpci{};
  dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  dpci.maxSets = 128;
  dpci.poolSizeCount = static_cast<uint32_t>(sizeof(poolSizes) / sizeof(poolSizes[0]));
  dpci.pPoolSizes = poolSizes;
  vr = vkCreateDescriptorPool(w->device_, &dpci, nullptr, &w->descriptorPool_);
  if (vr != VK_SUCCESS) {
    reason = std::string("vkCreateDescriptorPool failed (") + vkResultString(vr) + ")";
    w->descriptorPool_ = VK_NULL_HANDLE;
    return nullptr;
  }

  // ---- swapchain surface format + present mode (via the ImGui helper) -----------------------
  w->window_.Surface = w->surface_;
  const VkFormat wantFormats[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                  VK_FORMAT_B8G8R8_UNORM, VK_FORMAT_R8G8B8_UNORM};
  w->window_.SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
      w->physical_, w->surface_, wantFormats,
      static_cast<int>(sizeof(wantFormats) / sizeof(wantFormats[0])),
      VK_COLORSPACE_SRGB_NONLINEAR_KHR);
  // FIFO (vsync) — always supported per spec; robust and tear-free.
  const VkPresentModeKHR wantPresent[] = {VK_PRESENT_MODE_FIFO_KHR};
  w->window_.PresentMode = ImGui_ImplVulkanH_SelectPresentMode(
      w->physical_, w->surface_, wantPresent,
      static_cast<int>(sizeof(wantPresent) / sizeof(wantPresent[0])));
  w->minImageCount_ =
      static_cast<uint32_t>(ImGui_ImplVulkanH_GetMinImageCountFromPresentMode(w->window_.PresentMode));
  if (w->minImageCount_ < 2) w->minImageCount_ = 2;

  return w;
}

void GpuWindow::createOrResizeSwapchain(int fbWidth, int fbHeight) {
  if (fbWidth <= 0 || fbHeight <= 0) return;  // minimized — skip; the loop guards on this too.
  // The helper destroys the old swapchain (after an internal device-idle), rebuilds it,
  // re-creates per-image command pools/buffers/fences and the acquire/present semaphores.
  // E17 1C.6: add TRANSFER_SRC when the surface supports it, so File > Export PNG can copy the
  // presented image (the helper always adds COLOR_ATTACHMENT). It changes nothing that is
  // rendered. Without it, or if the query fails, the PNG items are disabled with the reason.
  VkSurfaceCapabilitiesKHR caps{};
  transferSrc_ = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps) == VK_SUCCESS &&
                 (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
  ImGui_ImplVulkanH_CreateOrResizeWindow(
      instance_, physical_, device_, &window_, queueFamily_, nullptr, fbWidth, fbHeight,
      minImageCount_,
      /*image_usage=*/transferSrc_ ? VkImageUsageFlags{VK_IMAGE_USAGE_TRANSFER_SRC_BIT} : 0);
  window_.FrameIndex = 0;
}

bool GpuWindow::canCapture() const {
  return transferSrc_ && window_.Swapchain != VK_NULL_HANDLE &&
         captureFormatSupported(window_.SurfaceFormat.format);
}

bool GpuWindow::shouldClose() const {
  return glfwWindowShouldClose(glfwWindow_) == GLFW_TRUE;
}

void GpuWindow::setTitle(const std::string& title) {
  if (title == title_) return;
  glfwSetWindowTitle(glfwWindow_, title.c_str());
  title_ = title;
}

void GpuWindow::cancelClose() { glfwSetWindowShouldClose(glfwWindow_, GLFW_FALSE); }

void GpuWindow::requestClose() { glfwSetWindowShouldClose(glfwWindow_, GLFW_TRUE); }

GpuWindow::~GpuWindow() {
  if (device_ != VK_NULL_HANDLE) {
    vkDeviceWaitIdle(device_);
    // The ImGui helper owns the swapchain, render pass, framebuffers, per-image command
    // pools/buffers/fences and the acquire/present semaphores — tear those down first.
    if (window_.Swapchain != VK_NULL_HANDLE)
      ImGui_ImplVulkanH_DestroyWindow(instance_, device_, &window_, nullptr);
    if (descriptorPool_ != VK_NULL_HANDLE)
      vkDestroyDescriptorPool(device_, descriptorPool_, nullptr);
    vkDestroyDevice(device_, nullptr);
  }
  if (surface_ != VK_NULL_HANDLE && instance_ != VK_NULL_HANDLE)
    vkDestroySurfaceKHR(instance_, surface_, nullptr);
  if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
  if (glfwWindow_ != nullptr) glfwDestroyWindow(glfwWindow_);
  glfwTerminate();
}

}  // namespace cryostudio
