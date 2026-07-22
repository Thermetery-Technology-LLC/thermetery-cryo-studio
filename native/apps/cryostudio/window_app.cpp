// ============================================================================================
// window_app.cpp — Cryo Studio GLFW/Vulkan/ImGui application lifetime.
//
// A GLFW + Vulkan + Dear ImGui (docking) window: owns the full application session, composes
// the Builder, Plate Lab, Workshop, and Results views, runs a FIFO-vsync frame loop, and tears
// every UI/GPU/worker resource down in dependency order.
//
//   --frames N   window-lifecycle verification: render exactly N frames, then exit(0) cleanly.
//                Lets local gates exercise the real window without leaving it open.
//   (no arg)     run until the window is closed.
//
// The frame loop follows the canonical ImGui GLFW+Vulkan example's FrameRender/FramePresent
// pair over the ImGui_ImplVulkanH_Window helper (robust swapchain sync — we do NOT hand-roll
// it). volk is wired into the ImGui backend via ImGui_ImplVulkan_LoadFunctions (REQUIRED under
// VK_NO_PROTOTYPES). No validation layers exist on the target box.
// ============================================================================================
#include "window_app.hpp"

#include "cli_options.hpp"
#include "credits.hpp"
#include "gpu_window.hpp"
#include "field_texture.hpp"
#include "solver_thread.hpp"
#include "ui/chrome_state.hpp"  // N5.2: ChromeState/ChromeActions + drawTopBar/drawStatusBar
#include "ui/ui_scale.hpp"      // session UI scale (Windows display-scale mirror)
#include "ui/results_view.hpp"  // N5.3: drawResultsView (Results window content)
#include "ui/builder/builder_canvas.hpp"   // N6: BuilderUiState + drawBuilderCanvas
#include "ui/builder/builder_palette.hpp"  // N6: drawBuilderPalette
#include "ui/builder/inspector.hpp"        // N6: drawInspector
#include "ui/platelab/loadmap_editor.hpp"  // N7: drawLoadMapEditor
#include "ui/platelab/plate_panels.hpp"    // N7: PlateLabUiState + the four plate-lab cards
#include "ui/platelab/plate_viewport.hpp"
#include "ui/transient/transient_panels.hpp"  // E9/α: native-only transient UI (own view-model)

#include "cryo/plate/transient.hpp"  // E9/α: Lane B's PowerProfile + authoritative preset generators
#include "ui/ui_font.hpp"
#include "ui/view_registry.hpp"
#include "ui/workshop/workshop_view.hpp"   // N8: WorkshopViewState + drawWorkshopView
#include "win32_dialog.hpp"
#include "window_async_controller.hpp"
#include "window_frame_renderer.hpp"
#include "window_staging.hpp"
#include "window_view_transition.hpp"
#include "workshop_renderer.hpp"           // N8: V1 offscreen instanced-Lambert pipeline

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <imgui_internal.h>  // DockBuilder API (per-view initial dock layouts; N5.2)

#include <algorithm>
#include <cstdio>
#include <cstdlib>  // std::getenv (APPDATA lookup, _WIN32 boundary)
#include <ctime>  // std::time/std::strftime — date-stamped default Save filename (UI boundary only)
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"      // cryo::app::demos / findDemo (canned demo designs)

#ifdef _WIN32
#include <direct.h>  // _mkdir
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>  // glfwGetWin32Window → HWND for the native file dialogs
#endif

namespace {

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

// Window-side, UI-thread-owned composition state. Authoritative design/solve state lives in
// cryo::app::AppState; the other members are device resources or component-local UI state.
struct ShellState {
  std::unique_ptr<cryostudio::FieldTexture> fieldTex;
  // N7: the plate result is authoritative in app.plate.result (the store). The shell owns the
  // device-bound texture; the pure presentation state and ImGui adapter live in plate_viewport.*.
  // The legacy solve fields (result/hasResult/input/table/srcLabel/design) are retired: the
  // interactive Run path now flows through app.beginRunPlate → SolverThread::submitPlateAuto →
  // finishRunPlate, and the File menu re-points to the AppState document flow (chrome actions).
  cryostudio::ui::PlateViewportState plateViewport;
  cryostudio::ui::PlateViewportCache plateViewportCache;
  bool showCredits{false};                     // Help > About toggles the Credits window
  void* hwnd{nullptr};                         // GLFW window HWND, for the native file dialogs

