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
// Headless cycle modes (N5.1 — no window/Vulkan; before window creation, following the same
// early-return block style as the field/save/credits self-tests above):
//   --load-demo <id>         load a canned demo design (cryo::app::demos) into an AppState.
//                            ids: "r290-chiller-1kw", "cascade-minus45-400w". Composes with
//                            --run-cycle. With --open instead of --load-demo, the opened design
//                            is loaded via AppState::loadDesign (its graph compiled the same way).
//   --run-cycle              AppState::beginRunCycle() → SystemSpec; solve it BOTH synchronously
//                            (makeCoolPropBackend + solveSystem on the main thread) AND through
//                            the SolverThread submitCycle path; canonicalize both SystemResults to
//                            JSON and byte-compare (the async==sync gate — nonzero on mismatch).
//   --dump-results-json <p>  write the canonicalized async SystemResult to <p>.
//   --check-golden <exp.json>  gate the async SystemResult against a wasm-cpu expected fixture
//                            within the Gate C1 cycle tolerances (labels the two demo ctests).
//   Cycle modes need a CoolProp build; without it the SystemResult is error-shaped and they exit 1.
//
// The frame loop follows the canonical ImGui GLFW+Vulkan example's FrameRender/FramePresent
// pair over the ImGui_ImplVulkanH_Window helper (robust swapchain sync — we do NOT hand-roll
// it). volk is wired into the ImGui backend via ImGui_ImplVulkan_LoadFunctions (REQUIRED under
// VK_NO_PROTOTYPES). No validation layers exist on the target box.
// ============================================================================================
#include "gpu_window.hpp"
#include "field_texture.hpp"
#include "font_data.hpp"  // embedded DejaVu Sans (generated TU; see third_party/dejavu-fonts)
#include "render3d.hpp"
#include "solver_thread.hpp"
#include "ui/chrome_state.hpp"  // N5.2: ChromeState/ChromeActions + drawTopBar/drawStatusBar
#include "ui/ui_scale.hpp"      // session UI scale (Windows display-scale mirror)
#include "ui/results_view.hpp"  // N5.3: drawResultsView (Results window content)
#include "ui/builder/builder_canvas.hpp"   // N6: BuilderUiState + drawBuilderCanvas
#include "ui/builder/builder_palette.hpp"  // N6: drawBuilderPalette
#include "ui/builder/inspector.hpp"        // N6: drawInspector
#include "ui/platelab/loadmap_editor.hpp"  // N7: drawLoadMapEditor
#include "ui/platelab/plate_panels.hpp"    // N7: PlateLabUiState + the four plate-lab cards
#include "ui/workshop/workshop_view.hpp"   // N8: WorkshopViewState + drawWorkshopView
#include "win32_dialog.hpp"
#include "workshop_cli.hpp"                // N8: headless workshop modes + --auto-route
#include "workshop_renderer.hpp"           // N8: V1 offscreen instanced-Lambert pipeline

namespace cryostudio {
// workshop_renderer.cpp — the --ws-smoke handler (gpu::workshop_renderer determinism tripwire;
// declared here rather than in the pinned contract header: the smoke is a test-only entry).
int smokeWorkshopRenderer();
}  // namespace cryostudio

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <imgui_internal.h>  // DockBuilder API (per-view initial dock layouts; N5.2)

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>  // std::time/std::strftime — date-stamped default Save filename (UI boundary only)
#include <filesystem>  // basename of --import-stl (importPlateMesh's name-match rule, E4/P1)
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"  // cryo::app::AppState (N5.1 headless cycle path — COOLPROP-free)
#include "cryo/app/demos.hpp"      // cryo::app::demos / findDemo (canned demo designs)
#include "cryo/app/units.hpp"      // cryo::app::fmtQ / fmtCOP (Results placeholder KPI text; N5.2)
#include "cryo/plate/design_lower.hpp"
#include "cryo/plate/sample.hpp"
#include "cryo/plate/simulate.hpp"
#include "cryo/plate/stl.hpp"  // parseSTL (import geometry for a design's named mesh)
#include "cryo/plate/viz.hpp"
#include "credits_manifest.hpp"  // generated: kCreditsManifestJson (embedded third_party MANIFEST)
#include "design_file.hpp"       // cryo::DesignFile (core/src on cryo_core's PUBLIC include path)
#include "json_adapters.hpp"     // cryo_core: SystemSpec/SystemResult (de)serialize (ADL; canonical JSON)

#ifdef CRYO_HAVE_COOLPROP
#include "cryo/cycle/cycle.hpp"               // cryo::cycle::solveSystem (synchronous cycle gate)
#include "cryo/plate/channels/satTable.hpp"  // makeSatInterp / SatInterp / SatSample
#include "cryo/props.hpp"                     // makeCoolPropBackend, buildSatTable
#endif

#ifdef CRYO_HAVE_TEST_SUPPORT
#include "golden.hpp"  // cryo_test_support: compareWarningSets / WarningSetReport (--check-golden)
#endif

#ifdef _WIN32
#include <direct.h>  // _mkdir
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>  // glfwGetWin32Window → HWND for the native file dialogs
#endif

