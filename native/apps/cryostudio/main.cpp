// ============================================================================================
// main.cpp — Cryo Studio N3.0 application shell entry point.
//
// A GLFW + Vulkan + Dear ImGui (docking) window: opens, shows a full-window dockspace with a
// menu bar and a couple of placeholder panels, runs a clean FIFO-vsync frame loop, and tears
// everything down with no leaks. This is the FOUNDATION the rest of the native app builds on
// (design v3alpha-native-app §1 N3.0).
//
//   --frames N   headless-verify: render exactly N frames, then exit(0) cleanly. Lets CI /
//                the executor confirm the render loop without a persistent window.
//   (no arg)     run until the window is closed.
//
// The frame loop follows the canonical ImGui GLFW+Vulkan example's FrameRender/FramePresent
// pair over the ImGui_ImplVulkanH_Window helper (robust swapchain sync — we do NOT hand-roll
// it). volk is wired into the ImGui backend via ImGui_ImplVulkan_LoadFunctions (REQUIRED under
// VK_NO_PROTOTYPES). No validation layers exist on the target box.
// ============================================================================================
#include "gpu_window.hpp"

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#include <direct.h>  // _mkdir
#endif

namespace {

// Parsed command line.
struct Options {
  bool headless{false};  // --frames given
  int frames{0};         // number of frames to render in headless mode
};

Options parseArgs(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      o.headless = true;
      o.frames = std::atoi(argv[++i]);
      if (o.frames < 0) o.frames = 0;
    }
  }
  return o;
}

// Resolve the imgui.ini path: %APPDATA%\CryoStudio\imgui.ini (dir created if absent), else the
// current dir as a portable fallback. Returned by value so ImGui can hold the c_str() (we keep
// the std::string alive for the process lifetime). Never disables persistence.
std::string resolveIniPath() {
#ifdef _WIN32
  if (const char* appdata = std::getenv("APPDATA"); appdata && appdata[0]) {
    std::string dir = std::string(appdata) + "\\CryoStudio";
    // _mkdir returns 0 on success; EEXIST (dir already there) is fine too.
    _mkdir(dir.c_str());
    return dir + "\\imgui.ini";
  }
#endif
  return "imgui.ini";  // portable fallback (exe/working dir)
}

// volk loader shim for ImGui_ImplVulkan_LoadFunctions. Under VK_NO_PROTOTYPES the backend has
// no Vulkan symbols of its own; it resolves each by name through this callback. volk's global
// vkGetInstanceProcAddr (set by volkInitialize/volkLoadInstance) is the right source — it
// serves both instance- and device-level functions once the instance is loaded.
PFN_vkVoidFunction imguiVulkanLoader(const char* name, void* user_data) {
  auto* inst = static_cast<VkInstance*>(user_data);
  return vkGetInstanceProcAddr(*inst, name);
}

// Record + submit ImGui draw data into the current swapchain frame, waiting on the acquire
// semaphore and signalling the render-complete semaphore. On success writes the acquired
// swapchain image index to *outImageIndex (present must target this exact image). Returns
// false if the swapchain must be rebuilt (OUT_OF_DATE) — the caller sets the rebuild flag and
// skips present.
bool frameRender(cryostudio::GpuWindow& gpu, ImDrawData* drawData, uint32_t* outImageIndex) {
  ImGui_ImplVulkanH_Window* wd = gpu.imguiWindow();
  VkDevice device = gpu.device();

  VkSemaphore imageAcquired = wd->FrameSemaphores[wd->SemaphoreIndex].ImageAcquiredSemaphore;
  VkSemaphore renderComplete = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;

  uint32_t imageIndex = 0;
  VkResult err = vkAcquireNextImageKHR(device, wd->Swapchain, UINT64_MAX, imageAcquired,
                                       VK_NULL_HANDLE, &imageIndex);
  if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) {
    gpu.requestRebuild();
    if (err == VK_ERROR_OUT_OF_DATE_KHR) return false;
  } else if (err != VK_SUCCESS) {
    std::fprintf(stderr, "vkAcquireNextImageKHR failed (%s)\n", cryostudio::vkResultString(err));
    return false;
  }
  *outImageIndex = imageIndex;

  ImGui_ImplVulkanH_Frame* fd = &wd->Frames[imageIndex];
  // Wait for the previous use of this frame's command buffer to finish (fence gate = frames in
  // flight bounded by swapchain image count).
  err = vkWaitForFences(device, 1, &fd->Fence, VK_TRUE, UINT64_MAX);
  if (err != VK_SUCCESS) {
    std::fprintf(stderr, "vkWaitForFences failed (%s)\n", cryostudio::vkResultString(err));
    return false;
  }
  vkResetFences(device, 1, &fd->Fence);
  vkResetCommandPool(device, fd->CommandPool, 0);

  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkBeginCommandBuffer(fd->CommandBuffer, &begin);

  VkRenderPassBeginInfo rp{};
  rp.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  rp.renderPass = wd->RenderPass;
  rp.framebuffer = fd->Framebuffer;
  rp.renderArea.extent.width = static_cast<uint32_t>(wd->Width);
  rp.renderArea.extent.height = static_cast<uint32_t>(wd->Height);
  rp.clearValueCount = 1;
  rp.pClearValues = &wd->ClearValue;
  vkCmdBeginRenderPass(fd->CommandBuffer, &rp, VK_SUBPASS_CONTENTS_INLINE);

  ImGui_ImplVulkan_RenderDrawData(drawData, fd->CommandBuffer);

  vkCmdEndRenderPass(fd->CommandBuffer);
  vkEndCommandBuffer(fd->CommandBuffer);

  VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.waitSemaphoreCount = 1;
  submit.pWaitSemaphores = &imageAcquired;
  submit.pWaitDstStageMask = &waitStage;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &fd->CommandBuffer;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &renderComplete;
  err = vkQueueSubmit(gpu.queue(), 1, &submit, fd->Fence);
  if (err != VK_SUCCESS) {
    std::fprintf(stderr, "vkQueueSubmit failed (%s)\n", cryostudio::vkResultString(err));
    return false;
  }
  return true;
}