  // N5.2 chrome integration ------------------------------------------------------------------
  cryo::app::AppState app;         // the store mirror the chrome bars READ/WRITE (view, cycle, fluids…)
  // Declared after AppState so its destructor stops/joins the worker before AppState is destroyed.
  cryostudio::SolverThread solver;  // N3.3 raw plate + N5.1 cycle + N7 auto-plate
  cryostudio::WindowAsyncController asyncController;
  cryostudio::ui::ChromeState chrome;  // transient load-error banner

  // N6 Builder view --------------------------------------------------------------------------
  cryostudio::ui::BuilderUiState builder;  // canvas view transform + interaction state
  std::optional<cryo::app::AppView> mountedView;  // component-lifecycle boundary

  // N7 Plate Lab parity ------------------------------------------------------------------------
  cryostudio::ui::PlateLabUiState platelab;  // panel + load-map transient UI state

  // E9/α transient (native-only, D-E9-12) -----------------------------------------------------
  // Own view-model/state slice — NOT a mirror of plate_panel_model/results_panel_model. The
  // floating "Transient march (E9α)" window (opened from the View menu) owns its own field
  // viewport preferences (transient.viewport) + this cache.
  cryostudio::ui::TransientUiState transient;
  cryostudio::ui::PlateViewportCache transientViewportCache;

  // N8 Workshop 3D -----------------------------------------------------------------------------
  cryostudio::ui::WorkshopViewState workshopUi;  // camera + interaction + writeback + renderer
  /// "Remember camera view" (MeshPanel.tsx / uiPrefsStore.persistCamera). Session-scoped
  /// in both implementations. When false, switching into a 3D view re-frames its orbit camera.
  bool persistCamera{false};

  /// UI scaling (View ▸ "Scale UI with Windows display", default ON). `systemScale` is the
  /// GLFW window content scale — the Windows resolution scaler (1.5 at 150%) — re-polled
  /// every frame so monitor moves re-apply. Session-scoped like persistCamera. `uiScaleDirty`
  /// defers (re)application to the TOP of the frame loop: fonts/style must never change
  /// mid-frame.
  bool scaleWithWindows{true};
  float systemScale{1.0f};
  bool uiScaleDirty{false};
};

// Workshop route edits are debounced before they update edge.line. Any action that consumes or
// replaces the graph must first publish the visible route state; flushAll is idempotent.
void flushWorkshopWrites(ShellState& st) {
  if (st.workshopUi.writeback) st.workshopUi.writeback->flushAll();
}

// Reverse-order cleanup for every return path after ImGui setup begins. GpuWindow is declared
// before this guard, so the backend/context always disappear before the Vulkan window/device.
struct ImGuiBackendLifetime {
  cryostudio::GpuWindow& gpu;
  bool contextCreated{false};
  bool glfwBackendInitialized{false};
  bool vulkanBackendInitialized{false};

  ~ImGuiBackendLifetime() {
    if (vulkanBackendInitialized) {
      (void)vkDeviceWaitIdle(gpu.device());
      ImGui_ImplVulkan_Shutdown();
    }
    if (glfwBackendInitialized) ImGui_ImplGlfw_Shutdown();
    if (contextCreated) ImGui::DestroyContext();
  }
};

// Declared after ShellState so this runs first: publish pending route writes, wait for window GPU
// work, and release ImGui-backed images. ShellState then joins SolverThread while both the ImGui
// backend and GpuWindow are still alive.
struct ShellSessionLifetime {
  ShellState& state;
  VkDevice device;

