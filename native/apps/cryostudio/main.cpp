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
#include "field_texture.hpp"

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/viz.hpp"
#include "design_file.hpp"  // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)

#ifdef _WIN32
#include <direct.h>  // _mkdir
#endif

namespace {

// Parsed command line.
struct Options {
  bool headless{false};      // --frames given
  int frames{0};             // number of frames to render in headless mode
  std::string dumpFieldPath; // --dump-field <path.bmp>: solve, write the colorized slice, exit
  std::string openPath;      // --open <design.json>: solve this design instead of the sample
};

Options parseArgs(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
      o.headless = true;
      o.frames = std::atoi(argv[++i]);
      if (o.frames < 0) o.frames = 0;
    } else if (std::strcmp(argv[i], "--dump-field") == 0 && i + 1 < argc) {
      o.dumpFieldPath = argv[++i];
    } else if (std::strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
      o.openPath = argv[++i];
    }
  }
  return o;
}

// Write a 24-bit uncompressed BMP (BGR, bottom-up, 4-byte row padding) from RGBA pixels. Tiny,
// dependency-free — a headless artifact to eyeball the solved+colorized field.
bool writeBmp(const std::string& path, int w, int h, const std::vector<std::array<uint8_t, 4>>& rgba) {
  if (w <= 0 || h <= 0 || rgba.size() != static_cast<std::size_t>(w) * static_cast<std::size_t>(h)) return false;
  const int rowBytes = w * 3;
  const int pad = (4 - (rowBytes % 4)) % 4;
  const int imgSize = (rowBytes + pad) * h;
  const int fileSize = 54 + imgSize;
  std::FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return false;
  auto u16 = [&](int v) { unsigned char b[2] = {static_cast<unsigned char>(v & 0xFF), static_cast<unsigned char>((v >> 8) & 0xFF)}; std::fwrite(b, 1, 2, f); };
  auto u32 = [&](int v) { unsigned char b[4] = {static_cast<unsigned char>(v & 0xFF), static_cast<unsigned char>((v >> 8) & 0xFF), static_cast<unsigned char>((v >> 16) & 0xFF), static_cast<unsigned char>((v >> 24) & 0xFF)}; std::fwrite(b, 1, 4, f); };
  std::fputc('B', f); std::fputc('M', f); u32(fileSize); u16(0); u16(0); u32(54);
  u32(40); u32(w); u32(h); u16(1); u16(24); u32(0); u32(imgSize); u32(2835); u32(2835); u32(0); u32(0);
  const unsigned char zero[3] = {0, 0, 0};
  for (int j = h - 1; j >= 0; --j) {  // BMP rows bottom-up
    for (int i = 0; i < w; ++i) {
      const auto& c = rgba[static_cast<std::size_t>(i) + static_cast<std::size_t>(w) * static_cast<std::size_t>(j)];
      const unsigned char bgr[3] = {c[2], c[1], c[0]};
      std::fwrite(bgr, 1, 3, f);
    }
    if (pad) std::fwrite(zero, 1, static_cast<std::size_t>(pad), f);
  }
  std::fclose(f);
  return true;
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

// ---- app state: a solved plate + its colorized field texture -------------------------------
struct AppState {
  std::unique_ptr<cryostudio::FieldTexture> fieldTex;
  bool hasResult{false};
  cryo::PlateSimResult result;
  int sliceK{0};
  std::string status{"Press Run to solve the sample plate."};
  cryo::PlateSimInput input;              // the case the Run button (re)solves
  std::string srcLabel{"E0 sample solve OK"};  // its status prefix (sample vs opened design)
};

// Colorize the z = sliceK slice of the result T field into nx*ny RGBA8 (viz::tempColor over the
// finite temperature range). Void/NaN voxels → a neutral gray.
std::vector<std::array<uint8_t, 4>> colorizeSlice(const cryo::PlateSimResult& r, int sliceK) {
  const int nx = r.grid.nx, ny = r.grid.ny, nz = r.grid.nz;
  std::vector<std::array<uint8_t, 4>> px(static_cast<std::size_t>(std::max(0, nx)) *
                                         static_cast<std::size_t>(std::max(0, ny)));
  if (nx <= 0 || ny <= 0 || nz <= 0) return px;
  const int k = std::min(std::max(0, sliceK), nz - 1);
  const auto range = cryo::plate::viz::finiteTempRange(r.solid, r.T);
  const double lo = range ? (*range)[0] : 0.0;
  const double hi = range ? (*range)[1] : 1.0;
  const double span = (hi > lo) ? (hi - lo) : 1.0;
  for (int j = 0; j < ny; ++j) {
    for (int i = 0; i < nx; ++i) {
      const std::size_t idx = static_cast<std::size_t>(i) +
                              static_cast<std::size_t>(nx) *
                                  (static_cast<std::size_t>(j) + static_cast<std::size_t>(ny) *
                                                                     static_cast<std::size_t>(k));
      const std::size_t dst = static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) * static_cast<std::size_t>(j);
      const float T = idx < r.T.size() ? r.T[idx] : std::nanf("");
      if (std::isfinite(T)) {
        const auto c = cryo::plate::viz::tempColor((static_cast<double>(T) - lo) / span);
        px[dst] = {static_cast<uint8_t>(std::lround(c[0] * 255)),
                   static_cast<uint8_t>(std::lround(c[1] * 255)),
                   static_cast<uint8_t>(std::lround(c[2] * 255)), 255};
      } else {
        px[dst] = {40, 40, 48, 255};  // void gray
      }
    }
  }
  return px;
}