namespace {

// Parsed command line.
struct Options {
  bool headless{false};      // --frames given
  int frames{0};             // number of frames to render in headless mode
  std::string dumpFieldPath; // --dump-field <path.bmp>: solve, write the colorized slice, exit
  std::string dump3dPath;    // --dump-3d <path.bmp>: solve, write a 3D surface-voxel render, exit
  std::string openPath;      // --open <design.json>: solve this design instead of the sample
  std::string meshPath;      // --mesh <file.stl>: geometry for a design's named (non-sample) mesh
  bool solveAsync{false};    // --solve-async: headless SolverThread self-test (no window), exit
  bool printCredits{false};  // --credits: print the embedded third-party manifest, exit
  double camAz{35.0};        // --cam <az> <el>: 3D camera for --dump-3d + the interactive default
  double camEl{33.0};
  std::string saveRtIn;      // --save-roundtrip <in.design.json> <out.json>: headless Save test
  std::string saveRtOut;
  std::string loadDemo;      // --load-demo <id>: load a canned demo design into the AppState
  bool runCycle{false};      // --run-cycle: compile+solve the cycle (sync AND async), gate equal
  std::string dumpResultsJson;  // --dump-results-json <path>: write the canonical async SystemResult
  std::string checkGolden;   // --check-golden <expected.json>: gate the cycle result vs a fixture
  std::string checkSpec;     // --check-spec <case.json>: compiled spec == case.input, field-for-field
  std::string demoRun;       // --demo-run <id>: WINDOWED self-proof — load demo, auto-Run via the
                             // chrome action once the engine boots, open the Results view (N5.3
                             // visual-review path; composes with --frames)
  std::string dumpGraphLayout;  // --dump-graph-layout <out.json>: headless (no window) Builder
                                // canvas layout dump for the demo/design graph — node rects, pins,
                                // fitView transform, smoothstep edge corner points (N6 goldens)
  std::string checkLayout;   // --check-layout <expected.json>: byte-gate the dump vs a golden
  std::string selectNode;    // --select <node-id>: windowed review affordance — select this node
                             // after --load-demo staging so PrintWindow captures show the
                             // Inspector's per-kind editor without desktop input (N6)
  // N7 headless plate E2E (the plate_e2e_ui gate — the sample design through the NEW UI path):
  bool plateUseSample{false};    // --plate-use-sample: setPlateMesh(sample) on the AppState
  bool runPlateHeadless{false};  // --run-plate: loadDesign → beginRunPlate → prep → simulatePlate
                                 // → finishRunPlate, synchronously (with --open <design>)
  std::string dumpPlateJson;     // --dump-plate-json <p>: {"input":<solved input>,"result":<result>}
  bool checkInputVsLower{false}; // --check-input-vs-lower: new-UI-path input == lowerDesign input,
                                 // field-for-field, PRE-PREP (before quality→enthalpy on both sides)
  bool plateAsync{false};        // --plate-async: same input through SolverThread::submitPlateAuto,
                                 // byte-compare the canonical result JSON vs the sync solve
  std::string plateBackend;      // --plate-backend <cpu|gpu>: conduction engine for HEADLESS plate
                                 // solves (default cpu — every byte gate keeps its behavior). With
                                 // "gpu", ONE backend is shared by the --plate-async sync and async
                                 // sides (same-engine byte compare, single Vulkan context); no
                                 // device ⇒ exit 125 (SKIP). The WINDOWED shell always keeps the
                                 // CPU engine (volk global-dispatch constraint — see ShellState
                                 // construction) and only warns when "gpu" was requested.
  std::string plateDemo;         // --plate-demo <design.json>: WINDOWED staging for the [F] visual
                                 // review (mirror --demo-run) — load, sample mesh, Platelab, Run
  int view3d{0};                 // --view3d <layers>: WINDOWED review staging — start the plate
                                 // viewport in 3D with the z-cutoff at <layers> (0 = flag absent;
                                 // <0 = full solid). Composes with --plate-demo.
  // E4/P1 mesh-import E2E + review staging:
  std::string importStl;       // --import-stl <file.stl>: route the STL through the REAL import
                               // pipeline (parseSTL → mm→m → importPlateMesh, the web MeshPanel
                               // path — the design's saved meshImport transforms re-apply when
                               // the file's basename matches its meshName). Composes with
                               // --run-plate (headless gate) AND --plate-demo (windowed review).
  std::string checkPlateMesh;  // --check-plate-mesh WxDxH,tol (mm): assert the session mesh's
                               // bbox extents after all plate staging flags — nonzero on mismatch
  // N8 Workshop 3D (contract + dispatch model in workshop_cli.hpp; flags compose with
  // --load-demo/--open like every other headless family, and --auto-route additionally
  // composes with --run-cycle for the workshop_route_cycle gate):
  cryostudio::workshop::WorkshopCliOptions ws;
  bool wsSmoke{false};  // --ws-smoke: N8 V1 surfaceless renderer determinism tripwire (the
                        // gpu::workshop_renderer ctest; exit 125 = no device, SKIP)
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
    } else if (std::strcmp(argv[i], "--dump-3d") == 0 && i + 1 < argc) {
      o.dump3dPath = argv[++i];
    } else if (std::strcmp(argv[i], "--open") == 0 && i + 1 < argc) {
      o.openPath = argv[++i];
    } else if (std::strcmp(argv[i], "--mesh") == 0 && i + 1 < argc) {
      o.meshPath = argv[++i];
    } else if (std::strcmp(argv[i], "--solve-async") == 0) {
      o.solveAsync = true;
    } else if (std::strcmp(argv[i], "--credits") == 0) {
      o.printCredits = true;
    } else if (std::strcmp(argv[i], "--cam") == 0 && i + 2 < argc) {
      o.camAz = std::atof(argv[++i]);
      o.camEl = std::atof(argv[++i]);
    } else if (std::strcmp(argv[i], "--save-roundtrip") == 0 && i + 2 < argc) {
      o.saveRtIn = argv[++i];
      o.saveRtOut = argv[++i];
    } else if (std::strcmp(argv[i], "--load-demo") == 0 && i + 1 < argc) {
      o.loadDemo = argv[++i];
    } else if (std::strcmp(argv[i], "--run-cycle") == 0) {
      o.runCycle = true;
    } else if (std::strcmp(argv[i], "--dump-results-json") == 0 && i + 1 < argc) {
      o.dumpResultsJson = argv[++i];
    } else if (std::strcmp(argv[i], "--check-golden") == 0 && i + 1 < argc) {
      o.checkGolden = argv[++i];
    } else if (std::strcmp(argv[i], "--check-spec") == 0 && i + 1 < argc) {
      o.checkSpec = argv[++i];
    } else if (std::strcmp(argv[i], "--demo-run") == 0 && i + 1 < argc) {
      o.demoRun = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-graph-layout") == 0 && i + 1 < argc) {
      o.dumpGraphLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--check-layout") == 0 && i + 1 < argc) {
      o.checkLayout = argv[++i];
    } else if (std::strcmp(argv[i], "--select") == 0 && i + 1 < argc) {
      o.selectNode = argv[++i];
    } else if (std::strcmp(argv[i], "--plate-use-sample") == 0) {
      o.plateUseSample = true;
    } else if (std::strcmp(argv[i], "--run-plate") == 0) {
      o.runPlateHeadless = true;
    } else if (std::strcmp(argv[i], "--dump-plate-json") == 0 && i + 1 < argc) {
      o.dumpPlateJson = argv[++i];
    } else if (std::strcmp(argv[i], "--check-input-vs-lower") == 0) {
      o.checkInputVsLower = true;
    } else if (std::strcmp(argv[i], "--plate-async") == 0) {
      o.plateAsync = true;
    } else if (std::strcmp(argv[i], "--plate-backend") == 0 && i + 1 < argc) {
      o.plateBackend = argv[++i];
      if (o.plateBackend != "cpu" && o.plateBackend != "gpu") {
        // Reject rather than default: headless treats non-"gpu" as CPU, so a typo ("GPU",
        // "vulkan") would silently gut the GPU gate while it reports Passed.
        std::fprintf(stderr, "--plate-backend: expected 'cpu' or 'gpu', got '%s'\n",
                     o.plateBackend.c_str());
        std::exit(2);
      }
    } else if (std::strcmp(argv[i], "--plate-demo") == 0 && i + 1 < argc) {
      o.plateDemo = argv[++i];
    } else if (std::strcmp(argv[i], "--view3d") == 0 && i + 1 < argc) {
      o.view3d = std::atoi(argv[++i]);
      if (o.view3d == 0) o.view3d = -1;  // "--view3d 0" reads as full solid
    } else if (std::strcmp(argv[i], "--import-stl") == 0 && i + 1 < argc) {
      o.importStl = argv[++i];
    } else if (std::strcmp(argv[i], "--check-plate-mesh") == 0 && i + 1 < argc) {
      o.checkPlateMesh = argv[++i];
    } else if (std::strcmp(argv[i], "--dump-workshop") == 0 && i + 1 < argc) {
      o.ws.dumpWorkshop = argv[++i];
    } else if (std::strcmp(argv[i], "--check-workshop") == 0 && i + 1 < argc) {
      o.ws.checkWorkshop = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-image") == 0 && i + 1 < argc) {
      o.ws.wsImage = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-camera") == 0 && i + 1 < argc) {
      o.ws.wsCamera = argv[++i];
    } else if (std::strcmp(argv[i], "--auto-route") == 0) {
      o.ws.autoRoute = true;
    } else if (std::strcmp(argv[i], "--ws-e2e-dump") == 0 && i + 1 < argc) {
      o.ws.wsE2eDump = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-demo") == 0) {
      o.ws.wsDemo = true;
    } else if (std::strcmp(argv[i], "--check-route-spec") == 0 && i + 1 < argc) {
      o.ws.checkRouteSpec = argv[++i];
    } else if (std::strcmp(argv[i], "--ws-smoke") == 0) {
      o.wsSmoke = true;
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
// Parse the embedded third-party manifest once (a JSON array of dependency records). Returns an
// empty array only if the compiled-in JSON were malformed (it is validated by a ctest).
const nlohmann::json& creditsManifest() {
  static const nlohmann::json m = [] {
    try {
      return nlohmann::json::parse(cryostudio::kCreditsManifestJson);
    } catch (...) {
      return nlohmann::json::array();
    }
  }();
  return m;
}

// N5.2: the plate-lab SHELL state (window-side, UI-thread-owned) — renamed from the old local
// `AppState` to disambiguate it from the store mirror cryo::app::AppState, which now lives here as
// the `app` member. Every plate field/behavior below is byte-identical to the pre-N5.2 struct; the
// two new members (`app`, `chrome`) carry the N5.2 chrome contract (see ui/chrome_state.hpp).
struct ShellState {
  std::unique_ptr<cryostudio::FieldTexture> fieldTex;
  // N7: the plate result is authoritative in app.plate.result (the store). ShellState owns only
  // the VIEWPORT presentation state below — the GPU field texture + which slice/camera it shows.
  // The legacy solve fields (result/hasResult/input/table/srcLabel/design) are retired: the
  // interactive Run path now flows through app.beginRunPlate → SolverThread::submitPlateAuto →
  // finishRunPlate, and the File menu re-points to the AppState document flow (chrome actions).
  int sliceK{0};
  std::string status;                          // legacy status line (still written by chrome actions)
  cryostudio::SolverThread solver;             // runs solves off the UI thread (N3.3 plate + N5.1 cycle + N7 auto)
  bool showCredits{false};                     // Help > About toggles the Credits window
  bool view3d{false};                          // Viewport: 3D surface render vs the 2D z-slice
  double camAz{35.0};                          // 3D orbit camera azimuth (deg), dragged in-viewport
  double camEl{33.0};                          // 3D orbit camera elevation (deg)
  void* hwnd{nullptr};                         // GLFW window HWND, for the native file dialogs

  // N5.2 chrome integration ------------------------------------------------------------------
  cryo::app::AppState app;         // the store mirror the chrome bars READ/WRITE (view, cycle, fluids…)
  cryostudio::ui::ChromeState chrome;  // transient chrome state (engine status, load-error banner)
  bool bootReturned{false};        // takeFluids() has published a BootDone this session
  bool bootOk{false};              // that BootDone was ok (engine ready) — else chrome.engineError holds why

  // N6 Builder view --------------------------------------------------------------------------
  cryostudio::ui::BuilderUiState builder;  // canvas view transform + interaction state
  cryo::app::AppView lastView{cryo::app::AppView::Builder};  // detects tab switches INTO Builder

  // N7 Plate Lab parity ------------------------------------------------------------------------
  cryostudio::ui::PlateLabUiState platelab;  // panel + load-map transient UI state

  // N8 Workshop 3D -----------------------------------------------------------------------------
  cryostudio::ui::WorkshopViewState workshopUi;  // camera + interaction + writeback + renderer
  /// 3D-view z-cutoff in layers (web Viewport3D "Z slice ≤ …"): draw only layers < cutoff3d.
  /// -1 ⇒ full solid (and the value a new result resets to; --dump-3d always renders full).
  int cutoff3d{-1};
  /// "Remember camera view" (MeshPanel.tsx / uiPrefsStore.persistCamera). Session-scoped
  /// (recorded deviation: the web persists it in localStorage). When false, switching INTO the
  /// plate-lab view re-frames the 3D orbit camera to the defaults (the web re-frames on mount).
  bool persistCamera{false};

  /// Temperature-legend cache (web Viewport3D OverlayLegend / finiteTempRange): the finite
  /// [min, max] of the CURRENT result's T field, memoized by result identity so the O(n) scan
  /// runs once per solve, not per frame/orbit-drag. nullopt ⇒ no finite temps ⇒ no legend
  /// (the web `hasField && tempRange` presence rule).
  const void* legendKey{nullptr};
  std::optional<std::array<double, 2>> legendRange;

  /// UI scaling (View ▸ "Scale UI with Windows display", default ON). `systemScale` is the
  /// GLFW window content scale — the Windows resolution scaler (1.5 at 150%) — re-polled
  /// every frame so monitor moves re-apply. Session-scoped like persistCamera. `uiScaleDirty`
  /// defers (re)application to the TOP of the frame loop: fonts/style must never change
  /// mid-frame.
  bool scaleWithWindows{true};
  float systemScale{1.0f};
  bool uiScaleDirty{false};
};

// Apply the session UI scale: rebuild the style from its defaults at the chosen scale (the
// app's only style setup is StyleColorsDark — ScaleAllSizes on a fresh style stays
// deterministic and non-cumulative), let ImGui 1.92's dynamic-font path rasterize crisply via
// style.FontScaleDpi (no atlas rebuild), and publish the scale for the absolute-px widgets
// (cryostudio::ui::uiScale — field widths, the viewport legend). Call ONLY between frames.
void applyUiScale(ShellState& st) {
  const float s = st.scaleWithWindows ? st.systemScale : 1.0f;
  ImGuiStyle& style = ImGui::GetStyle();
  style = ImGuiStyle();
  ImGui::StyleColorsDark();
  style.ScaleAllSizes(s);
  style.FontScaleDpi = s;
  cryostudio::ui::setUiScale(s);
  st.uiScaleDirty = false;
}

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

// N7: re-upload the field texture from the AUTHORITATIVE store result (app.plate.result), not the
// retired ShellState.result. No-op until a successful solve lands. Called on a new result and on
// every viewport control change (3D toggle / slice slider / camera drag).
void reuploadSliceFromApp(ShellState& st) {
  const std::shared_ptr<const cryo::PlateSimResult> res = st.app.plate.result;
  if (!res || !res->ok || !st.fieldTex) return;
  if (st.view3d) {
    const int W = 640, H = 480;
    const std::vector<std::array<uint8_t, 4>> px =
        cryostudio::renderSurface3D(*res, W, H, st.camAz, st.camEl, st.cutoff3d);
    st.fieldTex->upload(W, H, px);
  } else {
    const std::vector<std::array<uint8_t, 4>> px = colorizeSlice(*res, st.sliceK);
    st.fieldTex->upload(res->grid.nx, res->grid.ny, px);
  }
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

#ifdef CRYO_HAVE_COOLPROP
// Build the saturation table a needsSatTable design demands (worker channelsPrep.ts port): a
// 128-knot table over [0.4·P, 1.6·P]. Channels take precedence (mirrors the web worker's
// channels-first prep dispatch): around the channel inlet pressure and, when the spec carries
// an inlet quality, resolve inletEnthalpy = hF + x·hfg from the table at the inlet pressure.
// Otherwise the flooded pool (E4/P2) is the reason: build from the pool spec's
// refrigerant/pressure (prepareFloodedRun's range — nothing to resolve, the spec is already
// SI). Throws on a bad fluid (caught by the caller). The CoolProp backend is created once
// (thread-confined to whoever calls this).
cryo::SatTable buildE1Table(cryo::PlateSimInput& input) {
  static std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
  std::vector<cryo::SimWarning> warnings;
  if (!input.channels.has_value() && input.flooded.has_value()) {
    const cryo::FloodedPoolSpec& fl = *input.flooded;
    const double pLo = 0.4 * fl.pressure;
    const double pHi = 1.6 * fl.pressure;
    return cryo::buildSatTable(*props, fl.refrigerant, pLo, pHi, 128, warnings);
  }
  cryo::ChannelFlowSpec& ch = *input.channels;
  const double pLo = 0.4 * ch.inletPressure;
  const double pHi = 1.6 * ch.inletPressure;
  cryo::SatTable table = cryo::buildSatTable(*props, ch.refrigerant, pLo, pHi, 128, warnings);
  if (ch.inletQuality.has_value()) {
    cryo::plate::SatInterp interp = cryo::plate::makeSatInterp(table);
    const cryo::plate::SatSample s = interp.at(ch.inletPressure);
    const double x = std::min(1.0, std::max(0.0, *ch.inletQuality));
    ch.inletEnthalpy = s.hF + x * s.hfg;
  }
  return table;
}
#endif

// Read a Cryo Studio design file, open (DesignFile) + lower (lowerDesign) it to a PlateSimInput.
// On success returns the input and sets `tableOut` (an E1 saturation table when the design enables
// channels, else nullopt for E0). On failure returns nullopt and sets `err`. E1 designs need a
// CoolProp build: without CRYO_HAVE_COOLPROP the design still OPENS but the channels can't be
// solved, so it is rejected with a clear message.
std::optional<cryo::PlateSimInput> inputFromDesign(const std::string& path,
                                                   const std::string& meshPath,
                                                   std::optional<cryo::SatTable>& tableOut,
                                                   std::string& err,
                                                   cryo::DesignFile* captured = nullptr) {
  tableOut.reset();
  std::ifstream f(path, std::ios::binary);
  if (!f) { err = "cannot open design file: " + path; return std::nullopt; }
  std::ostringstream ss;
  ss << f.rdbuf();
  cryo::DesignFile design;
  const cryo::DesignOpenResult opened = design.open(ss.str());
  if (!opened.ok) { err = "design parse: " + opened.error; return std::nullopt; }

  // v5 (E4/P1) guard: lowerDesign never applies plate.meshImport (those transforms are
  // app-layer state), so solving a RAW --mesh override for a design that carries non-identity
  // transforms would silently compute the wrong geometry — fail loudly instead. The
  // interactive import and --import-stl (plate-e2e/plate-demo) paths apply the transforms.
  if (!meshPath.empty()) {
    const nlohmann::ordered_json& doc = design.document();
    if (doc.contains("plate") && doc["plate"].is_object() && doc["plate"].contains("meshImport")) {
      const nlohmann::ordered_json& mi = doc["plate"]["meshImport"];
      const bool identity =
          mi.is_object() &&
          (!mi.contains("loadFace") || mi["loadFace"] == "-z") &&
          (!mi.contains("center") || mi["center"] == false) &&
          (!mi.contains("hiddenBodies") ||
           (mi["hiddenBodies"].is_array() && mi["hiddenBodies"].empty()));
      if (!identity) {
        err = "design carries mesh-import transforms (plate.meshImport) that the raw --mesh "
              "override does not apply; import the STL in the app (or use --import-stl with the "
              "plate-e2e flags) so the saved rotation/visibility/centering take effect.";
        return std::nullopt;
      }
    }
  }

  // Optional STL geometry for a design that names an imported (non-sample) mesh.
  std::optional<cryo::TriangleMesh> meshOverride;
  if (!meshPath.empty()) {
    std::ifstream mf(meshPath, std::ios::binary);
    if (!mf) { err = "cannot open mesh file: " + meshPath; return std::nullopt; }
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(mf)),
                                     std::istreambuf_iterator<char>());
    cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
    if (mesh.positions.size() < 9) { err = "mesh file has no triangles: " + meshPath; return std::nullopt; }
    meshOverride = std::move(mesh);
  }

  cryo::plate::DesignLowerResult low = cryo::plate::lowerDesign(design, std::move(meshOverride));
  if (!low.ok) { err = low.error; return std::nullopt; }
  if (low.needsSatTable) {
#ifdef CRYO_HAVE_COOLPROP
    try {
      tableOut = buildE1Table(low.input);
    } catch (const std::exception& e) {
      err = std::string("saturation-table build failed: ") + e.what();
      return std::nullopt;
    }
#else
    err = low.input.channels.has_value()
              ? "design enables channels (E1); this shell was built without CoolProp. Rebuild "
                "with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels for an E0 "
                "solve."
              : "design uses the floodedPool wetted mode (E4); this shell was built without "
                "CoolProp. Rebuild with CRYO_BUILD_COOLPROP=ON to build the pool saturation "
                "table, or switch the wetted mode.";
    return std::nullopt;
#endif
  }
  if (captured) *captured = design;  // keep the parsed document for a document-preserving Save
  err.clear();
  return low.input;
}

// --import-stl (E4/P1): parse + mm→m + route through the REAL import pipeline (the web
// MeshPanel path — importPlateMesh). The design's saved meshImport transforms re-apply exactly
// when the file's basename matches the design's meshName/expectedMeshName; a foreign name
// resets to identity (web parity). Assumes mm units, the MeshPanel default for CAD exports.
bool importStlIntoApp(cryo::app::AppState& app, const std::string& stlPath, std::string& err) {
  std::ifstream mf(stlPath, std::ios::binary);
  if (!mf) { err = "cannot open stl: " + stlPath; return false; }
  const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(mf)),
                                   std::istreambuf_iterator<char>());
  cryo::TriangleMesh mesh = cryo::plate::parseSTL(bytes);
  if (mesh.positions.size() < 9) { err = "stl has no triangles: " + stlPath; return false; }
  mesh = cryo::plate::scaleMesh(mesh, 1e-3);
  app.importPlateMesh(std::make_shared<cryo::TriangleMesh>(std::move(mesh)),
                      std::filesystem::path(stlPath).filename().string());
  err.clear();
  return true;
}


// ============================================================================================
// N5.1 headless cycle path (no window/Vulkan). Shared helpers below; the driver block lives in
// main() beside the field/save/credits self-tests.
// ============================================================================================

// Canonical SystemResult JSON: plain nlohmann::json (ADL to_json), whose object keys sort
// alphabetically — the SAME canonical form cryoparity/cycle_golden use for their byte-compare
// (determinism check `json j1 = r1; j1.dump() == j2.dump()`). Never ordered_json here.
// [[maybe_unused]]: consumed only inside the CRYO_HAVE_COOLPROP cycle path — the COOLPROP-off
// build compiles the app (rejecting the cycle solve) but never canonicalizes a result.
[[maybe_unused]] nlohmann::json canonicalSystemJson(const cryo::SystemResult& r) {
  nlohmann::json j = r;  // ADL to_json(SystemResult)
  return j;
}

// N7: canonical PlateSimInput / PlateSimResult JSON. cryo_core has NO to_json for these two (only
// their sub-objects), so — per the lane brief — build them field-for-field HERE (do NOT modify
// cryo_core), reusing the ADL adapters for the sub-objects (VoxelGridInfo/PlateMaterial/LoadMap/
// ChannelFlowSpec/SimWarning/PlateChannelsResult). Plain nlohmann::json ⇒ keys sort alphabetically
// on dump(), so the same value serializes to the same bytes (the --dump-plate-json determinism
// gate + the --plate-async async==sync byte compare). NaN encodes as null (the T-field contract).
// provenance is deliberately omitted (report-only; not part of the byte gate).
[[maybe_unused]] nlohmann::json canonicalPlateInputJson(const cryo::PlateSimInput& in) {
  nlohmann::json j;
  j["mesh"] = {{"positions", in.mesh.positions}};  // TriangleMesh has no adapter — inline positions
  j["voxelSize"] = in.voxelSize;
  j["material"] = in.material;  // ADL PlateMaterial
  j["hCoolant"] = in.hCoolant;
  j["Tcoolant"] = in.Tcoolant;
  j["wettedMode"] = std::string(cryo::toString(in.wettedMode));
  j["floodLevel"] =  // v5 (E4/P1); both UI and lower paths set it (web-default fallback 0.5)
      in.floodLevel.has_value() ? nlohmann::json(*in.floodLevel) : nlohmann::json(nullptr);
  j["floodVaporH"] =  // v5 amendment (E4/P2); both paths set it (canonical-absent ⇒ 0.0)
      in.floodVaporH.has_value() ? nlohmann::json(*in.floodVaporH) : nlohmann::json(nullptr);
  if (in.flooded.has_value()) {  // E4/P2 runtime pool spec; no ADL adapter — inline
    nlohmann::json fl{{"refrigerant", in.flooded->refrigerant},
                      {"pressure", in.flooded->pressure}};
    if (in.flooded->chargeInverse.has_value()) {  // E4/P3 M2
      const cryo::FloodedChargeInverse& ci = *in.flooded->chargeInverse;
      fl["chargeInverse"] = {{"commandedKg", ci.commandedKg},
                             {"externalInventoryKg", ci.externalInventoryKg},
                             {"mdotTotal", ci.mdotTotal}};
    }
    j["flooded"] = std::move(fl);
  } else {
    j["flooded"] = nlohmann::json(nullptr);
  }
  j["load"] = in.load;  // ADL LoadMap
  j["hAmbient"] = in.hAmbient.has_value() ? nlohmann::json(*in.hAmbient) : nlohmann::json(nullptr);
  j["Tambient"] = in.Tambient.has_value() ? nlohmann::json(*in.Tambient) : nlohmann::json(nullptr);
  j["maxIterations"] =
      in.maxIterations.has_value() ? nlohmann::json(*in.maxIterations) : nlohmann::json(nullptr);
  j["tolerance"] = in.tolerance.has_value() ? nlohmann::json(*in.tolerance) : nlohmann::json(nullptr);
  j["channels"] =
      in.channels.has_value() ? nlohmann::json(*in.channels) : nlohmann::json(nullptr);  // ADL
  return j;
}