// Present the just-rendered image. Advances the helper's semaphore ring. Requests a rebuild on
// OUT_OF_DATE/SUBOPTIMAL.
void framePresent(cryostudio::GpuWindow& gpu, uint32_t imageIndex) {
  ImGui_ImplVulkanH_Window* wd = gpu.imguiWindow();
  VkSemaphore renderComplete = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;
  VkPresentInfoKHR present{};
  present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
  present.waitSemaphoreCount = 1;
  present.pWaitSemaphores = &renderComplete;
  present.swapchainCount = 1;
  present.pSwapchains = &wd->Swapchain;
  present.pImageIndices = &imageIndex;
  VkResult err = vkQueuePresentKHR(gpu.queue(), &present);
  if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) {
    gpu.requestRebuild();
    if (err == VK_ERROR_OUT_OF_DATE_KHR) return;
  } else if (err != VK_SUCCESS) {
    std::fprintf(stderr, "vkQueuePresentKHR failed (%s)\n", cryostudio::vkResultString(err));
  }
  // Advance to the next semaphore set (mod SemaphoreCount) for the next acquire.
  wd->SemaphoreIndex = (wd->SemaphoreIndex + 1) % wd->SemaphoreCount;
}

// Build the per-frame ImGui UI: a full-window dockspace + menu bar + two placeholder panels.
void buildUi() {
  // Full-window dockspace hosting all panels (passthrough central node so a future 3D
  // viewport can occupy it). This is the docking pin's canonical one-call host.
  ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(),
                               ImGuiDockNodeFlags_PassthruCentralNode);

  if (ImGui::BeginMainMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      ImGui::MenuItem("Open...", nullptr, false, false);
      ImGui::MenuItem("Save", nullptr, false, false);
      ImGui::Separator();
      ImGui::MenuItem("Exit", nullptr, false, false);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
      ImGui::MenuItem("Reset layout", nullptr, false, false);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
      ImGui::MenuItem("About Cryo Studio", nullptr, false, false);
      ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
  }

  // Placeholder panel 1 — the plate/channels editor lands in N3.2 / N4.
  if (ImGui::Begin("Plate & Channels")) {
    ImGui::TextUnformatted("Plate & channel editor (placeholder).");
    ImGui::TextUnformatted("N3.0 shell: dockspace + Vulkan present loop online.");
  }
  ImGui::End();

  // Placeholder panel 2 — the log/status surface.
  if (ImGui::Begin("Log")) {
    ImGui::TextUnformatted("Log (placeholder).");
  }
  ImGui::End();
}

}  // namespace