void reuploadSlice(AppState& st) {
  if (!st.hasResult || !st.fieldTex) return;
  const auto px = colorizeSlice(st.result, st.sliceK);
  st.fieldTex->upload(st.result.grid.nx, st.result.grid.ny, px);
}

// The built-in E0 demo case: a 60x60x8 mm copper sample plate with a central 200 W load and no
// channel table (⇒ uniform-h conduction). Shared by the interactive startup solve and the
// headless --dump-field path so the two can't drift.
cryo::PlateSimInput sampleInput() {
  cryo::PlateSimInput input;
  input.mesh = cryo::plate::generateSamplePlate();
  input.voxelSize = 0.001;
  input.material.k = 390;
  input.material.name = "copper";
  input.hCoolant = 5000;
  input.Tcoolant = 250;
  input.wettedMode = cryo::WettedMode::InternalChannels;
  cryo::HeatSourceRect rect;
  rect.x = 0.01; rect.y = 0.01; rect.w = 0.04; rect.d = 0.04; rect.power = 200;
  input.load.sources.push_back(rect);
  return input;
}

// Read a Cryo Studio design file, open (DesignFile) + lower (lowerDesign) it to a PlateSimInput.
// On success returns the input; on failure returns nullopt and sets `err`. E1 designs (channels
// enabled ⇒ needsSatTable) are rejected here: building the saturation table needs a CoolProp
// build this shell does not link — the design still OPENS, but only E0 solves are wired.
std::optional<cryo::PlateSimInput> inputFromDesign(const std::string& path, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "cannot open design file: " + path; return std::nullopt; }
  std::ostringstream ss;
  ss << f.rdbuf();
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(ss.str());
  if (!opened.ok) { err = "design parse: " + opened.error; return std::nullopt; }
  const cryo::plate::DesignLowerResult low = cryo::plate::lowerDesign(design);
  if (!low.ok) { err = low.error; return std::nullopt; }
  if (low.needsSatTable) {
    err = "design enables channels (E1); this shell has no CoolProp build to construct the "
          "saturation table — only E0 (channels-off) designs solve here.";
    return std::nullopt;
  }
  err.clear();
  return low.input;
}

// Solve `input` (E0: no channels), stash the result, upload the mid-z slice, and set the status.
void runSolve(AppState& st, const cryo::PlateSimInput& input, const char* srcLabel) {
  st.result = cryo::plate::simulatePlate(input, std::nullopt);
  st.hasResult = st.result.ok;
  st.sliceK = st.result.grid.nz / 2;
  if (st.result.ok) {
    reuploadSlice(st);
    char buf[192];
    std::snprintf(buf, sizeof(buf), "%s — Tmax %.2f K, Rjc %.4f K/W, %d CG iters", srcLabel,
                  st.result.Tmax, st.result.Rjc, st.result.iterations);
    st.status = buf;
  } else {
    st.status = st.result.error ? *st.result.error : std::string("Solve failed.");
  }
}