[[maybe_unused]] nlohmann::json canonicalPlateResultJson(const cryo::PlateSimResult& r) {
  nlohmann::json j;
  j["ok"] = r.ok;
  j["grid"] = r.grid;    // ADL VoxelGridInfo
  j["solid"] = r.solid;  // vector<uint8_t> → JSON array of ints
  j["T"] = r.T;          // vector<float>; non-finite (void voxels) → null on dump
  j["Tmax"] = r.Tmax;
  j["TmaxLocation"] = r.TmaxLocation;  // array<double,3>
  j["TbaseAvg"] = r.TbaseAvg;
  j["Rjc"] = r.Rjc;
  j["totalPower"] = r.totalPower;
  j["wettedArea"] = r.wettedArea;
  j["energyBalance"] = {{"Qin", r.energyBalance.Qin},
                        {"Qout", r.energyBalance.Qout},
                        {"relError", r.energyBalance.relError}};
  j["iterations"] = r.iterations;
  j["residual"] = r.residual;
  j["warnings"] = r.warnings;  // ADL vector<SimWarning>
  j["error"] = r.error.has_value() ? nlohmann::json(*r.error) : nlohmann::json(nullptr);
  j["channels"] =
      r.channels.has_value() ? nlohmann::json(*r.channels) : nlohmann::json(nullptr);  // ADL
  if (r.flooded.has_value()) {  // E4/P3 M2 — key present IFF chargeInverse ran (web-parity
    const cryo::FloodedChargeResult& f = *r.flooded;  // elision: absent stays absent)
    j["flooded"] = {{"levelFraction", f.levelFraction},   {"levelHeightM", f.levelHeightM},
                    {"swellFraction", f.swellFraction},   {"liquidMassKg", f.liquidMassKg},
                    {"vaporMassKg", f.vaporMassKg},       {"chfRatio", f.chfRatio},
                    {"outerIterations", f.outerIterations}, {"converged", f.converged}};
  }
  if (r.contactSources.has_value()) {  // E5/α — key present IFF any rect carried
    nlohmann::json arr = nlohmann::json::array();  // contactResistance (web-parity elision;
    for (const cryo::ContactSourceResult& c : *r.contactSources) {  // no ADL adapter — inline)
      nlohmann::json e{{"TbaseAvg", c.TbaseAvg},
                       {"appliedPower", c.appliedPower},
                       {"contactResistance", c.contactResistance},
                       {"junctionTemp", c.junctionTemp}};
      if (c.label.has_value()) e["label"] = *c.label;  // absent label ⇒ key absent (web rule)
      arr.push_back(std::move(e));
    }
    j["contactSources"] = std::move(arr);
  }
  return j;
}

// Load the cycle source into an AppState: --load-demo <id> (cryo::app::demos → setGraph) takes
// precedence; else --open <design.json> (AppState::loadDesign). Returns false + sets `err` on a
// bad id / unreadable / unparseable design. The compiled graph is produced later by beginRunCycle.
bool loadCycleAppState(cryo::app::AppState& st, const std::string& demoId, const std::string& openPath,
                       std::string& err) {
  if (!demoId.empty()) {
    const cryo::app::DemoDesign* demo = cryo::app::findDemo(demoId);
    if (demo == nullptr) {
      err = "unknown demo id '" + demoId + "' (expected r290-chiller-1kw or cascade-minus45-400w)";
      return false;
    }
    st.setGraph(demo->nodes, demo->edges);  // copies (setGraph takes by value + moves)
    return true;
  }
  if (!openPath.empty()) {
    std::ifstream f(openPath, std::ios::binary);
    if (!f) { err = "cannot open design file: " + openPath; return false; }
    std::ostringstream ss;
    ss << f.rdbuf();
    cryo::app::AppState::LoadResult lr = st.loadDesign(ss.str());
    if (!lr.ok) { err = "design load: " + lr.error; return false; }
    return true;
  }
  err = "no cycle source: pass --load-demo <id> or --open <design.json>";
  return false;
}

#ifdef CRYO_HAVE_TEST_SUPPORT
// Gate the native cycle result JSON against a wasm-cpu expected fixture within the Gate C1 cycle
// tolerances. This is a deliberate LOCAL DUPLICATION of cycle_golden_test.cpp's gateLoop body
// (same tolerances, same traversal) — extracting it into cryo_test_support would require adding
// gate-orchestration types to the [F]-owned golden.hpp, which port work must not do; the shared
// *primitives* (loadJsonFile, compareWarningSets) ARE reused (cryoparity documents this pattern).
// `gotResult` is canonicalSystemJson(result); `expectedDoc` is the fixture's `result` object.
// Prints each failure and returns false on any hard miss (warnings, scalars, per-loop, state).
bool gateCycleGolden(const nlohmann::json& gotResult, const nlohmann::json& expectedResult) {
  // Gate C1 tolerances — IDENTICAL to cycle_golden_test.cpp.
  constexpr double kRelScalar = 5e-4;    // ±0.05% — mdot/Q*/W/COP/Pe/Pc/P1/P2, state h/s/rho
  constexpr double kAbsTK = 0.02;        // ±0.02 K — state-point T
  constexpr double kAbsX = 0.001;        // ±0.001 — state 4 quality
  constexpr double kRelLineDrop = 1e-3;  // ±0.1% — lineDrops per role
  bool ok = true;

  auto relFail = [&](const std::string& field, double exp, double got, double tol) {
    const double denom = std::fabs(exp);
    const double relErr = denom > 0 ? std::fabs(got - exp) / denom : (got == exp ? 0.0 : 1e300);
    if (!(relErr <= tol)) {
      std::fprintf(stderr, "  [scalar] %s exp=%.10g got=%.10g relErr=%.3e tol=%.3e\n",
                   field.c_str(), exp, got, relErr, tol);
      ok = false;
    }
  };
  auto absFail = [&](const std::string& field, double exp, double got, double tol) {
    const double absErr = std::fabs(got - exp);
    if (!(absErr <= tol)) {
      std::fprintf(stderr, "  [abs] %s exp=%.10g got=%.10g absErr=%.3e tol=%.3e\n", field.c_str(),
                   exp, got, absErr, tol);
      ok = false;
    }
  };
  auto structFail = [&](bool cond, const std::string& note) {
    if (!cond) { std::fprintf(stderr, "  [struct] %s\n", note.c_str()); ok = false; }
  };

  // ---- ok flag ----
  structFail(gotResult.at("ok").get<bool>(), "native solve not ok");
  structFail(expectedResult.at("ok").get<bool>() == gotResult.at("ok").get<bool>(),
             "ok mismatch vs expected");

  // ---- system-level scalars ----
  relFail("netCapacity", expectedResult.at("netCapacity").get<double>(),
          gotResult.at("netCapacity").get<double>(), kRelScalar);
  relFail("systemCOP", expectedResult.at("systemCOP").get<double>(),
          gotResult.at("systemCOP").get<double>(), kRelScalar);
  if (expectedResult.contains("cascadeQ")) {
    structFail(gotResult.contains("cascadeQ"), "cascadeQ expected present, native absent");
    if (gotResult.contains("cascadeQ"))
      relFail("cascadeQ", expectedResult.at("cascadeQ").get<double>(),
              gotResult.at("cascadeQ").get<double>(), kRelScalar);
  }

  // ---- warning multiset (system-level, order-normalized) — reuse the shared comparator ----
  auto warnPairs = [](const nlohmann::json& warnings) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& w : warnings)
      out.emplace_back(w.at("code").get<std::string>(), w.at("severity").get<std::string>());
    return out;
  };
  const cryo::testing::WarningSetReport wrep = cryo::testing::compareWarningSets(
      warnPairs(expectedResult.at("warnings")), warnPairs(gotResult.at("warnings")));
  structFail(wrep.pass, "system warning multiset: " + wrep.describe());

  // ---- per-loop ----
  const nlohmann::json& expLoops = expectedResult.at("loops");
  const nlohmann::json& gotLoops = gotResult.at("loops");
  structFail(gotLoops.size() == expLoops.size(),
             "loop count: expected " + std::to_string(expLoops.size()) + " native " +
                 std::to_string(gotLoops.size()));
  const std::size_t nLoops = std::min(expLoops.size(), gotLoops.size());
  auto findState = [](const nlohmann::json& sps, const std::string& id) -> const nlohmann::json* {
    for (const auto& p : sps)
      if (p.at("id").get<std::string>() == id) return &p;
    return nullptr;
  };
  for (std::size_t i = 0; i < nLoops; i++) {
    const nlohmann::json& eL = expLoops[i];
    const nlohmann::json& gL = gotLoops[i];
    const std::string pfx = eL.at("loopId").get<std::string>() + ".";
    for (const char* f : {"massFlow", "Qevap", "Qcond", "Wcomp", "COP", "Pe", "Pc"})
      relFail(pfx + f, eL.at(f).get<double>(), gL.at(f).get<double>(), kRelScalar);
    for (const char* f : {"P1", "P2"}) {
      if (eL.contains(f)) {
        structFail(gL.contains(f), pfx + std::string(f) + " expected present, native absent");
        if (gL.contains(f)) relFail(pfx + f, eL.at(f).get<double>(), gL.at(f).get<double>(), kRelScalar);
      } else {
        structFail(!gL.contains(f), pfx + std::string(f) + " expected absent, native present");
      }
    }
    for (const auto& ep : eL.at("statePoints")) {
      const std::string id = ep.at("id").get<std::string>();
      const nlohmann::json* gp = findState(gL.at("statePoints"), id);
      structFail(gp != nullptr, pfx + "point " + id + " present");
      if (!gp) continue;
      absFail(pfx + "sp" + id + ".T", ep.at("T").get<double>(), gp->at("T").get<double>(), kAbsTK);
      for (const char* f : {"h", "s", "rho"})
        relFail(pfx + "sp" + id + "." + f, ep.at(f).get<double>(), gp->at(f).get<double>(), kRelScalar);
      const bool eNull = ep.at("quality").is_null();
      const bool gNull = gp->at("quality").is_null();
      structFail(eNull == gNull, pfx + "sp" + id + ".x nullness mismatch");
      if (id == "4" && !eNull && !gNull)
        absFail(pfx + "sp4.x", ep.at("quality").get<double>(), gp->at("quality").get<double>(), kAbsX);
    }
    if (eL.contains("lineDrops")) {
      structFail(gL.contains("lineDrops"), pfx + "lineDrops present");
      if (gL.contains("lineDrops")) {
        for (const char* role : {"suction", "discharge", "liquid", "twoPhase"})
          relFail(pfx + "lineDrops." + role, eL.at("lineDrops").at(role).get<double>(),
                  gL.at("lineDrops").at(role).get<double>(), kRelLineDrop);
      }
    }
    if (eL.contains("charge")) {
      structFail(gL.contains("charge"), pfx + "charge present");
      if (gL.contains("charge")) {
        relFail(pfx + "charge.total", eL.at("charge").at("total").get<double>(),
                gL.at("charge").at("total").get<double>(), kRelScalar);
      }
    }
  }
  return ok;
}
#endif  // CRYO_HAVE_TEST_SUPPORT

// ============================================================================================
// N5.2 shell chrome integration (top bar + status bar + per-view docking). The chrome bars READ
// st.app / st.chrome and drive their side effects through the ChromeActions callbacks below —
// the exact web split (TopBar.tsx dispatches store actions; the shell wires them to the solver
// thread + native file dialogs). All solve/save/load side effects stay in the shell.
// ============================================================================================

// Date-stamped default Save filename, mirroring the web saveDesignFile: `cryo-studio-YYYY-MM-DD.
// cryostudio.json` (TopBar.tsx: new Date().toISOString().slice(0,10)). Local-date stamping is a
// UI-boundary nicety (the default text in the Save dialog only) — it NEVER reaches solver/app
// state, so the determinism policy is untouched. std::time/std::strftime are display-only here.
std::string dateStampedSaveName() {
  std::time_t now = std::time(nullptr);
  char buf[32] = {0};
  std::tm tmv{};
#ifdef _WIN32
  localtime_s(&tmv, &now);
#else
  if (const std::tm* p = std::localtime(&now)) tmv = *p;
#endif
  char stamp[16] = {0};
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d", &tmv);
  std::snprintf(buf, sizeof(buf), "cryo-studio-%s.cryostudio.json", stamp);
  return std::string(buf);
}