int main(int argc, char** argv) {
  const Options opts = parseArgs(argc, argv);
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.headless) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  // ---- window + Vulkan context -------------------------------------------------------------
  std::string reason;
  std::unique_ptr<cryostudio::GpuWindow> gpu =
      cryostudio::GpuWindow::create(1280, 800, "Cryo Studio", reason);
  if (!gpu) {
    std::fprintf(stderr, "fatal: %s\n", reason.c_str());
    return 1;
  }
  std::printf("device: %s\n", gpu->deviceName().c_str());
  std::printf("swapchain format: %d, colorspace: %d, present mode: %d (FIFO=%d)\n",
              static_cast<int>(gpu->swapchainFormat()),
              static_cast<int>(gpu->swapchainColorSpace()),
              static_cast<int>(gpu->presentMode()),
              static_cast<int>(VK_PRESENT_MODE_FIFO_KHR));

  // ---- initial swapchain at the real framebuffer size --------------------------------------
  int fbW = 0, fbH = 0;
  glfwGetFramebufferSize(gpu->glfwWindow(), &fbW, &fbH);
  gpu->createOrResizeSwapchain(fbW, fbH);

  // ---- Dear ImGui context + docking + .ini policy ------------------------------------------
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  static std::string iniPath = resolveIniPath();  // must outlive ImGui (holds the c_str()).
  io.IniFilename = iniPath.c_str();
  std::printf("imgui.ini: %s\n", iniPath.c_str());
  ImGui::StyleColorsDark();

  // ---- backends: GLFW-for-Vulkan + Vulkan-via-volk -----------------------------------------
  if (!ImGui_ImplGlfw_InitForVulkan(gpu->glfwWindow(), /*install_callbacks=*/true)) {
    std::fprintf(stderr, "fatal: ImGui_ImplGlfw_InitForVulkan failed\n");
    return 1;
  }

  // volk loader wiring (REQUIRED under VK_NO_PROTOTYPES) — must precede ImGui_ImplVulkan_Init.
  VkInstance instance = gpu->instance();
  if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_2, imguiVulkanLoader, &instance)) {
    std::fprintf(stderr, "fatal: ImGui_ImplVulkan_LoadFunctions failed\n");
    return 1;
  }

  ImGui_ImplVulkan_InitInfo init{};
  init.ApiVersion = VK_API_VERSION_1_2;
  init.Instance = instance;
  init.PhysicalDevice = gpu->physicalDevice();
  init.Device = gpu->device();
  init.QueueFamily = gpu->queueFamily();
  init.Queue = gpu->queue();
  init.DescriptorPool = gpu->descriptorPool();
  init.MinImageCount = gpu->minImageCount();
  init.ImageCount = gpu->imguiWindow()->ImageCount;
  init.PipelineInfoMain.RenderPass = gpu->imguiWindow()->RenderPass;  // render-pass path
  init.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
  if (!ImGui_ImplVulkan_Init(&init)) {
    std::fprintf(stderr, "fatal: ImGui_ImplVulkan_Init failed\n");
    return 1;
  }

  // ---- main loop ---------------------------------------------------------------------------
  int rendered = 0;
  while (true) {
    if (opts.headless) {
      if (rendered >= opts.frames) break;
    } else if (gpu->shouldClose()) {
      break;
    }

    glfwPollEvents();

    // Handle resize / minimize: rebuild the swapchain when requested or size changed; when
    // minimized (0-size framebuffer), sleep briefly and skip the frame.
    glfwGetFramebufferSize(gpu->glfwWindow(), &fbW, &fbH);
    if (fbW == 0 || fbH == 0) {
      if (!opts.headless) {
        glfwWaitEventsTimeout(0.05);
        continue;
      }
      // Headless with a 0-size framebuffer should not happen (window not iconified), but guard.
    }
    if (gpu->takeRebuildRequest() ||
        gpu->imguiWindow()->Width != fbW || gpu->imguiWindow()->Height != fbH) {
      if (fbW > 0 && fbH > 0) {
        ImGui_ImplVulkan_SetMinImageCount(gpu->minImageCount());
        gpu->createOrResizeSwapchain(fbW, fbH);
      }
    }

    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    buildUi();

    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    const bool minimized = drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f;
    if (!minimized) {
      uint32_t imageIndex = 0;
      if (frameRender(*gpu, drawData, &imageIndex)) {
        // Present the exact image that was acquired + rendered (present!=acquire index).
        framePresent(*gpu, imageIndex);
      }
      ++rendered;
    }
  }

  std::printf("rendered %d frames\n", rendered);

  // ---- clean shutdown (reverse order; device-idle first) -----------------------------------
  vkDeviceWaitIdle(gpu->device());
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  // ~GpuWindow: destroy swapchain helper, descriptor pool, device, surface, instance, window.
  gpu.reset();

  std::printf("shutdown clean\n");
  return 0;
}