// Build the per-frame ImGui UI: dockspace + menu + Plate/Results/Viewport/Log panels.
void buildUi(AppState& st) {
  ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

  if (ImGui::BeginMainMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      ImGui::MenuItem("Open...", nullptr, false, false);
      ImGui::MenuItem("Save", nullptr, false, false);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
      ImGui::MenuItem("About Cryo Studio", nullptr, false, false);
      ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
  }

  if (ImGui::Begin("Plate & Channels")) {
    ImGui::TextUnformatted("Sample cold plate (5-bore, 1 mm voxels, copper).");
    if (ImGui::Button("Run CHT solve (E0)")) runSolve(st, st.input, st.srcLabel.c_str());
    ImGui::TextWrapped("%s", st.status.c_str());
    if (st.hasResult) {
      int k = st.sliceK;
      if (ImGui::SliderInt("z slice", &k, 0, std::max(0, st.result.grid.nz - 1))) {
        st.sliceK = k;
        reuploadSlice(st);
      }
    }
  }
  ImGui::End();

  if (ImGui::Begin("Results")) {
    if (st.hasResult) {
      ImGui::Text("Tmax        : %.3f K", st.result.Tmax);
      ImGui::Text("TbaseAvg    : %.3f K", st.result.TbaseAvg);
      ImGui::Text("Rjc         : %.5f K/W", st.result.Rjc);
      ImGui::Text("total power : %.1f W", st.result.totalPower);
      ImGui::Text("wetted area : %.5f m^2", st.result.wettedArea);
      ImGui::Text("energy bal  : Qin %.2f / Qout %.2f W (%.2e rel)", st.result.energyBalance.Qin,
                  st.result.energyBalance.Qout, st.result.energyBalance.relError);
      ImGui::Text("CG iters    : %d (residual %.2e)", st.result.iterations, st.result.residual);
      ImGui::Text("warnings    : %zu", st.result.warnings.size());
    } else {
      ImGui::TextUnformatted("No result yet.");
    }
  }
  ImGui::End();

  if (ImGui::Begin("Viewport")) {
    if (st.hasResult && st.fieldTex && st.fieldTex->valid()) {
      const ImVec2 avail = ImGui::GetContentRegionAvail();
      const float tw = static_cast<float>(st.fieldTex->width());
      const float th = static_cast<float>(st.fieldTex->height());
      const float scale = std::min(avail.x / tw, (avail.y - 4.0f) / th);
      const ImVec2 sz(tw * (scale > 0 ? scale : 1.0f), th * (scale > 0 ? scale : 1.0f));
      ImGui::Text("temperature slice z=%d (blue=cool -> red=hot)", st.sliceK);
      ImGui::Image(st.fieldTex->textureId(), sz);
    } else {
      ImGui::TextUnformatted("Run a solve to see the temperature field.");
    }
  }
  ImGui::End();

  if (ImGui::Begin("Log")) {
    ImGui::TextUnformatted(st.status.c_str());
  }
  ImGui::End();
}

}  // namespace

int main(int argc, char** argv) {
  const Options opts = parseArgs(argc, argv);
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.headless) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  // ---- headless field dump (no window/Vulkan): solve on CPU, colorize slice, write BMP -----
  if (!opts.dumpFieldPath.empty()) {
    cryo::PlateSimInput input = sampleInput();
    if (!opts.openPath.empty()) {
      std::string err;
      std::optional<cryo::PlateSimInput> loaded = inputFromDesign(opts.openPath, err);
      if (!loaded) { std::fprintf(stderr, "dump: %s\n", err.c_str()); return 1; }
      input = std::move(*loaded);
      std::printf("opened design %s\n", opts.openPath.c_str());
    }
    const cryo::PlateSimResult r = cryo::plate::simulatePlate(input, std::nullopt);
    if (!r.ok) { std::fprintf(stderr, "dump: solve failed\n"); return 1; }
    const int k = r.grid.nz / 2;
    const auto px = colorizeSlice(r, k);
    if (!writeBmp(opts.dumpFieldPath, r.grid.nx, r.grid.ny, px)) {
      std::fprintf(stderr, "dump: BMP write failed\n");
      return 1;
    }
    std::printf("dumped %dx%d field slice z=%d to %s (Tmax %.2f K, Rjc %.4f K/W)\n", r.grid.nx,
                r.grid.ny, k, opts.dumpFieldPath.c_str(), r.Tmax, r.Rjc);
    return 0;
  }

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

  // ---- app state + an initial sample solve (so the window opens showing the field) ---------
  AppState app;
  app.fieldTex = std::make_unique<cryostudio::FieldTexture>(
      gpu->physicalDevice(), gpu->device(), gpu->queueFamily(), gpu->queue());
  // Startup case: an opened design (--open) if given + loadable, else the built-in sample.
  if (!opts.openPath.empty()) {
    std::string err;
    std::optional<cryo::PlateSimInput> loaded = inputFromDesign(opts.openPath, err);
    if (loaded) {
      app.input = std::move(*loaded);
      app.srcLabel = "Design solve OK";
      std::printf("opened design %s\n", opts.openPath.c_str());
    } else {
      app.input = sampleInput();
      app.srcLabel = "Design open failed (see console) — sample solve OK";
      std::fprintf(stderr, "open %s: %s\n", opts.openPath.c_str(), err.c_str());
    }
  } else {
    app.input = sampleInput();
  }
  runSolve(app, app.input, app.srcLabel.c_str());
  std::printf("startup solve: %s\n", app.status.c_str());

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

    buildUi(app);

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
  app.fieldTex.reset();  // RemoveTexture (ImGui backend still alive) + destroy image (device alive)
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  // ~GpuWindow: destroy swapchain helper, descriptor pool, device, surface, instance, window.
  gpu.reset();

  std::printf("shutdown clean\n");
  return 0;
}