// Build the ChromeActions surface the TopBar invokes. Constructed fresh each frame (cheap —
// std::function over lambdas capturing &st; no per-frame allocation of note): keeps the wiring
// beside the shell state it mutates and avoids any lifetime coupling to a persistent object.
cryostudio::ui::ChromeActions makeChromeActions(ShellState& st) {
  cryostudio::ui::ChromeActions actions;

  // onRun — web runCycle(): beginRunCycle() compiles the graph. On a compile failure the store
  // already holds compileErrors (the status bar surfaces the chip; do nothing else — web parity,
  // appStore.ts:562 early return). Else submit the spec to the solver thread with one dome wanted
  // per loop refrigerant (mirrors the web dome fetch), and let the main-loop poll finish it.
  actions.onRun = [&st]() {
    std::optional<cryo::SystemSpec> spec = st.app.beginRunCycle();
    if (!spec.has_value()) return;  // compile failed — compileErrors already set (web early return)
    std::vector<std::string> domesWanted;
    for (const cryo::LoopSpec& lp : spec->loops) domesWanted.push_back(lp.refrigerant);
    st.solver.submitCycle(*spec, std::move(domesWanted), "ui-run");
  };

  // onSaveDesign — web handleSave(): native save dialog (date-stamped default) → write the store's
  // serialized design bytes to the chosen path (binary, byte-exact — serializeDesign is document-
  // preserving). This is the NEW AppState document flow; the File menu's plate-design Save is a
  // separate flow (see the coexistence note in buildUi).
  actions.onSaveDesign = [&st]() {
    std::optional<std::string> path = cryostudio::saveDesignDialog(st.hwnd, dateStampedSaveName());
    if (!path.has_value()) return;
    const std::string bytes = st.app.serializeDesign();
    std::ofstream out(*path, std::ios::binary);
    if (out) {
      out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
      st.status = out ? ("Saved design " + *path) : ("Save failed: " + *path);
    } else {
      st.status = "Save failed: " + *path;
    }
  };

  // onLoadDesign — web handleFileChosen(): native open dialog → read bytes → AppState::loadDesign.
  // On failure raise the transient TopBar banner (chrome.loadError + a 6 s ImGui::GetTime deadline,
  // matching the web setTimeout(…, 6000)); on success clear the banner and switch to Builder
  // (TopBar.tsx: setView('builder')).
  actions.onLoadDesign = [&st]() {
    std::optional<std::string> path = cryostudio::openDesignDialog(st.hwnd);
    if (!path.has_value()) return;
    std::ifstream f(*path, std::ios::binary);
    if (!f) {
      st.chrome.loadError = "cannot open file: " + *path;
      st.chrome.loadErrorUntil = ImGui::GetTime() + 6.0;
      return;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    cryo::app::AppState::LoadResult lr = st.app.loadDesign(ss.str());
    if (!lr.ok) {
      st.chrome.loadError = lr.error;
      st.chrome.loadErrorUntil = ImGui::GetTime() + 6.0;
    } else {
      st.chrome.loadError.clear();
      st.app.setView(cryo::app::AppView::Builder);
    }
  };

  // onLoadDemo — web loadDemo(): findDemo(id) → setGraph(copies of the demo nodes/edges) → Builder.
  // The demo objects are canonical singletons (demos()); pass COPIES so a reload never aliases them
  // (the web deep-clones via structuredClone). setGraph takes its vectors BY VALUE, so handing it
  // fresh copies of demo->nodes/edges gives it independent storage to move from.
  actions.onLoadDemo = [&st](const std::string& demoId) {
    const cryo::app::DemoDesign* demo = cryo::app::findDemo(demoId);
    if (demo == nullptr) return;
    st.app.setGraph(demo->nodes, demo->edges);  // copies (setGraph is by-value + moves internally)
    st.app.setView(cryo::app::AppView::Builder);
  };

  return actions;
}

// Per-view initial dock layout, rebuilt through the DockBuilder API when the layout-version marker
// changes or on first sight of a view's dockspace (the plan requires the marker). Bumping the
// marker forces every view's default arrangement to be re-seeded on next run. The layouts are kept
// minimal + robust. Persisted user docking (imgui.ini) still wins after the first seed —
// DockBuilder only writes the DEFAULT nodes into an empty dockspace.
// v2 (N7): the plate-lab view became the single "Plate Lab" window (the web three-column grid
// lives INSIDE it, like the Builder) — the five-window classic arrangement is gone, so seeded
// v1 trees must be rebuilt.
constexpr int kDockLayoutVersion = 2;

// Seed the default node tree for `view` under `dockspaceId` over `workArea`. Called only when a
// (re)build is due. Splits are chosen per view; unknown views get a single full-area node.
void buildDefaultDockLayout(cryo::app::AppView view, ImGuiID dockspaceId, const ImVec2& workAreaSize) {
  ImGui::DockBuilderRemoveNode(dockspaceId);
  // ImGuiDockNodeFlags_DockSpace lives in the private enum; PassthruCentralNode is applied on the
  // DockSpace() call below, so seed the node with just the (int-cast) dockspace flag to dodge the
  // deprecated cross-enum-OR warning (-Werror=deprecated-enum-enum-conversion).
  ImGui::DockBuilderAddNode(dockspaceId, static_cast<ImGuiDockNodeFlags>(ImGuiDockNodeFlags_DockSpace));
  ImGui::DockBuilderSetNodeSize(dockspaceId, workAreaSize);

  switch (view) {
    case cryo::app::AppView::Platelab: {
      // N7: one window — the web three-column grid renders inside it (drawPlateLabView).
      ImGui::DockBuilderDockWindow("Plate Lab", dockspaceId);
      break;
    }
    case cryo::app::AppView::Results: {
      ImGui::DockBuilderDockWindow("Results", dockspaceId);
      break;
    }
    case cryo::app::AppView::Builder: {
      ImGui::DockBuilderDockWindow("Builder", dockspaceId);
      break;
    }
    case cryo::app::AppView::Workshop: {
      ImGui::DockBuilderDockWindow("Workshop", dockspaceId);
      break;
    }
  }
  ImGui::DockBuilderFinish(dockspaceId);
}

// Draw a dockspace for the active view over the work area between the top/status bars, seeding its
// default layout once per (view, layout-version). Each view gets its OWN dockspace id so switching
// views swaps the whole panel set and its saved arrangement independently (per-view docking).
// Returns the dockspace id so the caller's per-view windows dock into it.
ImGuiID drawViewDockspace(cryo::app::AppView view) {
  // One stable id per view (folded with the marker so a version bump seeds a fresh node tree).
  char idName[48];
  std::snprintf(idName, sizeof(idName), "##CryoDock_%s_v%d", cryo::app::toString(view), kDockLayoutVersion);
  const ImGuiID dockspaceId = ImGui::GetID(idName);

  // Cover the viewport work area (already shrunk by the top/status side bars).
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->WorkPos);
  ImGui::SetNextWindowSize(vp->WorkSize);
  ImGui::SetNextWindowViewport(vp->ID);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  const ImGuiWindowFlags hostFlags =
      ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
      ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
      ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground;
  char hostName[48];
  std::snprintf(hostName, sizeof(hostName), "##CryoDockHost_%s", cryo::app::toString(view));
  ImGui::Begin(hostName, nullptr, hostFlags);
  ImGui::PopStyleVar(3);

  // Seed the default layout when this dockspace node does not yet exist (first run for this view /
  // after a layout-version bump / cleared imgui.ini). Existing (user-arranged) nodes are left alone.
  if (ImGui::DockBuilderGetNode(dockspaceId) == nullptr) {
    buildDefaultDockLayout(view, dockspaceId, vp->WorkSize);
  }
  ImGui::DockSpace(dockspaceId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);
  ImGui::End();
  return dockspaceId;
}

// Centre viewport: the native 2D-slice / 3D-orbit temperature painter (N4.4) with the point
// probe, plus the view toggles that used to live in the legacy "Plate & Channels" panel (the
// web keeps its view controls inside Viewport3D too). N7 scope note (plan of record): the web
// three.js viewport (overlay modes, port ghosts) is NOT ported — this stays the proven native
// painter. Two deviations since closed: the 3D z-cutoff (N7.3) and the temperature color
// legend (2026-07-10, drawPlateLegend below — the web OverlayLegend's temperature variant;
// the channels/quality/h legend variants stay unported with their overlay modes). [F]-mount
// (N7.0) still reads the legacy ShellState result fields; Lane D re-points the solve poll at
// the authoritative store (app.plate) and retires them.

// Temperature legend overlaid on the field image's bottom-right corner — a 1:1 mirror of the
// web OverlayLegend temperature variant + .vp-legend/.vp-grad CSS (Viewport3D.tsx:613-619,
// platelab.css:375-397): "<fmtT(min)>  [140×10 gradient]  <fmtT(max)>", 8 px gaps, 6×10 px
// padding, translucent rgba(8,12,18,0.72) pill inset 10 px, theme border/text. The strip is
// three AddRectFilledMultiColor segments sampling viz::tempColor at its knots (0, 1/3, 2/3, 1
// = blue, cyan, yellow, red) — identical stops to the web's linear-gradient, and tied to the
// real ramp so a ramp change can never desync the legend. Recorded deviations: the strip's
// 5 px corner radius is not reproduced (ImGui multicolor rects are square) and the label uses
// the app font (web: 11 px).
void drawPlateLegend(ImVec2 imgPos, ImVec2 imgSize, const std::array<double, 2>& range) {
  const std::string lo = cryo::app::fmtT(range[0]);
  const std::string hi = cryo::app::fmtT(range[1]);
  const ImVec2 loSz = ImGui::CalcTextSize(lo.c_str());
  const ImVec2 hiSz = ImGui::CalcTextSize(hi.c_str());
  const float us = cryostudio::ui::uiScale();  // CSS px × devicePixelRatio, the web's own rule
  const float gradW = 140.0f * us, gradH = 10.0f * us, gap = 8.0f * us, padX = 10.0f * us,
              padY = 6.0f * us;
  const float inset = 10.0f * us;
  const float rowH = std::max(gradH, std::max(loSz.y, hiSz.y));
  const ImVec2 pillSz(loSz.x + gap + gradW + gap + hiSz.x + 2 * padX, rowH + 2 * padY);
  const ImVec2 p1(imgPos.x + imgSize.x - inset, imgPos.y + imgSize.y - inset);  // pill max
  const ImVec2 p0(p1.x - pillSz.x, p1.y - pillSz.y);                            // pill min
  if (p0.x < imgPos.x || p0.y < imgPos.y) return;  // image too small for the overlay

  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(p0, p1, IM_COL32(8, 12, 18, 184), 6.0f * us);  // rgba(8,12,18,0.72), --radius
  dl->AddRect(p0, p1, ImGui::GetColorU32(ImGuiCol_Border), 6.0f * us);
  const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
  float x = p0.x + padX;
  const float midY = p0.y + padY + rowH * 0.5f;
  dl->AddText(ImVec2(x, midY - loSz.y * 0.5f), text, lo.c_str());
  x += loSz.x + gap;
  const auto knot = [](double t) {
    const cryo::plate::viz::Color3 c = cryo::plate::viz::tempColor(t);
    return IM_COL32(static_cast<int>(c[0] * 255.0 + 0.5), static_cast<int>(c[1] * 255.0 + 0.5),
                    static_cast<int>(c[2] * 255.0 + 0.5), 255);
  };
  const float y0 = midY - gradH * 0.5f, y1 = midY + gradH * 0.5f;
  for (int s = 0; s < 3; ++s) {
    const float sx0 = x + gradW * (static_cast<float>(s) / 3.0f);
    const float sx1 = x + gradW * (static_cast<float>(s + 1) / 3.0f);
    const ImU32 cl = knot(s / 3.0);
    const ImU32 cr = knot((s + 1) / 3.0);
    dl->AddRectFilledMultiColor(ImVec2(sx0, y0), ImVec2(sx1, y1), cl, cr, cr, cl);
  }
  x += gradW + gap;
  dl->AddText(ImVec2(x, midY - hiSz.y * 0.5f), text, hi.c_str());
}

void drawPlateViewport(ShellState& st) {
  // N7: the result is authoritative in the store (app.plate.result). The fieldTex is uploaded from
  // it by the frame poll on arrival + on every control change here.
  const std::shared_ptr<const cryo::PlateSimResult> res = st.app.plate.result;
  const bool haveResult = res && res->ok;
  // Legend range memo — one O(n) scan per new result (identity-keyed; slider/orbit changes
  // reuse it). Same full-field finite range BOTH painters normalize their colors with
  // (colorizeSlice + render3d call viz::finiteTempRange over the identical inputs), so one
  // legend serves the 2D slice and the 3D surface alike.
  if (haveResult && res.get() != st.legendKey) {
    st.legendKey = res.get();
    st.legendRange = cryo::plate::viz::finiteTempRange(res->solid, res->T);
  }
  if (haveResult) {
    if (ImGui::Checkbox("3D surface view", &st.view3d)) reuploadSliceFromApp(st);
    if (!st.view3d) {
      int k = st.sliceK;
      if (ImGui::SliderInt("z slice", &k, 0, std::max(0, res->grid.nz - 1))) {
        st.sliceK = k;
        reuploadSliceFromApp(st);
      }
    } else {
      // 3D z-cutoff (web Viewport3D "Z slice ≤ {mm}"): the slider stays LIVE in 3D — it cuts
      // the solid open at a layer, exposing the interior field (count = cumByLayer[layers]).
      // Pre-N7.3 the control was hidden in 3D (the legacy painter had no cutoff), which read
      // as the slider being "deactivated" vs the web.
      const int nz = std::max(1, res->grid.nz);
      int layers = st.cutoff3d < 0 ? nz : std::clamp(st.cutoff3d, 1, nz);
      if (ImGui::SliderInt("##zcutoff", &layers, 1, nz)) {
        st.cutoff3d = (layers >= nz) ? -1 : layers;  // full ⇒ back to the -1 sentinel
        reuploadSliceFromApp(st);
      }
      ImGui::SameLine();
      const double zTop = res->grid.origin[2] + layers * res->grid.dx;
      ImGui::Text("Z slice ≤ %s", cryo::app::fmtMm(zTop, 1).c_str());
    }
  }
  if (haveResult && st.fieldTex && st.fieldTex->valid()) {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float tw = static_cast<float>(st.fieldTex->width());
    const float th = static_cast<float>(st.fieldTex->height());
    const float scale = std::min(avail.x / tw, (avail.y - 4.0f * cryostudio::ui::uiScale()) / th);
    const ImVec2 sz(tw * (scale > 0 ? scale : 1.0f), th * (scale > 0 ? scale : 1.0f));
    if (st.view3d)
      ImGui::TextUnformatted("3D surface voxels (temperature; drag to rotate)");
    else
      ImGui::Text("temperature slice z=%d (blue=cool -> red=hot)", st.sliceK);
    const ImVec2 imgPos = ImGui::GetCursorScreenPos();
    ImGui::Image(st.fieldTex->textureId(), sz);
    // Temperature legend (web `hasField && tempRange` presence rule): only over a live field
    // with at least one finite temperature. Pure draw-list overlay — never affects the image
    // item's hover state, so the orbit-drag and probe below are untouched.
    if (st.legendRange.has_value()) drawPlateLegend(imgPos, sz, *st.legendRange);
    // 3D: left-drag over the image orbits the camera (az/el), re-rendering the surface voxels.
    if (st.view3d && ImGui::IsItemHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      const ImVec2 d = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
      st.camAz += d.x * 0.4;
      st.camEl = std::clamp(st.camEl - static_cast<double>(d.y) * 0.4, 5.0, 87.0);
      ImGui::ResetMouseDragDelta(ImGuiMouseButton_Left);
      reuploadSliceFromApp(st);
    }
    // Point probe (N4.4): hovering the 2D slice reads the voxel temperature under the cursor via
    // the CPU-side probePoint (no GPU readback). The slice texture is row-major with j=0 at top.
    // Only meaningful for the 2D slice (the 3D render is a projected view, not a voxel grid).
    if (!st.view3d && ImGui::IsItemHovered() && sz.x > 0 && sz.y > 0) {
      const ImVec2 mp = ImGui::GetMousePos();
      const int i = static_cast<int>((mp.x - imgPos.x) / sz.x * static_cast<float>(res->grid.nx));
      const int j = static_cast<int>((mp.y - imgPos.y) / sz.y * static_cast<float>(res->grid.ny));
      const std::array<double, 3> p{
          res->grid.origin[0] + (i + 0.5) * res->grid.dx,
          res->grid.origin[1] + (j + 0.5) * res->grid.dx,
          res->grid.origin[2] + (st.sliceK + 0.5) * res->grid.dx};
      const double t = cryo::plate::viz::probePoint(res->grid, res->T, p);
      if (std::isfinite(t)) ImGui::Text("probe (%d,%d,%d): %.2f K", i, j, st.sliceK, t);
      else ImGui::Text("probe (%d,%d,%d): void", i, j, st.sliceK);
    }
  } else {
    ImGui::TextUnformatted("Run a solve to see the temperature field.");
  }
}

