// ============================================================================================
// gpu_window.hpp — Cryo Studio N3.0 application window: GLFW (GLFW_NO_API) + a self-owned
// Vulkan instance/device/surface + the Dear ImGui ImplVulkanH swapchain helper.
//
// This is the FOUNDATION shell (design v3alpha-native-app §1 N3.0). It owns ALL windowing +
// Vulkan-presentation plumbing so the rest of the app can render ImGui panels into a dockspace.
// The CPU solver runs elsewhere in this milestone, so we deliberately create ONE Vulkan
// context here (not a second one) — device unification with the compute engine lands later.
//
// Device pick mirrors the PROVEN conduction/context.cpp pattern (ensureVolk once/process,
// vkCreateInstance apiVersion 1.2, volkLoadInstance, deterministic discrete-first pick,
// vkCreateDevice + volkLoadDevice + vkGetDeviceQueue) — extended with the GLFW surface
// extensions, a PRESENT-capable graphics+compute queue family, and VK_KHR_swapchain.
//
// Failure policy: create() returns nullptr + a reason string; it NEVER throws. runWindowedApp()
// prints the reason and exits non-zero. No validation layers are available on the target box, so we
// stay strictly inside the probe/context-proven API surface.
// ============================================================================================
#pragma once

#include <volk.h>

// The ImGui Vulkan backend (compiled with IMGUI_IMPL_VULKAN_USE_VOLK) brings in the
// ImGui_ImplVulkanH_Window helper struct we hold by value below.
#include <imgui_impl_vulkan.h>

#include <memory>
#include <string>

struct GLFWwindow;

namespace cryostudio {

// Human-readable VkResult for diagnostics (small subset — enough for the calls we make).
const char* vkResultString(VkResult r);

// Owns the GLFW window + Vulkan presentation stack + the ImGui swapchain helper. One instance
// per process. Construct via create(); destructor tears everything down in reverse order after
// a vkDeviceWaitIdle.
class GpuWindow {
 public:
  // Create the window + Vulkan context. On failure returns nullptr and sets `reason`.
  // width/height are the initial client-area size; title is the window caption.
  static std::unique_ptr<GpuWindow> create(int width, int height, const char* title,
                                           std::string& reason);

  ~GpuWindow();
  GpuWindow(const GpuWindow&) = delete;
  GpuWindow& operator=(const GpuWindow&) = delete;

  // ---- device facts (for diagnostics / the About panel later) ------------------------------
  const std::string& deviceName() const { return deviceName_; }
  /// The swapchain's surface format (the capture crop reads its channel order from it).
  VkFormat swapchainFormat() const { return window_.SurfaceFormat.format; }
  VkColorSpaceKHR swapchainColorSpace() const { return window_.SurfaceFormat.colorSpace; }
  VkPresentModeKHR presentMode() const { return window_.PresentMode; }

  // ---- handles the app/ImGui-init needs ----------------------------------------------------
  GLFWwindow* glfwWindow() const { return glfwWindow_; }
  VkInstance instance() const { return instance_; }
  VkPhysicalDevice physicalDevice() const { return physical_; }
  VkDevice device() const { return device_; }
  uint32_t queueFamily() const { return queueFamily_; }
  VkQueue queue() const { return queue_; }
  VkDescriptorPool descriptorPool() const { return descriptorPool_; }
  ImGui_ImplVulkanH_Window* imguiWindow() { return &window_; }
  uint32_t minImageCount() const { return minImageCount_; }

  // Build (or rebuild after a resize) the ImGui swapchain + per-frame command buffers/fences/
  // semaphores at the given framebuffer size. Safe to call every time a resize is detected.
  void createOrResizeSwapchain(int fbWidth, int fbHeight);

  // E17 1C.6 (spec 1C "Image export"): the swapchain images can be copied out for File > Export
  // PNG. True when a swapchain exists, the surface listed VK_IMAGE_USAGE_TRANSFER_SRC_BIT in its
  // supportedUsageFlags when it was (re)built (so the images were created with that usage), and
  // the surface format is one cropToRgb reads. False disables the PNG items with a reason.
  bool canCapture() const;
  // The usage half of canCapture(), for the disabled items' tooltip.
  bool swapchainTransferSrc() const { return transferSrc_; }

  // True once the app should stop (window close requested).
  bool shouldClose() const;

  // E17 1A.2: document-aware window chrome and close interception.
  // setTitle wraps glfwSetWindowTitle and calls it only when `title` differs from the caption
  // last set, so the shell may pass the formatted title every frame.
  void setTitle(const std::string& title);
  // Withdraw a pending close request (glfwSetWindowShouldClose false). The shell calls it when
  // the user clicks X, Alt+F4 or the taskbar close, then queues PendingAction::Close so the
  // save prompt can run first.
  void cancelClose();
  // Raise a close request exactly as the window manager would (glfwSetWindowShouldClose true).
  // --simulate-close-at uses it to exercise the interception path under --frames.
  void requestClose();

  // A pending swapchain rebuild was requested (resize / VK_SUBOPTIMAL / OUT_OF_DATE). The
  // frame loop consults + clears this via takeRebuildRequest().
  void requestRebuild() { swapchainRebuild_ = true; }
  bool takeRebuildRequest() {
    const bool r = swapchainRebuild_;
    swapchainRebuild_ = false;
    return r;
  }

 private:
  GpuWindow() = default;

  GLFWwindow* glfwWindow_{nullptr};
  VkInstance instance_{VK_NULL_HANDLE};
  VkSurfaceKHR surface_{VK_NULL_HANDLE};
  VkPhysicalDevice physical_{VK_NULL_HANDLE};
  VkDevice device_{VK_NULL_HANDLE};
  uint32_t queueFamily_{0};
  VkQueue queue_{VK_NULL_HANDLE};
  VkDescriptorPool descriptorPool_{VK_NULL_HANDLE};
  uint32_t minImageCount_{2};
  bool swapchainRebuild_{false};
  bool transferSrc_{false};  // the current swapchain was created with TRANSFER_SRC usage

  // The ImGui swapchain/frame helper (owns the VkSwapchainKHR, render pass, framebuffers,
  // per-image command pools/buffers/fences and the acquire/present semaphores).
  ImGui_ImplVulkanH_Window window_{};

  std::string deviceName_;
  std::string title_;  // caption last passed to GLFW (create() or setTitle())
};

}  // namespace cryostudio
