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

#include "build_info.hpp"  // E17 1C.6: releaseLine() opens the PNG footer
#include "cli_options.hpp"
#include "build_info.hpp"  // E17 1D.2: the About release line
#include "credits.hpp"
#include "export_field_vtk.hpp"  // E17 1C.5: File > Export > Temperature field (temperatureFieldVtk)
#include "export_stamp.hpp"  // E17 1C.2: the transient CSV stamp
#include "export_tables.hpp"  // E17 1C.2: kTableTransientMarch
#include "export_write.hpp"  // E17 1C.7: every export write is atomic
#include "document_session.hpp"  // E17 1A.2: deferred document actions, save prompt, lifecycle hooks
#include "gpu_window.hpp"
#include "run_history_session.hpp"  // E18 2E.3: run history and its .cryoruns sidecar
#include "run_fingerprint.hpp"      // E18 2E.4: the history rows' current-state hashes
#include "ui/run_history_panel.hpp"  // E18 2E.4: drawRunHistory in Plate Lab and Results
#include "ui/run_window.hpp"         // E19: the run window (measured progress and Cancel)
#include "ui/sweep_panel.hpp"        // E18 2E.6: the Sweep window (Simulate > Sweep…)
#include "field_texture.hpp"
#include "png_write.hpp"  // E17 1C.6: File > Export PNG crop and encode
#include "solver_thread.hpp"
#include "transient_cli.hpp"  // E9/α: shared app→engine transient lowering (CLI + shell, one def)
#include "ui/help_links.hpp"  // E17 1D.2: Help items, targets, the About release line
#include "ui/export_menu_model.hpp"  // E17 1C.5: File > Export items, enable rules, stamps
#include "ui/chrome_state.hpp"  // N5.2: ChromeState/ChromeActions + drawTopBar/drawStatusBar
#include "ui/ui_scale.hpp"      // session UI scale (Windows display-scale mirror)
#include "ui/results_view.hpp"  // N5.3: drawResultsView (Results window content)
#include "ui/builder/builder_canvas.hpp"   // N6: BuilderUiState + drawBuilderCanvas
#include "ui/builder/builder_palette.hpp"  // N6: drawBuilderPalette
#include "ui/builder/builder_palette_layout.hpp"  // palette CSS padding/overflow contract
#include "ui/builder/inspector.hpp"        // N6: drawInspector
#include "ui/platelab/loadmap_editor.hpp"  // N7: drawLoadMapEditor
#include "cryo/app/loadmap.hpp"
#include "cryo/app/project_file_io.hpp"
#include "cryo/app/host_memory.hpp"  // E19 no-cap: the per-run host memory budget
#include "ui/platelab/loop_panel.hpp"      // E13/P2: the native-only Loop card + results section
#include "ui/platelab/plate_panels.hpp"    // N7: PlateLabUiState + the four plate-lab cards
#include "ui/platelab/plate_viewport.hpp"
#include "ui/platelab/plate_model_tree.hpp"
#include "ui/platelab/plate_panel_model.hpp"
#include "cryo/plate/adaptive_plate_transient.hpp"
#include "ui/transient/transient_panels.hpp"  // E9/α: native-only transient UI (own view-model)

#include "cryo/plate/transient.hpp"  // E9/α: Lane B's PowerProfile + authoritative preset generators
#include "ui/ui_font.hpp"
#include "ui/view_registry.hpp"
#include "ui/workshop/workshop_view.hpp"   // N8: WorkshopViewState + drawWorkshopView
#include "win32_dialog.hpp"
#include "window_async_controller.hpp"
#include "window_frame_renderer.hpp"
#include "window_staging.hpp"
#include "window_startup.hpp"
#include "window_view_transition.hpp"
#include "workshop_renderer.hpp"           // N8: V1 offscreen instanced-Lambert pipeline

#include <volk.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <imgui_internal.h>  // DockBuilder API (per-view initial dock layouts; N5.2)

#include <algorithm>
#include <cfloat>   // FLT_MAX (E17 1C.6 footer measure)
#include <cmath>    // std::fabs/std::isfinite (E9/α peak-source attribution)
#include <cstdint>  // int64_t (E9/α transient config lowering)
#include <cstdio>
#include <cstdlib>  // std::getenv (APPDATA lookup, _WIN32 boundary)
#include <filesystem>  // E17 1C.5: export paths are built from UTF-8 (std::u8string)
#include <limits>   // std::numeric_limits (E9/α peak-source attribution)
#include <ctime>  // std::time/std::strftime — date-stamped default Save filename (UI boundary only)
#include <fstream>
#include <memory>
#include <optional>
#include <random>   // E18 2E.3: the run-history id nonce
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/demos.hpp"      // cryo::app::demos / findDemo (canned demo designs)
#include "cryo/app/plate_material.hpp"  // E9 (D-E9-6) catalog resolution at the transient seam

#ifdef _WIN32
#include <direct.h>  // _mkdir
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>  // glfwGetWin32Window → HWND for the native file dialogs
// <windows.h> pulls in winspool.h, whose DocumentEvent macro (DocumentEventA/W) would rename
// cryostudio::DocumentEvent below. The printer API is not used here.
#ifdef DocumentEvent
#undef DocumentEvent
#endif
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
  std::unique_ptr<cryostudio::WorkshopRenderer> plateSurfaceRenderer;
  std::unique_ptr<cryostudio::WorkshopRenderer> transientSurfaceRenderer;
  std::string plateSurfaceError;
  std::string transientSurfaceError;
  // N7: the plate result is authoritative in app.plate.result (the store). The shell owns the
  // device-bound texture; the pure presentation state and ImGui adapter live in plate_viewport.*.
  // The legacy solve fields (result/hasResult/input/table/srcLabel/design) are retired: the
  // interactive Run path now flows through app.beginRunPlate → SolverThread::submitPlateAuto →
  // finishRunPlate, and the File menu re-points to the AppState document flow (chrome actions).
  cryostudio::ui::PlateViewportState plateViewport;
  cryostudio::ui::PlateViewportCache plateViewportCache;
  bool showCredits{false};                     // Help > About toggles the Credits window
  // E17 1D.2: Help. A click touches no AppState field (no undo entry, no dirty flag).
  std::string helpFallback;  // non-empty: the address no opener could open; the 'Open link' window shows it
  std::string exeDir{cryostudio::executableDirectory()};  // where docs/ and RELEASE.json live
  // The About line, cached at startup: build_info::releaseLine() plus the RELEASE.json name.
  std::string releaseLine{cryostudio::ui::aboutReleaseLine(cryostudio::releaseLine(),
                                                           cryostudio::ui::releaseName(exeDir))};
  void* hwnd{nullptr};                         // GLFW window HWND, for the native file dialogs

  // N5.2 chrome integration ------------------------------------------------------------------
  cryostudio::WindowDocumentSession document;
  // Ctrl+S / Ctrl+Shift+S are deferred one frame (ClearActiveID, then act) like every
  // PendingAction, so an active numeric/text draft commits before serialization.
  enum class SaveRequest { None, Save, SaveAs };
  SaveRequest saveRequest{SaveRequest::None};
  // E17 1B.8: the frame's document transaction is open, from buildUi's beginDocumentEdit to its
  // frame-end commit (the pairs in between close and reopen it). A save or a Run that commits the
  // transient draft reads it, so the draft's step leaves the transaction as it found it.
  bool documentEditOpen = false;

  // E17 1A.2 document session (spec 1A "Shell control flow") ---------------------------------
  // Replace and close requests queue here and resolve on a later frame through the save prompt.
  // The lifecycle hook lists are registered once in runWindowSession (registerShellDocumentHooks).
  cryostudio::DocumentSession session;
  cryostudio::RecentFiles recentFiles;
  // E17 1A.4: autosave, the session lock and the recovery candidates (spec 1A "Autosave and
  // recovery"). Declared before `app`, so it is destroyed after it; its destructor leaves every
  // file in place (an unclean exit stays recoverable), and only a clean exit calls finish().
  cryostudio::AutosaveSession autosave;
  /// meta.originalPath of a recovered design while it stays Untitled: the title shows
  /// '<file> (recovered)*' and Save As offers this path (D-E17-1). Cleared by a save or another
  /// replace.
  std::optional<std::string> recoveredFrom;
  bool autosaveFailureShown{false};  ///< the one banner for a failed autosave write
  /// E17 1A.9: the state folder (empty: none, and the crash recovery item is disabled) and the
  /// crash recovery option as the user chose it (crash-recovery.txt; the File menu's check mark).
  std::filesystem::path stateDirectory;
  bool crashRecovery{true};
  bool closeRequested{false};  ///< the window asked to close this iteration (X, Alt+F4, simulated)
  bool closeApproved{false};   ///< Close ran (clean, saved or Don't Save): leave the main loop
  /// The modified marker shown in the title and top bar, re-evaluated at most every 250 ms
  /// (documentKey cost on large designs) and at once after a replace or save. Prompts and saves
  /// always evaluate the exact state (documentModified).
  bool modifiedDisplay{false};
  double modifiedEvaluatedAt{0.0};
  bool modifiedRefreshDue{true};
  cryo::app::AppState app{cryo::app::PlateCreationPolicy::NativeQualifiedDefaults};
  // Native interactive creation opts in; authoritative file loading retains saved/absent modes.
  // Declared after AppState so its destructor stops/joins the worker before AppState is destroyed.
  cryostudio::SolverThread solver;  // N3.3 raw plate + N5.1 cycle + N7 auto-plate
  cryostudio::WindowAsyncController asyncController;
  // E18 2E.3: the run history of the active design, persisted to '<design>.cryoruns'. It follows
  // the document through 1A's lifecycle hooks (registerRunHistoryHooks) and is adopted directly
  // after startup staging. A run never marks the design modified (D-E18-7).
  cryostudio::RunHistorySession runHistory;
  // E18 2E.4: what the two history sections draw from. The cache keeps the current-state plate
  // and cycle hashes by revision pair, so an open section hashes only after an edit.
  cryostudio::RunFingerprintCache runFingerprints;
  cryostudio::ui::RunHistoryPanelState plateHistoryPanel;
  cryostudio::ui::RunHistoryPanelState cycleHistoryPanel;
  // E18 2E.6: the Sweep window (Simulate > Sweep…). The sweep itself lives in asyncController;
  // the shell keeps when each point settled (its CSV created_utc) and how many sweeps it began
  // (the CSV's sweep_id).
  cryostudio::ui::SweepWindowState sweepWindow;
  std::vector<std::string> sweepPointUtc;
  std::size_t sweepsBegun{0};
  cryostudio::ui::ChromeState chrome;  // transient load-error banner
  // E19 run window: the modal that shows a live run's measured progress and its Cancel. The
  // tracker holds the opening delay, the cancelling latch and the token of a cancelled job the
  // worker accepted (stopping(), until SolverThread::plateJobLive turns false) — see
  // run_window_model.hpp.
  cryostudio::ui::RunWindowTracker runWindow;
  /// The token of the last loop run this shell started (startPlateLoopRun). The active plate
  /// token equal to it is a loop run.
  std::optional<cryo::app::EngineJobToken> loopToken;

  // N6 Builder view --------------------------------------------------------------------------
  cryostudio::ui::BuilderUiState builder;  // canvas view transform + interaction state
  std::optional<cryo::app::AppView> mountedView;  // component-lifecycle boundary

  // N7 Plate Lab parity ------------------------------------------------------------------------
  cryostudio::ui::PlateLabUiState platelab;  // panel + load-map transient UI state

  // E9/α transient (native-only, D-E9-12) -----------------------------------------------------
  // Own view-model/state slice — NOT a mirror of plate_panel_model/results_panel_model. The
  // dockable Plate Lab "Transient load" window (opened from the Simulate menu, QW-1) owns its
  // own field viewport preferences (transient.viewport) + this cache.
  cryostudio::ui::TransientUiState transient;
  cryostudio::ui::PlateViewportCache transientViewportCache;
  /// E17 1A.2 draft-pending check: the config the editable spec draft lowered to at its last
  /// seed (design load or replace, window open, undo, Run, Save). The draft is pending, and the
  /// design reads modified, while transientConfigFromDraft(normalizeSpecDraft(draft)) differs
  /// from it by transientConfigsEquivalent.
  cryo::app::PlateTransientConfig transientDraftSeed;
  /// Integration seam 2d: the transient window's scrubbed-field viewport gets its OWN
  /// FieldTexture — the plate-lab viewport owns fieldTex, and sharing one texture would thrash
  /// re-uploads every frame while both windows are visible (each viewport's render key differs).
  /// Created beside fieldTex, reset beside it at session teardown.
  std::unique_ptr<cryostudio::FieldTexture> transientFieldTex;
  /// Shell-retained transient run state — the read side TransientLiveData is assembled from
  /// each frame. takeTransientResult()/takeScrubResult() return once, so the shell keeps the
  /// last snapshot (chart series, summary, scrubbed field, refusal text) here.
  struct TransientRunState {
    bool running{false};        ///< submit → takeTransientResult lifecycle (shell-side)
    bool windowWasOpen{false};  ///< logical-open latch; survives hidden non-Plate-Lab workspaces
    std::shared_ptr<const cryo::plate::TransientResult> result;  ///< last finished (maybe partial)
    cryostudio::ui::TransientResultsSummary summary;
    bool haveSummary{false};
    std::optional<std::string> error;        ///< refusal text (ok=false) — seam 2e surfacing
    std::vector<std::string> warningLines;   ///< "CODE: message" (TRANSIENT_CHF_APPROX etc.)
    std::optional<double> submittedJunctionLimitK;   ///< spec at submit (store may drift after)
    std::vector<double> submittedBreakpointTimes;    ///< forced-node times at submit (tick marks)
    // Chart/scrub metadata rebuilt once per finished march.
    std::vector<double> timeS;
    std::vector<cryostudio::ui::TjChartSeries> series;
    std::vector<int> keyframeSteps;
    std::vector<int> tickSteps;
    int peakStep{-1};
    // The scrubbed field adapted to a PlateSimResult for the field-agnostic viewport.
    std::shared_ptr<const cryo::PlateSimResult> scrubbedResult;
    int scrubbedStep{-1};
    // F-3 run-generation attribution (review MAJOR): every submitTransient/submitScrub is
    // stamped with transientJobToken(generation); a TransientDone/ScrubDone echoing a
    // non-current token is DROPPED by the drain, and a design load zeroes the expected
    // generations — stale physics from a previous design can never present as the loaded
    // rig's. `nextGeneration` is monotonic and never reset, so generations are never reused.
    uint64_t nextGeneration{1};       ///< mint source for the next submit
    uint64_t submittedGeneration{0};  ///< generation of the in-flight march (0 = none)
    uint64_t resultGeneration{0};     ///< generation of the adopted result (0 = none)
    // [QW-3] staleness snapshot — exactly what the march consumed, captured at submit: the
    // emitted config, the profile store, and plateInputRevision (mesh/material/load edits all
    // bump it). Compared by VALUE each frame (transientConfigsEquivalent /
    // transientProfileStoresEquivalent) so no edit site can be missed; drift marks the
    // displayed chart/results/scrubber stale (audit T4-F2).
    bool haveSubmittedSnapshot{false};
    cryo::app::PlateTransientConfig submittedConfig;
    std::vector<cryo::app::PlateSourcePowerProfile> submittedProfiles;
    uint64_t submittedPlateInputRevision{0};
    // [QW-4] previous-run retention — an EXPLICIT scalars+metadata kept-copy of the last
    // adopted summary, moved aside at submit instead of being cleared. The full previous
    // TransientResult (fields + keyframe ring) is deliberately NOT retained: the ring budget
    // applies once, the previous run can never be scrubbed/re-marched, and the generation
    // model is untouched (the kept-copy carries no generation — it is display-only).
    std::optional<cryostudio::ui::TransientResultsSummary> prevSummary;
    // [QW-4] the CURRENT march's identity echo, captured at submit; rides the summary on
    // adoption (and from there into the retention).
    std::string runStampText;
    std::string specEchoText;
  } transientRun;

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

  /// Plate Lab ▸ "GPU conduction engine" (native-only; session-scoped like persistCamera —
  /// deliberately NOT a design-file key: the design describes the rig, not this machine's
  /// hardware). Applied at every plate submit via SolverThread::setBackendPreference, so a
  /// toggle takes effect on the NEXT solve. Safe alongside the live render context since the
  /// conduction lane owns per-context Vulkan dispatch (vk/context.hpp); requests degrade to
  /// the CPU engine with a visible reason when no shaderFloat64 device exists. CPU default —
  /// byte-identical results with the web engine; GPU results are deterministic per device but
  /// differ from CPU in low-order bits (the D-N6 tolerance contract).
  bool plateGpuEngine{false};
  std::string computeGpuId;  // selected Vulkan device UUID; empty uses automatic selection
  std::optional<std::vector<cryo::conduction::ConductionDevice>> computeDevices;
  /// CPU solver width for this session (0 = auto), including GPU fallback.
  int cpuThreads{0};

  /// E17 1C.6: File > Export PNG. A click arms `requested`; the capture runs only then. One
  /// settle frame lets the File menu close, so the next frame is the capture frame: buildUi
  /// draws the footer over the captured area, the frame renderer copies the presented image,
  /// and the main loop crops, encodes and saves it. Window facts are refreshed by the loop
  /// before every buildUi.
  struct PngCapture {
    std::optional<cryostudio::ui::ExportMenuItem> requested;
    int settleFrames{0};
    bool captureFrame{false};  ///< this frame is the capture frame
    // Window facts (GpuWindow), set by the main loop each frame.
    bool swapchainTransferSrc{false};
    bool captureSupported{false};
    bool framebufferVisible{false};
    // Recorded while building each frame: the main menu bar's bottom edge, and the plate
    // viewport child's visible rectangle and the result it draws (the Plate Lab view only).
    float menuBarBottom{0.0f};
    bool viewportDrawnThisFrame{false};
    bool viewportShown{false};  ///< drawn in the last completed frame (the menu reads this)
    ImVec2 viewportMin{0.0f, 0.0f};
    ImVec2 viewportMax{0.0f, 0.0f};
    std::shared_ptr<const cryo::PlateSimResult> viewportResult;
    // The capture frame's area in ImGui coordinates, and its stamp.
    ImVec2 rectMin{0.0f, 0.0f};
    ImVec2 rectMax{0.0f, 0.0f};
    cryostudio::ExportStamp stamp;
  } png;
};

// Workshop route edits are debounced before they update edge.line. Any action that consumes or
// replaces the graph must first publish the visible route state; flushAll is idempotent.
void flushWorkshopWrites(ShellState& st) {
  if (st.workshopUi.writeback) st.workshopUi.writeback->flushAll();
}

// E17 1B.5: every commit the shell makes goes through here, except the restore lambda's own. A
// marked step is flushed first, so the gesture's debounced line writes join the same step and
// each pushed entry's edge lines match its routes. An unmarked commit does not flush: its writes
// arrive later and are absorbed into the present state.
bool commitDocumentEditFlushed(ShellState& st) {
  if (st.app.hasPendingUserEdit()) flushWorkshopWrites(st);
  return st.app.commitDocumentEdit();
}

// E9/α F-3: transient lifecycle across design loads (defined beside the transient seam below;
// forward-declared here because the load actions are wired before it).
void resetTransientForDesignLoad(ShellState& st);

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
    state.transientFieldTex.reset();  // E9/α: same lifecycle as fieldTex (seam 2d)
    state.plateSurfaceRenderer.reset();
    state.transientSurfaceRenderer.reset();
    state.workshopUi.renderer.reset();
  }
};

// Rebuild from the unscaled style when the monitor changes so sizes never compound.
void applyUiScale(ShellState& st) {
  const float s = st.scaleWithWindows ? st.systemScale : 1.0f;
  ImGuiStyle& style = ImGui::GetStyle();
  style = ImGuiStyle();
  ImGui::StyleColorsDark();
  style.FrameRounding = 3.0f;
  style.PopupRounding = 4.0f;
  style.ScrollbarSize = 12.0f;
  style.GrabRounding = 3.0f;
  const ImVec4 surface = ImColor(20, 28, 36);
  const ImVec4 field = ImColor(35, 48, 59);
  const ImVec4 hover = ImColor(44, 68, 81);
  const ImVec4 selected = ImColor(38, 84, 99);
  const ImVec4 accent = ImColor(83, 215, 240);
  auto& colors = style.Colors;
  colors[ImGuiCol_Text] = ImColor(224, 234, 242);
  colors[ImGuiCol_TextDisabled] = ImColor(154, 173, 187);
  colors[ImGuiCol_WindowBg] = surface;
  colors[ImGuiCol_MenuBarBg] = colors[ImGuiCol_TitleBg] = ImColor(15, 22, 29);
  colors[ImGuiCol_PopupBg] = ImColor(26, 37, 47);
  colors[ImGuiCol_Border] = colors[ImGuiCol_Separator] = ImColor(53, 69, 82);
  colors[ImGuiCol_FrameBg] = colors[ImGuiCol_Button] = colors[ImGuiCol_Header] = field;
  colors[ImGuiCol_FrameBgHovered] = colors[ImGuiCol_ButtonHovered] = colors[ImGuiCol_HeaderHovered] = hover;
  colors[ImGuiCol_FrameBgActive] = colors[ImGuiCol_ButtonActive] = colors[ImGuiCol_HeaderActive] = selected;
  colors[ImGuiCol_TitleBgActive] = colors[ImGuiCol_TabSelected] = field;
  colors[ImGuiCol_Tab] = surface;
  colors[ImGuiCol_TabHovered] = hover;
  colors[ImGuiCol_CheckMark] = colors[ImGuiCol_SliderGrab] = colors[ImGuiCol_NavCursor] = accent;
  style.ScaleAllSizes(s);
  style.FontScaleDpi = s;
  cryostudio::ui::setUiScale(s);
  st.uiScaleDirty = false;
}