  ~ShellSessionLifetime() {
    cryostudio::ui::workshopViewUnmounted(state.workshopUi);
    (void)vkDeviceWaitIdle(device);
    state.fieldTex.reset();
    state.workshopUi.renderer.reset();
  }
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

void showFileError(ShellState& st, std::string error) {
  st.chrome.loadError = std::move(error);
  st.chrome.loadErrorUntil = ImGui::GetTime() + 6.0;
}

// Start a cycle run with the caller's navigation policy. The worker carries the generation token;
// the shell retains `stay` beside that token so a tab switch while solving cannot rewrite intent.
bool startCycleRun(ShellState& st, bool stay) {
  std::optional<cryostudio::WindowCycleSubmission> run =
      st.asyncController.beginCycleRun(st.app, stay, [&st]() { flushWorkshopWrites(st); });
  if (!run.has_value()) return false;
  st.solver.submitCycle(std::move(run->spec), std::move(run->domesWanted), run->token);
  return true;
}

// v0.5 (D-V5-2): route a plate submission to the right SolverThread mailbox — the coupled mailbox
// (re-solve the cycle at each candidate load) when the store flagged the coupled condition, else
// the byte-identical plate-auto mailbox. Shared by the interactive Run and the plate-demo startup.
void submitPlateSubmission(ShellState& st, cryostudio::WindowPlateSubmission&& run) {
  if (run.coupledCycleSpec.has_value()) {
    st.solver.submitPlateCoupled(std::move(run.input), std::move(*run.coupledCycleSpec),
                                 run.commandedChargeKg, run.token);
  } else {
    st.solver.submitPlateAuto(std::move(run.input), run.token);
  }
}

bool startPlateRun(ShellState& st) {
  std::optional<cryostudio::WindowPlateSubmission> run =
      st.asyncController.beginPlateRun(st.app);
  if (!run.has_value()) return false;
  submitPlateSubmission(st, std::move(*run));
  return true;
}

// Adapt SolverThread's transport structs to one device-neutral controller snapshot. Reading all
// ready slots first does not bypass ownership: AppState still accepts every event by token and
// captured input revision inside WindowAsyncController::advance.
cryostudio::WindowAsyncEvents takeWindowAsyncEvents(ShellState& st) {
  cryostudio::WindowAsyncEvents events;
  if (auto done = st.solver.takePlateAutoResult()) {
    if (done->token.has_value()) {
      events.plate = cryostudio::WindowPlateCompletion{
          std::move(done->result), *done->token};
    } else {
      events.plateCompletionTokenMissing = true;
    }
  }
  // v0.5 (D-V5-2): the coupled mailbox publishes a PlateSimResult through the SAME completion path
  // as plate-auto (finishRunPlate by token). The plate-auto and coupled mailboxes are mutually
  // exclusive per run (the store routes to exactly one), so draining both here cannot double-finish.
  if (auto done = st.solver.takeCoupledResult()) {
    if (done->token.has_value()) {
      events.plate = cryostudio::WindowPlateCompletion{std::move(done->result), *done->token};
    } else {
      events.plateCompletionTokenMissing = true;
    }
  }
  if (st.app.plate.running) {
    cryostudio::SolverThread::ProgressSnapshot progress = st.solver.progressSnapshot();
    events.plateProgress = cryostudio::WindowPlateProgress{
        progress.pct, std::move(progress.note), std::move(progress.token)};
  }
  if (auto boot = st.solver.takeFluids()) {
    events.boot = cryostudio::WindowBootCompletion{
        boot->ok, std::move(boot->fluids), std::move(boot->error)};
  }
  if (auto done = st.solver.takeCycleResult()) {
    if (done->token.has_value()) {
      events.cycle = cryostudio::WindowCycleCompletion{
          std::move(done->result), std::move(done->domes), *done->token};
    } else {
      events.cycleCompletionTokenMissing = true;
    }
  }
  return events;
}

// Build the ChromeActions surface the TopBar invokes. Constructed fresh each frame (cheap —
// std::function over lambdas capturing &st; no per-frame allocation of note): keeps the wiring
// beside the shell state it mutates and avoids any lifetime coupling to a persistent object.
cryostudio::ui::ChromeActions makeChromeActions(ShellState& st) {
  cryostudio::ui::ChromeActions actions;

  // TopBar runCycle() uses the default navigation policy: completion opens Results. Workshop's
  // HUD supplies stay=true separately in drawWorkshopWindow.
  actions.onRun = [&st]() {
    (void)startCycleRun(st, /*stay=*/false);
  };

  // onSaveDesign — web handleSave(): native save dialog (date-stamped default) → write the store's
  // serialized design bytes to the chosen path (binary, byte-exact — serializeDesign is document-
  // preserving). The File menu and top bar share this AppState document flow.
  actions.onSaveDesign = [&st]() {
    std::optional<std::string> path = cryostudio::saveDesignDialog(st.hwnd, dateStampedSaveName());
    if (!path.has_value()) return;
    flushWorkshopWrites(st);
    const std::string bytes = st.app.serializeDesign();
    std::ofstream out(*path, std::ios::binary);
    if (!out) {
      showFileError(st, "cannot create file: " + *path);
      return;
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) {
      showFileError(st, "cannot write file: " + *path);
      return;
    }
    st.chrome.loadError.clear();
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
      showFileError(st, "cannot open file: " + *path);
      return;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    // Flush while the old graph is still installed. Otherwise a pending write with a reused edge
    // id could land in the newly loaded design during the view-transition unmount.
    flushWorkshopWrites(st);
    cryo::app::AppState::LoadResult lr = st.app.loadDesign(ss.str());
    if (!lr.ok) {
      showFileError(st, lr.error);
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
    flushWorkshopWrites(st);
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

  ImGui::DockBuilderDockWindow(cryostudio::ui::viewDescriptor(view).windowTitle, dockspaceId);
  ImGui::DockBuilderFinish(dockspaceId);
}

// Draw a dockspace for the active view over the work area between the top/status bars, seeding its
// default layout once per (view, layout-version). Each view gets its OWN dockspace id so switching
// views swaps the whole panel set and its saved arrangement independently (per-view docking).
// Returns the dockspace id so the caller's per-view windows dock into it.
ImGuiID drawViewDockspace(cryo::app::AppView view) {
  // One stable id per view (folded with the marker so a version bump seeds a fresh node tree).
  char idName[48];
  const cryostudio::ui::ViewDescriptor& descriptor =
      cryostudio::ui::viewDescriptor(view);
  std::snprintf(idName, sizeof(idName), "##CryoDock_%s_v%d", descriptor.stableKey,
                kDockLayoutVersion);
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
  std::snprintf(hostName, sizeof(hostName), "##CryoDockHost_%s", descriptor.stableKey);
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

// The Plate viewport module stays device-neutral. These callbacks are the only bridge to the
// shell-owned FieldTexture, whose Vulkan descriptor may be recreated by an upload.
cryostudio::ui::PlateViewportDeps makePlateViewportDeps(ShellState& st) {
  cryostudio::ui::PlateViewportDeps deps;
  deps.upload = [&st](int width, int height,
                      const cryostudio::ui::PlateViewportPixels& pixels) {
    if (st.fieldTex) (void)st.fieldTex->upload(width, height, pixels);
  };
  deps.currentTexture = [&st]() {
    if (!st.fieldTex || !st.fieldTex->valid()) {
      return cryostudio::ui::PlateViewportTextureView{};
    }
    cryostudio::ui::PlateViewportTextureView view{};
    view.textureId = st.fieldTex->textureId();
    view.width = st.fieldTex->width();
    view.height = st.fieldTex->height();
    // D-V4-9 (0.4.2 review NOTE-1): the point-sampling switch is the ImGui Vulkan backend's OWN
    // draw callback, registered into platform_io at backend init (imgui_impl_vulkan.cpp) — it
    // binds the backend's set-1 NEAREST sampler descriptor. null before init ⇒ the viewport keeps
    // the default linear sampler.
    view.setSamplerNearest = ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest;
    return view;
  };
  return deps;
}

// Borrowed derived plate geometry for the viewport's pre-solve CAD preview + post-solve overlay
// (web Viewport3D selectors). All references are into AppState, valid for the frame.
cryostudio::ui::PlateViewportGeometry makePlateViewportGeometry(ShellState& st) {
  cryostudio::ui::PlateViewportGeometry geometry;
  geometry.mesh = st.app.plate.mesh.get();
  geometry.bodies = &st.app.plate.bodies;
  geometry.hiddenBodies = &st.app.plate.meshImport.hiddenBodies;
  geometry.bounds = st.app.plate.meshBounds;
  // P2 viz MAJOR-1: the render key needs mesh CONTENT identity, not just allocation identity —
  // a Load-face / Center-on-origin re-derive copy-assigns into the same bodies buffer. Every
  // mesh mutation bumps plateInputRevision (markPlateInputChanged), so it is the truthful signal.
  geometry.inputRevision = st.app.plateInputRevision;
  return geometry;
}

void applyWindowAsyncEffects(ShellState& st, cryostudio::WindowAsyncEffects effects) {
  if (effects.plateResultAccepted && st.app.plate.result) {
    cryostudio::ui::plateViewportResultArrived(st.plateViewport, st.app.plate.result->grid.nz);
    cryostudio::ui::refreshPlateViewport(st.app.plate.result, makePlateViewportGeometry(st),
                                         st.plateViewport, makePlateViewportDeps(st));
  }
  if (effects.cycleSubmission.has_value()) {
    cryostudio::WindowCycleSubmission& run = *effects.cycleSubmission;
    st.solver.submitCycle(std::move(run.spec), std::move(run.domesWanted), run.token);
  }
  if (effects.plateSubmission.has_value()) {
    submitPlateSubmission(st, std::move(*effects.plateSubmission));
  }
  for (cryostudio::WindowAsyncNotice notice : effects.notices) {
    std::FILE* stream = cryostudio::windowAsyncNoticeIsError(notice) ? stderr : stdout;
    std::fprintf(stream, "%s\n", cryostudio::windowAsyncNoticeText(notice));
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
    (void)startPlateRun(st);
  };
  return actions;
}

// E9/α transient controller seam (native-only). ACTION callbacks the transient UI invokes,
// coded against Lane C's SolverThread mailbox SKETCH (submitTransient / requestTransientCancel /
// submitScrub) + Lane B's generator. INTEGRATION SEAM — the run/cancel/scrub bodies are STUBBED
// so the exe launches before Lanes B/C land (their symbols are not yet in this tree; Lane C's
// branch is deliberately NOT merged here — header-shape agreement via the sketch is the
// contract). At integration, replace the stub bodies with the exact calls below:
//
//   controller.submit  → st.solver.submitTransient(*st.app.plateInput(),
//                            toTransientSpec(st.transient.spec, st.transient.profiles));
//   controller.cancel  → st.solver.requestTransientCancel();
//   controller.requestScrub(k) → st.solver.submitScrub(k);
//   controller.compilePreset   → Lane B's cryo::plate::generateProfile(kind, params, dur)
//                                 (adapted to TransientProfile); defaults to the UI fallback.
//   controller.importCsv → openFileDialog(...) → Lane B's CSV compile → resampled PWL
//                          (left UNSET here so the editor hides the button until B lands).
cryostudio::ui::TransientController makeTransientController(ShellState& st) {
  cryostudio::ui::TransientController controller;
  // compilePreset is wired to Lane B's AUTHORITATIVE generators (real in 85d4d17) so the editor's
  // compiled PWL matches the engine byte-for-byte; the UI fallback stays the controller's default.
  controller.compilePreset = [](cryostudio::ui::TransientPresetKind kind,
                                const cryostudio::ui::TransientPresetParams& params, double dur) {
    namespace cp = cryo::plate;
    using K = cryostudio::ui::TransientPresetKind;
    cp::PowerProfile p;
    switch (kind) {
      case K::Constant: p = cp::constantProfile(params.constantW); break;
      case K::Step: p = cp::stepProfile(params.step0W, params.step1W, params.stepTimeS); break;
      case K::Pl1Pl2: p = cp::pl1Pl2Profile(params.pl2W, params.pl1W, params.tauS); break;
      case K::PulseTrain:
        p = cp::pulseTrainProfile(params.pulseLowW, params.pulseHighW, params.pulsePeriodS,
                                  params.pulseDuty, dur);
        break;
    }
    cryostudio::ui::TransientProfile out;
    out.reserve(p.breakpoints.size());
    for (const cp::ProfileBreakpoint& bp : p.breakpoints) out.push_back({bp.tS, bp.powerW});
    return cryostudio::ui::normalizeProfile(std::move(out));
  };
  // Run/cancel/scrub STAY stubbed: they need Lane C's SolverThread mailbox (submitTransient /
  // requestTransientCancel / submitScrub), whose branch is deliberately NOT merged here. At
  // integration the bodies become the exact calls in the block above makeTransientController.
  controller.submit = [&st]() { (void)st; /* INTEGRATION: st.solver.submitTransient(...) */ };
  controller.cancel = [&st]() { (void)st; /* INTEGRATION: st.solver.requestTransientCancel() */ };
  controller.requestScrub = [&st](int step) {
    (void)st;
    (void)step; /* INTEGRATION: st.solver.submitScrub(step) */
  };
  // importCsv stays UNSET (the editor hides the button) until Lane B's compileCsvProfile lands
  // (a stub in 85d4d17). INTEGRATION: openFileDialog → read → cryo::plate::compileCsvProfile(text,
  // spec.durationS, dtResampleS) → outcome.ok ? toTransientProfile(outcome.profile) : nullopt.
  return controller;
}

// E9/α read-side snapshot. INTEGRATION SEAM: assemble from Lane C's mailbox each frame —
// st.solver.takeTransientResult() → summarize Lane B's TransientResult into a shell-owned
// TransientResultsSummary (point live.summary at it); build timeS/series/keyframeSteps/tickSteps/
// peakStep from the result; st.solver.takeScrubResult() → adapt the TransientField to a
// PlateSimResult for live.scrubbedResult (+ live.scrubbedStep); progress via
// st.solver.progressSnapshot() (pct + "t = … s" note). STUBBED empty here (pre-run state) so
// every surface renders its honest placeholder and the exe launches before Lanes B/C land.
cryostudio::ui::TransientLiveData takeTransientLiveData(ShellState& st) {
  (void)st;
  return cryostudio::ui::TransientLiveData{};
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
  const bool open = ImGui::Begin(
      cryostudio::ui::viewDescriptor(cryo::app::AppView::Platelab).windowTitle);
  ImGui::PopStyleVar();
  if (open) {
    const bool narrow = ImGui::GetContentRegionAvail().x < 1200.0f * us;
    const float kLeftW = (narrow ? 260.0f : 300.0f) * us;
    const float kRightW = (narrow ? 340.0f : 400.0f) * us;
    const float kGap = 10.0f * us;
    cryostudio::ui::PlateLabFrameCommands commands;
    cryostudio::ui::PlateLabActions actions = makePlateLabActions(st);
    actions.runPlate = [&commands]() { cryostudio::ui::requestPlateRun(commands); };
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kGap, 0.0f));

    if (ImGui::BeginChild("platelab-left", ImVec2(kLeftW, 0))) {
      cryostudio::ui::drawGeometryPanel(st.app, st.platelab, actions, st.persistCamera);
      cryostudio::ui::drawPlateSimPanel(st.app, st.platelab, actions);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    const float centreW = std::max(1.0f, ImGui::GetContentRegionAvail().x - kRightW - kGap);
    if (ImGui::BeginChild("platelab-center", ImVec2(centreW, 0))) {
      const cryostudio::ui::PlateViewportDeps viewportDeps = makePlateViewportDeps(st);
      cryostudio::ui::drawPlateViewport(st.app.plate.result, makePlateViewportGeometry(st),
                                        st.plateViewport, st.plateViewportCache, viewportDeps,
                                        st.app.plate.material.k);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    if (ImGui::BeginChild("platelab-right", ImVec2(kRightW, 0))) {
      cryostudio::ui::drawLoadMapEditor(st.app, st.platelab);
      cryostudio::ui::drawPlateResultsPanel(st.app, st.platelab);
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
    if (cryostudio::ui::takePlateRunRequest(commands)) (void)startPlateRun(st);
  }
  ImGui::End();
}

// Results view (N5.3): the shell owns the dockable "Results" window; ui/results_view.cpp owns
// its content (empty / solver-error / full-dashboard states per the results_view.hpp contract).
void drawResultsWindow(ShellState& st) {
  if (ImGui::Begin(
          cryostudio::ui::viewDescriptor(cryo::app::AppView::Results).windowTitle)) {
    cryostudio::ui::drawResultsView(st.app);
  }
  ImGui::End();
}

// Workshop view (N8): the shell owns the dockable "Workshop" window; ui/workshop/
// workshop_view.cpp owns its content per the workshop_view.hpp contract (U1b). The deps
// carry the Workshop-specific Run policy + the frame clock for the writeback debounce.
void drawWorkshopWindow(ShellState& st) {
  if (ImGui::Begin(
          cryostudio::ui::viewDescriptor(cryo::app::AppView::Workshop).windowTitle)) {
    cryostudio::ui::WorkshopViewDeps deps;
    deps.onRun = [&st]() { (void)startCycleRun(st, /*stay=*/true); };
    deps.nowMs = ImGui::GetTime() * 1000.0;
    deps.solverBusy = st.app.workerStatus() == cryo::app::WorkerStatus::Busy;
    cryostudio::ui::drawWorkshopView(st.app, st.workshopUi, deps);
  }
  ImGui::End();
}

// Builder view (N6): the shell owns the dockable "Builder" window; the three panes mirror the
// web's fixed grid (builder.css: 216px palette | 1fr canvas | 264px inspector). Pane CONTENT
// is owned by ui/builder/{builder_palette,builder_canvas,inspector}.cpp per their contracts.
void drawBuilderWindow(ShellState& st) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const bool open = ImGui::Begin(
      cryostudio::ui::viewDescriptor(cryo::app::AppView::Builder).windowTitle);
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
      cryostudio::ui::drawInspector(st.app, st.builder.inspector);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::PopStyleVar();
  }
  ImGui::End();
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
      ImGui::Separator();
      // E9/α: the native-only transient march window (floating, like About/Credits).
      ImGui::MenuItem("Transient march (E9\xCE\xB1)", nullptr, &st.transient.open);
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
  cryostudio::ui::drawStatusBar(st.app);

  // --- per-view dockspace over the remaining work area, then that view's windows ---
  const cryo::app::AppView view = st.app.view;
  // Conditional views unmount on real tab changes. First sight is an initial mount, so startup
  // staging (notably `--cam`) is not mistaken for a synthetic transition from Builder.
  const cryostudio::WindowViewTransitionPlan transition =
      cryostudio::planWindowViewTransition(st.mountedView, view, st.persistCamera,
                                           st.plateViewport.view3d);
  if (transition.changed) {
    for (std::size_t i = 0; i < transition.actionCount; ++i) {
      switch (transition.actions[i]) {
        case cryostudio::WindowViewAction::UnmountWorkshop:
          cryostudio::ui::workshopViewUnmounted(st.workshopUi);
          break;
        case cryostudio::WindowViewAction::UnmountBuilder:
          cryostudio::ui::builderViewUnmounted(st.builder);
          break;
        case cryostudio::WindowViewAction::UnmountPlateLab:
          cryostudio::ui::plateLabViewUnmounted(st.platelab);
          break;
        case cryostudio::WindowViewAction::ResetPlateCamera:
          cryostudio::ui::resetPlateViewportCamera(st.plateViewport);
          break;
        case cryostudio::WindowViewAction::RefreshPlateViewport:
          cryostudio::ui::refreshPlateViewport(st.app.plate.result, makePlateViewportGeometry(st),
                                               st.plateViewport, makePlateViewportDeps(st));
          break;
        case cryostudio::WindowViewAction::ResetWorkshopCamera:
          st.workshopUi.camera = cryo::app::workshop::WorkshopCamera{};
          break;
      }
    }
    st.mountedView = view;
  }
  drawViewDockspace(view);
  switch (view) {
    case cryo::app::AppView::Platelab: drawPlateLabView(st); break;
    case cryo::app::AppView::Builder:  drawBuilderWindow(st); break;
    case cryo::app::AppView::Workshop: drawWorkshopWindow(st); break;
    case cryo::app::AppView::Results:  drawResultsWindow(st); break;
  }

  // E9/α transient march window — native-only, floating (view-independent, like About/Credits).
  // The controller seam + live-data snapshot are shell-assembled from Lane C's mailbox (STUBBED
  // pre-B/C; see makeTransientController / takeTransientLiveData). The scrubbed-field viewport
  // reuses the field-agnostic drawPlateViewport; at integration a second FieldTexture (or a
  // draw-order guard vs. the plate-lab viewport) avoids sharing the shell texture while both are
  // visible — until scrubbedResult is non-null (post-integration) the viewport is never drawn.
  if (st.transient.open) {
    cryostudio::ui::TransientController controller = makeTransientController(st);
    cryostudio::ui::TransientLiveData live = takeTransientLiveData(st);
    cryostudio::ui::drawTransientWindow(st.app, st.transient, controller, live,
                                        makePlateViewportGeometry(st), st.transientViewportCache,
                                        makePlateViewportDeps(st), st.app.plate.material.k);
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
        for (const auto& d : cryostudio::creditsManifest()) {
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

namespace cryostudio {
namespace {

int runWindowSession(const Options& opts) {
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

  ImGuiBackendLifetime imguiLifetime{*gpu};

  // ---- initial swapchain at the real framebuffer size --------------------------------------
  int fbW = 0, fbH = 0;
  glfwGetFramebufferSize(gpu->glfwWindow(), &fbW, &fbH);
  gpu->createOrResizeSwapchain(fbW, fbH);

  // ---- Dear ImGui context + docking + .ini policy ------------------------------------------
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  imguiLifetime.contextCreated = true;
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  static std::string iniPath = resolveIniPath();  // must outlive ImGui (holds the c_str()).
  io.IniFilename = iniPath.c_str();
  std::printf("imgui.ini: %s\n", iniPath.c_str());
  ImGui::StyleColorsDark();

  // ---- UI font: embedded DejaVu Sans 2.37 (third_party/dejavu-fonts) ------------------------
  if (cryostudio::ui::addEmbeddedUiFont(io) == nullptr) {
    std::fprintf(stderr, "warning: embedded font failed to load; falling back to ProggyClean\n");
    io.Fonts->AddFontDefault();
  }

  // ---- backends: GLFW-for-Vulkan + Vulkan-via-volk -----------------------------------------
  if (!ImGui_ImplGlfw_InitForVulkan(gpu->glfwWindow(), /*install_callbacks=*/true)) {
    std::fprintf(stderr, "fatal: ImGui_ImplGlfw_InitForVulkan failed\n");
    return 1;
  }
  imguiLifetime.glfwBackendInitialized = true;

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
  imguiLifetime.vulkanBackendInitialized = true;

  // ---- app state (N7: opens with the store defaults — NO startup solve, NO mesh; web parity) ---
  ShellState app;
  ShellSessionLifetime shellLifetime{app, gpu->device()};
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
  cryostudio::ui::setPlateViewportCamera(app.plateViewport, opts.camAz, opts.camEl);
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
    app.workshopUi.adapter.invalidateRenderTarget();
    app.workshopUi.renderer = cryostudio::WorkshopRenderer::create(*gpu, wsRendererErr);
    if (app.workshopUi.renderer == nullptr) {
      std::printf("workshop renderer unavailable: %s\n", wsRendererErr.c_str());
    }
  }

  // N7 (plan of record): the interactive startup sample solve is retired — the app opens with the
  // store defaults (no mesh set, view = Builder, web parity); the plate-lab tab shows its no-mesh
  // hints when visited. Review staging flags below may override the landing view.

  // Boot the engine ONCE (web App.tsx: initEngine on mount). The solver worker fetches the curated
  // fluid list (props->fluids()); the main-loop poll drains takeFluids() into AppState's
  // EngineCoordinator. Until it returns, workerStatus() remains Booting.
  app.solver.submitBoot();

  // Validate and apply the mutually-exclusive window startup source. This owns the documented
  // --open/--mesh path as well as the review-only demo latches; no staging flag is silently ignored.
  const WindowStagingResult staged = stageWindowStartup(app.app, opts);
  if (!staged.ok) {
    std::fprintf(stderr, "%s\n", staged.error.c_str());
    return 1;
  }
  app.asyncController.stageStartupRun(staged.startupRun);
  for (const std::string& notice : staged.notices) std::printf("%s\n", notice.c_str());

  // --view3d <layers>: review staging — the viewport opens in 3D with the z-cutoff pre-set (the
  // on-arrival reupload renders through it once the staged solve lands).
  cryostudio::ui::stagePlateViewport3d(app.plateViewport, opts.view3d);

  // ---- main loop ---------------------------------------------------------------------------
  int rendered = 0;
  while (true) {
    if (opts.frameLimited) {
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
      if (cryostudio::zeroExtentAction(opts.frameLimited) ==
          cryostudio::ZeroExtentAction::Wait) {
        glfwWaitEventsTimeout(0.05);
        continue;
      }
      std::fprintf(stderr,
                   "fatal: --frames verification cannot render a zero-size framebuffer\n");
      return 1;
    }
    if (gpu->takeRebuildRequest() ||
        gpu->imguiWindow()->Width != fbW || gpu->imguiWindow()->Height != fbH) {
      if (fbW > 0 && fbH > 0) {
        ImGui_ImplVulkan_SetMinImageCount(gpu->minImageCount());
        gpu->createOrResizeSwapchain(fbW, fbH);
      }
    }

    // Poll the CPU-only worker transport, apply every token/revision-owned transition, then bridge
    // the resulting submissions and accepted Plate result back to SolverThread/the GPU viewport.
    cryostudio::WindowAsyncEvents asyncEvents = takeWindowAsyncEvents(app);
    cryostudio::WindowAsyncEffects asyncEffects = app.asyncController.advance(
        app.app, std::move(asyncEvents), [&app]() { flushWorkshopWrites(app); });
    applyWindowAsyncEffects(app, std::move(asyncEffects));
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    buildUi(app);

    ImGui::Render();
    ImDrawData* drawData = ImGui::GetDrawData();
    const bool minimized = drawData->DisplaySize.x <= 0.0f || drawData->DisplaySize.y <= 0.0f;
    if (minimized) {
      if (opts.frameLimited) {
        std::fprintf(stderr,
                     "fatal: --frames verification produced minimized ImGui draw data\n");
        return 1;
      }
      continue;
    }

    const cryostudio::FrameRenderResult frame =
        cryostudio::renderAndPresentFrame(*gpu, drawData);
    if (frame.outcome == cryostudio::FrameOutcome::Fatal) {
      std::fprintf(stderr, "fatal: %s\n", frame.error.c_str());
      return 1;
    }
    if (cryostudio::countsAsPresented(frame.outcome)) ++rendered;
  }

  std::printf("rendered %d frames\n", rendered);
  return 0;
}

}  // namespace

int runWindowedApp(const Options& opts) {
  const int result = runWindowSession(opts);
  if (result == 0) {
    std::printf("shutdown clean\n");
  }
  return result;
}

}  // namespace cryostudio