// PlateLabActions wiring (the ChromeActions pattern — constructed fresh each frame): ONLY the
// shell services the panels cannot own — the STL open dialog (hwnd) and the Run submission
// (solver thread). Everything else the panels drive through the store directly.
cryostudio::ui::PlateLabActions makePlateLabActions(ShellState& st) {
  cryostudio::ui::PlateLabActions actions;
  actions.openStlDialog = [&st]() {
    return cryostudio::openFileDialog(
        st.hwnd, {{"STL mesh (*.stl)", "*.stl"}, {"All files (*.*)", "*.*"}});
  };
  actions.runPlate = [&st]() {
    // Authoritative run path (web runPlate): beginRunPlate() assembles the PlateSimInput from the
    // store (nullopt = no mesh, the web early return) and flips plate.running; the solver worker
    // builds the sat table + resolves inlet quality ("the worker owns props") and solves. The
    // frame poll routes the result through finishRunPlate and forwards progress via
    // setPlateProgress.
    std::optional<cryo::PlateSimInput> in = st.app.beginRunPlate();
    if (in) st.solver.submitPlateAuto(std::move(*in), "plate-ui");
  };
  return actions;
}

// The plate-lab view (N7): ONE dockable "Plate Lab" window mirroring the web's three-column
// grid — platelab.css `.platelab`: 300px | minmax(0,1fr) | 400px, gap/padding 10px, with the
// ≤1200px breakpoint dropping the columns to 260/340 (applied here on the window's content
// width — the closest native analogue of the page-width media query). Card content is owned
// by ui/platelab/{plate_panels,loadmap_editor}.cpp per their [F] contracts; the centre column
// is the native viewport above. Replaces the legacy five-window set (Plate & Channels /
// Viewport / Plate Results / Warnings / Log): warnings render inside the Results card and the
// status line lives in the N5.2 status bar, exactly like the web.
void drawPlateLabView(ShellState& st) {
  const float us = cryostudio::ui::uiScale();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f * us, 10.0f * us));
  const bool open = ImGui::Begin("Plate Lab");
  ImGui::PopStyleVar();
  if (open) {
    const bool narrow = ImGui::GetContentRegionAvail().x < 1200.0f * us;
    const float kLeftW = (narrow ? 260.0f : 300.0f) * us;
    const float kRightW = (narrow ? 340.0f : 400.0f) * us;
    const float kGap = 10.0f * us;
    const cryostudio::ui::PlateLabActions actions = makePlateLabActions(st);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kGap, 0.0f));

    if (ImGui::BeginChild("platelab-left", ImVec2(kLeftW, 0))) {
      cryostudio::ui::drawGeometryPanel(st.app, st.platelab, actions, st.persistCamera);
      cryostudio::ui::drawPlateSimPanel(st.app, st.platelab, actions);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    const float centreW = std::max(1.0f, ImGui::GetContentRegionAvail().x - kRightW - kGap);
    if (ImGui::BeginChild("platelab-center", ImVec2(centreW, 0))) {
      drawPlateViewport(st);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    if (ImGui::BeginChild("platelab-right", ImVec2(kRightW, 0))) {
      cryostudio::ui::drawLoadMapEditor(st.app, st.platelab);
      cryostudio::ui::drawPlateResultsPanel(st.app, st.platelab);
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
  }
  ImGui::End();
}

// Results view (N5.3): the shell owns the dockable "Results" window; ui/results_view.cpp owns
// its content (empty / solver-error / full-dashboard states per the results_view.hpp contract).
void drawResultsWindow(ShellState& st) {
  if (ImGui::Begin("Results")) {
    cryostudio::ui::drawResultsView(st.app);
  }
  ImGui::End();
}

// Workshop view (N8): the shell owns the dockable "Workshop" window; ui/workshop/
// workshop_view.cpp owns its content per the workshop_view.hpp contract (U1b). The deps
// carry the chrome Run handler + the frame clock for the writeback debounce.
void drawWorkshopWindow(ShellState& st, const cryostudio::ui::ChromeActions& actions) {
  if (ImGui::Begin("Workshop")) {
    cryostudio::ui::WorkshopViewDeps deps;
    deps.onRun = actions.onRun;
    deps.nowMs = ImGui::GetTime() * 1000.0;
    deps.solverBusy = st.solver.busy();
    cryostudio::ui::drawWorkshopView(st.app, st.workshopUi, deps);
  }
  ImGui::End();
}

// Builder view (N6): the shell owns the dockable "Builder" window; the three panes mirror the
// web's fixed grid (builder.css: 216px palette | 1fr canvas | 264px inspector). Pane CONTENT
// is owned by ui/builder/{builder_palette,builder_canvas,inspector}.cpp per their contracts.
void drawBuilderWindow(ShellState& st) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const bool open = ImGui::Begin("Builder");
  ImGui::PopStyleVar();
  if (open) {
    const float kPaletteW = 216.0f * cryostudio::ui::uiScale();  // CSS px × UI scale
    const float kInspectorW = 264.0f * cryostudio::ui::uiScale();
    const ImU32 panelBg = IM_COL32(0x11, 0x18, 0x23, 0xff);  // --panel (sidebar background)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, panelBg);
    if (ImGui::BeginChild("builder-palette", ImVec2(kPaletteW, 0),
                          ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar)) {
      cryostudio::ui::drawBuilderPalette(st.app, st.builder);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    const float canvasW = std::max(1.0f, ImGui::GetContentRegionAvail().x - kInspectorW);
    if (ImGui::BeginChild("builder-canvas", ImVec2(canvasW, 0))) {
      cryostudio::ui::drawBuilderCanvas(st.app, st.builder);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, panelBg);
    if (ImGui::BeginChild("builder-inspector", ImVec2(kInspectorW, 0),
                          ImGuiChildFlags_AlwaysUseWindowPadding)) {
      cryostudio::ui::drawInspector(st.app);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::PopStyleVar();
  }
  ImGui::End();
}

// Load the embedded DejaVu Sans UI font into an ImGui IO's atlas (windowed shell AND the
// headless --dump-graph-layout measurer share it — the layout goldens must measure through the
// SAME atlas the app renders with). ImGui's ProggyClean default covers Latin-1 only; the chrome
// + results + builder views draw a handful of glyphs past it. Ranges = default Latin + exactly
// those extras via ImFontGlyphRangesBuilder. `ranges` is static: the atlas keeps a pointer to
// it. FontDataOwnedByAtlas=false: the TTF bytes live in the binary (generated font_data.cpp)
// and must not be freed by the atlas.
ImFont* addEmbeddedUiFont(ImGuiIO& io) {
  static ImVector<ImWchar> ranges;
  if (ranges.empty()) {
    ImFontGlyphRangesBuilder rb;
    rb.AddRanges(io.Fonts->GetGlyphRangesDefault());
    rb.AddText(
        "❄▾▶…—–’·ρ̇°³→ŁΣẆ✓"
        // N6 Builder strings: ⌀ cap-tube diameter fig, ⇄ plate-lab link chip (DejaVu lacks the
        // web's ⛓ U+26D3 — documented deviation in builder_layout.hpp nodeVisual), ← cascade
        // cold arrow, ṁ/η/ε inspector + palette labels (ṁ·cp, η volumetric, ε-NTU), • the
        // compile-issues list marker (U+2022 — '·' U+00B7 is a different glyph).
        "⌀⇄←ṁηε•"
        // N7 Plate Lab strings: “ ” the expectedMeshName re-import hint quotes, Δ the
        // ΔT-to-coolant / ΔP readouts, ≈ the grid-cell estimate. U+0304 (combining macron) for
        // the channel table's h̄ header — DejaVu's zero-advance mark overstrikes the h exactly
        // like the proven Q̇ (U+0307) in results_view.cpp; same literal-splitting rule applies
        // (\xCC\x84 must not be followed by a hex-digit-leading word in ONE literal — the GCC
        // greedy hex-escape gotcha, see results_view.cpp).
        "“”Δ≈"
        "\xCC\x84"
        // N7.3 viewport z-cutoff readout: ≤ (U+2264, "Z slice ≤ {mm}" — Viewport3D.tsx:516).
        "≤"
        // N8 workshop gauge labels: ″ (U+2033 DOUBLE PRIME, tubes/gauges "3/8″ ACR"). Its own
        // literal — never adjacent to a \x escape (the GCC greedy-hex gotcha above).
        "″"
        // N8 workshop HUD (U1b deviation adjudicated): ⚠ (U+26A0, LiveReadouts condensation
        // chip) + ▸ (U+25B8, collapsed-HUD caret) — U1b emitted the byte-verbatim strings;
        // the atlas catches up here.
        "⚠▸");
    rb.BuildRanges(&ranges);
  }
  ImFontConfig fontCfg;
  fontCfg.FontDataOwnedByAtlas = false;
  std::snprintf(fontCfg.Name, sizeof(fontCfg.Name), "DejaVuSans 15px");
  return io.Fonts->AddFontFromMemoryTTF(
      const_cast<unsigned char*>(cryostudio::dejaVuSansTTF()), cryostudio::dejaVuSansTTFSize(),
      15.0f, &fontCfg, ranges.Data);
}

// Build the per-frame ImGui UI: MainMenuBar → top chrome band → status band → the active view's
// dockspace + its windows. N7 (plan of record) UNIFIES the document flow: the File menu Open/Save
// now re-point to the SAME ChromeActions handlers as the TopBar (onLoadDesign/onSaveDesign) — one
// AppState document flow (loadDesign / serializeDesign). The legacy plate-design menu path
// (openDesignInteractive / saveDesignTo) is retired.
void buildUi(ShellState& st) {
  // ChromeActions built first so the File menu and the TopBar dispatch the SAME handlers.
  const cryostudio::ui::ChromeActions actions = makeChromeActions(st);

  // --- MainMenuBar: File (the unified AppState document flow) + Help/About. ---
  if (ImGui::BeginMainMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      // Same handlers as the TopBar Load/Save (one document flow, N7): the handler opens the
      // native dialog itself, so the menu item just dispatches.
      if (ImGui::MenuItem("Open design...") && actions.onLoadDesign) actions.onLoadDesign();
      if (ImGui::MenuItem("Save design...") && actions.onSaveDesign) actions.onSaveDesign();
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
      // Follow the Windows resolution scaler (GLFW content scale) for fonts, style metrics,
      // and px-sized widgets. Session-scoped (the persistCamera precedent). The toggle only
      // marks the scale dirty — fonts/style are rebuilt at the top of the NEXT frame, never
      // mid-frame.
      char scaleLabel[64];
      std::snprintf(scaleLabel, sizeof(scaleLabel), "Scale UI with Windows display (%d%%)",
                    static_cast<int>(st.systemScale * 100.0f + 0.5f));
      if (ImGui::MenuItem(scaleLabel, nullptr, &st.scaleWithWindows)) st.uiScaleDirty = true;
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
      ImGui::MenuItem("About / Credits", nullptr, &st.showCredits);
      ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
  }

  // --- N5.2 chrome bands: top bar (brand/tabs/Demos/Save/Load/Run) then status bar (engine dot +
  //     KPIs). Drawn BEFORE the dockspace so their viewport side bars shrink the work area first. ---
  cryostudio::ui::drawTopBar(st.app, st.chrome, actions);
  cryostudio::ui::drawStatusBar(st.app, st.chrome);

  // --- per-view dockspace over the remaining work area, then that view's windows ---
  const cryo::app::AppView view = st.app.view;
  // Web parity: BuilderView remounts on each tab switch and ReactFlow re-fits the viewport
  // then (builder_interaction.hpp CanvasState::needFitView). Detected here, same frame as the
  // tab click.
  if (view != st.lastView) {
    if (view == cryo::app::AppView::Builder) st.builder.canvas.needFitView = true;
    // N7 (MeshPanel.tsx / uiPrefsStore.persistCamera): the web re-frames the 3D orbit camera on
    // mount into the plate lab UNLESS "Remember camera view" is set. Detected on the switch INTO
    // Platelab; reset to the ShellState defaults and re-upload if a 3D view is currently showing.
    if (view == cryo::app::AppView::Platelab && !st.persistCamera) {
      st.camAz = 35.0;
      st.camEl = 33.0;
      if (st.view3d) reuploadSliceFromApp(st);
    }
    // N8 (CameraRig.tsx mount): re-frame the workshop orbit camera on the switch INTO Workshop
    // unless "Remember camera view" is set (the shared persistCamera toggle names both views).
    if (view == cryo::app::AppView::Workshop && !st.persistCamera) {
      st.workshopUi.camera = cryo::app::workshop::WorkshopCamera{};
    }
    // N8 unmount rule (WorkshopView.tsx:73-85): switching AWAY from Workshop flushes (never
    // drops) pending debounced route writes, then disposes the writeback.
    if (st.lastView == cryo::app::AppView::Workshop) {
      cryostudio::ui::workshopViewUnmounted(st.app, st.workshopUi);
    }
    st.lastView = view;
  }
  drawViewDockspace(view);
  switch (view) {
    case cryo::app::AppView::Platelab: drawPlateLabView(st); break;
    case cryo::app::AppView::Builder:  drawBuilderWindow(st); break;
    case cryo::app::AppView::Workshop: drawWorkshopWindow(st, actions); break;
    case cryo::app::AppView::Results:  drawResultsWindow(st); break;
  }

  // About / Credits — the embedded third-party manifest (opened from Help > About). License
  // compliance for the proprietary product: every bundled component is permissive. View-independent
  // (a floating modal-less window), so drawn after the per-view windows.
  if (st.showCredits) {
    const float us = cryostudio::ui::uiScale();
    ImGui::SetNextWindowSize(ImVec2(560.0f * us, 420.0f * us), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("About / Credits", &st.showCredits)) {
      ImGui::TextUnformatted("Cryo Studio — a Thermetery engineering simulator (proprietary).");
      ImGui::TextUnformatted("Bundled third-party components (all permissive licenses):");
      ImGui::Separator();
      if (ImGui::BeginTable("credits", 3,
                            ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("component");
        ImGui::TableSetupColumn("version");
        ImGui::TableSetupColumn("license");
        ImGui::TableHeadersRow();
        for (const auto& d : creditsManifest()) {
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(d.value("name", std::string("?")).c_str());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(d.value("version", std::string("?")).c_str());
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(d.value("spdx", std::string("?")).c_str());
        }
        ImGui::EndTable();
      }
    }
    ImGui::End();
  }
}

}  // namespace

int main(int argc, char** argv) {
  const Options opts = parseArgs(argc, argv);
  std::printf("Cryo Studio N3.0 shell (GLFW + Vulkan + Dear ImGui docking)\n");
  if (opts.headless) std::printf("headless-verify: rendering %d frame(s)\n", opts.frames);

  // ---- N8 V1 GPU smoke (no window/GLFW): surfaceless workshop renderer, hardcoded one-box ---
  // DisplayList rendered twice into fresh targets + readback byte-compare. 125 = no device.
  if (opts.wsSmoke) return cryostudio::smokeWorkshopRenderer();

  // ---- headless field dump (no window/Vulkan): solve on CPU, colorize slice, write BMP -----
  if (!opts.dumpFieldPath.empty()) {
    cryo::PlateSimInput input = sampleInput();
    std::optional<cryo::SatTable> table;
    if (!opts.openPath.empty()) {
      std::string err;
      std::optional<cryo::PlateSimInput> loaded =
          inputFromDesign(opts.openPath, opts.meshPath, table, err);
      if (!loaded) { std::fprintf(stderr, "dump: %s\n", err.c_str()); return 1; }
      input = std::move(*loaded);
      std::printf("opened design %s (%s)\n", opts.openPath.c_str(), table ? "E1" : "E0");
    }
    const cryo::PlateSimResult r = cryo::plate::simulatePlate(input, table);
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

  // ---- headless 3D surface-voxel render (no window/Vulkan): solve + render + BMP -------------
  if (!opts.dump3dPath.empty()) {
    cryo::PlateSimInput input = sampleInput();
    std::optional<cryo::SatTable> table;
    if (!opts.openPath.empty()) {
      std::string err;
      std::optional<cryo::PlateSimInput> loaded =
          inputFromDesign(opts.openPath, opts.meshPath, table, err);
      if (!loaded) { std::fprintf(stderr, "dump-3d: %s\n", err.c_str()); return 1; }
      input = std::move(*loaded);
      std::printf("opened design %s (%s)\n", opts.openPath.c_str(), table ? "E1" : "E0");
    }
    const cryo::PlateSimResult r = cryo::plate::simulatePlate(input, table);
    if (!r.ok) { std::fprintf(stderr, "dump-3d: solve failed\n"); return 1; }
    const int W = 900, H = 675;
    const std::vector<std::array<uint8_t, 4>> px =
        cryostudio::renderSurface3D(r, W, H, opts.camAz, opts.camEl);
    if (!writeBmp(opts.dump3dPath, W, H, px)) {
      std::fprintf(stderr, "dump-3d: BMP write failed\n");
      return 1;
    }
    std::printf("dumped %dx%d 3D surface-voxel render to %s (Tmax %.2f K)\n", W, H,
                opts.dump3dPath.c_str(), r.Tmax);
    return 0;
  }

  // ---- headless async-solver self-test (no window): submit → poll → print → exit ------------
  // Exercises the N3.3 SolverThread end-to-end (submit/run/takeResult) off the caller thread and
  // checks it reproduces the synchronous solve. No Vulkan needed.
  if (opts.solveAsync) {
    cryo::PlateSimInput input = sampleInput();
    std::optional<cryo::SatTable> table;
    if (!opts.openPath.empty()) {
      std::string err;
      std::optional<cryo::PlateSimInput> loaded =
          inputFromDesign(opts.openPath, opts.meshPath, table, err);
      if (!loaded) { std::fprintf(stderr, "async: %s\n", err.c_str()); return 1; }
      input = std::move(*loaded);
    }
    const cryo::PlateSimResult sync = cryo::plate::simulatePlate(input, table);

    cryostudio::SolverThread solver;
    solver.submit(input, table, "async");
    std::optional<cryostudio::SolverThread::Done> done;
    for (int i = 0; i < 20000 && !done; ++i) {  // up to ~100 s; the sample is sub-second
      done = solver.takeResult();
      if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!done || !done->result) { std::fprintf(stderr, "async: no result produced\n"); return 1; }
    const cryo::PlateSimResult& r = *done->result;
    const bool matches = r.ok && sync.ok && r.Tmax == sync.Tmax && r.Rjc == sync.Rjc &&
                         r.iterations == sync.iterations;
    std::printf("async solve: ok=%d Tmax %.2f K Rjc %.4f K/W %d iters; matches sync=%d\n",
                r.ok ? 1 : 0, r.Tmax, r.Rjc, r.iterations, matches ? 1 : 0);
    return (r.ok && matches) ? 0 : 1;
  }

  // ---- headless Save self-test (N7: driven through the AppState document flow — see report) ----
  // The pre-existing gate's assertion INTENT is preserved (plate scalars round-trip through a
  // document-preserving AND a fresh-build save), but now via loadDesign→serializeDesign, which is
  // THE flow (saveDesignTo/inputFromDesign's design-capture retired). Document-preserving = the
  // loaded store's backing document; fresh-build = a brand-new store's empty backing document
  // holding the loaded plate state.
  if (!opts.saveRtIn.empty()) {
    std::ifstream f(opts.saveRtIn, std::ios::binary);
    if (!f) { std::fprintf(stderr, "save-rt open: cannot open %s\n", opts.saveRtIn.c_str()); return 1; }
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string bytes = ss.str();

    cryo::app::AppState src;
    cryo::app::AppState::LoadResult lr = src.loadDesign(bytes);
    if (!lr.ok) { std::fprintf(stderr, "save-rt open: %s\n", lr.error.c_str()); return 1; }

    // Reference plate scalars come from the loaded store; a reopened save must reproduce them.
    auto scalarsMatch = [&](const cryo::app::AppState& re) -> bool {
      return re.plate.material.k == src.plate.material.k && re.plate.hCoolant == src.plate.hCoolant &&
             re.plate.tcoolantManual == src.plate.tcoolantManual &&
             re.plate.voxelSize == src.plate.voxelSize &&
             re.plate.load.sources.size() == src.plate.load.sources.size() &&
             (src.plate.load.sources.empty() ||
              re.plate.load.sources[0].power == src.plate.load.sources[0].power);
    };
    auto reopenMatches = [&](const std::string& saved, const std::string& path) -> bool {
      std::ofstream out(path, std::ios::binary);
      if (!out) { std::fprintf(stderr, "save-rt write %s failed\n", path.c_str()); return false; }
      out << saved;
      if (!out) { std::fprintf(stderr, "save-rt write %s failed\n", path.c_str()); return false; }
      cryo::app::AppState re;
      cryo::app::AppState::LoadResult rr = re.loadDesign(saved);
      if (!rr.ok) { std::fprintf(stderr, "save-rt reopen %s: %s\n", path.c_str(), rr.error.c_str()); return false; }
      return scalarsMatch(re);
    };

    // document-preserving: serialize the loaded store (backing doc = the opened file).
    const std::string docSave = src.serializeDesign();
    const bool okDoc = reopenMatches(docSave, opts.saveRtOut);
    // fresh-build: a new store's empty backing document holding the loaded plate state.
    cryo::app::AppState fresh;
    fresh.plate = src.plate;
    const std::string freshSave = fresh.serializeDesign();
    const bool okFresh = reopenMatches(freshSave, opts.saveRtOut + ".fresh.json");
    std::printf("save-roundtrip: doc-preserving=%d fresh-build=%d\n", okDoc ? 1 : 0, okFresh ? 1 : 0);
    return (okDoc && okFresh) ? 0 : 1;
  }

  // ---- headless plate E2E (N7 gate of record, no window/Vulkan): the sample design through the ----
  // NEW UI path. loadDesign → [--plate-use-sample: setPlateMesh(sample)] → beginRunPlate → shared
  // channelsPrep → simulatePlate → finishRunPlate, synchronously; then the optional gates:
  //   --check-input-vs-lower : new-UI-path input == cryo::plate::lowerDesign input (PRE-PREP)
  //   --dump-plate-json <p>  : {"input":<solved input>,"result":<result>} canonical JSON
  //   --plate-async          : the SAME input through SolverThread::submitPlateAuto, result JSON
  //                            byte-compared vs the sync solve ("matches sync=1", --solve-async style)
  if (opts.runPlateHeadless || opts.plateUseSample || !opts.dumpPlateJson.empty() ||
      opts.checkInputVsLower || opts.plateAsync || !opts.checkPlateMesh.empty()) {
    if (opts.openPath.empty()) {
      std::fprintf(stderr, "plate-e2e: --open <design.json> is required\n");
      return 1;
    }
    std::ifstream f(opts.openPath, std::ios::binary);
    if (!f) { std::fprintf(stderr, "plate-e2e: cannot open design %s\n", opts.openPath.c_str()); return 1; }
    std::ostringstream ss;
    ss << f.rdbuf();
    const std::string bytes = ss.str();

    cryo::app::AppState app;
    cryo::app::AppState::LoadResult lr = app.loadDesign(bytes);
    if (!lr.ok) { std::fprintf(stderr, "plate-e2e: design load: %s\n", lr.error.c_str()); return 1; }

    // --plate-use-sample: the design names the procedural sample sentinel; supply that geometry
    // (design files store only meshName, never geometry — appStore.ts setPlateMesh).
    if (opts.plateUseSample) {
      app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                       std::string(cryo::plate::kSampleMeshName));
    }

    // --import-stl (E4/P1): the REAL import pipeline — the design's saved meshImport transforms
    // (rotation, hidden bodies, centering) re-apply via the basename match.
    if (!opts.importStl.empty()) {
      std::string ierr;
      if (!importStlIntoApp(app, opts.importStl, ierr)) {
        std::fprintf(stderr, "plate-e2e: import-stl: %s\n", ierr.c_str());
        return 1;
      }
    }

    // --check-plate-mesh WxDxH,tol (mm): the derived session mesh's bbox extents. With
    // --import-stl this pins the whole derivation — cpu-evap lands 66x66x79 only when the -y
    // load face was baked AND the mounting frame is hidden (raw part: 110x10x90 frame over a
    // 110x139x90 envelope; unrotated pot: 66x75x66).
    if (!opts.checkPlateMesh.empty()) {
      double ew = 0, ed = 0, eh = 0, tol = 0;
      if (std::sscanf(opts.checkPlateMesh.c_str(), "%lfx%lfx%lf,%lf", &ew, &ed, &eh, &tol) != 4) {
        std::fprintf(stderr, "plate-e2e: --check-plate-mesh expects WxDxH,tol in mm\n");
        return 1;
      }
      if (!app.plate.meshBounds.has_value()) {
        std::fprintf(stderr, "plate-e2e: check-plate-mesh: no session mesh\n");
        return 1;
      }
      const auto& b = *app.plate.meshBounds;
      const double w = (b[1][0] - b[0][0]) * 1e3;
      const double d = (b[1][1] - b[0][1]) * 1e3;
      const double h = (b[1][2] - b[0][2]) * 1e3;
      const bool ok =
          std::abs(w - ew) <= tol && std::abs(d - ed) <= tol && std::abs(h - eh) <= tol;
      std::printf("plate-e2e: check-plate-mesh %s (%.1f x %.1f x %.1f mm vs %s)\n",
                  ok ? "OK" : "FAIL", w, d, h, opts.checkPlateMesh.c_str());
      if (!ok) return 1;
    }

    // --check-input-vs-lower: the new-UI-path input (beginRunPlate) must equal the legacy lowering
    // (cryo::plate::lowerDesign), field-for-field, BEFORE quality→enthalpy resolution on BOTH sides
    // (beginRunPlate leaves inletEnthalpy=0/inletQuality set; lowerDesign does the same). This is
    // the new-UI-path ≡ legacy-lowering proof. Runs in ANY build (no solve).
    if (opts.checkInputVsLower) {
      std::optional<cryo::PlateSimInput> uiIn = app.beginRunPlate();
      if (!uiIn) {
        std::fprintf(stderr,
                     "plate-e2e: check-input-vs-lower: beginRunPlate returned nullopt (no mesh — "
                     "pass --plate-use-sample)\n");
        return 1;
      }
      cryo::DesignFile df;
      const cryo::DesignOpenResult opened = df.open(bytes);
      if (!opened.ok) { std::fprintf(stderr, "plate-e2e: lower open: %s\n", opened.error.c_str()); return 1; }
      // With --import-stl, hand lowerDesign the DERIVED merged mesh: lowerDesign never applies
      // meshImport (app-layer state), so the web-equivalent lowering geometry for an imported
      // design IS the derivation's output. Proves beginRunPlate ≡ lowerDesign given equivalent
      // geometry (the raw-override trap itself is guarded in inputFromDesign).
      std::optional<cryo::TriangleMesh> lowerMesh;
      if (!opts.importStl.empty()) {
        if (!app.plate.mesh) {
          std::fprintf(stderr,
                       "plate-e2e: check-input-vs-lower: import produced no visible mesh\n");
          return 1;
        }
        lowerMesh = *app.plate.mesh;
      }
      const cryo::plate::DesignLowerResult low = cryo::plate::lowerDesign(df, std::move(lowerMesh));
      if (!low.ok) { std::fprintf(stderr, "plate-e2e: lowerDesign: %s\n", low.error.c_str()); return 1; }
      const nlohmann::json uiJson = canonicalPlateInputJson(*uiIn);
      const nlohmann::json lowJson = canonicalPlateInputJson(low.input);
      const bool match = (uiJson == lowJson);
      std::printf("plate-e2e: check-input-vs-lower = %s\n", match ? "MATCH" : "MISMATCH");
      if (!match) {
        std::fprintf(stderr, "plate-e2e: new-UI-path input != lowerDesign input:\n%s\n",
                     nlohmann::json::diff(lowJson, uiJson).dump(2).c_str());
        return 1;
      }
    }

    // The synchronous solve through the new UI path (beginRunPlate → shared prep → simulatePlate →
    // finishRunPlate). `solvedInput` is the input ACTUALLY handed to simulatePlate (post-prep for
    // E1: inletEnthalpy resolved on the prep's copy).
    std::optional<cryo::PlateSimInput> in = app.beginRunPlate();
    if (!in) {
      std::fprintf(stderr,
                   "plate-e2e: run-plate: beginRunPlate returned nullopt (no mesh — pass "
                   "--plate-use-sample)\n");
      return 1;
    }
    cryo::PlateSimInput solvedInput = *in;
    const bool needsFloodedPrep =
        in->wettedMode == cryo::WettedMode::FloodedPool && in->flooded.has_value();
    // --plate-backend gpu (headless — no window ever exists on this path, so the volk global
    // dispatch is exclusively the conduction context's): ONE GPU backend is created here and
    // SHARED by the sync solve and (via setInjectedBackend) the SolverThread async solve —
    // same engine on both sides keeps async==sync a byte compare, and a single Vulkan context
    // means no second volkLoad* and no teardown through another context's pointers. A box with
    // no shaderFloat64 device SKIPS (exit 125): a degraded CPU-vs-CPU run would let the gpu
    // report claim "pass" with nothing executed on a GPU (adversarial-review finding).
    // Default (flag absent): backend stays null ⇒ the CPU engine, every gate byte-unchanged.
    std::unique_ptr<cryo::conduction::ConductionBackend> syncBackend;
    if (opts.plateBackend == "gpu") {
      syncBackend = cryo::conduction::makeConductionBackend(cryo::conduction::BackendPreference::Gpu);
      if (!syncBackend->fallbackReason().empty()) {
        std::fprintf(stderr, "plate-e2e: SKIP — %s\n", syncBackend->fallbackReason().c_str());
        return 125;
      }
    }
    if (in->channels.has_value() || needsFloodedPrep) {
#ifdef CRYO_HAVE_COOLPROP
      std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
      // Web worker dispatch parity (engine.worker.ts): channels-first, else flooded prep —
      // Gate-P2 review fix: the sync path previously prepped channels only, so a flooded
      // design degraded to FLOODED_TABLE_MISSING and the silent-skip guard failed the run.
      cryostudio::ChannelsPrepResult prep = in->channels.has_value()
                                                ? cryostudio::prepareChannelsRun(*props, *in)
                                                : cryostudio::prepareFloodedRun(*props, *in);
      solvedInput = prep.input;
      cryo::PlateSimResult res = cryo::plate::simulatePlate(prep.input, prep.table, syncBackend.get());
      for (cryo::SimWarning& w : prep.warnings) res.warnings.push_back(std::move(w));
      app.finishRunPlate(std::make_shared<cryo::PlateSimResult>(std::move(res)));
#else
      app.failRunPlate(
          in->channels.has_value()
              ? "plate channels (E1) unavailable — this shell was built without CoolProp. "
                "Rebuild with CRYO_BUILD_COOLPROP=ON to solve channels, or disable channels "
                "for an E0 solve."
              : "flooded pool unavailable — this shell was built without CoolProp. Rebuild "
                "with CRYO_BUILD_COOLPROP=ON to build the pool saturation table.");
#endif
    } else {
      cryo::PlateSimResult res = cryo::plate::simulatePlate(*in, std::nullopt, syncBackend.get());
      app.finishRunPlate(std::make_shared<cryo::PlateSimResult>(std::move(res)));
    }
    const std::shared_ptr<const cryo::PlateSimResult> sync = app.plate.result;
    if (!sync) { std::fprintf(stderr, "plate-e2e: run-plate produced no result\n"); return 1; }
    std::printf("plate-e2e: run-plate ok=%d Tmax %.2f K Rjc %.4f K/W %d iters\n", sync->ok ? 1 : 0,
                sync->Tmax, sync->Rjc, sync->iterations);

    // Silent-skip guard (N7 gate-integrity review): a channels-prep failure degrades E1→E0 with
    // a Critical warning while every downstream assertion (determinism, sync==async, PRE-prep
    // input parity) still passes — so the gate must also assert the solve genuinely ran the
    // fixture's physics: ok, no Critical warning, and a channels result whenever the lowered
    // input carried a channels spec.
    {
      bool critical = false;
      for (const cryo::SimWarning& w : sync->warnings)
        critical = critical || w.severity == cryo::WarningSeverity::Critical;
      if (!sync->ok || critical || (in->channels.has_value() && !sync->channels.has_value())) {
        std::fprintf(stderr,
                     "plate-e2e: FAIL — solve degraded (ok=%d critical=%d channels expected=%d "
                     "present=%d)\n",
                     sync->ok ? 1 : 0, critical ? 1 : 0, in->channels.has_value() ? 1 : 0,
                     sync->channels.has_value() ? 1 : 0);
        return 1;
      }
    }

    const std::string syncJson = canonicalPlateResultJson(*sync).dump();

    // --plate-async: the SAME pre-prep input through the REAL SolverThread::submitPlateAuto (prep
    // + solve happen on the worker), canonical result JSON byte-compared vs the sync solve.
    if (opts.plateAsync) {
      cryostudio::SolverThread solver;
      // Share the sync solve's backend (single Vulkan context — see the syncBackend note).
      if (syncBackend != nullptr) solver.setInjectedBackend(syncBackend.get());
      solver.submitPlateAuto(*in, "plate-async");
      std::optional<cryostudio::SolverThread::Done> done;
      for (int i = 0; i < 20000 && !done; ++i) {  // up to ~100 s; the sample is sub-second
        done = solver.takePlateAutoResult();
        if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
      if (!done || !done->result) { std::fprintf(stderr, "plate-e2e: async produced no result\n"); return 1; }
      const std::string asyncJson = canonicalPlateResultJson(*done->result).dump();
      const bool bytesMatch = (asyncJson == syncJson);
      std::printf("plate-e2e: async ok=%d; matches sync=%d\n", done->result->ok ? 1 : 0,
                  bytesMatch ? 1 : 0);
      if (!bytesMatch) {
        std::fprintf(stderr, "plate-e2e: FAIL — async result is NOT byte-identical to sync\n");
        return 1;
      }
    }

    // --dump-plate-json: canonical {"input":<solved input>,"result":<result>}. Plain nlohmann::json
    // (alphabetical keys) ⇒ deterministic bytes (the ctest runs this twice and byte-compares).
    if (!opts.dumpPlateJson.empty()) {
      nlohmann::json doc;
      doc["input"] = canonicalPlateInputJson(solvedInput);
      doc["result"] = canonicalPlateResultJson(*sync);
      std::ofstream out(opts.dumpPlateJson, std::ios::binary);
      if (!out) { std::fprintf(stderr, "plate-e2e: cannot open --dump-plate-json '%s'\n", opts.dumpPlateJson.c_str()); return 1; }
      out << doc.dump() << '\n';
      if (!out) { std::fprintf(stderr, "plate-e2e: dump write failed\n"); return 1; }
      std::printf("plate-e2e: wrote %s\n", opts.dumpPlateJson.c_str());
    }
    return 0;
  }

  // ---- headless Builder layout dump (N6, no window/Vulkan): load demo/design → layoutGraph ----
  // through the embedded font atlas → deterministic ordered-JSON dump (node rects/pins, fitView
  // for a canonical 1280x720 canvas, smoothstep edge corner points) → optional --check-layout
  // byte gate vs a committed golden. The measurer is the SAME atlas + CalcTextSizeA the canvas
  // painter uses, so the golden trips on any layout-affecting change (font, metrics, port math).
  if (!opts.dumpGraphLayout.empty()) {
    cryo::app::AppState app;
    std::string loadErr;
    if (!loadCycleAppState(app, opts.loadDemo, opts.openPath, loadErr)) {
      std::fprintf(stderr, "dump-layout: %s\n", loadErr.c_str());
      return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImFont* font = addEmbeddedUiFont(ImGui::GetIO());
    if (font == nullptr) {
      std::fprintf(stderr, "dump-layout: embedded font failed to load\n");
      ImGui::DestroyContext();
      return 1;
    }
    const cryo::app::TextMeasurer measure = [font](const std::string& text, double sizePx) {
      const ImVec2 s = font->CalcTextSizeA(static_cast<float>(sizePx), FLT_MAX, 0.0f,
                                           text.c_str(), text.c_str() + text.size());
      return cryo::app::Vec2{static_cast<double>(s.x), static_cast<double>(s.y)};
    };
    const cryo::app::GraphLayout layout = cryo::app::layoutGraph(app.nodes, measure);
    const cryo::app::ViewTransform fit = cryo::app::fitViewTransform(
        cryo::app::graphBounds(layout), cryo::app::Vec2{1280, 720});

    nlohmann::ordered_json doc;
    doc["viewport"] = {{"w", 1280}, {"h", 720}};
    doc["fitView"] = {{"x", fit.x}, {"y", fit.y}, {"zoom", fit.zoom}};
    doc["nodes"] = nlohmann::ordered_json::array();
    for (const cryo::app::NodeLayout& n : layout.nodes) {
      nlohmann::ordered_json jn;
      jn["id"] = n.id;
      jn["kind"] = cryo::app::toString(n.kind);
      jn["rect"] = {{"x", n.rect.x}, {"y", n.rect.y}, {"w", n.rect.w}, {"h", n.rect.h}};
      jn["pins"] = nlohmann::ordered_json::array();
      for (const cryo::app::PinLayout& p : n.pins) {
        jn["pins"].push_back({{"id", p.id},
                              {"out", p.isOutput},
                              {"side", p.side == cryo::app::Side::Left ? "left" : "right"},
                              {"x", p.pos.x},
                              {"y", p.pos.y}});
      }
      doc["nodes"].push_back(std::move(jn));
    }
    doc["edges"] = nlohmann::ordered_json::array();
    for (const cryo::app::PartEdge& e : app.edges) {
      nlohmann::ordered_json je;
      je["id"] = e.id;
      je["points"] = nlohmann::ordered_json::array();
      if (const std::optional<cryo::app::EdgeEndpoints> ep = cryo::app::edgeEndpoints(layout, e)) {
        for (const cryo::app::Vec2& p : cryo::app::smoothStepPoints(ep->source, ep->sourceSide,
                                                                    ep->target, ep->targetSide)) {
          je["points"].push_back({p.x, p.y});
        }
      }
      doc["edges"].push_back(std::move(je));
    }
    ImGui::DestroyContext();

    const std::string dumped = doc.dump(2) + "\n";
    {
      std::ofstream out(opts.dumpGraphLayout, std::ios::binary);
      out << dumped;
      if (!out) {
        std::fprintf(stderr, "dump-layout: write failed: %s\n", opts.dumpGraphLayout.c_str());
        return 1;
      }
    }
    std::printf("dump-layout: wrote %s (%zu nodes, %zu edges)\n", opts.dumpGraphLayout.c_str(),
                layout.nodes.size(), app.edges.size());

    if (!opts.checkLayout.empty()) {
      std::ifstream gf(opts.checkLayout, std::ios::binary);
      std::stringstream gs;
      gs << gf.rdbuf();
      if (!gf) {
        std::fprintf(stderr, "dump-layout: golden unreadable: %s\n", opts.checkLayout.c_str());
        return 1;
      }
      const bool match = gs.str() == dumped;
      std::printf("dump-layout: golden gate (%s) = %s\n", opts.checkLayout.c_str(),
                  match ? "MATCH" : "MISMATCH");
      return match ? 0 : 1;
    }
    return 0;
  }

  // ---- N8 headless workshop modes (no window unless --ws-image needs the surfaceless GPU ----
  // path internally): load demo/design → settle (--auto-route semantics are implied by the
  // dump contract) → dump/check/image/e2e. Dispatch + exit codes owned by workshop_cli.
  if (opts.ws.anyHeadless()) {
    cryo::app::AppState app;
    std::string loadErr;
    if (!loadCycleAppState(app, opts.loadDemo, opts.openPath, loadErr)) {
      std::fprintf(stderr, "workshop: %s\n", loadErr.c_str());
      return 1;
    }
    return cryostudio::workshop::runWorkshopCli(app, opts.ws);
  }

  // ---- headless cycle solve (N5.1, no window): load demo/design → compile → solve sync AND ----
  // async → async==sync byte gate → optional --dump-results-json → optional --check-golden.
  if (opts.runCycle) {
    // 1) Load the graph into an AppState (demo id or --open design), then compile it to a spec.
    cryo::app::AppState app;
    std::string loadErr;
    if (!loadCycleAppState(app, opts.loadDemo, opts.openPath, loadErr)) {
      std::fprintf(stderr, "run-cycle: %s\n", loadErr.c_str());
      return 1;
    }
    // N8 workshop_route_cycle gate: --auto-route settles the workshop routes and writes the
    // derived edge.line specs BEFORE compile, so the solved cycle carries router-authored
    // line drops (native --auto-route --run-cycle vs web expected under CYCLE_NATIVE_GATES).
    if (opts.ws.autoRoute) {
      const int rc = cryostudio::workshop::autoRouteAll(app);
      if (rc != 0) return rc;
    }
    // --check-route-spec: gate the router-authored LoopLines against the golden case's
    // embedded web spec under the [F]-pinned tolerances (workshop_cli.hpp) — the spec-side
    // half of the workshop_route_cycle gate (--check-golden gates the solved result).
    if (!opts.ws.checkRouteSpec.empty()) {
      const int rc = cryostudio::workshop::checkRouteSpec(app, opts.ws.checkRouteSpec);
      if (rc != 0) return rc;
    }
    std::optional<cryo::SystemSpec> spec = app.beginRunCycle();
    if (!spec.has_value()) {
      std::fprintf(stderr, "run-cycle: compile failed (%zu error(s)):\n", app.compileErrors.size());
      for (const std::string& e : app.compileErrors) std::fprintf(stderr, "  - %s\n", e.c_str());
      return 1;
    }

    // Compile-parity clause: the COMPILED spec (beginRunCycle output) must equal the case file's
    // embedded `input` spec, field-for-field. Serialize via the json_adapters and compare with
    // nlohmann's order-independent json::operator== (object keys compared by name, not position).
    // Runs in ALL builds (no CoolProp needed — it never solves). Fixture read directly (plain path).
    if (!opts.checkSpec.empty()) {
      nlohmann::json caseDoc;
      try {
        std::ifstream cf(opts.checkSpec, std::ios::binary);
        if (!cf) { std::fprintf(stderr, "run-cycle: cannot open --check-spec '%s'\n", opts.checkSpec.c_str()); return 1; }
        cf >> caseDoc;
      } catch (const std::exception& e) {
        std::fprintf(stderr, "run-cycle: --check-spec parse error: %s\n", e.what());
        return 1;
      }
      const nlohmann::json compiled = *spec;       // ADL to_json(SystemSpec)
      const nlohmann::json embedded = caseDoc.at("input");
      const bool specMatch = (compiled == embedded);
      std::printf("run-cycle: compile-parity (%s) = %s\n", opts.checkSpec.c_str(),
                  specMatch ? "PASS" : "FAIL");
      if (!specMatch) {
        // nlohmann diff pinpoints the field(s) that differ (RFC 6902 patch ops).
        std::fprintf(stderr, "run-cycle: compiled spec != case.input:\n%s\n",
                     nlohmann::json::diff(embedded, compiled).dump(2).c_str());
        return 1;
      }
    }
#ifndef CRYO_HAVE_COOLPROP
    std::fprintf(stderr,
                 "run-cycle: this shell was built without CoolProp — the cycle solve is "
                 "unavailable. Rebuild with CRYO_BUILD_COOLPROP=ON.\n");
    return 1;
#else
    // Refrigerants whose saturation domes the async path fetches (mirrors web runCycle: one per
    // loop, deduped by the worker's cache) — proves the dome-fetch path end-to-end.
    std::vector<std::string> domesWanted;
    for (const cryo::LoopSpec& lp : spec->loops) domesWanted.push_back(lp.refrigerant);

    // 2) Synchronous reference solve on the MAIN thread (its own fresh backend — mirrors the
    //    per-backend determinism contract: worker owns props; this reference owns its own).
    std::unique_ptr<cryo::PropsAPI> props = cryo::makeCoolPropBackend();
    const cryo::SystemResult sync = cryo::cycle::solveSystem(*spec, *props);

    // 3) Async solve through the SolverThread submitCycle path.
    cryostudio::SolverThread solver;
    solver.submitCycle(*spec, domesWanted, "run-cycle");
    std::optional<cryostudio::SolverThread::CycleDone> done;
    for (int i = 0; i < 20000 && !done; ++i) {  // up to ~100 s; a cycle solve is sub-second
      done = solver.takeCycleResult();
      if (!done) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!done || !done->result) {
      std::fprintf(stderr, "run-cycle: async produced no result\n");
      return 1;
    }
    const cryo::SystemResult& async = *done->result;

    // 4) async == sync byte gate on the canonical JSON (the determinism-critical clause).
    const std::string syncJson = canonicalSystemJson(sync).dump();
    const std::string asyncJson = canonicalSystemJson(async).dump();
    const bool bytesMatch = (syncJson == asyncJson);
    std::printf(
        "run-cycle: sync.ok=%d async.ok=%d netCapacity=%.6g systemCOP=%.6g iters=%d domes=%zu; "
        "async==sync=%d\n",
        sync.ok ? 1 : 0, async.ok ? 1 : 0, async.netCapacity, async.systemCOP, async.iterations,
        done->domes.size(), bytesMatch ? 1 : 0);
    if (!async.ok && async.error) std::fprintf(stderr, "run-cycle: solve error: %s\n", async.error->c_str());
    if (!bytesMatch) {
      std::fprintf(stderr, "run-cycle: FAIL — async result is NOT byte-identical to sync\n");
      return 1;
    }
    if (!async.ok) { std::fprintf(stderr, "run-cycle: FAIL — solve not ok\n"); return 1; }

    // 5) Optional: dump the canonicalized async SystemResult.
    if (!opts.dumpResultsJson.empty()) {
      std::ofstream out(opts.dumpResultsJson, std::ios::binary);
      if (!out) {
        std::fprintf(stderr, "run-cycle: cannot open --dump-results-json path '%s'\n",
                     opts.dumpResultsJson.c_str());
        return 1;
      }
      out << asyncJson << '\n';
      if (!out) { std::fprintf(stderr, "run-cycle: write failed\n"); return 1; }
      std::printf("run-cycle: wrote %s\n", opts.dumpResultsJson.c_str());
    }

    // 6) Optional: gate the async result against a wasm-cpu expected fixture (the demo ctests).
    if (!opts.checkGolden.empty()) {
#ifdef CRYO_HAVE_TEST_SUPPORT
      nlohmann::json expectedDoc;
      try {
        expectedDoc = cryo::testing::loadJsonFile(opts.checkGolden);
      } catch (const std::exception& e) {
        std::fprintf(stderr, "run-cycle: cannot load --check-golden fixture: %s\n", e.what());
        return 1;
      }
      const nlohmann::json gotJson = canonicalSystemJson(async);
      const bool gated = gateCycleGolden(gotJson, expectedDoc.at("result"));
      std::printf("run-cycle: golden gate (%s) = %s\n", opts.checkGolden.c_str(),
                  gated ? "PASS" : "FAIL");
      if (!gated) return 1;
#else
      std::fprintf(stderr,
                   "run-cycle: --check-golden requires a CRYO_BUILD_TESTS build (cryo_test_support "
                   "not linked)\n");
      return 1;
#endif
    }
    return 0;
#endif  // CRYO_HAVE_COOLPROP
  }

  // ---- print the embedded third-party manifest (credits) and exit ---------------------------
  if (opts.printCredits) {
    const nlohmann::json& m = creditsManifest();
    std::printf("Cryo Studio third-party components (%zu):\n", m.size());
    for (const auto& d : m) {
      std::printf("  %-32s %-26s %s\n", d.value("name", std::string("?")).c_str(),
                  d.value("version", std::string("?")).c_str(),
                  d.value("spdx", std::string("?")).c_str());
    }
    return m.empty() ? 1 : 0;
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

  // ---- UI font: embedded DejaVu Sans 2.37 (third_party/dejavu-fonts) ------------------------
  if (addEmbeddedUiFont(io) == nullptr) {
    std::fprintf(stderr, "warning: embedded font failed to load; falling back to ProggyClean\n");
    io.Fonts->AddFontDefault();
  }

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

  // ---- app state (N7: opens with the store defaults — NO startup solve, NO mesh; web parity) ---
  ShellState app;
  // The INTERACTIVE shell keeps the CPU conduction engine (the SolverThread default) even when
  // --plate-backend gpu was given: creating the conduction Vulkan context calls
  // volkLoadInstance/volkLoadDevice, which rewrite the process-GLOBAL dispatch tables the live
  // GpuWindow render loop is using — the exact constraint pinned at workshop_renderer.hpp
  // ("NEVER create a surfaceless [context] while the windowed device is alive"; adversarial
  // review 2026-07-10 confirmed it applies here, worst on hybrid-GPU boxes). In-app GPU solves
  // are deferred until the conduction context owns per-context dispatch (VolkDeviceTable, the
  // VMA pattern) — see e2-native-app-status.md. Headless paths (no window ever exists there)
  // honor --plate-backend gpu; the CPU engine is now pool-threaded to memory bandwidth.
  if (opts.plateBackend == "gpu")
    std::fprintf(stderr,
                 "[solver] --plate-backend gpu is headless-only for now (windowed shell keeps "
                 "the CPU engine; volk global-dispatch constraint) — see e2-native-app-status.md\n");
  // Windows display scale (150% ⇒ 1.5): follow it by default (View menu toggles). Applied
  // here, before the first frame — fonts rasterize crisply at the scaled size from frame one.
  {
    float sx = 1.0f, sy = 1.0f;
    glfwGetWindowContentScale(gpu->glfwWindow(), &sx, &sy);
    app.systemScale = sx > 0.0f ? sx : 1.0f;
    applyUiScale(app);
  }
  app.camAz = opts.camAz;
  app.camEl = opts.camEl;
#ifdef _WIN32
  app.hwnd = glfwGetWin32Window(gpu->glfwWindow());
#endif
  app.fieldTex = std::make_unique<cryostudio::FieldTexture>(
      gpu->physicalDevice(), gpu->device(), gpu->queueFamily(), gpu->queue());
  // N8 (U1b): the workshop offscreen renderer shares fieldTex's lifecycle — created after the
  // ImGui Vulkan backend init, reset beside fieldTex before backend shutdown. Creation failure
  // is LOUD but never fatal: the view draws its placeholder note while renderer == nullptr.
  {
    std::string wsRendererErr;
    app.workshopUi.renderer = cryostudio::WorkshopRenderer::create(*gpu, wsRendererErr);
    if (app.workshopUi.renderer == nullptr) {
      std::printf("workshop renderer unavailable: %s\n", wsRendererErr.c_str());
    }
  }

  // N7 (plan of record): the interactive startup sample solve is retired — the app opens with the
  // store defaults (no mesh set, view = Builder, web parity); the plate-lab tab shows its no-mesh
  // hints when visited. Review staging flags below may override the landing view.

  // Boot the engine ONCE (web App.tsx: initEngine on mount). The solver worker fetches the curated
  // fluid list (props->fluids()); the main-loop poll drains takeFluids() to Ready/Error. Until it
  // returns, chrome.engineStatus stays Booting (see the per-frame engineStatus computation below).
  app.solver.submitBoot();

  // --plate-demo <design.json> (N7 [F] visual-review staging, mirror --demo-run): load the design
  // into the store, supply the procedural sample geometry when the design names the sentinel, open
  // the Plate Lab, and fire the REAL runPlate action once the engine boots (plateDemoPending below).
  bool plateDemoPending = false;
  if (!opts.plateDemo.empty()) {
    std::ifstream pf(opts.plateDemo, std::ios::binary);
    if (!pf) { std::fprintf(stderr, "plate-demo: cannot open %s\n", opts.plateDemo.c_str()); return 1; }
    std::ostringstream ps;
    ps << pf.rdbuf();
    cryo::app::AppState::LoadResult plr = app.app.loadDesign(ps.str());
    if (!plr.ok) { std::fprintf(stderr, "plate-demo: design load: %s\n", plr.error.c_str()); return 1; }
    if (app.app.plate.expectedMeshName.has_value() &&
        *app.app.plate.expectedMeshName == cryo::plate::kSampleMeshName) {
      app.app.setPlateMesh(std::make_shared<cryo::TriangleMesh>(cryo::plate::generateSamplePlate()),
                           std::string(cryo::plate::kSampleMeshName));
    }
    // --import-stl (E4/P1 review staging): the design's named STL through the REAL import
    // pipeline, saved transforms applied — the Geometry card shows the body list.
    if (!opts.importStl.empty()) {
      std::string ierr;
      if (!importStlIntoApp(app.app, opts.importStl, ierr)) {
        std::fprintf(stderr, "plate-demo: import-stl: %s\n", ierr.c_str());
        return 1;
      }
    }
    app.app.setView(cryo::app::AppView::Platelab);
    plateDemoPending = true;
    std::printf("plate-demo: staged '%s'; Run fires when the engine is ready\n",
                opts.plateDemo.c_str());
  }
  // --view3d <layers>: review staging — the viewport opens in 3D with the z-cutoff pre-set (the
  // on-arrival reupload renders through it once the staged solve lands).
  if (opts.view3d != 0) {
    app.view3d = true;
    app.cutoff3d = opts.view3d < 0 ? -1 : opts.view3d;
  }

  // --demo-run <id> (N5.3 self-proof): stage the demo graph now and open the Results view; the
  // main loop fires the REAL chrome onRun action once the engine boots (see demoRunPending below).
  // Exercises the exact interactive path (beginRunCycle → submitCycle → finishRunCycle) so a
  // PrintWindow review can capture a solved Results view without desktop input.
  bool demoRunPending = !opts.demoRun.empty();
  if (demoRunPending) {
    const cryo::app::DemoDesign* demo = cryo::app::findDemo(opts.demoRun);
    if (demo == nullptr) {
      std::fprintf(stderr, "demo-run: unknown demo id '%s'\n", opts.demoRun.c_str());
      return 1;
    }
    app.app.setGraph(demo->nodes, demo->edges);  // copies (setGraph is by-value)
    app.app.setView(cryo::app::AppView::Results);
    std::printf("demo-run: staged '%s'; Run fires when the engine is ready\n", opts.demoRun.c_str());
  }

  // Windowed --load-demo <id> (N6 self-proof): stage the demo graph on the BUILDER view without
  // running it — the visual-review path for the node canvas (PrintWindow captures the graph,
  // palette, inspector without desktop input). Headless flag combos consumed --load-demo above.
  if (!opts.loadDemo.empty() && opts.demoRun.empty()) {
    const cryo::app::DemoDesign* demo = cryo::app::findDemo(opts.loadDemo);
    if (demo == nullptr) {
      std::fprintf(stderr, "load-demo: unknown demo id '%s'\n", opts.loadDemo.c_str());
      return 1;
    }
    app.app.setGraph(demo->nodes, demo->edges);
    app.app.setView(cryo::app::AppView::Builder);  // web loadDemo(): setGraph + view -> Builder
    std::printf("load-demo: staged '%s' on the Builder view\n", opts.loadDemo.c_str());
    if (!opts.selectNode.empty()) {
      app.app.setSelectedNode(opts.selectNode);  // review affordance (Options::selectNode)
      std::printf("load-demo: selected '%s'\n", opts.selectNode.c_str());
    }
  }

  // --ws-demo (N8 [F] visual-review staging, mirror --demo-run): land on the Workshop view so a
  // PrintWindow review captures the bench (parts/tints/tube gradients/gizmo/HUD/Inspector)
  // without desktop input. Composes with --load-demo/--open staging above and --frames.
  if (opts.ws.wsDemo) {
    app.app.setView(cryo::app::AppView::Workshop);
    std::printf("ws-demo: staged the Workshop view\n");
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

    // UI scale upkeep (between frames — fonts/style must never change mid-frame): re-poll the
    // window content scale (monitor moves / live scaler changes; GLFW_SCALE_TO_MONITOR already
    // resizes the window) and apply any pending View-menu toggle.
    {
      float sx = 0.0f, sy = 0.0f;
      glfwGetWindowContentScale(gpu->glfwWindow(), &sx, &sy);
      if (sx > 0.0f && sx != app.systemScale) {
        app.systemScale = sx;
        if (app.scaleWithWindows) app.uiScaleDirty = true;
      }
    }
    if (app.uiScaleDirty) applyUiScale(app);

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

    // N7: drain the latest finished plate-auto solve. The worker owns props (it built the sat
    // table + resolved inlet quality); the UI thread owns the GPU upload. Route the result through
    // the authoritative store (finishRunPlate — ok=false results included, the web resolve path),
    // then re-point the viewport at app.plate.result: mid-z slice on arrival, view3d/camera
    // preserved, field texture re-uploaded from the new result.
    if (auto done = app.solver.takePlateAutoResult()) {
      app.app.finishRunPlate(done->result);
      app.sliceK = done->result ? done->result->grid.nz / 2 : 0;
      reuploadSliceFromApp(app);
    }
    // While a plate solve is in flight, forward the worker's progress to the store (web runPlate's
    // progress callback: set plate.progress). progress()<0 ⇒ indeterminate (web pct: null).
    if (app.app.plate.running) {
      const double pct = app.solver.progress();
      const std::optional<double> pctOpt =
          pct >= 0.0 ? std::optional<double>(pct) : std::nullopt;
      app.app.setPlateProgress(pctOpt, app.solver.note());
    }

    // N5.2: drain the boot fluids. ok ⇒ store the curated fluid list on the AppState (engineReady)
    // and mark boot ready; !ok ⇒ record chrome.engineError (its "rebuild with CoolProp" message)
    // and leave the engine flagged failed. Consumed exactly once (takeFluids clears the flag).
    if (auto bd = app.solver.takeFluids()) {
      app.bootReturned = true;
      app.bootOk = bd->ok;
      if (bd->ok) {
        app.app.engineReady(std::move(bd->fluids));  // fluids → AppState::fluids (web initEngine resolve)
        app.chrome.engineError.clear();
      } else {
        app.chrome.engineError = bd->error;
        app.app.engineFailed(bd->error);
      }
    }

    // --demo-run: fire the staged Run exactly once, through the same ChromeActions path the
    // TopBar button uses, as soon as the boot resolves. A failed boot cancels it (the button
    // would be disabled then too — same engineStatus==Ready gating).
    if (demoRunPending && app.bootReturned) {
      demoRunPending = false;
      if (app.bootOk) {
        makeChromeActions(app).onRun();
        std::printf("demo-run: Run fired\n");
      } else {
        std::fprintf(stderr, "demo-run: engine boot failed — Run not fired\n");
      }
    }

    // --plate-demo: fire the staged plate Run exactly once, through the SAME PlateLabActions path
    // the panel's Run button uses (beginRunPlate → submitPlateAuto), as soon as the boot resolves.
    if (plateDemoPending && app.bootReturned) {
      plateDemoPending = false;
      if (app.bootOk) {
        makePlateLabActions(app).runPlate();
        std::printf("plate-demo: Run fired\n");
      } else {
        std::fprintf(stderr, "plate-demo: engine boot failed — Run not fired\n");
      }
    }

    // N5.2: drain a finished cycle solve. Route per app_state.hpp's async split, mirroring the web
    // runCycle resolve-vs-reject: the worker ALWAYS publishes a CycleDone (it never throws to the
    // UI), so a solveSystem-produced result (ok=true — a clean solve; view→Results) goes through
    // finishRunCycle with domesWanted merged and stay=false. A null/absent result body — the only
    // transport failure the UI thread can observe — is the reject analogue → failRunCycle. (An
    // engine-unavailable ok=false result cannot arise here in the shipping CoolProp build: Run is
    // gated on engineStatus==Ready, which requires a successful boot; a NO_CONVERGENCE ok=false
    // result is a web *resolve* and is carried through finishRunCycle so the Results view shows it.)
    if (auto cyc = app.solver.takeCycleResult()) {
      if (cyc->result) {
        // N8 (U1b deviation adjudicated): a run finishing while the WORKSHOP view is active
        // stays there — the web HUD's runCycle({stay: true}). The web TopBar run navigates
        // to Results even from the workshop; native folds both into the view-based rule
        // (accepted micro-deviation, recorded — the HUD is the workshop's primary Run).
        const bool stay = app.app.view == cryo::app::AppView::Workshop;
        app.app.finishRunCycle(cyc->result, std::move(cyc->domes), stay);
      } else {
        app.app.failRunCycle("cycle solve produced no result");
      }
    }

    // N5.2: compute the DISPLAYED chrome engine status each frame (mirrors web workerStatus
    // precedence): Error (boot failed) > Booting (boot not yet returned) > Busy (a solve is in
    // flight: the solver worker is busy OR a cycle run is pending in the store) > Ready.
    if (app.bootReturned && !app.bootOk) {
      app.chrome.engineStatus = cryostudio::ui::EngineStatus::Error;
    } else if (!app.bootReturned) {
      app.chrome.engineStatus = cryostudio::ui::EngineStatus::Booting;
    } else if (app.solver.busy() || app.app.cycleRunning) {
      app.chrome.engineStatus = cryostudio::ui::EngineStatus::Busy;
    } else {
      app.chrome.engineStatus = cryostudio::ui::EngineStatus::Ready;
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
  app.workshopUi.renderer.reset();  // N8 (U1b): same teardown ordering (backend + device alive)
  ImGui_ImplVulkan_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  // ~GpuWindow: destroy swapchain helper, descriptor pool, device, surface, instance, window.
  gpu.reset();

  std::printf("shutdown clean\n");
  return 0;
}