// [QW-4] wall-clock stamp for the transient run-identity echo. UI boundary only (the shell,
// same posture as dateStampedSaveName below — the engine determinism guards do not cover the
// app shell, and nothing derived from this string feeds a solve).
std::string transientRunStampText() {
  std::time_t now = std::time(nullptr);
  std::tm tmv{};
#ifdef _WIN32
  localtime_s(&tmv, &now);
#else
  if (const std::tm* p = std::localtime(&now)) tmv = *p;
#endif
  char stamp[32] = {0};
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &tmv);
  return std::string(stamp);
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

void recordRecentFile(ShellState& st, const std::optional<std::string>& path) {
  std::string error;
  if (path && !st.recentFiles.record(*path, error)) {
    showFileError(st, "Open Recent: cannot save recent.json: " + error);
  }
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

// Conduction-engine preference rides EVERY solve submission (session toggle, next-solve
// semantics — see ShellState::plateGpuEngine). Cheap: SolverThread rebuilds only on an actual
// change. Called from ALL paths that reach SolverThread::conductionBackend(): plate/coupled
// submits AND the transient march + scrub-refine lanes (review 2026-08-10 finding — the
// transient lanes solve conduction too and must honor the toggle).
void applyConductionEnginePreference(ShellState& st) {
  st.solver.setBackendPreference(st.plateGpuEngine
                                     ? cryo::conduction::BackendPreference::Gpu
                                     : cryo::conduction::BackendPreference::Cpu, st.computeGpuId);
  st.solver.setCpuThreadCount(st.cpuThreads);
}

// v0.5 (D-V5-2): route a plate submission to the right SolverThread mailbox — the coupled mailbox
// (re-solve the cycle at each candidate load) when the store flagged the coupled condition, else
// the byte-identical plate-auto mailbox. Shared by the interactive Run and the plate-demo startup.
void submitPlateSubmission(ShellState& st, cryostudio::WindowPlateSubmission&& run) {
  applyConductionEnginePreference(st);
  if (run.coupledCycleSpec.has_value()) {
    st.solver.submitPlateCoupled(std::move(run.input), std::move(*run.coupledCycleSpec),
                                 run.commandedChargeKg, run.token);
  } else {
    st.solver.submitPlateAuto(std::move(run.input), run.token, std::move(run.coolantFluid));
  }
}

bool startPlateRun(ShellState& st) {
  std::optional<cryostudio::WindowPlateSubmission> run =
      st.asyncController.beginPlateRun(st.app);
  if (!run.has_value()) return false;
  submitPlateSubmission(st, std::move(*run));
  return true;
}

// E13/P2 (D-E13-17): the loop-of-plates run — the startPlateRun shape over the OTHER mailbox.
// beginPlateLoopRun refuses (nullopt) when AppState::loopRunBlocker fires, the manifold inlet
// does not resolve, or the engine coordinator is busy; the conduction-engine preference rides
// this submission exactly like every other solve.
bool startPlateLoopRun(ShellState& st) {
  std::optional<cryostudio::WindowPlateLoopSubmission> run =
      st.asyncController.beginPlateLoopRun(st.app);
  if (!run.has_value()) return false;
  applyConductionEnginePreference(st);
  st.loopToken = run->token;  // E19: the run window tells a loop from a plate run by it
  st.solver.submitPlateLoop(std::move(run->spec), run->token, std::move(run->cycleSpec));
  return true;
}

// Adapt SolverThread's transport structs to one device-neutral controller snapshot. Reading all
// ready slots first does not bypass ownership: AppState still accepts every event by token and
// captured input revision inside WindowAsyncController::advance.
cryostudio::WindowAsyncEvents takeWindowAsyncEvents(ShellState& st) {
  cryostudio::WindowAsyncEvents events;
  if(auto done=st.solver.takePlatePreparationResult())
    (void)st.app.finishPreparePlate(done->token,std::move(done->report));
  if (auto done = st.solver.takePlateAutoResult()) {
    if (done->token.has_value()) {
      events.plate = cryostudio::WindowPlateCompletion{
          std::move(done->result), *done->token, std::move(done->backend)};
    } else {
      events.plateCompletionTokenMissing = true;
    }
  }
  // v0.5 (D-V5-2): the coupled mailbox publishes a PlateSimResult through the SAME completion path
  // as plate-auto (finishRunPlate by token). The plate-auto and coupled mailboxes are mutually
  // exclusive per run (the store routes to exactly one), so draining both here cannot double-finish.
  if (auto done = st.solver.takeCoupledResult()) {
    if (done->token.has_value()) {
      events.plate = cryostudio::WindowPlateCompletion{
          std::move(done->result), *done->token, std::move(done->backend)};
    } else {
      events.plateCompletionTokenMissing = true;
    }
  }
  // E13/P2: the loop mailbox drains beside the plate ones. Both claim EngineJobKind::Plate, so
  // at most one of the three can be live in any frame — the controller's token policy is the
  // same, and an untokened completion raises the plateLoop-specific notice.
  if (auto done = st.solver.takePlateLoopResult()) {
    if (done->token.has_value()) {
      events.plateLoop = cryostudio::WindowPlateLoopCompletion{std::move(done->result),
                                                               *done->token};
    } else {
      events.plateLoopCompletionTokenMissing = true;
    }
  }
  if (st.app.plate.running) {
    cryostudio::SolverThread::ProgressSnapshot progress = st.solver.progressSnapshot();
    events.plateProgress = cryostudio::WindowPlateProgress{
        progress.pct, std::move(progress.note), std::move(progress.token), progress.phase};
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

// E18 2F.5 (spec 2F, "Custom editor and property preview"): the Loop card's property preview,
// polled once per frame beside the loop mailbox. The UI thread never calls CoolProp and never
// waits: CoolProp and INCOMP previews go to the worker's coalescing preview mailbox (a newer
// request replaces a waiting one) and come back here by ticket; library and custom fluids are
// built here, CoolProp-free. A completion is shown only for the request the card still waits
// for (acceptCoolantPreview: its ticket AND its fluid, pressure and anchor), so an answer that
// arrives after its draft changed or after a document replace is dropped. Nothing here touches
// the engine coordinator, the run history, the document history or a revision: a preview is not
// a run and not an edit. Outside the Plate Lab no request is made.
void pollCoolantPreview(ShellState& st) {
  cryostudio::ui::CoolantPreviewState& preview = st.platelab.coolantPreview;
  if (std::optional<cryostudio::SolverThread::CoolantPreviewDone> done =
          st.solver.takeCoolantPreview()) {
    (void)cryostudio::ui::acceptCoolantPreview(preview, done->ticket, std::move(done->preview));
  }
  preview.workerBusy = st.solver.busy();
  const std::optional<cryostudio::ui::CoolantPreviewRequest> request =
      st.app.view == cryo::app::AppView::Platelab ? cryostudio::ui::coolantPreviewRequest(st.app)
                                                  : std::nullopt;
  switch (cryostudio::ui::stepCoolantPreview(preview, request)) {
    case cryostudio::ui::CoolantPreviewStep::SubmitToWorker:
      cryostudio::ui::coolantPreviewSubmitted(
          preview, st.solver.submitCoolantPreview(request->fluid, request->pressure,
                                                  request->anchorK));
      break;
    case cryostudio::ui::CoolantPreviewStep::ComputeHere:
      if (std::optional<cryostudio::ui::CoolantPreview> local = cryostudio::previewCoolantWithoutProps(
              request->fluid, request->pressure, request->anchorK)) {
        (void)cryostudio::ui::acceptLocalCoolantPreview(preview, std::move(*local));
      }
      break;
    case cryostudio::ui::CoolantPreviewStep::None:
      break;
  }
}

// ---- E17 1A.2: document state, deferred actions and lifecycle hooks -------------------------

// The transient spec draft reaches plate.transient only on Run (or Save). It is pending while it
// lowers to a different config than at its last seed, compared by value like the staleness check.
void captureTransientDraftSeed(ShellState& st) {
  st.transientDraftSeed = cryostudio::ui::transientConfigFromDraft(
      cryostudio::ui::normalizeSpecDraft(st.transient.spec));
}

bool transientDraftPending(const ShellState& st) {
  const cryo::app::PlateTransientConfig current = cryostudio::ui::transientConfigFromDraft(
      cryostudio::ui::normalizeSpecDraft(st.transient.spec));
  return !cryostudio::ui::transientConfigsEquivalent(current, st.transientDraftSeed);
}

// Persist the draft exactly as Run does (normalize, write plate.transient, advance the plate
// input revision), then take it as the new seed. Run and Save both call this, only through
// commitTransientDraftAsStep.
void commitTransientDraft(ShellState& st) {
  st.transient.spec = cryostudio::ui::normalizeSpecDraft(st.transient.spec);
  st.app.plate.transient = cryostudio::ui::transientConfigFromDraft(st.transient.spec);
  st.app.markPlateInputChanged();
  captureTransientDraftSeed(st);
}

// E17 1B.8 ([F] ruling 49): the draft's commit is its own "Edit transient settings" undo step on
// every path, a Run and every save, whether or not the frame's transaction is still open.
void commitTransientDraftAsStep(ShellState& st) {
  cryostudio::TransientDraftStep step;
  step.transactionOpen = st.documentEditOpen;
  step.flushBeforeMarkedCommit = [&st]() { flushWorkshopWrites(st); };
  step.writeDraft = [&st]() { commitTransientDraft(st); };
  cryostudio::commitTransientDraftStep(st.app, step);
}

// The exact modified state the prompt and every save use: the value-based document key, or a
// transient draft that has not yet been committed.
bool documentModified(const ShellState& st) {
  return st.app.documentDirty() || transientDraftPending(st);
}

// The title/top-bar marker: re-evaluated at most every 250 ms, or at once after a replace/save.
void refreshModifiedDisplay(ShellState& st) {
  const double now = ImGui::GetTime();
  if (!st.modifiedRefreshDue && now - st.modifiedEvaluatedAt < 0.25) return;
  st.modifiedDisplay = documentModified(st);
  st.modifiedEvaluatedAt = now;
  st.modifiedRefreshDue = false;
}

// Queue a replace or close (the Ctrl+S deferral: ClearActiveID now, act on a later frame). A
// request while another is pending or the prompt is open is ignored.
void requestDocumentAction(ShellState& st, cryostudio::PendingAction action,
                           std::string argument = {}) {
  if (st.session.request(action, std::move(argument))) ImGui::ClearActiveID();
}

// E17 1A.4, the Recover replace (spec 1A "Autosave and recovery", D-E17-1). The candidate's bytes
// are an ordinary v5 design: loadDesign, then markDocumentUnsaved, with an empty path, so the
// design opens as an unsaved Untitled one whose title names the original file. The candidate's
// autosave then becomes this session's (adoptCandidate), so a second crash before the next edit
// still has it. A failed load leaves the current design, and the candidate held, in place.
// E17 1A.8: the replace is cryostudio::recoverWindowAutosave (document_session.cpp, tested with
// a real AppState); this keeps only its two log lines.
bool recoverAutosave(ShellState& st, const std::string& sessionId, std::string& error) {
  std::string adoptError;
  if (!cryostudio::recoverWindowAutosave(st.autosave, st.app, st.document, st.recoveredFrom,
                                         sessionId, error, adoptError)) {
    return false;
  }
  if (!adoptError.empty()) std::fprintf(stderr, "recovery: %s\n", adoptError.c_str());
  std::printf("recovery: recovered session %s\n", sessionId.c_str());
  return true;
}

// The shell's effects for document_session. Every replace path is here, and nowhere else.
cryostudio::DocumentPorts makeDocumentPorts(ShellState& st) {
  cryostudio::DocumentPorts ports;
  ports.currentPath = [&st]() { return st.document.activeDocumentPath; };
  // Publish pending Workshop route writes first (debounced 300 ms), so the exact check sees an
  // edit made just before the request. Publishing early is safe even if the prompt is cancelled.
  ports.modified = [&st]() {
    flushWorkshopWrites(st);
    return documentModified(st);
  };
  // Save on Untitled and Save As: the native save dialog, defaulting to the current file name, the
  // original path of a recovered design (E17 1A.4, D-E17-1), or a date-stamped name (web
  // handleSave()).
  ports.chooseSavePath = [&st](cryostudio::SaveMode) {
    const std::string defaultName =
        st.document.activeDocumentPath.has_value()
            ? cryostudio::documentDisplayName(st.document.activeDocumentPath)
            : (st.recoveredFrom.has_value() ? *st.recoveredFrom : dateStampedSaveName());
    return cryostudio::saveDesignDialog(st.hwnd, defaultName);
  };
  // Publish pending Workshop route writes and commit a pending transient draft (as Run does, its
  // own undo step, E17 1B.8), then write through the document-preserving atomic writer, which
  // marks the document saved: the save point is the state with the draft committed.
  ports.writeDesign = [&st](const std::string& path, std::string& error) {
    flushWorkshopWrites(st);
    if (transientDraftPending(st)) commitTransientDraftAsStep(st);
    if (!cryostudio::saveWindowDesign(st.app, st.document, path, error)) return false;
    st.chrome.loadError.clear();
    // E17 1A.4: the saved file now holds this design, so its autosave goes (the queued write is
    // dropped, the in-flight one waited for, then autosave and meta are deleted).
    st.autosave.discardOwnAutosave();
    st.recoveredFrom.reset();
    return true;
  };
  ports.chooseOpenPath = [&st]() { return cryostudio::openDesignDialog(st.hwnd); };
  ports.replaceDocument = [&st](const cryostudio::PendingRequest& request,
                                const std::optional<std::string>& path, std::string& error) {
    bool replaced = false;
    switch (request.action) {
      case cryostudio::PendingAction::Open:
      case cryostudio::PendingAction::OpenRecent:
        if (!path.has_value()) return false;
        replaced = cryostudio::openWindowDesign(st.app, st.document, *path, error);
        if (!replaced && request.action == cryostudio::PendingAction::OpenRecent) {
          std::string recentError;
          if (!st.recentFiles.removeMissing(*path, recentError)) {
            error += "\nOpen Recent: cannot save recent.json: " + recentError;
          }
        }
        break;
      case cryostudio::PendingAction::New:
        st.app.newDesign(cryo::app::PlateCreationPolicy::NativeQualifiedDefaults);
        st.document.activeDocumentPath.reset();
        error.clear();
        replaced = true;
        break;
      case cryostudio::PendingAction::LoadDemo:
        replaced = cryostudio::openWindowDemo(st.app, st.document, request.argument, error);
        break;
      case cryostudio::PendingAction::Recover:
        return recoverAutosave(st, request.argument, error);
      case cryostudio::PendingAction::Close: break;
    }
    // E17 1A.4: the replaced design's autosave goes with it. A failed replace keeps the current
    // design, and its autosave with it.
    if (replaced) st.autosave.discardOwnAutosave();
    return replaced;
  };
  ports.approveClose = [&st]() { st.closeApproved = true; };
  ports.reportError = [&st](const std::string& error) { showFileError(st, error); };
  return ports;
}

// A restored design may reuse a body name or an object index. Cancel captured gestures and
// edits before its objects can become pointer targets. Keep camera and pane preferences.
void restorePlateWorkspace(ShellState& st, bool newDocument) {
  using Page = cryostudio::ui::PlateWorkspacePage;
  const auto page = st.platelab.workspace.page;
  cryostudio::ui::plateLabViewUnmounted(st.platelab);
  if (!newDocument && page != Page::Selection && page != Page::Component && page != Page::Port)
    st.platelab.workspace.page = page;
  auto& viewport = st.plateViewport;
  viewport.directEdit = {};
  viewport.editor = {};
  viewport.selectedBodyId.reset();
  viewport.selectedPort.reset();
  viewport.bodyDraftRevision.reset();
  viewport.contextRevision.reset();
  viewport.contextBodyDraft = {};
  viewport.pointerNavigation = {};
  viewport.placementScreenStart = {};
  viewport.diagnosticLocation.reset();
  viewport.diagnosticNeedsFrame = false;
  viewport.showPreparedMesh = false;
  if (newDocument || st.plateViewportCache.rulerGeometry.lock() != st.app.plate.mesh)
    cryostudio::ui::clearRuler(viewport.ruler);
  else
    cryostudio::ui::endRulerDrag(viewport.ruler, true);
  st.plateViewportCache.lastRenderKey.reset();
}

// The shell's own lifecycle hooks, registered once before the first frame and before any other
// spec's. beforeDocumentReplace: flushWorkshopWrites first, so the outgoing design's debounced
// routes are published (replacing the inline calls Open and demo made). afterDocumentReplaced:
// what Open and plate undo did inline — the shell's transient state, the Plate Lab viewport
// edits and render key, the banner — then the Builder view.
void registerShellDocumentHooks(ShellState& st) {
  st.session.beforeDocumentReplace.push_back(
      [&st](const cryostudio::DocumentEvent&) { flushWorkshopWrites(st); });
  st.session.afterDocumentReplaced.push_back([&st](const cryostudio::DocumentEvent& event) {
    st.chrome.loadError.clear();
    st.chrome.undoNotice.clear();  // E17 1B.5: a notice about the old design does not outlive it
    // F-3 (review MAJOR): the store is load-authoritative but the SHELL retains transient
    // run/scrub/draft state — clear it and invalidate in-flight completions so design A's march
    // can never present, scrub, or persist inside design B's session.
    resetTransientForDesignLoad(st);
    // E18 2F.5: design A's Loop card state (sink stash, card message, custom-fluid draft,
    // property preview; 2F.6: the Evaporator Apply status and an undrained Apply request) never
    // reaches design B, and a waiting preview request is dropped from the worker; a preview
    // already running answers with an old ticket, which the card drops. Named apart from the
    // unmount below so it holds even if the Plate Lab stays mounted across a replace.
    cryostudio::ui::resetLoopUiOnDocumentReplace(st.platelab);
    st.solver.discardCoolantPreview();
    restorePlateWorkspace(st, true);
    st.app.setView(cryo::app::AppView::Builder);
    st.modifiedRefreshDue = true;
    // E17 1A.4: only a Recover leaves a recovered original path behind.
    if (event.kind != cryostudio::DocumentEventKind::Recover) st.recoveredFrom.reset();
    if (event.kind == cryostudio::DocumentEventKind::Open ||
        event.kind == cryostudio::DocumentEventKind::OpenRecent) {
      recordRecentFile(st, event.newPath);
    }
  });
  st.session.afterDocumentSaved.push_back([&st](const cryostudio::DocumentEvent& event) {
    st.modifiedRefreshDue = true;
    recordRecentFile(st, event.newPath);
  });
}

// Act on a queued request once no widget is active. Close prints its outcome, which the
// gpu::window_lifecycle e2e reads under --simulate-close-at.
void resolveDocumentRequest(ShellState& st) {
  if (!st.session.pending().has_value() || st.session.promptOpen()) return;
  const cryostudio::PendingAction action = st.session.pending()->action;
  const cryostudio::ActionOutcome outcome = st.session.resolve(makeDocumentPorts(st));
  if (action != cryostudio::PendingAction::Close) return;
  if (outcome == cryostudio::ActionOutcome::Prompted) {
    std::printf("close: unsaved prompt\n");
  } else if (outcome == cryostudio::ActionOutcome::Completed) {
    std::printf("close: clean exit\n");
  }
}

// A window close request while the framebuffer is zero-size (minimised): buildUi does not run,
// so the request cannot wait for a frame. Queue and resolve Close here. A clean design exits at
// once (taskbar close, logoff); a modified one, or a request already pending, restores the window
// so the frames that show the prompt or act on the pending request can run.
void resolveCloseWhileMinimized(ShellState& st, GLFWwindow* window) {
  st.closeRequested = false;
  if (st.session.request(cryostudio::PendingAction::Close)) resolveDocumentRequest(st);
  if (st.session.busy()) glfwRestoreWindow(window);
}

const char* promptVerb(cryostudio::PendingAction action) {
  switch (action) {
    case cryostudio::PendingAction::Close: return "closing";
    case cryostudio::PendingAction::Open: return "opening another design";
    case cryostudio::PendingAction::OpenRecent: return "opening another design";
    case cryostudio::PendingAction::New: return "starting a new design";
    case cryostudio::PendingAction::LoadDemo: return "loading the demo";
    case cryostudio::PendingAction::Recover: return "recovering the autosave";
  }
  return "continuing";
}

// E17 1D.2: open a Help item. The local guide when it sits beside the exe, else its URL; a local
// file the system cannot open (no .md association) is retried as its URL, but on Windows Notepad
// comes first (E17 1D.13, inside openExternal: a .md or .txt file with no program is opened as
// plain text, so a tester without access to the repository can still read the guide); if nothing
// opens, the address goes to the 'Open link' window so the user can copy it.
void openHelpLink(ShellState& st, const cryostudio::ui::HelpLink& link) {
  const std::string target = cryostudio::ui::resolveHelpTarget(link, st.exeDir, cryostudio::fileExists);
  if (cryostudio::openExternal(target)) return;
  if (target != link.url && cryostudio::openExternal(link.url)) return;
  st.helpFallback = link.url;
}

// The 'Save changes?' modal: Save, Don't Save, Cancel (Escape cancels). Cancel leaves the
// design, path and view unchanged.
void drawSavePrompt(ShellState& st) {
  constexpr const char* kPromptId = "Save changes?";
  if (!st.session.promptOpen() || !st.session.pending().has_value()) return;
  const cryostudio::PendingAction action = st.session.pending()->action;
  if (!ImGui::IsPopupOpen(kPromptId)) ImGui::OpenPopup(kPromptId);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  std::optional<cryostudio::PromptChoice> choice;
  if (ImGui::BeginPopupModal(kPromptId, nullptr,
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
    const std::string name = cryostudio::documentDisplayName(st.document.activeDocumentPath);
    ImGui::Text("Save changes to %s before %s?", name.c_str(), promptVerb(action));
    ImGui::Spacing();
    if (ImGui::Button("Save")) choice = cryostudio::PromptChoice::Save;
    ImGui::SameLine();
    if (ImGui::Button("Don't Save")) choice = cryostudio::PromptChoice::DontSave;
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
      choice = cryostudio::PromptChoice::Cancel;
    if (choice.has_value()) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  if (!choice.has_value()) return;
  const cryostudio::ActionOutcome outcome = st.session.answer(*choice, makeDocumentPorts(st));
  st.modifiedRefreshDue = true;
  if (action == cryostudio::PendingAction::Close &&
      outcome == cryostudio::ActionOutcome::Completed) {
    std::printf("close: exit after prompt\n");
  }
}

// E17 1A.4: the recovery modal is up: a candidate is held and no document request or save
// prompt is pending. The run window steps aside while it is (E19).
bool recoveryPromptPending(const ShellState& st) {
  return !st.autosave.candidates().empty() && !st.session.busy();
}

// E17 1A.4: the startup recovery modal, 'Recover, Discard or Later' for the newest candidate the
// scan holds. Hidden while a document request or the save prompt is pending, and shown again if a
// Recover is cancelled at the prompt or fails, since the candidate is still held. Recover is a
// replace (the save prompt first when the open design is modified); Discard deletes the
// candidate's files and shows the next one; Later releases every candidate's lock and leaves the
// files for a later launch.
void drawRecoveryPrompt(ShellState& st) {
  constexpr const char* kRecoveryId = "Recover unsaved work?";
  if (!recoveryPromptPending(st)) return;
  if (!ImGui::IsPopupOpen(kRecoveryId)) ImGui::OpenPopup(kRecoveryId);
  const ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kRecoveryId, nullptr,
                              ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
    return;
  }
  // A copy: Discard and Later change the list.
  const cryostudio::RecoveryCandidate candidate = st.autosave.candidates().front();
  const std::string name = cryostudio::documentDisplayName(candidate.originalPath);
  ImGui::TextUnformatted("Cryo Studio did not close normally. An autosave was found:");
  ImGui::Spacing();
  ImGui::Text("Design: %s", name.c_str());
  if (candidate.originalPath.has_value()) ImGui::TextDisabled("%s", candidate.originalPath->c_str());
  ImGui::Text("Saved: %s", candidate.savedAt.empty() ? "unknown" : candidate.savedAt.c_str());
  const std::size_t others = st.autosave.candidates().size() - 1;
  if (others > 0) {
    ImGui::TextDisabled("%d more autosave(s) after this one.", static_cast<int>(others));
  }
  ImGui::Spacing();
  bool close = false;
  if (ImGui::Button("Recover")) {
    requestDocumentAction(st, cryostudio::PendingAction::Recover, candidate.sessionId);
    close = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard")) {
    st.autosave.discardCandidate(candidate.sessionId);
    std::printf("recovery: discarded session %s\n", candidate.sessionId.c_str());
    close = true;
  }
  ImGui::SameLine();
  if (ImGui::Button("Later") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    st.autosave.releaseAllCandidates();
    close = true;
  }
  if (close) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

// E17 1A.4: one autosave tick per frame (spec 1A "Autosave and recovery"), after the frame's
// document edit is committed. It serializes on this thread with serializeDesignCopy and never
// marks the document or fires a hook. Each finished write logs one line (bytes and ms); the first
// failed write also shows a banner, later ones only log.
void autosaveTick(ShellState& st) {
  for (const cryostudio::AutosaveWriteReport& report : st.autosave.takeReports()) {
    if (report.ok) {
      std::printf("autosave: %zu bytes, serialize %.1f ms, write %.1f ms, next in %.0f s\n",
                  report.bytes, report.serializeMs, report.writeMs, report.intervalSeconds);
      continue;
    }
    std::fprintf(stderr, "autosave: failed: %s\n", report.error.c_str());
    if (!st.autosaveFailureShown) {
      st.autosaveFailureShown = true;
      showFileError(st, "Autosave failed: " + report.error);
    }
  }
  // E17 1A.8: the inputs and the tick are cryostudio::tickWindowAutosave (document_session.cpp,
  // tested with a real AppState). Nothing happens here after it: an autosave marks nothing and
  // fires no hook. A gesture whose document edit is still open (a drag on the canvas) holds an
  // autosave back as an active item does. E17 1A.9: the tick runs with autosave off too, where it
  // only retries a delete that failed at switching crash recovery off; it computes nothing else.
  (void)cryostudio::tickWindowAutosave(st.autosave, st.app, st.document, st.recoveredFrom,
                                       ImGui::GetTime(), ImGui::IsAnyItemActive(),
                                       st.documentEditOpen);
}

// ---- E19 run window: the live run's kind and the Plate Lab's cancel --------------------------

/// The kind of the run that is live this frame (run_window_model.hpp, liveRunKind).
cryostudio::ui::RunWindowKind currentRunKind(const ShellState& st) {
  const std::optional<cryo::app::EngineJobToken>& active = st.app.engineCoordinator.active;
  const bool activeIsLoop =
      active.has_value() && st.loopToken.has_value() && *active == *st.loopToken;
  const std::optional<cryostudio::SweepRunner>& sweep = st.asyncController.sweep();
  return cryostudio::ui::liveRunKind(st.app.plate.running, st.app.plate.preparing, activeIsLoop,
                                     sweep.has_value() && sweep->active(),
                                     st.transientRun.running);
}

/// Cancel the Plate Lab's running plate-family job (a plate run, a loop, a Prepare): the top
/// bar's "Cancel plate" and the run window's button. As before, the worker is asked to drop the
/// job and the claim is released at once (plate.result and lastCompletedResult stay). When the
/// worker knows the job, the run window holds its token until the worker has dropped it and says
/// "Cancelling…" until then and "Run cancelled." after (RunWindowTracker::cancelSent).
void cancelPlateRun(ShellState& st) {
  const std::optional<cryo::app::EngineJobToken> token = st.app.engineCoordinator.active;
  if (!st.app.plate.running || !token || token->kind != cryo::app::EngineJobKind::Plate) return;
  const cryostudio::ui::RunWindowKind kind = currentRunKind(st);
  const bool accepted = st.solver.requestPlateCancel(*token);
  (void)st.app.cancelRunPlate(*token);
  st.runWindow.cancelSent(kind, accepted ? token : std::nullopt);
}

/// Cancel the running transient march: the transient window's CANCEL and the run window's
/// button. Both latch the transient UI's cancelRequested and tell the run window, which then says
/// "Cancelling…" until the march stops; a march behind a live plate run or sweep is shown
/// cancelling once it is the live kind (RunWindowTracker::cancelSent).
void cancelTransientRun(ShellState& st) {
  st.transient.cancelRequested = true;
  st.solver.requestTransientCancel();
  st.runWindow.cancelSent(cryostudio::ui::RunWindowKind::Transient, std::nullopt);
}

// Build the ChromeActions surface the TopBar invokes. Constructed fresh each frame (cheap —
// std::function over lambdas capturing &st; no per-frame allocation of note): keeps the wiring
// beside the shell state it mutates and avoids any lifetime coupling to a persistent object.
cryostudio::ui::ChromeActions makeChromeActions(
    ShellState& st, std::optional<cryostudio::ui::WorkspaceRunRequest>& pendingRun) {
  cryostudio::ui::ChromeActions actions;

  // Read newly blurred fields after every workspace has submitted its widgets for this frame.
  actions.onRunCycle = [&st, &pendingRun]() { pendingRun = {cryo::app::EngineJobKind::Cycle, st.app.view}; };
  actions.onRunPlate = [&st, &pendingRun]() { pendingRun = {cryo::app::EngineJobKind::Plate, st.app.view}; };
  actions.onCancelPlate = [&st]() { cancelPlateRun(st); };
  actions.documentName = cryostudio::documentDisplayName(st.document.activeDocumentPath);
  if (!st.document.activeDocumentPath && st.recoveredFrom)
    actions.documentName = cryostudio::documentDisplayName(st.recoveredFrom) + " (recovered)";
  actions.documentBusy = st.session.busy();
  actions.solverBusy = st.solver.busy();

  // E17 1A.2: every save and replace goes through document_session, so the save prompt and the
  // lifecycle hooks see each one. Save writes to the current path (the dialog only on
  // Untitled); Save As always asks. Both commit a pending transient draft and flush Workshop
  // route writes before writing (makeDocumentPorts).
  actions.onSaveDesign = [&st]() {
    (void)st.session.save(cryostudio::SaveMode::Save, makeDocumentPorts(st));
  };
  actions.onSaveDesignAs = [&st]() {
    (void)st.session.save(cryostudio::SaveMode::SaveAs, makeDocumentPorts(st));
  };
  // Open, New, Open Recent and a demo are deferred replaces: the prompt first when modified,
  // then (Open) the native open dialog, then beforeDocumentReplace, the replace, and
  // afterDocumentReplaced. A demo is a clean Untitled design (openWindowDemo), not a carry-over.
  actions.onLoadDesign = [&st]() { requestDocumentAction(st, cryostudio::PendingAction::Open); };
  actions.onNewDesign = [&st]() { requestDocumentAction(st, cryostudio::PendingAction::New); };
  actions.onOpenRecent = [&st](const std::string& path) {
    // A stale entry is reported and dropped here, before the prompt and the before hooks.
    if (st.session.requestOpenRecent(path, st.recentFiles, makeDocumentPorts(st))) {
      ImGui::ClearActiveID();
    }
  };
  actions.onLoadDemo = [&st](const std::string& demoId) {
    requestDocumentAction(st, cryostudio::PendingAction::LoadDemo, demoId);
  };
  actions.modified = st.modifiedDisplay;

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
  deps.surfaceUnavailableReason = st.plateSurfaceError;
  deps.selectComponent = [&st](std::optional<std::size_t> index) {
    using Page = cryostudio::ui::PlateWorkspacePage;
    auto& workspace = st.platelab.workspace;
    if (index && st.app.plate.rawImport && *index < st.app.plate.bodies.size()) {
      workspace.page = Page::Component;
      workspace.component = *index;
      workspace.componentSource = st.app.plate.rawImport;
      workspace.revealSelectionInTree = true;
    } else {
      if (workspace.page == Page::Component) workspace.page = Page::Geometry;
      workspace.componentSource.reset();
    }
  };
  // E18 2E.4: the retained result's stale cause follows the history rows' fingerprint rule.
  deps.retainedResultFacts = [&st](const std::shared_ptr<const cryo::PlateSimResult>& result) {
    cryostudio::ui::RetainedResultFacts facts;
    if (!result) return facts;
    facts.resultFingerprint =
        st.asyncController.publishedFingerprint(std::shared_ptr<const void>(result));
    facts.currentFingerprint = st.runFingerprints.plate(st.app);
    facts.engineStamp = cryostudio::engineStamp(*result);
    return facts;
  };
  if (st.plateSurfaceRenderer) {
    deps.renderSurface = [&st](std::shared_ptr<const cryostudio::SurfaceScene> scene,
        const cryostudio::OrbitCamera& camera, int width, int height) {
      std::string error;
      if (!st.plateSurfaceRenderer->resize(width, height, error) ||
          !st.plateSurfaceRenderer->renderSurfaceScene(std::move(scene), camera, error))
        throw std::runtime_error(error);
      return cryostudio::ui::PlateViewportTextureView{
          st.plateSurfaceRenderer->textureId(), width, height,
          ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest};
    };
  }
  deps.upload = [&st](int width, int height,
                      const cryostudio::ui::PlateViewportPixels& pixels) {
    if (!st.fieldTex || !st.fieldTex->upload(width, height, pixels))
      throw std::runtime_error("The graphics device could not upload the viewport image.");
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
  deps.adaptiveAuthoring=st.app.plate.discretization && st.app.plate.discretization->mode==cryo::DiscretizationMode::Adaptive;
  deps.voxelSize = st.app.plate.voxelSize;
  deps.maxTotalCells = st.app.plate.maxTotalCells;
  deps.maxSolidCells = st.app.plate.maxSolidCells;
  deps.ihsBlock = st.app.plate.ihsBlock;
  deps.placeLoad = [&st](cryo::HeatSourceRect load) {
    auto sources = st.app.plate.load.sources;
    sources.push_back(std::move(load));
    cryo::app::applyLoadSources(st.app, std::move(sources));
  };
  deps.placeRegion = [&st](std::size_t bodyIndex, cryo::HeatRegionSpec region) {
    if (bodyIndex >= st.app.plate.sourceBodies.size()) return;
    auto regions = st.app.plate.sourceBodies[bodyIndex].regions;
    regions.push_back(std::move(region));
    cryo::app::applyHeatRegions(st.app, bodyIndex, std::move(regions));
  };
  // E18 2B: Place inlet / Place outlet, offered only with channels on in InternalChannels. A user
  // mutator: applyPortPlacement marks the frame's document transaction (markUserEdit, E17 1B), so
  // one pick is one undo step; a refused pick never reaches it.
  if (cryostudio::ui::portToolsOffered(st.app.plate.channels.enabled, st.app.plate.wettedMode)) {
    deps.placePort = [&st](cryostudio::ui::PortEnd end, cryo::PortBox box) {
      cryostudio::ui::applyPortPlacement(st.app, end, box);
    };
  }
  deps.updateLoad = [&st](std::size_t index, cryo::HeatSourceRect load) {
    auto sources = st.app.plate.load.sources;
    if (index >= sources.size()) return;
    sources[index] = std::move(load);
    cryo::app::applyLoadSources(st.app, std::move(sources));
  };
  deps.updateRegion = [&st](std::size_t bodyIndex, std::size_t index, cryo::HeatRegionSpec region) {
    if (bodyIndex >= st.app.plate.sourceBodies.size()) return;
    auto regions = st.app.plate.sourceBodies[bodyIndex].regions;
    if (index >= regions.size()) return;
    regions[index] = std::move(region);
    cryo::app::applyHeatRegions(st.app, bodyIndex, std::move(regions));
  };
  deps.removeLoad = [&st](std::size_t index) {
    auto sources=st.app.plate.load.sources;if(index>=sources.size())return;
    sources.erase(sources.begin()+static_cast<std::ptrdiff_t>(index));
    cryo::app::applyLoadSources(st.app,std::move(sources));
  };
  deps.removeRegion = [&st](std::size_t bodyIndex,std::size_t index) {
    if(bodyIndex>=st.app.plate.sourceBodies.size())return;
    auto regions=st.app.plate.sourceBodies[bodyIndex].regions;if(index>=regions.size())return;
    regions.erase(regions.begin()+static_cast<std::ptrdiff_t>(index));
    cryo::app::applyHeatRegions(st.app,bodyIndex,std::move(regions));
  };
  deps.removeBody = [&st](std::size_t index) {
    if(index>=st.app.plate.sourceBodies.size())return;
    auto edit=cryo::app::withRemovedBody(st.app.plate.sourceBodies,st.app.plate.interfaces,index);
    cryo::app::applySourceBodies(st.app,std::move(edit.bodies));
    cryo::app::applyInterfaces(st.app,std::move(edit.interfaces));
  };
  deps.updateBody = [&st](std::size_t index,cryo::SourceBodySpec body) {
    auto bodies=st.app.plate.sourceBodies;if(index>=bodies.size())return;
    bodies[index]=std::move(body);cryo::app::applySourceBodies(st.app,std::move(bodies));
  };
  return deps;
}

// E9/α (integration seam 2d): the transient window's viewport bridge — identical adapter shape,
// bound to the DEDICATED transientFieldTex so the plate-lab and transient viewports never share
// (and thrash) one texture while both are visible.
cryostudio::ui::PlateViewportDeps makeTransientViewportDeps(ShellState& st) {
  cryostudio::ui::PlateViewportDeps deps;
  deps.surfaceUnavailableReason = st.transientSurfaceError;
  if (st.transientSurfaceRenderer) {
    deps.renderSurface = [&st](std::shared_ptr<const cryostudio::SurfaceScene> scene,
        const cryostudio::OrbitCamera& camera, int width, int height) {
      std::string error;
      if (!st.transientSurfaceRenderer->resize(width, height, error) ||
          !st.transientSurfaceRenderer->renderSurfaceScene(std::move(scene), camera, error))
        throw std::runtime_error(error);
      return cryostudio::ui::PlateViewportTextureView{
          st.transientSurfaceRenderer->textureId(), width, height,
          ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest};
    };
  }
  deps.upload = [&st](int width, int height,
                      const cryostudio::ui::PlateViewportPixels& pixels) {
    if (!st.transientFieldTex || !st.transientFieldTex->upload(width, height, pixels))
      throw std::runtime_error("The graphics device could not upload the viewport image.");
  };
  deps.currentTexture = [&st]() {
    if (!st.transientFieldTex || !st.transientFieldTex->valid()) {
      return cryostudio::ui::PlateViewportTextureView{};
    }
    cryostudio::ui::PlateViewportTextureView view{};
    view.textureId = st.transientFieldTex->textureId();
    view.width = st.transientFieldTex->width();
    view.height = st.transientFieldTex->height();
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
  geometry.meshOwner = st.app.plate.mesh;
  geometry.rawImport = st.app.plate.rawImport.get();
  geometry.rawImportOwner = st.app.plate.rawImport;
  geometry.importFrame = {static_cast<int>(st.app.plate.meshImport.loadFace),
                            st.app.plate.meshImport.center ? 1 : 0};
  geometry.bodies = &st.app.plate.bodies;
  geometry.hiddenBodies = &st.app.plate.meshImport.hiddenBodies;
  const auto& workspace = st.platelab.workspace;
  if (st.app.plate.rawImport && workspace.componentSource.lock() == st.app.plate.rawImport)
    geometry.selectedComponent = workspace.component;
  // E13/P2 (D-E13-18, WP-C): the authored 3-D source bodies, drawn as tinted boxes hung under
  // the plate in the pre-solve CAD preview. Borrowed, valid for the frame like every other
  // reference here; an empty list is byte-identical to the pre-E13 plan.
  geometry.sourceBodies = &st.app.plate.sourceBodies;
  geometry.sourceRects = &st.app.plate.load.sources;
  geometry.bounds = st.app.plate.meshBounds;
  geometry.ihs=st.app.plate.ihsBlock;
  if(st.app.plate.preparationReport) {geometry.preparedGeometry=st.app.plate.preparationReport->geometryPreview;
    geometry.preparationRevision=st.app.plate.preparationInputRevision;}
  // P2 viz MAJOR-1: the render key needs mesh CONTENT identity, not just allocation identity —
  // a Load-face / Center-on-origin re-derive copy-assigns into the same bodies buffer. Every
  // mesh mutation bumps plateInputRevision (markPlateInputChanged), so it is the truthful signal.
  geometry.inputRevision = st.app.plateInputRevision;
  geometry.resultInputRevision = st.app.plate.result && st.app.plate.result->ok ?
      st.app.plate.resultInputRevision : st.app.plate.lastCompletedInputRevision;
  if (st.app.plate.loopResult) geometry.station = std::to_string(st.app.plate.loopStationSelected);
  // E18 2B: the ports drawn as wireframes, while the port tools are offered.
  if (cryostudio::ui::portToolsOffered(st.app.plate.channels.enabled, st.app.plate.wettedMode)) {
    geometry.inlet = st.app.plate.channels.inlet;
    geometry.outlet = st.app.plate.channels.outlet;
  }
  // Generator lock (spec 2B): while a 2A generator drives the plate it is the only port writer
  // (E18 2A.4 passes plate.generator.has_value(); Detach gives the port tools back).
  const bool generatorActive = st.app.plate.generator.has_value();
  geometry.channelsAuthorable = !generatorActive;
  return geometry;
}

std::string utcNowText();

void applyWindowAsyncEffects(ShellState& st, cryostudio::WindowAsyncEffects effects) {
  // Completed results already carry the worker's actual backend, including a CPU fallback.
  if (!effects.recordedRuns.empty()) {
    st.runHistory.append(std::move(effects.recordedRuns), utcNowText());
  }
  // E18 2E.6: when each sweep point settled, for the Sweep window's CSV.
  for (std::size_t k : effects.sweepPointsSettled) {
    if (k < st.sweepPointUtc.size()) st.sweepPointUtc[k] = utcNowText();
  }
  if (effects.plateResultAccepted && st.app.plate.result) {
    cryostudio::ui::plateViewportResultArrived(st.plateViewport, *st.app.plate.result, st.app.plateInputRevision);
    st.plateViewportCache.lastRenderKey.reset();
  }
  if (effects.cycleSubmission.has_value()) {
    cryostudio::WindowCycleSubmission& run = *effects.cycleSubmission;
    st.solver.submitCycle(std::move(run.spec), std::move(run.domesWanted), run.token);
  }
  if (effects.plateSubmission.has_value()) {
    submitPlateSubmission(st, std::move(*effects.plateSubmission));
  }
  // E13/P2: a loop result is published through plate.result's alias into the SELECTED station,
  // so the viewport owes it the same arrival treatment as a plain plate result.
  if (effects.plateLoopResultAccepted && st.app.plate.result) {
    cryostudio::ui::plateViewportResultArrived(st.plateViewport, *st.app.plate.result, st.app.plateInputRevision);
    st.plateViewportCache.lastRenderKey.reset();
  }
  if (effects.plateLoopSubmission.has_value()) {
    cryostudio::WindowPlateLoopSubmission& run = *effects.plateLoopSubmission;
    applyConductionEnginePreference(st);
    st.solver.submitPlateLoop(std::move(run.spec), run.token, std::move(run.cycleSpec));
  }
  for (cryostudio::WindowAsyncNotice notice : effects.notices) {
    std::FILE* stream = cryostudio::windowAsyncNoticeIsError(notice) ? stderr : stdout;
    std::fprintf(stream, "%s\n", cryostudio::windowAsyncNoticeText(notice));
  }
}

// E9/α: the persisted-config ⇄ spec-draft mapping (transientConfigFromDraft /
// seedDraftFromConfig) lives in the view-model since F-5 so its round-trip contract is
// ctest-pinned — Run persists the draft to plate.transient, then lowers via the SAME shared
// lowering the headless CLI uses (transient_cli.hpp — one definition, no drift).

// F-3 (review MAJOR): a successful loadDesign/loadDemo replaces the working design; every piece
// of shell-retained transient state describes the PREVIOUS design and must go with it:
//  - display state (result/summary/chart/warnings/scrubbed field) — else stale physics renders
//    as if it were the new rig's;
//  - the scrubber — else moving it re-marches the OLD design on the worker (the worker-side
//    token guard now also refuses that, see SolverThread::submitScrub);
//  - the spec DRAFT — else the next Run persists design A's spec into design B's file (the
//    draft otherwise reseeds only on a window-open TRANSITION, which a load does not cause);
//  - the expected generations — else a march/scrub in flight during the load completes
//    afterwards and is adopted as fresh. nextGeneration is deliberately NOT reset (no reuse).
void resetTransientForDesignLoad(ShellState& st) {
  ShellState::TransientRunState& run = st.transientRun;
  // Delta-review NEW-1: setting running=false alone left an in-flight march burning the worker
  // as an uncancellable zombie (the CANCEL button rides `running`), delaying any post-load
  // submit behind it. Cancel it cooperatively — the cancel is sequence-scoped to marches
  // submitted at or before NOW, so the post-load submit (a newer sequence) is untouched, and
  // the zombie's partial completion is token-dropped by the drain like any stale result.
  st.solver.requestTransientCancel();
  run.running = false;
  run.result.reset();
  run.summary = {};
  run.haveSummary = false;
  run.error.reset();
  run.warningLines.clear();
  run.submittedJunctionLimitK.reset();
  run.submittedBreakpointTimes.clear();
  run.timeS.clear();
  run.series.clear();
  run.keyframeSteps.clear();
  run.tickSteps.clear();
  run.peakStep = -1;
  run.scrubbedResult.reset();
  run.scrubbedStep = -1;
  run.submittedGeneration = 0;  // 0 never matches a minted token — in-flight completions drop
  run.resultGeneration = 0;
  // [QW-3] the staleness snapshot describes the previous design's march — drop it with it.
  run.haveSubmittedSnapshot = false;
  run.submittedConfig = {};
  run.submittedProfiles.clear();
  run.submittedPlateInputRevision = 0;
  // [QW-4] the retained previous-run summary is the previous DESIGN's — it goes too.
  run.prevSummary.reset();
  run.runStampText.clear();
  run.specEchoText.clear();
  st.transient.scrubber = {};
  // Reseed the editable draft from the NEWLY loaded design's persisted config (engine defaults
  // when the file carries no transient block) — window open or not.
  st.transient.spec = {};
  if (st.app.plate.transient.has_value()) {
    cryostudio::ui::seedDraftFromConfig(st.transient.spec, *st.app.plate.transient);
  }
  // [QW-7] the loaded design's solve-for limit pre-seeds the junction limit the same way the
  // window-open transition does (the draft-holds-no-limit guard applies).
  (void)cryostudio::ui::seedJunctionLimitFromSolveFor(
      st.transient.spec, st.app.plate.solveFor.enabled, st.app.plate.solveFor.maxJunctionTemp);
  captureTransientDraftSeed(st);  // E17 1A.2: a reseeded draft is not pending
}

// Adapt a full-grid f64 field (a keyframe or a scrub re-march) to a PlateSimResult the
// field-agnostic viewport can draw: the march's finalized lastStep provides grid/solid/
// decoration; T swaps to the requested step's field (f32 on publish — the T contract). The
// scalar readouts (Tmax/TbaseAvg/…) still describe the LAST step, not the scrubbed one — the
// viewport draws the field and the results section reads the summary, so nothing consumes them
// here (α posture, recorded in the integration note).
std::shared_ptr<const cryo::PlateSimResult> adaptScrubbedField(
    const cryo::plate::TransientResult& result, const std::vector<double>& field) {
  if (result.lastStep.adaptive) return {}; // adaptive replay must publish its own topology/field
  auto adapted = std::make_shared<cryo::PlateSimResult>(result.lastStep);
  adapted->T.resize(field.size());
  for (std::size_t i = 0; i < field.size(); ++i) adapted->T[i] = static_cast<float>(field[i]);
  return adapted;
}

// ---- E17 1C.5: File > Export ---------------------------------------------------------------
// The submenu's items, enable rules, tooltips, default names and the cycle and plate stamps come
// from ui/export_menu_model (pure, ctest-pinned); the bytes come from export_tables' builders,
// temperatureFieldVtk and the transient handler's transientMarchCsv, the same ones the headless
// --export-dir path calls. Nothing here formats, quotes or converts a value. A handler re-checks
// its item's enable rule, builds the bytes first, then opens the save dialog (Cancel writes
// nothing) and writes them unchanged. No handler re-solves, submits a run or touches AppState:
// an export makes no undo step and no dirty flag.

/// The local date as YYYY-MM-DD, for the default file names. The _WIN32 branch is compile-checked
/// only; localtime_s takes the tm pointer first.
std::string localDateText() {
  std::time_t now = std::time(nullptr);
  std::tm tmv{};
#ifdef _WIN32
  localtime_s(&tmv, &now);
#else
  if (const std::tm* p = std::localtime(&now)) tmv = *p;
#endif
  char stamp[16] = {0};
  std::strftime(stamp, sizeof(stamp), "%Y-%m-%d", &tmv);
  return stamp;
}

/// The UTC wall clock as YYYY-MM-DDTHH:MM:SSZ, the stamp's exported_utc.
std::string utcNowText() {
  const std::time_t utcNow = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &utcNow);
#else
  gmtime_r(&utcNow, &utc);
#endif
  char utcText[24] = {0};
  std::strftime(utcText, sizeof(utcText), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return utcText;
}

/// Writes `bytes` unchanged to `path`, a UTF-8 path from the save dialog, through a temporary
/// file in the same directory and a rename (E17 1C.7, export_write.hpp): a failed write leaves
/// the earlier file and no partial or temporary file. Binary, because the CSV is LF-only and the
/// VTK and PNG payloads hold every byte value. `what` prefixes the error ("CSV export", ...).
void writeExportBytes(ShellState& st, const std::string& path, const std::string& bytes,
                      const char* what) {
  std::string error;
  if (!cryostudio::writeExportFileAtomic(path, bytes, error)) {
    showFileError(st, std::string(what) + ": cannot write " + path + " (" + error + ")");
    return;
  }
  st.chrome.loadError.clear();
}

/// The save dialog with the item's default name and filter, then the write. Cancel (nullopt,
/// also when zenity is missing on POSIX) writes nothing and shows no error.
void saveExportFile(ShellState& st, cryostudio::ui::ExportMenuItem item, const std::string& bytes) {
  using Item = cryostudio::ui::ExportMenuItem;
  const bool vtk = item == Item::TemperatureField;
  const bool png = item == Item::WindowImage || item == Item::PlateViewportImage;  // E17 1C.6
  const std::string defaultName = cryostudio::ui::exportDefaultFileName(item, localDateText());
  std::optional<std::string> path = cryostudio::saveFileDialog(
      st.hwnd, defaultName,
      {vtk   ? cryostudio::FileFilter{"VTK (legacy binary)", "*.vtk"}
       : png ? cryostudio::FileFilter{"PNG image", "*.png"}
             : cryostudio::FileFilter{"CSV (comma-separated)", "*.csv"},
       {"All files (*.*)", "*.*"}},
      vtk ? "vtk" : png ? "png" : "csv");
  if (!path.has_value()) return;  // user cancelled
  writeExportBytes(st, *path, bytes, vtk ? "VTK export" : png ? "PNG export" : "CSV export");
}

cryostudio::ui::ExportTransientFacts exportTransientFacts(const ShellState& st) {
  cryostudio::ui::ExportTransientFacts facts;
  facts.haveResult = st.transientRun.result != nullptr;
  facts.resultOk = st.transientRun.result && st.transientRun.result->ok;
  facts.hasSamples = !st.transientRun.timeS.empty();
  return facts;
}

bool exportItemEnabled(const ShellState& st, cryostudio::ui::ExportMenuItem item) {
  for (const cryostudio::ui::ExportMenuEntry& e :
       cryostudio::ui::exportMenuEntries(st.app, exportTransientFacts(st)))
    if (e.item == item) return e.enabled;
  return false;
}

/// The stamp of a cycle or plate item. input_hash is the run ledger's admission fingerprint of
/// the exported owner (cycleResult, or plate.result, which owner equivalence resolves to the loop
/// run's entry for a loop station); a missing entry leaves "unavailable".
cryostudio::ExportStamp exportStampOf(const ShellState& st, cryostudio::ui::ExportMenuItem item) {
  using Item = cryostudio::ui::ExportMenuItem;
  const bool cycle = item == Item::CycleStatePoints || item == Item::CycleSummary;
  const std::shared_ptr<const void> owner =
      cycle ? std::shared_ptr<const void>(st.app.cycleResult)
            : std::shared_ptr<const void>(st.app.plate.result);
  std::optional<std::string> fingerprint;
  if (owner) fingerprint = st.asyncController.publishedFingerprint(owner);
  return cryostudio::ui::exportStampFor(st.app, item, fingerprint, utcNowText());
}

/// Cycle state points and Cycle summary. Mirrors cycle_cli.cpp's --export-dir block.
void exportCycleTable(ShellState& st, cryostudio::ui::ExportMenuItem item) {
  using Item = cryostudio::ui::ExportMenuItem;
  if (!exportItemEnabled(st, item) || !st.app.cycleResult) return;
  const cryostudio::ExportStamp stamp = exportStampOf(st, item);
  const cryo::SystemResult& result = *st.app.cycleResult;
  saveExportFile(st, item,
                 item == Item::CycleStatePoints ? cryostudio::cycleStatePointsCsv(result, stamp)
                                                : cryostudio::cycleSummaryCsv(result, stamp));
}

/// Plate summary, Coolant channel march and Per-source results. Mirrors plate_e2e_cli.cpp's
/// exportPlateTables, including the presentation provenance argument of the sources table.
void exportPlateTable(ShellState& st, cryostudio::ui::ExportMenuItem item) {
  using Item = cryostudio::ui::ExportMenuItem;
  if (!exportItemEnabled(st, item) || !st.app.plate.result) return;
  const cryostudio::ExportStamp stamp = exportStampOf(st, item);
  const cryo::PlateSimResult& result = *st.app.plate.result;
  std::string csv;
  if (item == Item::PlateSummary) {
    csv = cryostudio::plateSummaryCsv(result, stamp);
  } else if (item == Item::PlateChannelMarch) {
    csv = cryostudio::plateChannelMarchCsv(result, stamp);
  } else {
    const cryo::app::PlateResultPresentationProvenance* provenance =
        st.app.plate.resultPresentationProvenance ? &*st.app.plate.resultPresentationProvenance
                                                  : nullptr;
    csv = cryostudio::plateSourcesCsv(result, provenance, stamp);
  }
  saveExportFile(st, item, csv);
}

/// Temperature field for ParaView (VTK). Mirrors exportPlateTables' temperatureFieldVtk call; no
/// field to write is an error and no dialog.
void exportFieldVtk(ShellState& st) {
  const cryostudio::ui::ExportMenuItem item = cryostudio::ui::ExportMenuItem::TemperatureField;
  if (!exportItemEnabled(st, item) || !st.app.plate.result) return;
  const std::optional<std::string> vtk =
      cryostudio::temperatureFieldVtk(*st.app.plate.result, exportStampOf(st, item));
  if (!vtk.has_value()) {
    showFileError(st, "VTK export: the result has no temperature field");
    return;
  }
  saveExportFile(st, item, *vtk);
}

/// Transient march (CSV): the same handler as the transient window's "Export CSV..." button.
void exportTransientCsv(ShellState& st) {
  ShellState::TransientRunState& run = st.transientRun;
  if (!run.result || !run.result->ok || run.timeS.empty()) return;  // UI gates this too
  const cryo::plate::TransientResult& r = *run.result;
  std::vector<cryostudio::ui::TransientCsvSeriesK> seriesK;
  seriesK.reserve(run.series.size());
  for (const cryostudio::ui::TjChartSeries& s : run.series)
    seriesK.push_back({s.label, &s.valuesK});
  const std::vector<cryostudio::ui::TransientCsvColumn> cols =
      cryostudio::ui::transientCsvColumns(seriesK, &r);

  // The stamp (E17 1C.2): identity from the build, engine_version from the transient's own
  // provenance, input_hash and mesh "unavailable" (no canonical transient input yet), and
  // inputs_current = NOT the [QW-3] stale expression of takeTransientLiveData, read from the
  // same ShellState fields (a run the shell has a summary for, not running, with a snapshot).
  cryostudio::ExportStamp exportStamp = cryostudio::buildIdentityStamp();
  exportStamp.engineVersion = cryostudio::engineStamp(r);
  bool stale = false;
  if (!run.running && run.haveSubmittedSnapshot && (run.haveSummary || run.error.has_value())) {
    const cryo::app::PlateTransientConfig current = cryostudio::ui::transientConfigFromDraft(
        cryostudio::ui::normalizeSpecDraft(st.transient.spec));
    stale = st.app.plateInputRevision != run.submittedPlateInputRevision ||
            !cryostudio::ui::transientConfigsEquivalent(current, run.submittedConfig) ||
            !cryostudio::ui::transientProfileStoresEquivalent(st.app.plate.transientProfiles,
                                                              run.submittedProfiles);
  }
  exportStamp.inputsCurrent = !stale;
  exportStamp.exportedUtc = utcNowText();
  cryo::app::CsvStampLines lines = cryostudio::stampLines(exportStamp,
                                                          cryostudio::kTableTransientMarch);
  // E17 1C.7: a cancelled march says so, with the time reached and the duration asked for.
  cryostudio::ui::appendTransientCancelledStamp(lines, r.cancelled, run.timeS.back(),
                                                run.submittedConfig.durationS);
  const std::string csv = cryostudio::ui::transientMarchCsv(run.timeS, cols, lines);
  saveExportFile(st, cryostudio::ui::ExportMenuItem::TransientMarch, csv);
}

// ---- E18 2E.6: the Sweep window's actions -------------------------------------------------------

/// Run: the controller's beginSweep (the window adds no second way to run points). A refusal
/// (the runner's text, among them Run's void-check text for a generated plate) is shown under
/// the form; a started sweep's first submission goes out through the usual seams.
void runSweepFromWindow(ShellState& st, const cryostudio::SweepPlan& plan) {
  cryostudio::WindowSweepBegin begin =
      st.asyncController.beginSweep(st.app, plan, [&st]() { flushWorkshopWrites(st); });
  const std::optional<cryostudio::SweepRunner>& sweep = st.asyncController.sweep();
  // Started: no refusal, or the new sweep stopped at once (its stop reason is the refusal text,
  // which the status line shows).
  const bool started = begin.refusal.empty() ||
                       (sweep.has_value() && sweep->state() == cryostudio::SweepState::Stopped &&
                        sweep->stopReason() == begin.refusal);
  st.sweepWindow.runRefusal = started ? std::string() : begin.refusal;
  if (started && sweep.has_value()) {
    ++st.sweepsBegun;
    st.sweepPointUtc.assign(sweep->points().size(), std::string());
  }
  applyWindowAsyncEffects(st, std::move(begin.effects));
}

/// Cancel: release the running point at once (cancelSweep) and ask the worker to drop a plate
/// point; a cycle point cannot stop, so the worker finishes it and its result is discarded.
/// True when the worker accepted the cancel of a running plate point (it stops that point's
/// solve); false for a cycle point, a point the worker no longer knows, or no running sweep.
bool cancelSweepFromWindow(ShellState& st) {
  const std::optional<cryo::app::EngineJobToken> token = st.asyncController.cancelSweep(st.app);
  return token.has_value() && st.solver.requestPlateCancel(*token);
}

/// Cancel the running sweep: the Sweep window's Cancel and the run window's button. The running
/// point's token is read first; when the worker accepted its cancel (a plate point) the run window
/// holds it until the worker drops it. A cycle point cannot stop: the window closes at once.
void cancelSweepRun(ShellState& st) {
  const cryostudio::ui::RunWindowKind kind = currentRunKind(st);
  const std::optional<cryostudio::SweepRunner>& sweep = st.asyncController.sweep();
  const std::optional<cryo::app::EngineJobToken> point =
      sweep.has_value() ? sweep->runningToken() : std::nullopt;
  const bool accepted = cancelSweepFromWindow(st);
  if (kind == cryostudio::ui::RunWindowKind::Sweep)
    st.runWindow.cancelSent(kind, accepted ? point : std::nullopt);
}

/// E19: what the run window shows for `track.kind`. The worker's progress snapshot is used only
/// when it belongs to this run (by token: the active plate token or the stopping one, the sweep's
/// running point or the stopping one, the transient march's generation); any other snapshot gives
/// empty facts ("Starting", no bar, no detail).
cryostudio::ui::RunWindowFacts runWindowFacts(ShellState& st,
                                              const cryostudio::ui::RunTrackOutput& track) {
  using cryostudio::ui::RunWindowKind;
  cryostudio::ui::RunWindowFacts facts;
  facts.kind = track.kind;
  facts.cancelling = track.cancelling;
  cryostudio::SolverThread::ProgressSnapshot snapshot = st.solver.progressSnapshot();
  const auto snapshotOf = [&snapshot](const std::optional<cryo::app::EngineJobToken>& token) {
    return snapshot.token.has_value() && token.has_value() && *snapshot.token == *token;
  };
  bool matches = false;
  switch (track.kind) {
    case RunWindowKind::None:
      break;
    case RunWindowKind::Plate:
    case RunWindowKind::Prepare:
    case RunWindowKind::Loop:
      matches = snapshotOf(st.app.engineCoordinator.active) || snapshotOf(st.runWindow.stopping());
      break;
    case RunWindowKind::Transient:
      matches = cryostudio::ui::transientTokenCurrent(snapshot.token,
                                                      st.transientRun.submittedGeneration);
      break;
    case RunWindowKind::Sweep: {
      const std::optional<cryostudio::SweepRunner>& sweep = st.asyncController.sweep();
      if (sweep.has_value()) {
        facts.settled = sweep->settledCount();
        facts.total = sweep->points().size();
        facts.sweepHeadline = cryostudio::ui::sweepStatusView(*sweep).headline;
        facts.sweepCancelLabel = cryostudio::ui::sweepCancelText(sweep->target()).label;
        matches = snapshotOf(sweep->runningToken()) || snapshotOf(st.runWindow.stopping());
      }
      break;
    }
  }
  if (matches) {
    facts.note = std::move(snapshot.note);
    facts.pct = snapshot.pct;
    if (snapshot.solve.has_value()) facts.solve.emplace(*snapshot.solve);
  }
  return facts;
}

/// E19: the run window, once per frame at the tail of buildUi and before the document prompts.
/// It is drawn every frame, hidden when it should not show, so an open window is dropped then
/// (run_window.hpp). ImGui::GetTime() decides only when the window opens, never what it shows.
void drawRunWindowFrame(ShellState& st) {
  using cryostudio::ui::RunWindowKind;
  const double now = ImGui::GetTime();
  const std::optional<cryo::app::EngineJobToken>& held = st.runWindow.stopping();
  cryostudio::ui::RunShellInput in;
  in.live = currentRunKind(st);
  in.stoppingJobLive = held.has_value() && st.solver.plateJobLive(*held);
  in.sessionBusy = st.session.busy();
  in.recoveryPending = recoveryPromptPending(st);
  in.transientRunning = st.transientRun.running;
  in.now = now;
  const cryostudio::ui::RunShellFrame frame = st.runWindow.frame(in);
  const cryostudio::ui::RunTrackOutput& track = frame.track;
  if (track.notice.has_value()) {
    st.chrome.undoNotice = *track.notice;
    st.chrome.undoNoticeUntil = now + 4.0;
  } else if (cryostudio::ui::withdrawCancelNotice(track, st.chrome.undoNotice)) {
    st.chrome.undoNotice.clear();  // a new run is live: the status bar shows it, not the old cancel
  }
  const cryostudio::ui::RunWindowView view =
      frame.hidden ? cryostudio::ui::RunWindowView{}
                   : cryostudio::ui::runWindowView(runWindowFacts(st, track));
  if (!cryostudio::ui::drawRunWindow(view, frame.hidden)) return;
  switch (track.kind) {
    case RunWindowKind::None:
      break;
    case RunWindowKind::Plate:
    case RunWindowKind::Prepare:
    case RunWindowKind::Loop:
      cancelPlateRun(st);
      break;
    case RunWindowKind::Transient:
      cancelTransientRun(st);
      break;
    case RunWindowKind::Sweep:
      cancelSweepRun(st);
      break;
  }
}

/// Export CSV: the settled points in screen units (runRecordsCsv through 1C's csv_format), with
/// 1C's stamp block (identity and exported_utc; runRecordsCsv writes table run_records, the
/// per-row lines and mesh) and each row's status against the document now.
void exportSweepCsvFromWindow(ShellState& st) {
  const std::optional<cryostudio::SweepRunner>& sweep = st.asyncController.sweep();
  if (!sweep.has_value() || sweep->active() || !cryostudio::ui::sweepCsvAvailable(*sweep)) return;
  cryostudio::ExportStamp stamp = cryostudio::buildIdentityStamp();
  stamp.exportedUtc = utcNowText();
  cryostudio::ui::SweepCsvContext context;
  context.sweepId = "sweep-" + std::to_string(st.sweepsBegun);
  context.pointUtc = st.sweepPointUtc;
  context.stampLines = cryostudio::stampLines(stamp, cryo::app::kRunRecordsTableId);
  context.statusOf = [&st](const cryo::app::RunRecord& record) {
    return cryostudio::currentRunStatus(record, st.app, st.runFingerprints);
  };
  const std::string csv = cryostudio::ui::sweepCsv(*sweep, context);
  std::optional<std::string> path = cryostudio::saveFileDialog(
      st.hwnd, cryostudio::ui::sweepCsvFileName(sweep->plan().field, localDateText()),
      {cryostudio::FileFilter{"CSV (comma-separated)", "*.csv"}, {"All files (*.*)", "*.*"}},
      "csv");
  if (!path.has_value()) return;  // user cancelled
  writeExportBytes(st, *path, csv, "Sweep CSV export");
}

/// A click on a File > Export item.
void runExportItem(ShellState& st, cryostudio::ui::ExportMenuItem item) {
  using Item = cryostudio::ui::ExportMenuItem;
  switch (item) {
    case Item::CycleStatePoints:
    case Item::CycleSummary:
      exportCycleTable(st, item);
      break;
    case Item::PlateSummary:
    case Item::PlateChannelMarch:
    case Item::PlateSources:
      exportPlateTable(st, item);
      break;
    case Item::TemperatureField:
      exportFieldVtk(st);
      break;
    case Item::TransientMarch:
      exportTransientCsv(st);
      break;
    case Item::WindowImage:
    case Item::PlateViewportImage:
      break;  // the image group arms a capture instead (requestPngCapture)
  }
}

// ---- E17 1C.6: File > Export PNG ------------------------------------------------------------

cryostudio::ui::ExportImageFacts exportImageFacts(const ShellState& st) {
  cryostudio::ui::ExportImageFacts facts;
  facts.swapchainTransferSrc = st.png.swapchainTransferSrc;
  facts.captureSupported = st.png.captureSupported;
  facts.framebufferVisible = st.png.framebufferVisible;
  facts.plateViewportShown = st.png.viewportShown;
  facts.plateViewportResult = st.png.viewportResult;
  return facts;
}

/// The reason a PNG item is disabled now, or nullopt when it is enabled.
std::optional<std::string> imageItemRefusal(const ShellState& st,
                                            const cryostudio::ui::ExportImageFacts& facts,
                                            cryostudio::ui::ExportMenuItem item) {
  for (const cryostudio::ui::ExportMenuEntry& e : cryostudio::ui::exportImageEntries(st.app, facts))
    if (e.item == item) return e.enabled ? std::nullopt : std::optional<std::string>(e.tooltip);
  return std::string("not a PNG item");
}

/// A click on a PNG item arms the capture; nothing is copied until the capture frame. The settle
/// frame lets the File menu and its submenu close first, so they are never in the image.
void requestPngCapture(ShellState& st, cryostudio::ui::ExportMenuItem item) {
  if (imageItemRefusal(st, exportImageFacts(st), item)) return;
  st.png.requested = item;
  st.png.settleFrames = 1;
}

void cancelPngCapture(ShellState& st, const std::string& reason) {
  st.png.requested.reset();
  st.png.captureFrame = false;
  showFileError(st, "PNG export: " + reason);
}

/// The footer at the bottom of [min, max), drawn on the foreground draw list (above every
/// window) in the capture frame only. One line where it fits; the font shrinks, to at most 60 %
/// of its size, to keep it on one line, and when even that is too wide the line wraps at its
/// " | " separators, so no field is cut off in a narrow viewport.
void drawCaptureFooter(const ImVec2& min, const ImVec2& max, const std::string& text) {
  ImDrawList* draw = ImGui::GetForegroundDrawList();
  ImFont* font = ImGui::GetFont();
  const ImVec2 pad = ImGui::GetStyle().FramePadding;
  const float base = ImGui::GetFontSize();
  const float room = std::max(1.0f, (max.x - min.x) - 2.0f * pad.x);
  const auto widthAt = [&](float size, const std::string& line) {
    return font->CalcTextSizeA(size, FLT_MAX, 0.0f, line.c_str()).x;
  };
  const float full = widthAt(base, text);
  const float size = full > room ? std::max(base * room / full, base * 0.6f) : base;
  std::vector<std::string> lines;
  if (widthAt(size, text) <= room) {
    lines.push_back(text);
  } else {
    std::string line;
    std::size_t from = 0;
    while (from <= text.size()) {
      const std::size_t sep = text.find(" | ", from);
      const std::string field = text.substr(from, sep == std::string::npos ? std::string::npos : sep - from);
      const std::string joined = line.empty() ? field : line + " | " + field;
      if (!line.empty() && widthAt(size, joined) > room) {
        lines.push_back(line);
        line = field;
      } else {
        line = joined;
      }
      if (sep == std::string::npos) break;
      from = sep + 3;
    }
    if (!line.empty()) lines.push_back(line);
  }
  const float height = static_cast<float>(lines.size()) * size + 2.0f * pad.y;
  const ImVec2 top(min.x, std::max(min.y, max.y - height));
  draw->AddRectFilled(top, max, IM_COL32(0, 0, 0, 235));
  draw->PushClipRect(top, max, true);
  for (std::size_t i = 0; i < lines.size(); ++i)
    draw->AddText(font, size, ImVec2(top.x + pad.x, top.y + pad.y + static_cast<float>(i) * size),
                  IM_COL32(255, 255, 255, 255), lines[i].c_str());
  draw->PopClipRect();
}

/// The capture frame, at the end of buildUi (every window is laid out, so the areas are this
/// frame's): settle the area and the stamp, then draw the footer. A request that can no longer be
/// served (the viewport left the screen, the result went away) is dropped with the reason.
void preparePngCaptureFrame(ShellState& st) {
  using Item = cryostudio::ui::ExportMenuItem;
  if (!st.png.captureFrame || !st.png.requested) return;
  const Item item = *st.png.requested;
  cryostudio::ui::ExportImageFacts facts = exportImageFacts(st);
  facts.plateViewportShown = st.png.viewportDrawnThisFrame;  // this frame's, not the last
  if (const std::optional<std::string> refusal = imageItemRefusal(st, facts, item)) {
    cancelPngCapture(st, *refusal);
    return;
  }
  if (item == Item::WindowImage) {
    // The work area below the main menu bar: the menu itself is never captured.
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    st.png.rectMin = ImVec2(vp->Pos.x, std::max(vp->Pos.y, st.png.menuBarBottom));
    st.png.rectMax = ImVec2(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
  } else {
    st.png.rectMin = st.png.viewportMin;
    st.png.rectMax = st.png.viewportMax;
  }
  if (st.png.rectMax.x <= st.png.rectMin.x || st.png.rectMax.y <= st.png.rectMin.y) {
    cancelPngCapture(st, "the area to capture is empty");
    return;
  }
  const cryostudio::ui::ExportImageSource source =
      cryostudio::ui::exportImageSource(st.app, item, facts);
  std::optional<std::string> fingerprint;
  if (source.kind == cryostudio::ui::ExportImageResult::Cycle && source.cycle)
    fingerprint = st.asyncController.publishedFingerprint(std::shared_ptr<const void>(source.cycle));
  else if (source.kind == cryostudio::ui::ExportImageResult::Plate && source.plate)
    fingerprint = st.asyncController.publishedFingerprint(std::shared_ptr<const void>(source.plate));
  st.png.stamp = cryostudio::ui::exportImageStampFor(st.app, source, fingerprint, utcNowText());
  drawCaptureFooter(st.png.rectMin, st.png.rectMax,
                    cryostudio::ui::exportImageFooter(cryostudio::releaseLine(), st.png.stamp,
                                                      source.kind));
}

/// After the capture frame is presented: crop the image to the frame's area (scaled by the
/// framebuffer scale for HiDPI), encode it, then the save dialog and the write, as every export
/// builds its bytes before the dialog. A frame that ended before its submit keeps the request
/// armed, so the next frame captures instead.
void finishPngCapture(ShellState& st, const cryostudio::FrameCapture& capture,
                      const ImVec2& displayPos, const ImVec2& framebufferScale) {
  if (!st.png.requested) return;
  const cryostudio::ui::ExportMenuItem item = *st.png.requested;
  if (!capture.captured) {
    if (!capture.error.empty()) cancelPngCapture(st, capture.error);
    return;  // no copy was submitted: the next frame is the capture frame again
  }
  st.png.requested.reset();
  st.png.captureFrame = false;
  const std::optional<cryostudio::CropRect> rect = cryostudio::cropRectFromUi(
      st.png.rectMin.x - displayPos.x, st.png.rectMin.y - displayPos.y,
      st.png.rectMax.x - displayPos.x, st.png.rectMax.y - displayPos.y, framebufferScale.x,
      framebufferScale.y, capture.width, capture.height);
  if (!rect) {
    showFileError(st, "PNG export: the area to capture is outside the window");
    return;
  }
  const std::optional<std::vector<std::uint8_t>> rgb = cryostudio::cropToRgb(
      static_cast<VkFormat>(capture.format), capture.pixels.data(), capture.pixels.size(),
      capture.width, capture.height, capture.rowBytes, *rect);
  if (!rgb) {
    showFileError(st, "PNG export: the captured image could not be cropped");
    return;
  }
  const std::optional<std::string> png = cryostudio::encodePng(*rgb, rect->width, rect->height);
  if (!png) {
    showFileError(st, "PNG export: the image could not be encoded");
    return;
  }
  saveExportFile(st, item, *png);
}

// E9/α transient controller seam (native-only) — WIRED at integration to Lane C's REAL
// SolverThread mailboxes (submitTransient / requestTransientCancel / submitScrub) and Lane B's
// authoritative generators + CSV compile.
cryostudio::ui::TransientController makeTransientController(ShellState& st) {
  cryostudio::ui::TransientController controller;
  // compilePreset → Lane B's AUTHORITATIVE generators so the editor's compiled PWL matches the
  // engine byte-for-byte; the UI fallback stays the controller's default in tests only.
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
      case K::SinglePulse:
        // [QW-2] a single pulse IS a step down to 0 at the pulse width — reuse the SAME
        // authoritative generator (no new engine code; byte-identical PWL geometry).
        p = cp::stepProfile(params.singleW, 0.0, params.singleWidthS);
        break;
    }
    cryostudio::ui::TransientProfile out;
    out.reserve(p.breakpoints.size());
    for (const cp::ProfileBreakpoint& bp : p.breakpoints) out.push_back({bp.tS, bp.powerW});
    return cryostudio::ui::normalizeProfile(std::move(out));
  };
  // Run: persist the draft spec (design-file source of truth), lower store → engine types via
  // the shared lowering, and submit. The worker builds any pool seed table ("the worker owns
  // props") and REFUSES unsupported rigs honestly inside runTransient — the refusal surfaces
  // through the drain below (seam 2e), never a silent nothing.
  controller.submit = [&st]() {
    if (st.transientRun.running) return;
    // E18 2A.7: a generated plate that fails the void invariant is refused here, with the steady
    // Run's text, before the draft is committed or anything is submitted. The refusal shows as
    // the march's refusal ("March refused: ..."); the previous march's display is left as it is.
    cryostudio::ui::TransientSubmitInput submitInput = cryostudio::ui::transientSubmitInput(st.app);
    if (submitInput.refusal.has_value()) {
      st.transientRun.error = std::move(submitInput.refusal);
      return;
    }
    std::optional<cryo::PlateSimInput> input = std::move(submitInput.input);
    if (!input.has_value()) return;  // run gate already blocks; defensive
    // Normalize, persist to plate.transient, bump the input revision: its own undo step (1B.8).
    commitTransientDraftAsStep(st);
    cryo::plate::TransientInput tin;
    tin.plate = std::move(*input);
    // E9 (D-E9-6) catalog resolution, TRANSIENT SEAM ONLY (the twin of transient_cli's line):
    // a material that merely REFERENCES a preset adopts that preset's 300 K ρcp here, so a march
    // needs no material-combo round-trip. Deliberately NOT in AppState::plateInput() — density/cp
    // are transient-only inputs (the steady solve reads material.k alone), and the steady input
    // is byte-compared against cryo::plate::lowerDesign's in --check-input-vs-lower, which reads
    // the design file with no catalog knowledge.
    tin.plate.material = cryo::app::materialWithPresetThermalMass(tin.plate.material);
    tin.profiles = cryostudio::lowerTransientProfiles(st.app.plate.transientProfiles);
    cryo::plate::TransientSpec spec = cryostudio::lowerTransientSpec(*st.app.plate.transient);
    ShellState::TransientRunState& run = st.transientRun;
    run.running = true;
    run.error.reset();
    // [QW-4] retain the previous march's SUMMARY before the F-9 clear below erases it —
    // scalars + metadata only (never the field/keyframe payload; the ring budget applies).
    if (run.haveSummary) run.prevSummary = run.summary;
    // [QW-4] stamp this march's identity (adoption copies both onto the summary).
    run.runStampText = transientRunStampText();
    run.specEchoText = cryostudio::ui::transientSpecEcho(st.transient.spec);
    // F-9 (review MINOR): clear the PREVIOUS march's display state NOW — otherwise the progress
    // overlay scales the new march's pct onto the old run's step count ("step 240/481" in a
    // 48-step march) and the chart/results/scrubber keep serving run 1's data unmarked while
    // run 2 marches. totalSteps = 0 makes the overlay fall back to the honest "t = … s" note.
    run.result.reset();
    run.summary = {};
    run.haveSummary = false;
    run.warningLines.clear();
    run.timeS.clear();
    run.series.clear();
    run.keyframeSteps.clear();
    run.tickSteps.clear();
    run.peakStep = -1;
    run.scrubbedResult.reset();
    run.scrubbedStep = -1;
    run.resultGeneration = 0;  // the previous result is gone; scrubs against it are over
    st.transient.scrubber = {};
    // F-3: stamp this march with a fresh run generation; the drain adopts ONLY a completion
    // echoing this token, and the worker retains it to guard scrub servicing.
    run.submittedGeneration = run.nextGeneration++;
    // [QW-3] snapshot the submit payload for staleness comparison (config + profiles +
    // plate-input revision — everything a subsequent edit could drift).
    run.haveSubmittedSnapshot = true;
    run.submittedConfig = *st.app.plate.transient;
    run.submittedProfiles = st.app.plate.transientProfiles;
    run.submittedPlateInputRevision = st.app.plateInputRevision;
    run.submittedJunctionLimitK = spec.junctionLimitK;
    run.submittedBreakpointTimes = cryostudio::ui::transientBreakpointTimes(
        st.app.plate.transientProfiles, spec.durationS);
    // E9/β (D-E9β-6): a DYNAMIC-pool march carries the compiled cycle spec so the worker can
    // build the quasi-static hook (fromCycle pool only; a manual pool marches sealed-vessel).
    std::optional<cryo::SystemSpec> cycleSpec;
    if (spec.pool.posture == cryo::plate::PoolPosture::Dynamic)
      cycleSpec = st.app.transientCycleSpec();
    applyConductionEnginePreference(st);
    st.solver.submitTransient(std::move(tin), std::move(spec),
                              cryostudio::ui::transientJobToken(run.submittedGeneration),
                              std::move(cycleSpec), st.app.plate.channels.fluid);
  };
  controller.cancel = [&st]() { cancelTransientRun(st); };
  controller.requestScrub = [&st](int step) {
    // F-3: scrubs are stamped with the ADOPTED result's generation — no adopted result, no
    // scrub (and the worker refuses a token that does not match its retained march anyway).
    if (st.transientRun.resultGeneration == 0) return;
    applyConductionEnginePreference(st);
    st.solver.submitScrub(step,
                          cryostudio::ui::transientJobToken(st.transientRun.resultGeneration));
  };
  // CSV import (Lane B's compileCsvProfile is REAL post-merge): file dialog → read → canonical
  // deterministic resample onto t_k = k·dtMax (+ exact end node). The RESAMPLED PWL is returned;
  // the raw CSV is never stored. Failures surface through the chrome toast.
  controller.importCsv = [&st]() -> std::optional<cryostudio::ui::TransientProfile> {
    std::optional<std::string> path = cryostudio::openFileDialog(
        st.hwnd, {{"CSV (t, power)", "*.csv"}, {"All files (*.*)", "*.*"}});
    if (!path.has_value()) return std::nullopt;  // user cancelled
    std::ifstream file(*path, std::ios::binary);
    if (!file) {
      showFileError(st, "CSV import: cannot open " + *path);
      return std::nullopt;
    }
    std::ostringstream text;
    text << file.rdbuf();
    const cryostudio::ui::TransientSpecDraft d =
        cryostudio::ui::normalizeSpecDraft(st.transient.spec);
    cryo::plate::CsvProfileOutcome out =
        cryo::plate::compileCsvProfile(text.str(), d.durationS, d.dtMaxS);
    if (!out.ok) {
      showFileError(st, "CSV import: " + out.error);
      return std::nullopt;
    }
    for (const cryo::SimWarning& w : out.warnings)
      std::fprintf(stderr, "[transient] csv import: %s: %s\n", w.code.c_str(),
                   w.message.c_str());
    cryostudio::ui::TransientProfile prof;
    prof.reserve(out.profile.breakpoints.size());
    for (const cryo::plate::ProfileBreakpoint& bp : out.profile.breakpoints)
      prof.push_back({bp.tS, bp.powerW});
    return cryostudio::ui::normalizeProfile(std::move(prof));
  };
  // [QW-5] CSV EXPORT of the adopted march's series — the transient counterpart of the
  // profile-import affordance (the export gap the audit flagged, T4). Columns: the chart
  // series (T_max + per-source T_j + Pool T_sat, in degrees C), the pool per-step state when
  // the march ran dynamic (SI), and the γ film fraction when enabled (its EXPERIMENTAL marker
  // rides the column header). %.17g round-trip precision and the E17 stamp block, built by the
  // pure transientCsvColumns + transientMarchCsv (ctest-pinned). The handler is
  // exportTransientCsv, which File > Export > Transient march (CSV) calls as well (E17 1C.5).
  controller.exportCsv = [&st]() { exportTransientCsv(st); };
  return controller;
}

// E9/α drain (once per frame, window open or not — the mailboxes return each result once):
// takeTransientResult → summarize into the shell-retained TransientRunState (chart series,
// results summary, refusal text, scrubber reset onto the final field); takeScrubResult → adapt
// the re-marched field; plus same-frame keyframe resolution for scrub targets already in the
// ring.
void drainTransientMailboxes(ShellState& st) {
  namespace cui = cryostudio::ui;
  ShellState::TransientRunState& run = st.transientRun;

  std::optional<cryostudio::SolverThread::TransientDone> done = st.solver.takeTransientResult();
  // F-3 (review MAJOR): adopt ONLY the completion of the march this shell submitted for the
  // CURRENT design. A march in flight across a design load (or any token-less/foreign
  // completion) is DROPPED — cross-design result attribution is the failure class the steady
  // path's token discipline exists to prevent.
  if (done.has_value() &&
      !cryostudio::ui::transientTokenCurrent(done->token, run.submittedGeneration)) {
    done.reset();
  }
  if (done) {
    run.running = false;
    run.resultGeneration = run.submittedGeneration;
    run.result = done->result;
    run.haveSummary = false;
    run.error.reset();
    run.warningLines.clear();
    run.timeS.clear();
    run.series.clear();
    run.keyframeSteps.clear();
    run.tickSteps.clear();
    run.peakStep = -1;
    run.scrubbedResult.reset();
    run.scrubbedStep = -1;

    const cryo::plate::TransientResult* r = done->result.get();
    if (r != nullptr) {
      for (const cryo::SimWarning& w : r->warnings)
        run.warningLines.push_back(w.code + ": " + w.message);
      if (r->ok && r->cancelled && r->timeS.empty()) {
        // Setup cancellation is a successful completion with no seed/series. Present a focused
        // status instead of manufacturing zero-valued peak/energy rows or treating it as a
        // refusal. There is deliberately no scrub/export context for this shape.
        cui::TransientResultsSummary sum;
        sum.cancelled = true;
        sum.cancelledDuringSetup = true;
        sum.runStampText = run.runStampText;
        sum.specEchoText = run.specEchoText;
        run.summary = std::move(sum);
        run.haveSummary = true;
      } else if (!r->ok && (r->timeS.empty() || !r->lastStep.channels)) {
        // Honest refusal (TRANSIENT_UNSUPPORTED_MODE / MATERIAL_INCAPABLE / BAD_SPEC / …) —
        // surfaced by the results section (seam 2e).
        run.error = r->error.has_value() ? *r->error : std::string("transient march failed");
      } else {
        if (!r->ok) run.error = r->error.value_or("Water-channel step failed.");
        // ---- chart series (row 0 = the t=0 seed) ----
        run.timeS = r->timeS;
        {
          cui::TjChartSeries tmax;
          tmax.label = "T_max";
          tmax.valuesK = r->TmaxK;
          tmax.isTmax = true;
          run.series.push_back(std::move(tmax));
        }
        for (const cryo::plate::TransientSourceSeries& s : r->TjBySource) {
          cui::TjChartSeries e;
          e.label = s.label;
          e.valuesK = s.TjK;
          run.series.push_back(std::move(e));
        }
        // E9/β (D-E9β-9): the pool saturation temperature rides the Tj chart on the SAME axis
        // (it IS a temperature — the junction rides above it; the existing chart idiom). The
        // pressure/level/mass series read from the shared result handle in the scrubber +
        // results rows.
        if (!r->poolTsatK.empty()) {
          cui::TjChartSeries pool;
          pool.label = "Pool T_sat";
          pool.valuesK = r->poolTsatK;
          run.series.push_back(std::move(pool));
        }
        // ---- scrub metadata ----
        for (const cryo::plate::TransientKeyframe& kf : r->keyframes)
          run.keyframeSteps.push_back(static_cast<int>(kf.stepIndex));
        run.peakStep = static_cast<int>(r->peakTjStepIndex);
        for (double bt : run.submittedBreakpointTimes) {
          for (std::size_t i = 0; i < r->timeS.size(); ++i) {
            if (r->timeS[i] == bt) {  // schedule writes node times EXACTLY (Lane B)
              run.tickSteps.push_back(static_cast<int>(i));
              break;
            }
          }
        }
        if (run.peakStep >= 0) run.tickSteps.push_back(run.peakStep);
        std::sort(run.tickSteps.begin(), run.tickSteps.end());
        run.tickSteps.erase(std::unique(run.tickSteps.begin(), run.tickSteps.end()),
                            run.tickSteps.end());

        // ---- results summary ----
        cui::TransientResultsSummary sum;
        sum.peakTjK = r->peakTjK;
        const int64_t pk = r->peakTjStepIndex;
        const bool pkValid = pk >= 0 && pk < static_cast<int64_t>(r->timeS.size());
        sum.peakTimeS = pkValid ? r->timeS[static_cast<std::size_t>(pk)] : 0.0;
        if (pkValid) {
          double best = -std::numeric_limits<double>::infinity();
          std::string bestLabel;
          for (const cryo::plate::TransientSourceSeries& s : r->TjBySource) {
            if (static_cast<std::size_t>(pk) < s.TjK.size() &&
                s.TjK[static_cast<std::size_t>(pk)] > best) {
              best = s.TjK[static_cast<std::size_t>(pk)];
              bestLabel = s.label;
            }
          }
          // Attribute only when a designated source genuinely holds the peak value.
          if (std::isfinite(best) && std::fabs(best - r->peakTjK) <= 1e-9)
            sum.peakSourceLabel = bestLabel;
        }
        sum.hasJunctionLimit = run.submittedJunctionLimitK.has_value();
        sum.junctionLimitK = run.submittedJunctionLimitK.value_or(0.0);
        sum.timeToLimitS = r->timeToLimitS;
        sum.timeAboveLimitS = r->timeAboveLimitS;
        sum.timeToCHFS = r->timeToCHFS;
        double eIn = 0.0, eOut = 0.0, eStored = 0.0, dtMin = 0.0, dtMax = 0.0;
        for (std::size_t i = 1; i < r->timeS.size(); ++i) {
          const double dt = r->timeS[i] - r->timeS[i - 1];
          if (i < r->energyLedger.size()) {
            eIn += r->energyLedger[i].qInW * dt;
            eOut += r->energyLedger[i].qOutW * dt;
            eStored += r->energyLedger[i].dStoredJ;
          }
          if (dtMin == 0.0 || dt < dtMin) dtMin = dt;
          if (dt > dtMax) dtMax = dt;
        }
        sum.energyInJ = eIn;
        sum.energyOutJ = eOut;
        sum.energyStoredJ = eStored;
        if (r->lastStep.channels && !r->energyLedger.empty()) {
          const auto& last = r->energyLedger.back();
          sum.waterHeatW = last.waterEnthalpyGainW;
          sum.tecElectricalW = last.tecElectricalW;
          sum.waterOutletK = r->lastStep.channels->mixedExitTemperature;
        }
        sum.steps = static_cast<int>(r->timeS.size()) - 1;  // row 0 = seed
        sum.dtMinS = dtMin;
        sum.dtMaxS = dtMax;
        sum.keyframesKept = static_cast<int>(r->keyframes.size());
        sum.cancelled = done->cancelled;
        // E9/β (D-E9β-9): whole-march pool readouts (present-IFF the march ran dynamic).
        if (!r->poolPressurePa.empty()) {
          sum.hasPool = true;
          sum.poolPressure0Pa = r->poolPressurePa.front();
          sum.poolPressureEndPa = r->poolPressurePa.back();
          sum.poolPeakPressurePa = r->poolPeakPressurePa.value_or(r->poolPressurePa.back());
          sum.poolTsat0K = r->poolTsatK.front();
          sum.poolTsatEndK = r->poolTsatK.back();
          sum.poolLevel0 = r->poolLevelFraction.front();
          sum.poolLevelEnd = r->poolLevelFraction.back();
          sum.poolBoilOffKg = r->poolBoilOffKg.value_or(0.0);
          sum.loopCapacityW = r->loopCapacityW;
          sum.capacityExceededEnterS = r->poolCapacityExceededEnterS;
          sum.capacityExceededDurationS = r->poolCapacityExceededDurationS;
          // F-1: the pool energy books (unconditional on dynamic marches).
          sum.poolEnergyDefectJ = r->poolEnergyDefectJ;
          sum.poolAbsNetJ = r->poolAbsNetJ.value_or(0.0);
        }
        // E9/γ (D-E9γ-7): EXPERIMENTAL readouts (present-IFF the march ran with the γ flag).
        if (!r->gammaFilmAreaFrac.empty()) {
          sum.hasGamma = true;
          sum.gammaFilmOnsetS = r->gammaFilmOnsetS;
          sum.gammaRewetS = r->gammaRewetS;
          sum.gammaPeakFilmAreaFrac = r->gammaPeakFilmAreaFrac.value_or(0.0);
          sum.gammaDefectJ = r->gammaDefectJ.value_or(0.0);
        }
        // [QW-4] the identity echo captured at submit rides the adopted summary.
        sum.runStampText = run.runStampText;
        sum.specEchoText = run.specEchoText;
        run.summary = std::move(sum);
        run.haveSummary = true;

        // ---- land the scrubber on the final marched field (lastStep IS that full result) ----
        const int last = static_cast<int>(r->timeS.size()) - 1;
        st.transient.scrubber.selectedStep = last;
        st.transient.scrubber.shownStep = last;
        st.transient.scrubber.remarchInFlight = false;
        st.transient.scrubber.pendingScrubStep.reset();
        run.scrubbedStep = last;
        // Aliasing shared_ptr — shares ownership with the result, no field copy.
        run.scrubbedResult =
            std::shared_ptr<const cryo::PlateSimResult>(done->result, &done->result->lastStep);
      }
    }
  }

  if (std::optional<cryostudio::SolverThread::ScrubDone> sd = st.solver.takeScrubResult()) {
    // F-3: a scrub response is adopted only for the CURRENT adopted result's generation — a
    // re-march of a previous design (or previous run) must never paint this session's viewport.
    if (cryostudio::ui::transientTokenCurrent(sd->token, run.resultGeneration) && run.result &&
        !run.timeS.empty() && sd->stepIndex == st.transient.scrubber.selectedStep) {
      if (sd->adaptiveResult && sd->adaptiveResult->ok && sd->adaptiveResult->adaptive &&
          run.result->adaptiveRun && run.result->lastStep.adaptive &&
          sd->adaptiveResult->adaptive->meshFingerprint == run.result->lastStep.adaptive->meshFingerprint) {
        run.scrubbedResult = sd->adaptiveResult;
        run.scrubbedStep = static_cast<int>(sd->stepIndex);
        run.error.reset();
      } else if (run.result->lastStep.adaptive) {
        run.error = "Adaptive frame replay is unavailable on the legacy vector scrub path.";
        st.transient.scrubber.remarchInFlight = false;
        st.transient.scrubber.pendingScrubStep.reset();
      } else if (sd->field && !sd->field->empty()) {
        run.scrubbedResult = adaptScrubbedField(*run.result, *sd->field);
        run.scrubbedStep = static_cast<int>(sd->stepIndex);
      } else {
        // Review B-1 (verified with F-3): an EMPTY field is the worker's refusal shape (no
        // retained run / invalid index). Clear the pending indicator so "re-marching…" cannot
        // stick forever on a refused scrub.
        st.transient.scrubber.remarchInFlight = false;
        st.transient.scrubber.pendingScrubStep.reset();
      }
    }
  }

  // Same-frame keyframe resolution: a scrub target already in the ring never round-trips the
  // worker — adapt it here so the viewport updates immediately (the scrubber's contract).
  if (run.result && !run.timeS.empty()) {
    const int sel = st.transient.scrubber.selectedStep;
    if (run.result->lastStep.adaptive && sel != run.scrubbedStep) {
      // Adaptive frames require worker-owned fixed-mesh replay. Never replace a uniform vector.
      // The scrub controller submits missing frames and keeps the last completed display visible.
    } else if (sel != run.scrubbedStep) {
      for (const cryo::plate::TransientKeyframe& kf : run.result->keyframes) {
        if (static_cast<int>(kf.stepIndex) == sel) {
          run.scrubbedResult = adaptScrubbedField(*run.result, kf.T);
          run.scrubbedStep = sel;
          break;
        }
      }
    }
  }
}

// E9/α read-side snapshot, assembled from the shell-retained run state each frame. Progress
// rides the EXISTING progressSnapshot transport (pct + "t = … s" note) while a march runs.
cryostudio::ui::TransientLiveData takeTransientLiveData(ShellState& st) {
  ShellState::TransientRunState& run = st.transientRun;
  cryostudio::ui::TransientLiveData live;
  live.running = run.running;
  if (run.running) {
    cryostudio::SolverThread::ProgressSnapshot p = st.solver.progressSnapshot();
    // F-10 (rides F-3's tokens): the progress slot is SHARED across every worker job — a
    // co-pending steady/cycle solve's publishes (or a steady submit's blanking) must not paint
    // the transient bar. Adopt only snapshots stamped with the in-flight march's token; an
    // unmatched snapshot leaves the bar indeterminate until the march's next per-step publish.
    if (cryostudio::ui::transientTokenCurrent(p.token, run.submittedGeneration)) {
      live.progressPct = p.pct;
      live.progressNote = std::move(p.note);
    }
  }
  live.totalSteps = static_cast<int>(run.timeS.size());
  live.summary = run.haveSummary ? &run.summary : nullptr;
  // [QW-4] the retained previous-run summary (display-only kept-copy).
  live.previousSummary = run.prevSummary.has_value() ? &*run.prevSummary : nullptr;
  live.error = run.error;
  live.warningLines = run.warningLines;
  live.timeS = run.timeS;
  live.series = run.series;
  live.junctionLimitK = run.submittedJunctionLimitK;
  live.keyframeSteps = run.keyframeSteps;
  live.tickSteps = run.tickSteps;
  live.peakStep = run.peakStep;
  live.scrubbedResult = run.scrubbedResult;
  live.scrubbedStep = run.scrubbedStep;
  // E9/β (D-E9β-9): the shared result handle — pool series read per-step from here (a
  // shared_ptr, never a per-frame copy: the N-10 obligation applied to the β seam touch).
  live.result = run.result;
  // [QW-3] stale detection by VALUE against the submit snapshot: a displayed result (or
  // refusal) whose spec/profiles/plate input have since drifted is marked stale on the chart,
  // results, and scrubber (the cycle's asterisk idiom, audit T4-F2). Never marked mid-march —
  // the in-flight run owns the screen.
  if (!run.running && run.haveSubmittedSnapshot &&
      (run.haveSummary || run.error.has_value())) {
    const cryo::app::PlateTransientConfig current = cryostudio::ui::transientConfigFromDraft(
        cryostudio::ui::normalizeSpecDraft(st.transient.spec));
    live.stale =
        st.app.plateInputRevision != run.submittedPlateInputRevision ||
        !cryostudio::ui::transientConfigsEquivalent(current, run.submittedConfig) ||
        !cryostudio::ui::transientProfileStoresEquivalent(st.app.plate.transientProfiles,
                                                          run.submittedProfiles);
  }
  return live;
}

using PlatePage = cryostudio::ui::PlateWorkspacePage;

bool drawPlatePreparation(ShellState& st) {
  bool prepareRequested = false;
  ImGui::SeparatorText("Preparation");
  if(st.app.plate.discretization && st.app.plate.discretization->mode==cryo::DiscretizationMode::Adaptive) {
    const std::string geometryReason = st.app.emptyPlateImportReason();
    ImGui::BeginDisabled(!st.app.plate.mesh || !geometryReason.empty() ||
                         st.app.plate.running || st.solver.busy());
    if(ImGui::Button("Prepare / check Adaptive")) prepareRequested=true;
    ImGui::EndDisabled();
    if ((!geometryReason.empty() || !st.app.plate.mesh) && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s", geometryReason.empty() ? "Import or create a cold plate in Geometry." : geometryReason.c_str());
    ImGui::TextWrapped("Checks geometry and assignments without solving temperatures.");
  } else {
    ImGui::TextWrapped("Geometry preparation is available with the Adaptive mesh method.");
    if (ImGui::Button("Open simulation setup")) st.platelab.workspace.page = PlatePage::Simulation;
  }
  if(st.app.plate.preparationReport) {
    const auto& report=*st.app.plate.preparationReport;
    const bool current=st.app.plate.preparationInputRevision==st.app.plateInputRevision;
    ImGui::TextWrapped(current ? "Preparation report (current inputs)" : "Preparation report (earlier inputs; prepare again)");
    if(report.mesh) {
      ImGui::Text("Leaves: %llu (%llu solid)",static_cast<unsigned long long>(report.mesh->cells),static_cast<unsigned long long>(report.mesh->solidCells));
      if(report.mesh->estimatedDofs) ImGui::Text("Estimated unknowns: %llu",static_cast<unsigned long long>(*report.mesh->estimatedDofs));
      if(report.mesh->minCellSize && report.mesh->maxCellSize) ImGui::Text("Actual cells: %.3g .. %.3g mm",*report.mesh->minCellSize*1000,*report.mesh->maxCellSize*1000);
    }
    ImGui::TextWrapped(report.completion==cryo::app::PlateSolveCompletion::Completed ?
        "Geometry prepared. Thermal resolution and physical applicability have not been assessed." : "Preparation refused; review diagnostics.");
    for(size_t n=0;n<report.diagnostics.size();++n) {
      const auto& diagnostic=report.diagnostics[n]; ImGui::PushID(static_cast<int>(n));
      ImGui::TextWrapped("%s: %s",diagnostic.code.c_str(),diagnostic.message.c_str());
      if(diagnostic.entityId) ImGui::TextWrapped("Entity: %s",diagnostic.entityId->c_str());
      if(diagnostic.patchId) ImGui::TextWrapped("Patch: %s",diagnostic.patchId->c_str());
      ImGui::BeginDisabled(!current || st.app.plate.running);
      for(const auto& action:diagnostic.actions) {
        const char* label="Review assignment in CAD";
        switch(action.kind) {
          case cryo::app::PlateCorrectiveActionKind::ReviewBinding: break;
          case cryo::app::PlateCorrectiveActionKind::RepairGeometry: label="Review geometry in CAD"; break;
          case cryo::app::PlateCorrectiveActionKind::RefineRegion: label="Review global minimum cell size"; break;
          case cryo::app::PlateCorrectiveActionKind::IncreaseCellBudget: label="Review cell budget controls"; break;
          case cryo::app::PlateCorrectiveActionKind::SelectUniform: label="Select Uniform"; break;
          case cryo::app::PlateCorrectiveActionKind::ReviewPhysicalModel: label="Review physics controls"; break;
        }
        if(ImGui::SmallButton(label)) {
          (void)cryostudio::ui::focusPlatePreparationDiagnostic(st.plateViewport,diagnostic,makePlateViewportGeometry(st));
          if(action.kind==cryo::app::PlateCorrectiveActionKind::RefineRegion ||
             action.kind==cryo::app::PlateCorrectiveActionKind::IncreaseCellBudget ||
             action.kind==cryo::app::PlateCorrectiveActionKind::ReviewPhysicalModel) {
              st.platelab.focusResolutionControls = true;
              st.platelab.workspace.page = PlatePage::Simulation;
            } else if (action.kind == cryo::app::PlateCorrectiveActionKind::RepairGeometry ||
                       action.kind == cryo::app::PlateCorrectiveActionKind::ReviewBinding) {
              st.platelab.workspace.compactInspector = false;
            }
          if(action.kind==cryo::app::PlateCorrectiveActionKind::SelectUniform) {
            // E17 1B.5: a document commit (a plate change pushes on its own, "Plate edit"),
            // then the rest of the frame is recorded as every other frame is.
            if(cryostudio::ui::applyPlateDiscretizationMode(st.app.plate,cryo::DiscretizationMode::Uniform)) st.app.markPlateInputChanged();
            (void)commitDocumentEditFlushed(st);
            st.app.beginDocumentEdit();
          }
        }
      }
      ImGui::EndDisabled(); ImGui::PopID();
    }
  }
  return prepareRequested;
}

void refreshPlateInspectorAdvisories(ShellState& st) {
  const auto page = st.platelab.workspace.page;
  if (page == PlatePage::Loads) {
    cryostudio::ui::refreshPlateRegionCells(st.plateViewportCache, makePlateViewportGeometry(st),
                                            makePlateViewportDeps(st));
    st.platelab.previewRegionCells = cryostudio::ui::regionCellsForAdvisory(
        st.plateViewportCache.placement, st.app.plateInputRevision);
  }
  if (page != PlatePage::Channels && page != PlatePage::Port) return;
  // E18 2B.5: the Uniform port check on the same engine-built preview, re-run only when the
  // preview grid, the ports, the wetted mode, channels enabled or the method change. A derived
  // reader: it writes no AppState, marks nothing and never claims the Engine Coordinator.
  {
    const auto& plate = st.app.plate;
    const cryo::DiscretizationMode method =
        plate.discretization ? plate.discretization->mode : cryo::DiscretizationMode::Uniform;
    std::shared_ptr<const cryostudio::ui::PlacementPreview> portPreview;
    if (plate.mesh && cryostudio::ui::uniformPortCheckWanted(plate.channels.enabled,
            plate.wettedMode, method, plate.channels.inlet, plate.channels.outlet)) {
      const auto* built = cryostudio::ui::ensurePlacementPreview(st.plateViewportCache.placement,
          cryostudio::ui::makePlacementPreviewInputs(plate.mesh, plate.mesh.get(),
              plate.voxelSize, plate.sourceBodies, &plate.bodies,
              &plate.meshImport.hiddenBodies, plate.maxTotalCells, plate.maxSolidCells,
              plate.ihsBlock));
      if (built && built == st.plateViewportCache.placement.grid.get())
        portPreview = st.plateViewportCache.placement.grid;
    }
    (void)cryostudio::ui::refreshPortCheck(st.platelab.portCheck, portPreview, plate.mesh.get(),
        plate.channels.inlet, plate.channels.outlet, plate.wettedMode, plate.channels.enabled,
        method);
  }

}

void selectPlateModelTarget(ShellState& st, const cryostudio::ui::PlateModelTarget& target) {
  auto& workspace = st.platelab.workspace;
  workspace.page = target.page;
  workspace.compactInspector = true;
  workspace.showInspector = true;
  if (target.page == PlatePage::Results) {
    if (st.plateViewport.editor.tool != cryostudio::ui::PlacementTool::Orbit)
      cryostudio::ui::selectPlateViewportTool(st.plateViewport, cryostudio::ui::PlacementTool::Orbit);
    st.plateViewport.adaptiveAuthoring = false;
    return;
  }
  workspace.componentSource.reset();
  const auto geometry = makePlateViewportGeometry(st);
  if (target.port)
    cryostudio::ui::selectPlateCadPort(st.plateViewport, geometry, *target.port);
  else
    cryostudio::ui::selectPlateCadObject(st.plateViewport, geometry, target.object, target.body);
  const auto& selected = st.plateViewport.directEdit.selected;
  if (selected && !selected->region) {
    st.platelab.loadmap.selected = {static_cast<int>(selected->index)};
    st.platelab.loadFaceContext = selected->dir;
  }
  if (target.page == PlatePage::Component) {
    workspace.component = target.component;
    workspace.componentSource = st.app.plate.rawImport;
    st.plateViewport.adaptiveAuthoring = true;
  }
}

void drawPlateWorkspaceInspector(ShellState& st, const cryostudio::ui::PlateLabActions& actions,
                                bool& prepareRequested, bool sourcesOnCanvas) {
  auto& ui = st.platelab;
  switch (ui.workspace.page) {
    case PlatePage::Geometry:
      if (sourcesOnCanvas) {
        ImGui::SeparatorText("Geometry");
        ImGui::TextWrapped("Import an STL, generate a plate from dimensions, or choose a design preset on the canvas.");
      } else cryostudio::ui::drawGeometryPanel(st.app, ui, actions, st.persistCamera);
      break;
    case PlatePage::Component:
      cryostudio::ui::drawPlateComponentInspector(st.app, ui);
      break;
    case PlatePage::Selection:
      if (!cryostudio::ui::drawPlateCadInspector(makePlateViewportGeometry(st), st.plateViewport,
              st.plateViewportCache, makePlateViewportDeps(st)))
        ImGui::TextWrapped("Select a load, a source body or a heat region in the model or on the canvas.");
      break;
    case PlatePage::Loads:
      if (ImGui::Button("Transient load…")) st.transient.open = true;
      cryostudio::ui::drawLoadMapEditor(st.app, ui, &st.plateViewport);
      break;
    case PlatePage::Channels:
      cryostudio::ui::drawPlateChannelsPanel(st.app, ui);
      break;
    case PlatePage::Port:
      if (st.plateViewport.selectedPort) {
        const auto port = *st.plateViewport.selectedPort;
        if (cryostudio::ui::drawPlatePortPanel(st.app, ui, port)) {
          cryostudio::ui::selectPlateViewportTool(st.plateViewport, port == cryostudio::ui::PortEnd::Inlet ?
              cryostudio::ui::PlacementTool::Inlet : cryostudio::ui::PlacementTool::Outlet);
          ui.workspace.compactInspector = false;
        }
      } else ImGui::TextWrapped("Select an inlet or outlet in the model or on the canvas.");
      break;
    case PlatePage::Loop:
      cryostudio::ui::drawLoopPanel(st.app, ui, actions);
      break;
    case PlatePage::Simulation:
      cryostudio::ui::drawPlateSimPanel(st.app, ui, st.plateGpuEngine,
                                        st.computeGpuId, st.computeDevices,
                                        st.cpuThreads, st.solver.engineDescription());
      break;
    case PlatePage::Preparation:
      prepareRequested = drawPlatePreparation(st);
      break;
    case PlatePage::Results:
      cryostudio::ui::drawPlateResultsPanel(st.app, ui);
      cryostudio::ui::drawLoopResultsPanel(st.app, ui);
      break;
    case PlatePage::History:
      cryostudio::ui::drawRunHistory(st.app, cryo::app::RunKind::Plate);
      break;
  }
}

void drawPlateLabView(ShellState& st) {
  using namespace cryostudio::ui;
  const float us = uiScale();
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * us, 8.0f * us));
  const bool open = ImGui::Begin(viewDescriptor(cryo::app::AppView::Platelab).windowTitle);
  ImGui::PopStyleVar();
  if (!open) { ImGui::End(); return; }

  auto& ui = st.platelab;
  auto& workspace = ui.workspace;
  auto& vp = st.plateViewport;
  auto& plate = st.app.plate;
  PlateLabActions actions;
  actions.openStlDialog = [&st]() {
    return cryostudio::openFileDialog(st.hwnd, {{"STL mesh (*.stl)", "*.stl"}, {"All files (*.*)", "*.*"}});
  };
  PlateLabFrameCommands commands;
  bool prepareRequested = false;
  actions.runPlateLoop = [&commands]() { requestPlateLoopRun(commands); };

  const float width = ImGui::GetContentRegionAvail().x;
  const auto layout = plateWorkspaceLayout(width, us, workspace);
  const bool treeVisible = layout.modelWidth > 0;
  const bool compact = layout.compact;
  const bool showCanvas = layout.canvasWidth > 0;
  const bool showInspector = layout.inspectorWidth > 0;
  const bool newPlate = !plate.mesh && !plate.rawImport && !plate.expectedMeshName;
  std::optional<PlateModelTarget> target;
  bool toggleCompact = false;

  if (!compact) {
    if (ImGui::Button("Panes")) ImGui::OpenPopup("##plate-panes");
    if (ImGui::BeginPopup("##plate-panes")) {
      if (layout.modelFits) ImGui::MenuItem("Model", nullptr, &workspace.showModel);
      ImGui::MenuItem("Inspector", nullptr, &workspace.showInspector);
      ImGui::EndPopup();
    }
    if (!treeVisible) ImGui::SameLine();
  }
  if (!treeVisible) {
    if (ImGui::Button("Model")) ImGui::OpenPopup("##plate-model");
    ImGui::SetNextWindowSizeConstraints(ImVec2(200.0f * us, 0),
        ImVec2(std::max(200.0f * us, width), std::max(ImGui::GetFrameHeight() * 3.0f,
                                                      ImGui::GetContentRegionAvail().y * 0.9f)));
    if (ImGui::BeginPopup("##plate-model")) {
      target = drawPlateModelTree(plate, ui, vp);
      if (target) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    if (compact) {
      ImGui::SameLine();
      if (ImGui::RadioButton("Canvas", showCanvas)) toggleCompact = !showCanvas;
      ImGui::SameLine();
      if (ImGui::RadioButton("Inspector", showInspector)) toggleCompact = !showInspector;
    }
  }
  // Result identity uses the same run fingerprint as history, so undoing to the solved
  // inputs clears the stale notice. Keep it visible when the inspector fills a small window.
  const auto displayedResult = retainedPlateViewportResult(plate.result, plate.lastCompletedResult);
  // E19: a running plate shows its progress in the run window (drawRunWindowFrame).
  if (!plate.running && plate.result && !plate.result->ok && workspace.page != PlatePage::Results) {
    if (ImGui::SmallButton("Plate run failed — view results")) target.emplace(PlatePage::Results);
  }
  if (displayedResult && displayedResult->ok) {
    const auto facts = makePlateViewportDeps(st).retainedResultFacts(displayedResult);
    const auto note = retainedResultNote(facts);
    if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
  }
  if (treeVisible) {
    if (ImGui::BeginChild("plate-model", ImVec2(layout.modelWidth, 0), ImGuiChildFlags_Borders))
      if (auto choice = drawPlateModelTree(plate, ui, vp)) target = std::move(choice);
    ImGui::EndChild();
    ImGui::SameLine(0, layout.gap);
  }
  const auto previousObject = vp.directEdit.selected;
  const auto previousBody = vp.selectedBodyId;
  const auto previousTool = vp.editor.tool;
  const auto previousPort = vp.selectedPort;
  if (showCanvas) {
    // Stable scrollbar reservation avoids frame-to-frame oscillation of fitted raster/legend size.
    if (ImGui::BeginChild("platelab-center", ImVec2(layout.canvasWidth, 0), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
      if (newPlate && !displayedResult) {
        ImGui::SeparatorText("Start a plate");
        drawPlateGeometrySources(st.app, ui, actions);
        if (ui.geoError) ImGui::TextWrapped("%s", ui.geoError->c_str());
      } else {
        st.png.viewportDrawnThisFrame = true;
        st.png.viewportMin = ImGui::GetWindowDrawList()->GetClipRectMin();
        st.png.viewportMax = ImGui::GetWindowDrawList()->GetClipRectMax();
        st.png.viewportResult = displayedResult;
        drawPlateViewport(displayedResult, makePlateViewportGeometry(st), vp,
                          st.plateViewportCache, makePlateViewportDeps(st), plate.material.k);
      }
    }
    ImGui::EndChild();
    if (showInspector) ImGui::SameLine(0, layout.gap);
  }
  if (showInspector) {
    refreshPlateInspectorAdvisories(st);
    // Give each inspector page its own scroll position. Field and child IDs stay scoped to
    // their model owner as the user moves between unrelated objects and settings.
    ImGui::PushID(static_cast<int>(workspace.page));
    if (workspace.page == PlatePage::Component) ImGui::PushID(static_cast<int>(workspace.component));
    const bool componentPage = workspace.page == PlatePage::Component;
    if (ImGui::BeginChild("plate-inspector", ImVec2(0, 0), ImGuiChildFlags_Borders,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
      drawPlateWorkspaceInspector(st, actions, prepareRequested, newPlate && showCanvas && !displayedResult);
    }
    ImGui::EndChild();
    if (componentPage) ImGui::PopID();
    ImGui::PopID();
  }

  if (target) {
    selectPlateModelTarget(st, *target);
  } else if (vp.selectedPort && vp.selectedPort != previousPort) {
    workspace.componentSource.reset();
    workspace.page = PlatePage::Port;
    workspace.revealSelectionInTree = true;
  } else if (vp.directEdit.selected != previousObject || vp.selectedBodyId != previousBody ||
             vp.editor.tool != previousTool) {
    if (vp.directEdit.selected || vp.selectedBodyId || vp.editor.tool != PlacementTool::Orbit) {
      workspace.componentSource.reset();
      workspace.page = PlatePage::Selection;
      workspace.revealSelectionInTree = true;
      if (vp.directEdit.selected && !vp.directEdit.selected->region) {
        ui.loadmap.selected = {static_cast<int>(vp.directEdit.selected->index)};
        ui.loadFaceContext = vp.directEdit.selected->dir;
      }
    }
  }
  if (toggleCompact) workspace.compactInspector = !workspace.compactInspector;
  if (prepareRequested) {
    if (auto request = st.app.beginPreparePlate())
      st.solver.submitPlatePreparation(std::move(request->input), request->token,
                                       std::to_string(st.app.plateInputRevision));
  }
  if (takePlateLoopRunRequest(commands)) (void)startPlateLoopRun(st);
  if (takeEvaporatorApplyRequest(ui)) ui.evaporatorApplyStatus = st.app.applySecondaryLoopToEvaporator();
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
// documentKeysBlocked is buildUi's runTracked, the value that gates Ctrl+N/O/Z/Y (E19).
void drawWorkshopWindow(ShellState& st, bool documentKeysBlocked) {
  if (ImGui::Begin(
          cryostudio::ui::viewDescriptor(cryo::app::AppView::Workshop).windowTitle)) {
    cryostudio::ui::WorkshopViewDeps deps;
    deps.onRun = [&st]() { (void)startCycleRun(st, /*stay=*/true); };
    deps.nowMs = ImGui::GetTime() * 1000.0;
    deps.solverBusy = st.app.workerStatus() == cryo::app::WorkerStatus::Busy;
    deps.documentKeysBlocked = documentKeysBlocked;
    cryostudio::ui::drawWorkshopView(st.app, st.workshopUi, deps);
  }
  ImGui::End();
}

// Builder view (N6): the shell owns the dockable "Builder" window; the three panes mirror the
// web's fixed grid (builder.css: 216px palette | 1fr canvas | 264px inspector). Pane CONTENT
// is owned by ui/builder/{builder_palette,builder_canvas,inspector}.cpp per their contracts.
// documentKeysBlocked is buildUi's runTracked, the value that gates Ctrl+N/O/Z/Y (E19).
void drawBuilderWindow(ShellState& st, bool documentKeysBlocked) {
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  const bool open = ImGui::Begin(
      cryostudio::ui::viewDescriptor(cryo::app::AppView::Builder).windowTitle);
  ImGui::PopStyleVar();
  if (open) {
    const float uiScale = cryostudio::ui::uiScale();
    const float kPaletteW = 216.0f * uiScale;  // CSS px × UI scale
    const float kInspectorW = 264.0f * cryostudio::ui::uiScale();
    const cryostudio::ui::BuilderPalettePx palettePx =
        cryostudio::ui::builderPalettePx(uiScale);
    const ImU32 panelBg = IM_COL32(0x11, 0x18, 0x23, 0xff);  // --panel (sidebar background)
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, panelBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,
                        ImVec2(palettePx.panePadX, palettePx.panePadY));
    const ImGuiWindowFlags paletteFlags =
        cryostudio::ui::kBuilderPaletteShowsScrollbarOnOverflow
            ? ImGuiWindowFlags_None
            : ImGuiWindowFlags_NoScrollbar;
    const bool paletteOpen =
        ImGui::BeginChild("builder-palette", ImVec2(kPaletteW, 0),
                          ImGuiChildFlags_AlwaysUseWindowPadding, paletteFlags);
    // BeginChild snapshots WindowPadding. Restore the normal style before the palette can open a
    // tooltip, otherwise the popup inherits the pane's wider CSS padding.
    ImGui::PopStyleVar();
    if (paletteOpen) {
      cryostudio::ui::drawBuilderPalette(st.app, st.builder);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine();
    const float canvasW = std::max(1.0f, ImGui::GetContentRegionAvail().x - kInspectorW);
    if (ImGui::BeginChild("builder-canvas", ImVec2(canvasW, 0))) {
      cryostudio::ui::drawBuilderCanvas(st.app, st.builder, documentKeysBlocked);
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

// Reserve the menu, workspace header and status bar before laying out the active workspace.
void buildUi(ShellState& st) {
  // E17 1A.2: the throttled modified marker for the top bar and the title.
  refreshModifiedDisplay(st);
  // E17 1C.6: a PNG export armed by an earlier click becomes the capture frame after its settle
  // frame. No request: no capture frame, no footer, no copy.
  st.png.captureFrame = false;
  if (st.png.requested) {
    if (st.png.settleFrames > 0) --st.png.settleFrames;
    else st.png.captureFrame = true;
  }
  // Defer one frame so losing focus commits active numeric/text drafts before serialization.
  // Replace and close requests (PendingAction) reuse the same deferral: whatever is queued at
  // the start of this frame resolves at its end, so a request made this frame waits one frame.
  const ShellState::SaveRequest completeSaveRequest = st.saveRequest;
  const bool resolveQueuedRequest = st.session.busy() && !st.session.promptOpen();
  if (st.closeRequested) {
    st.closeRequested = false;
    requestDocumentAction(st, cryostudio::PendingAction::Close);
  }
  // E19: while a run is live, or a cancelled one is still stopping, Ctrl+N, Ctrl+O, Ctrl+Z and
  // Ctrl+Y do nothing, nor do Delete and Backspace in the Workshop and the Builder canvas; Ctrl+S
  // still saves.
  const bool runTracked = st.runWindow.blocksDocumentKeys(currentRunKind(st));
  // Ctrl+S saves and Ctrl+Shift+S is Save As (the old check ignored Shift); Ctrl+N and Ctrl+O
  // queue New and Open. None of them act while a request or the prompt is pending.
  if (ImGui::GetIO().KeyCtrl && !st.session.busy()) {
    const bool shift = ImGui::GetIO().KeyShift;
    if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
      ImGui::ClearActiveID();
      st.saveRequest = shift ? ShellState::SaveRequest::SaveAs : ShellState::SaveRequest::Save;
    } else if (!shift && !runTracked && ImGui::IsKeyPressed(ImGuiKey_N, false)) {
      requestDocumentAction(st, cryostudio::PendingAction::New);
    } else if (!shift && !runTracked && ImGui::IsKeyPressed(ImGuiKey_O, false)) {
      requestDocumentAction(st, cryostudio::PendingAction::Open);
    }
  }
  // One document edit per completed widget gesture or drag. The app snapshots the authored
  // inputs of every view (graph, ambient, Workshop routes, plate), sharing immutable CAD storage;
  // render, selection and solver state never enter history. E17 1B.5: the frame opens the
  // document transaction here and commits it at the end of buildUi.
  st.app.beginDocumentEdit();
  st.documentEditOpen = true;
  // One restore for the Edit menu and the shortcuts, undo and redo. Order matters: the flush
  // publishes a pending Workshop line into the present state before the restore (undo within
  // 300 ms of a tube edit), then the commit closes the frame's transaction, and only then does
  // canUndo/canRedo tell the truth (an open transaction holding a revision bump with no change in
  // value makes canUndo true with nothing to undo, ruling 32). Nothing to act on: change nothing.
  auto restoreDocumentHistory = [&](bool redo) {
    flushWorkshopWrites(st);
    (void)st.app.commitDocumentEdit();
    if (!(redo ? st.app.canRedo() : st.app.canUndo())) {
      st.app.beginDocumentEdit();
      return;
    }
    const cryo::app::RestoreReport report = redo ? st.app.redoEdit() : st.app.undoEdit();
    ImGui::ClearActiveID();
    // Disposes the (already flushed) writeback and resets the gesture machine and drafts; the
    // Workshop camera stays, and drawWorkshopView recreates the writeback on its next frame.
    cryostudio::ui::workshopViewUnmounted(st.workshopUi);
    cryostudio::ui::builderEditRestored(st.builder, st.app);  // keeps pan and zoom
    if (report.plateChanged) {
      restorePlateWorkspace(st, false);
      resetTransientForDesignLoad(st);
    }
    // E17 1B.8 (U3): an Apply into the graph changes no plate, so the reset above can miss it;
    // its "Applied ..." lines go after every restore, and nothing else of Plate Lab does.
    cryostudio::ui::clearApplyStatusesAfterRestore(st.platelab);
    // Undo never switches view. When the step was made in another view, say so (display timing
    // only: ImGui::GetTime() never reaches AppState or the history).
    if (report.view != st.app.view) {
      st.chrome.undoNotice = std::string(redo ? "Redid " : "Undid ") + report.label + " in " +
                             cryostudio::ui::viewDescriptor(report.view).tabLabel;
      st.chrome.undoNoticeUntil = ImGui::GetTime() + 4.0;
    } else {
      // The latest restore acted in this view: a notice left by an earlier restore (still inside
      // its 4 s) would describe the wrong step, so it goes ([F] read of 1B.5, review note 1).
      st.chrome.undoNotice.clear();
    }
    st.app.beginDocumentEdit();
  };
  // Today's guard in every view: idle session, no focused text field (it keeps its own Ctrl+Z),
  // no active item and no left button held (Ctrl+Z mid-drag is ignored).
  const bool documentHistoryKeys = !st.session.busy() && !runTracked &&
      !ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive() &&
      !ImGui::IsMouseDown(ImGuiMouseButton_Left);
  if (documentHistoryKeys && ImGui::GetIO().KeyCtrl) {
    if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
      restoreDocumentHistory(ImGui::GetIO().KeyShift);
    } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) restoreDocumentHistory(true);
  }
  std::optional<cryostudio::ui::WorkspaceRunRequest> pendingRun;
  const cryostudio::ui::ChromeActions actions = makeChromeActions(st, pendingRun);

  // --- MainMenuBar: File, Edit, Simulate, View, Help (E17 1A.2 owns this order). ---
  if (ImGui::BeginMainMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      const bool idle = !st.session.busy();
      if (ImGui::MenuItem("New", "Ctrl+N", false, idle) && actions.onNewDesign) actions.onNewDesign();
      if (ImGui::MenuItem("Open...", "Ctrl+O", false, idle) && actions.onLoadDesign)
        actions.onLoadDesign();
      if (ImGui::BeginMenu("Open Recent", idle && !st.recentFiles.paths().empty())) {
        int index = 0;
        // Act after the loop: a stale entry is dropped from the list being iterated.
        std::optional<std::string> chosen;
        for (const auto& path : st.recentFiles.paths()) {
          ImGui::PushID(index++);
          // Render the path verbatim, including any hashes reserved by ImGui label syntax.
          const ImVec2 textPosition = ImGui::GetCursorScreenPos();
          const ImVec2 textSize = ImGui::CalcTextSize(path.c_str());
          if (ImGui::Selectable("##recentPath", false, ImGuiSelectableFlags_SpanAvailWidth,
                                 textSize) && actions.onOpenRecent && !chosen) {
            chosen = path;
          }
          if (ImGui::IsItemVisible()) {
            ImGui::GetWindowDrawList()->AddText(textPosition, ImGui::GetColorU32(ImGuiCol_Text),
                                                path.c_str());
          }
          ImGui::PopID();
        }
        ImGui::EndMenu();
        if (chosen) actions.onOpenRecent(*chosen);
      }
      if (ImGui::BeginMenu("Examples", idle && !cryo::app::demos().empty())) {
        for (const auto& demo : cryo::app::demos()) {
          if (ImGui::MenuItem(demo.name.c_str())) actions.onLoadDemo(demo.id);
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", demo.description.c_str());
        }
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Save", "Ctrl+S", false, idle) && actions.onSaveDesign) actions.onSaveDesign();
      if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S", false, idle) && actions.onSaveDesignAs)
        actions.onSaveDesignAs();
      // E17 1A.9: the crash recovery option, an app setting beside the save items. The menu
      // action is cryostudio::switchWindowCrashRecovery (document_session.cpp, tested there).
      if (ImGui::MenuItem("Autosave for crash recovery", nullptr, st.crashRecovery,
                          !st.stateDirectory.empty())) {
        st.crashRecovery = !st.crashRecovery;
        const cryostudio::CrashRecoverySwitch result = cryostudio::switchWindowCrashRecovery(
            st.autosave, st.stateDirectory, st.crashRecovery, ImGui::GetTime());
        // No "recovery:" in these lines: the window test reads that marker as the startup scan.
        // The line says so when the session could not follow the setting (the banner has why).
        std::printf("crash recovery is now %s%s\n", st.crashRecovery ? "on" : "off",
                    result.switched ? "" : " (this session could not switch)");
        if (!result.banner.empty()) {
          std::fprintf(stderr, "crash recovery switch: %s\n", result.banner.c_str());
          showFileError(st, result.banner);
        }
      }
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("On: a copy of a modified design is written to Cryo Studio's state "
                          "folder about once a minute and offered after a crash.\nOff: nothing of "
                          "the open design is written there, and unsaved work is lost in a crash.");
      }
      ImGui::Separator();
      // E17 1C.5: File > Export. The model decides the items, labels, enable rules and tooltips;
      // a click runs its handler inline, as Save As does. Entries are computed only while the
      // submenu is open. A disabled item's reason shows on hover (the flag lets a disabled item
      // be hovered).
      if (ImGui::BeginMenu("Export", idle)) {
        for (const cryostudio::ui::ExportMenuEntry& entry :
             cryostudio::ui::exportMenuEntries(st.app, exportTransientFacts(st))) {
          if (entry.separatorBefore) ImGui::Separator();
          if (ImGui::MenuItem(entry.label.c_str(), nullptr, false, entry.enabled))
            runExportItem(st, entry.item);
          if (!entry.enabled && !entry.tooltip.empty() &&
              ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", entry.tooltip.c_str());
        }
        // E17 1C.6: the PNG group, last. A click arms the capture (requestPngCapture).
        for (const cryostudio::ui::ExportMenuEntry& entry :
             cryostudio::ui::exportImageEntries(st.app, exportImageFacts(st))) {
          if (entry.separatorBefore) ImGui::Separator();
          if (ImGui::MenuItem(entry.label.c_str(), nullptr, false, entry.enabled))
            requestPngCapture(st, entry.item);
          if (!entry.enabled && !entry.tooltip.empty() &&
              ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", entry.tooltip.c_str());
        }
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Exit", nullptr, false, idle))
        requestDocumentAction(st, cryostudio::PendingAction::Close);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")) {
      // E17 1B.5: the labelled Undo and Redo, in every view. A menu item acts on mouse release,
      // so in the frame where it can act (no button held, no text field) close the open
      // transaction first: canUndo() is only exact when none is open (ruling 32). No "no active
      // item" term here: a PressedOnRelease menu item is the active item in its release frame.
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::GetIO().WantTextInput) {
        (void)commitDocumentEditFlushed(st);
        st.app.beginDocumentEdit();
      }
      const bool idle = !st.session.busy();
      const bool canUndo = idle && st.app.canUndo();
      const bool canRedo = idle && st.app.canRedo();
      // The fixed "###" ids keep a click alive when the label changes between press and release.
      const std::string undoItem = (canUndo ? "Undo " + st.app.undoLabel() : std::string("Undo")) + "###editUndo";
      const std::string redoItem = (canRedo ? "Redo " + st.app.redoLabel() : std::string("Redo")) + "###editRedo";
      if (ImGui::MenuItem(undoItem.c_str(), "Ctrl+Z", false, canUndo)) restoreDocumentHistory(false);
      if (ImGui::MenuItem(redoItem.c_str(), "Ctrl+Y", false, canRedo)) restoreDocumentHistory(true);
      ImGui::EndMenu();
    }
    // [QW-1] v0.7.1: the transient window gets its own menu home — it is a simulation mode,
    // not a display preference (the audit's discoverability finding: the old View-menu item
    // "Transient march (E9α)" sat beside the UI-scale toggle under an internal epic tag).
    if (ImGui::BeginMenu("Simulate")) {
      const bool canRunCycle = !actions.documentBusy && !actions.solverBusy &&
                               st.app.workerStatus() == cryo::app::WorkerStatus::Ready;
      if (ImGui::MenuItem("Run cycle", nullptr, false, canRunCycle)) actions.onRunCycle();
      ImGui::Separator();
      ImGui::MenuItem("Transient load\xE2\x80\xA6", nullptr, &st.transient.open);
      // E18 2E.6: the last of the fixed menu edits (1A.2, 1B.5, 1C.5, 1C.6, 1D.2, then 2E.6).
      ImGui::MenuItem("Sweep\xE2\x80\xA6", nullptr, &st.sweepWindow.open);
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
      // E17 1D.2: guides and issue forms from the table, then About / Credits.
      for (const cryostudio::ui::HelpLink& link : cryostudio::ui::helpLinks()) {
        if (ImGui::MenuItem(link.label)) openHelpLink(st, link);
      }
      ImGui::Separator();
      ImGui::MenuItem("About / Credits", nullptr, &st.showCredits);
      ImGui::EndMenu();
    }
    // E17 1C.6: the Window image starts below this bar.
    st.png.menuBarBottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
    ImGui::EndMainMenuBar();
  }
  // E17 1C.6: the views below record the plate viewport afresh each frame (the menu above read
  // the last frame's).
  st.png.viewportDrawnThisFrame = false;
  st.png.viewportResult.reset();

  cryostudio::ui::drawTopBar(st.app, actions);
  // E19 (ruling 42b): "Cancelling…" in the engine segment until a cancelled run has stopped.
  cryostudio::ui::drawStatusBar(st.app, st.chrome, st.runWindow.engineStatusOverride());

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
        case cryostudio::WindowViewAction::UnmountPlateLab: {
          const auto workspace = st.platelab.workspace;
          cryostudio::ui::plateLabViewUnmounted(st.platelab);
          st.platelab.workspace = workspace;
          st.plateViewport.pointerNavigation = {};
          cryostudio::ui::cancelViewportEditDrag(st.plateViewport.directEdit);
          cryostudio::ui::endRulerDrag(st.plateViewport.ruler, true);
          st.plateViewport.editor.dragStart.reset();
          st.plateViewport.contextRevision.reset();
          break;
        }
        case cryostudio::WindowViewAction::ResetPlateCamera:
          cryostudio::ui::resetPlateViewportCamera(st.plateViewport);
          break;
        case cryostudio::WindowViewAction::RefreshPlateViewport:
          st.plateViewportCache.lastRenderKey.reset();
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
    case cryo::app::AppView::Builder:  drawBuilderWindow(st, runTracked); break;
    case cryo::app::AppView::Workshop: drawWorkshopWindow(st, runTracked); break;
    case cryo::app::AppView::Results:  drawResultsWindow(st); break;
  }

  // E9/α transient march window — native-only and owned by the Plate Lab dockspace. Its
  // logical-open state is session-global, but the window is not submitted while another
  // workspace is active: Dear ImGui would otherwise detach its unresolved Plate Lab DockId and
  // surface it as a floating window over that workspace (issue #63).
  // The controller seam + live-data snapshot are shell-assembled from Lane C's REAL mailboxes
  // (integration): drain runs EVERY frame (results return once, even with the window closed);
  // the scrubbed-field viewport draws through its DEDICATED transientFieldTex (seam 2d).
  drainTransientMailboxes(st);
  const cryostudio::TransientWindowFramePlan transientFrame =
      cryostudio::planTransientWindowFrame(view, st.transient.open,
                                           st.transientRun.windowWasOpen);
  if (transientFrame.draw) {
    if (transientFrame.seedDraft) {
      // Window just opened: seed the editable draft from the persisted design config (D-E9-7).
      if (st.app.plate.transient.has_value()) {
        cryostudio::ui::seedDraftFromConfig(st.transient.spec, *st.app.plate.transient);
      }
      // [QW-7] pre-seed the junction limit from solve-for's Max junction temperature (audit
      // T1-F5: timeToLimit was invisible-by-default). Only fires when the draft holds no limit;
      // the seeded value is visible + editable before any Run persists it.
      (void)cryostudio::ui::seedJunctionLimitFromSolveFor(
          st.transient.spec, st.app.plate.solveFor.enabled, st.app.plate.solveFor.maxJunctionTemp);
      captureTransientDraftSeed(st);  // E17 1A.2: seeding is not an edit
    }
    cryostudio::ui::TransientController controller = makeTransientController(st);
    cryostudio::ui::TransientLiveData live = takeTransientLiveData(st);
    auto transientGeometry=makePlateViewportGeometry(st);
    transientGeometry.selectedComponent.reset();
    transientGeometry.preparedGeometry.reset();transientGeometry.preparationRevision.reset();
    transientGeometry.resultInputRevision=st.transientRun.submittedPlateInputRevision;
    transientGeometry.runSequence=st.transientRun.resultGeneration;
    if(st.transientRun.scrubbedStep>=0) transientGeometry.frame=static_cast<uint64_t>(st.transientRun.scrubbedStep);
    transientGeometry.station.reset();
    cryostudio::ui::drawTransientWindow(st.app, st.transient, controller, live,
                                        transientGeometry, st.transientViewportCache,
                                        makeTransientViewportDeps(st), st.app.plate.material.k);
  }
  st.transientRun.windowWasOpen = transientFrame.windowWasOpenAfterFrame;

  // E18 2E.6: the Sweep window (Simulate > Sweep…), view-independent like About / Credits.
  if (st.sweepWindow.open) {
    cryostudio::ui::SweepWindowActions sweepActions;
    sweepActions.run = [&st](const cryostudio::SweepPlan& plan) { runSweepFromWindow(st, plan); };
    sweepActions.cancel = [&st]() { cancelSweepRun(st); };
    sweepActions.exportCsv = [&st]() { exportSweepCsvFromWindow(st); };
    cryostudio::ui::drawSweepWindow(st.app, st.asyncController.sweep(), st.sweepWindow,
                                    sweepActions);
  }

  // About / Credits — the embedded third-party manifest (opened from Help > About). License
  // information for bundled components. View-independent
  // (a floating modal-less window), so drawn after the per-view windows.
  if (st.showCredits) {
    const float us = cryostudio::ui::uiScale();
    ImGui::SetNextWindowSize(ImVec2(560.0f * us, 420.0f * us), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("About / Credits", &st.showCredits)) {
      // E17 1D.2: first line; the issue forms ask for it (ImGui text is not selectable, so a button).
      ImGui::TextUnformatted(st.releaseLine.c_str());
      ImGui::SameLine();
      if (ImGui::Button("Copy release line")) ImGui::SetClipboardText(st.releaseLine.c_str());
      ImGui::TextUnformatted("Cryo Studio — a Thermetery engineering simulator.");
      ImGui::TextUnformatted("Bundled third-party components:");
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
  // E17 1D.2: the address no opener could open, selectable, with a Copy link button.
  if (!st.helpFallback.empty()) {
    const float us = cryostudio::ui::uiScale();
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(520.0f * us, 0.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Open link", &open, ImGuiWindowFlags_NoCollapse)) {
      ImGui::TextWrapped("Cryo Studio could not open this address. Copy it into a browser.");
      std::string address = st.helpFallback;  // InputText wants a writable buffer; ReadOnly never writes
      ImGui::SetNextItemWidth(-1.0f);
      ImGui::InputText("##helpAddress", address.data(), address.size() + 1, ImGuiInputTextFlags_ReadOnly);
      if (ImGui::Button("Copy link")) ImGui::SetClipboardText(st.helpFallback.c_str());
    }
    ImGui::End();
    if (!open) st.helpFallback.clear();
  }
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsAnyItemActive()) {
    (void)commitDocumentEditFlushed(st);
    st.documentEditOpen = false;
  }
  if (pendingRun && !st.session.busy() && !st.solver.busy() &&
      st.app.workerStatus() == cryo::app::WorkerStatus::Ready) {
    if (pendingRun->kind == cryo::app::EngineJobKind::Plate) {
      (void)startPlateRun(st);
    } else {
      (void)startCycleRun(st, pendingRun->keepWorkspaceOnCycleCompletion());
    }
  }
  // E17 1A.4: after the commit, before this frame's save or replace acts.
  autosaveTick(st);
  const bool settled = !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left);
  if (completeSaveRequest != ShellState::SaveRequest::None && settled) {
    st.saveRequest = ShellState::SaveRequest::None;
    const std::function<void()>& save = completeSaveRequest == ShellState::SaveRequest::SaveAs
                                            ? actions.onSaveDesignAs
                                            : actions.onSaveDesign;
    if (save && !st.session.busy()) save();
  }
  // E17 1A.2: act on the request queued before this frame (clean: run it; modified: open the
  // prompt), then draw the prompt while it is open.
  if (resolveQueuedRequest && settled) resolveDocumentRequest(st);
  // E19: the run window, before the prompts: it hides while one of them is up.
  drawRunWindowFrame(st);
  drawRecoveryPrompt(st);  // E17 1A.4: only while no request or prompt is pending
  drawSavePrompt(st);
  // E17 1C.6: last, so every area is laid out and the footer is drawn above everything.
  st.png.viewportShown = st.png.viewportDrawnThisFrame;
  preparePngCaptureFrame(st);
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
  app.cpuThreads = opts.cpuThreads;
  // E19 no-cap: this machine's per-run host memory budget (CRYO_HOST_MEMORY_BYTES overrides it).
  app.app.hostMemoryBudget = cryo::app::hostRunBudgetFromEnvironment();
  const std::filesystem::path stateDirectory =
      cryostudio::resolveStateDirectory(opts.stateDir, opts.frameLimited);
  app.recentFiles.load(stateDirectory);
  app.computeGpuId = opts.plateDevice.empty() ? cryostudio::loadComputeDeviceId(stateDirectory)
                                              : opts.plateDevice;
  std::string lastGpuSelection = app.computeGpuId;
  // E17 1A.4: autosave and recovery live under the same state folder; an empty one (--frames
  // without --state-dir) turns both off. A folder or lock that cannot be made turns them off for
  // this session with one banner, and never stops the app from starting. The scan holds each
  // candidate's lock until Recover, Discard or Later. E17 1A.9: crash-recovery.txt says whether
  // this session writes; with it off nothing is created, and what crashed sessions left in an
  // existing folder is still offered.
  {
    app.stateDirectory = stateDirectory;
    app.crashRecovery = cryostudio::loadCrashRecoverySetting(stateDirectory);
    // Not "recovery:": the window test reads that marker as the scan's line.
    std::printf("crash recovery is %s\n", stateDirectory.empty() ? "off (no state folder)"
                                           : app.crashRecovery    ? "on"
                                                                  : "off");
    std::string autosaveError;
    if (!app.autosave.start(stateDirectory, ImGui::GetTime(), autosaveError, app.crashRecovery)) {
      std::fprintf(stderr, "autosave: off for this session: %s\n", autosaveError.c_str());
      showFileError(app, "Autosave and recovery are off for this session: " + autosaveError);
    } else if (!app.autosave.directory().empty()) {
      const std::size_t candidates = app.autosave.scan();
      std::printf("recovery: %zu candidate%s\n", candidates, candidates == 1 ? "" : "s");
    }
  }
  // E17 1A.2: the shell's lifecycle hooks go first in each list; later specs append theirs.
  registerShellDocumentHooks(app);
  // E18 2E.3: run history follows every replace and save; a replace cancels a running sweep
  // first, so none of its points lands in the next design's history.
  {
    std::random_device entropy;
    app.runHistory.setIdPrefix(cryostudio::runRecordIdPrefix(utcNowText(), entropy()));
  }
  cryostudio::registerRunHistoryHooks(app.session, app.runHistory, [&app]() {
    const std::optional<cryo::app::EngineJobToken> token =
        app.asyncController.cancelSweep(app.app);
    if (token.has_value()) (void)app.solver.requestPlateCancel(*token);
  });
  // E18 2E.4: Plate Lab's results card and the Results view draw the history through this
  // binding, for the window's life (their signatures do not carry the shell state).
  cryostudio::ui::RunHistoryPanelContext runHistoryPanel{app.runHistory, app.runFingerprints,
                                                         app.plateHistoryPanel,
                                                         app.cycleHistoryPanel};
  const cryostudio::ui::RunHistoryPanelBinding runHistoryPanelBinding(runHistoryPanel);
  // The interactive shell honors --plate-backend gpu (and the Plate Lab's session toggle):
  // the conduction Vulkan context now owns PER-CONTEXT dispatch (vk/context.hpp) — it loads
  // its entry points privately from the OS loader and never reads or writes the process-global
  // volk tables the GpuWindow render loop uses, so the old workshop_renderer.hpp coexistence
  // constraint ("never create a surfaceless context while the windowed device is alive") no
  // longer applies to the conduction lane. The preference is applied per submit
  // (submitPlateSubmission); requests degrade to the CPU engine with a visible reason when no
  // shaderFloat64 device exists (D-N6).
  if (opts.plateBackend == "gpu") {
    app.plateGpuEngine = true;
    std::fprintf(stderr, "[solver] windowed shell: GPU conduction engine requested "
                         "(per-context dispatch; applies from the first plate solve)\n");
  }
  // Windows display scale (150% ⇒ 1.5): follow it by default (View menu toggles). Applied
  // here, before the first frame — fonts rasterize crisply at the scaled size from frame one.
  {
    float sx = 1.0f, sy = 1.0f;
    glfwGetWindowContentScale(gpu->glfwWindow(), &sx, &sy);
    app.systemScale = sx > 0.0f ? sx : 1.0f;
    applyUiScale(app);
  }
  cryostudio::ui::setPlateViewportCamera(app.plateViewport, opts.camAz, opts.camEl);
  // E9/α windowed staging: force the transient march window open (launch-smoke gate — its five
  // surfaces' draw code must run under --frames without a human clicking the View menu).
  if (opts.openTransient) app.transient.open = true;
#ifdef _WIN32
  app.hwnd = glfwGetWin32Window(gpu->glfwWindow());
#endif
  app.fieldTex = std::make_unique<cryostudio::FieldTexture>(
      gpu->physicalDevice(), gpu->device(), gpu->queueFamily(), gpu->queue());
  // E9/α (seam 2d): the transient window's scrubbed-field viewport owns its OWN texture so the
  // two field viewports never thrash one image while both are visible. Same lifecycle as fieldTex.
  app.transientFieldTex = std::make_unique<cryostudio::FieldTexture>(
      gpu->physicalDevice(), gpu->device(), gpu->queueFamily(), gpu->queue());
  app.plateSurfaceRenderer = cryostudio::WorkshopRenderer::create(*gpu, app.plateSurfaceError);
  app.transientSurfaceRenderer = cryostudio::WorkshopRenderer::create(*gpu, app.transientSurfaceError);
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
  app.document.activeDocumentPath=staged.activeDocumentPath;
  recordRecentFile(app, staged.activeDocumentPath);
  app.asyncController.stageStartupRun(staged.startupRun);
  // E18 2E.3: startup staging is not a hook path, so the --open design's sidecar is adopted here.
  app.runHistory.adopt(staged.activeDocumentPath);
  for (const std::string& notice : staged.notices) std::printf("%s\n", notice.c_str());
  // E17 1A.2: startup staging is not a hook path. The modified state at launch is whatever the
  // source left (clean for none, --open, --load-demo and --demo-run; modified for --open --mesh,
  // --plate-demo with a mesh and --import-stl), and the untouched transient draft is its own seed.
  captureTransientDraftSeed(app);

  // --view3d <layers>: review staging — the viewport opens in 3D with the z-cutoff pre-set (the
  // on-arrival reupload renders through it once the staged solve lands).
  cryostudio::ui::stagePlateViewport3d(app.plateViewport, opts.view3d);

  // ---- main loop ---------------------------------------------------------------------------
  int rendered = 0;
  bool simulatedClose = false;
  while (true) {
    // E17 1A.2: leave only once Close has run through the document session (clean, saved, or
    // Don't Save). A window close request (X, Alt+F4, the taskbar) is withdrawn and queued as
    // PendingAction::Close instead; a second one while the prompt is open is ignored.
    if (app.closeApproved) break;
    if (opts.frameLimited && rendered >= opts.frames) break;
    if (opts.simulateCloseAt.has_value() && !simulatedClose && rendered >= *opts.simulateCloseAt) {
      simulatedClose = true;
      gpu->requestClose();  // hidden --simulate-close-at: the X click, under --frames
    }
    if (gpu->shouldClose()) {
      gpu->cancelClose();
      app.closeRequested = true;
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
      if (app.closeRequested) resolveCloseWhileMinimized(app, gpu->glfwWindow());
      if (app.closeApproved) continue;  // the loop head leaves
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
    pollCoolantPreview(app);  // E18 2F.5: display only, after the run completions
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // E17 1C.6: the window facts the PNG items read.
    app.png.swapchainTransferSrc = gpu->swapchainTransferSrc();
    app.png.captureSupported = gpu->canCapture();
    app.png.framebufferVisible = fbW > 0 && fbH > 0;
    buildUi(app);
    if (app.computeGpuId != lastGpuSelection) {
      lastGpuSelection = app.computeGpuId;
      std::string error;
      if (!cryostudio::saveComputeDeviceId(stateDirectory, lastGpuSelection, error))
        showFileError(app, "Could not remember the compute GPU for the next session: " + error);
    }
    // E17 1A.2: '<file>*', 'Untitled*' (and 1A.4's '<file> (recovered)*'), then ' - Cryo Studio'.
    // setTitle reaches GLFW only when the text changes.
    gpu->setTitle(cryostudio::formatWindowTitle(app.document.activeDocumentPath,
                                                app.modifiedDisplay, app.recoveredFrom));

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

    // E17 1C.6: only the capture frame of a user's PNG export passes a FrameCapture.
    cryostudio::FrameCapture capture;
    const bool capturing = app.png.captureFrame && app.png.requested.has_value();
    const cryostudio::FrameRenderResult frame =
        cryostudio::renderAndPresentFrame(*gpu, drawData, capturing ? &capture : nullptr);
    if (frame.outcome == cryostudio::FrameOutcome::Fatal) {
      std::fprintf(stderr, "fatal: %s\n", frame.error.c_str());
      return 1;
    }
    if (capturing) {
      finishPngCapture(app, capture, drawData->DisplayPos, drawData->FramebufferScale);
    }
    if (cryostudio::countsAsPresented(frame.outcome)) ++rendered;
  }

  // E17 1A.4: a clean exit (Close ran, or --frames ended) deletes this session's autosave, meta
  // and lock in that order, and leaves every candidate's files for a later launch. The fatal
  // returns above skip this, so their autosave stays recoverable.
  app.autosave.finish();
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
