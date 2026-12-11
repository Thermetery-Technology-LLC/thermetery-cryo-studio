// ============================================================================================
// plate_lab_view_model.hpp - pure, instance-owned state for the native Plate Lab view.
//
// React destroys PlateLabView and all of its component-local state whenever another tab is
// selected. Native rendering is immediate-mode, so that lifetime is represented explicitly.
// Design state remains in AppState, while viewport preferences remain in PlateViewportState.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"
#include "cryo/plate_loop.hpp"                // E18 2F.3: cryo::SinkSpec (the chiller sink stash)
#include "ui/platelab/coolant_fluid_editor_model.hpp"  // E18 2F.4: CustomFluidDraft
#include "ui/platelab/loop_panel_model.hpp"   // E18 2F.3: LoopCardMessage
#include "ui/platelab/plate_panel_model.hpp"
#include "ui/platelab/port_placement_model.hpp"  // E18 2B.5: PortCheckCache
#include "ui/platelab/results_panel_model.hpp"

namespace cryostudio::ui {

/// React destroys conditional NumberField subtrees independently. Keep those lifetimes separate
/// in the immediate-mode adapter so a hidden field cannot retain an editing buffer and later bind
/// it to a different semantic owner (notably an index-reused load-map source).
enum class PlateDraftDomain : std::uint8_t {
  Controls,
  LoadMapPreset,
  LoadMapSources,
  /// E13/P2 (D-E13-18): the 3-D source-body list — its own domain + generation PushID so an
  /// index-reused body row never inherits a stale draft (the IHS block's domain-less placement is
  /// deliberately NOT copied).
  LoadMapBodies,
  /// E13/P2 (D-E13-17): the Loop card (branch/station counts, inlet, per-station scales).
  Loop,
  Count,
};

struct PlateFieldDraft {
  std::array<char, 64> buf{};
  bool editing{false};
  PlateDraftDomain domain{PlateDraftDomain::Controls};
  std::uint64_t generation{0};
  std::uint64_t lastSeenPass{0};
};

/// ImGui-only buffers for one mounted PlateLabView instance. IDs are stored as their underlying
/// integer so this pure model does not depend on ImGui headers.
struct PlateLabAdapterState {
  std::unordered_map<std::uint32_t, PlateFieldDraft> numberFields;
  std::array<std::uint64_t, static_cast<std::size_t>(PlateDraftDomain::Count)>
      draftGenerations{};
  std::optional<PlateDraftDomain> activeDraftDomain;
  std::uint64_t activeDraftPass{0};
  std::uint64_t nextDraftPass{1};
};

/// E5β stack-calculator UI state (stateless convenience, D-E5-2): ONE calculator instance,
/// opened per source row; inputs are component-local and NOT persisted (recorded decision) —
/// they survive row switches, and any structural change closes the panel (web parity:
/// LoadMapEditor.tsx initialStackCalcState). The IHS defaults are cryo::plate::defaultIhs()
/// (3 mm Cu @ 390) spelled as literals so this header stays cryo_plate-include-free (the
/// plate_lab_view_model test links cryo_app only); plate_panel_model_test cross-pins them
/// against the gated defaultIhs().
struct ContactStackCalcState {
  std::optional<int> openFor;
  /// E8β (D-E8-3): meshed mode — the IHS layer writes ihsBlock.thicknessMm, the TIMs write the
  /// per-source split tim1R/tim2R. Off ⇒ the lumped mode (composes one R″, arbitrary stacks).
  bool meshed{false};
  std::string tim1Id{"arctic-mx4"};
  double tim1BltMm{0.05};
  bool ihsOn{false};
  double ihsThicknessMm{3};
  double ihsKWmK{390};
  bool tim2On{false};
  std::string tim2Id{"arctic-mx4"};
  double tim2BltMm{0.05};
};

/// Native-only mouse-wheel zoom for the heat-load-map 2D canvas (no web twin -- the SVG there has
/// no zoom control). `panPx` is the screen-px origin offset a zoom leaves behind so the mm point
/// under the cursor stays put; both fields default to identity (1x, no pan), which collapses the
/// canvas transform back to the pre-zoom plain mm->px mapping (loadmap_editor.cpp toScreen).
struct PlateLabCanvasZoom {
  double zoom{1.0};
  double panPxX{0.0};
  double panPxY{0.0};
};

enum class PlateWorkspacePage {
  Geometry, Component, Loads, Selection, Channels, Port, Loop, Simulation, Preparation, Results, History
};

// Navigation and compact-pane choices are session UI, outside the design and its undo history.
struct PlateWorkspaceState {
  PlateWorkspacePage page{PlateWorkspacePage::Geometry};
  bool compactInspector{false};
  bool showModel{true};
  bool showInspector{true};
  bool revealSelectionInTree{false};
  std::size_t component{0};
  std::weak_ptr<const cryo::TriangleMesh> componentSource;
};

struct PlateWorkspaceLayout {
  bool modelFits;
  bool compact;
  float modelWidth;
  float canvasWidth;
  float inspectorWidth;
  float gap;
};

PlateWorkspaceLayout plateWorkspaceLayout(float width, float scale, const PlateWorkspaceState& state);

/// Component-local Plate Lab state. AppState inputs/results and PlateViewportState preferences
/// deliberately live elsewhere and therefore cannot be reset by the unmount transition.
struct PlateLabUiState {
  PlateWorkspaceState workspace;
  bool focusResolutionControls{false};
  MeshUnit stlUnit{MeshUnit::Mm};
  /// Geometry-panel error line (STL import / sample failures).
  std::optional<std::string> geoError;
  cryo::app::LoadMapUiState loadmap;
  int loadFaceContext{4}; // legacy -Z, display-only selected plate face
  /// Heat-load-map canvas zoom/pan (unmount resets with the struct, like the rest of this state).
  PlateLabCanvasZoom loadmapZoom;
  /// E5β stack calculator (per-row open flag + stack inputs; unmount resets with the struct).
  ContactStackCalcState stackCalc;
  /// Results-panel "Apply duty + delta-P to loop" inline status. nullopt until first pressed.
  std::optional<cryo::app::AppState::ApplyResult> applyStatus;
  /// E13/P2: the Loop results section's "Apply loop duty + ΔP to loop" inline status (native-only).
  std::optional<cryo::app::AppState::ApplyResult> loopApplyStatus;
  /// Display-only, weak-owner cache for the expensive junction-grid projection.
  PlateResultsPresentationCache resultsPresentation;
  /// Display-only, weak-owner cache for imported-body triangle/bounds rows.
  PlateBodyPresentationCache bodyPresentation;
  /// Reuses the voxel-size offer and tagged-component bounds across unchanged frames.
  VoxelAdvisorPresentationCache voxelAdvisorPresentation;
  /// E14 (D-E14-24): the plateInputRevision at which the user dismissed the voxel-size offer.
  /// "Dismiss for this edit" — the next edit to any plate input advances the revision and the
  /// offer returns. Component-local like the rest of this struct (unmount clears it).
  std::optional<std::uint64_t> voxelAdvisorDismissedRevision;
  /// E14/M6: per body, the cells the viewport's engine-built preview gives each heat region of a
  /// tagged component (region_editor_model previewRegionCellCounts), for the CURRENT
  /// plateInputRevision only. nullopt keeps the region advisory bbox-only.
  std::optional<std::vector<std::vector<std::int64_t>>> previewRegionCells;
  /// E18 2B.5: the Uniform port check, cached on the preview grid, the ports, the wetted mode,
  /// channels enabled and the method (never plateInputRevision). The shell refreshes it each frame
  /// (window_app.cpp); the Channels card reads it through currentPortCheck. UI state only: never
  /// persisted, never part of an undo step.
  PortCheckCache portCheck;
  /// E18 2B.5: why the last typed port value was refused (withPortField), shown under the port
  /// fields until the ports change by any route (dropStalePortFieldRejection: an accepted field,
  /// Auto-propose, Clear, undo/redo, a viewport pick, a design or preset load). nullopt when
  /// nothing was refused.
  std::optional<PortFieldRejection> portFieldRejection;
  /// E18 2F.3 (spec 2F, "Data model and validation"): the sink the chiller-loop toggle moved off
  /// plate.loop when it was turned off; turning it back on restores it. Non-persisted UI state:
  /// never in plate.loop, an undo snapshot or serializeDesign(). 2F.5 resets it on every
  /// document replace (afterDocumentReplaced).
  std::optional<cryo::SinkSpec> chillerSinkStash;
  /// E18 2F.3: the Loop card's last refusal or disable notice (loop_panel_model's
  /// recordLoopCommit / visibleLoopCardMessage), shown only while its plateInputRevision stands.
  std::optional<LoopCardMessage> loopCardMessage;
  /// E18 2F.4 (spec 2F, "Custom editor and property preview"): the Loop card's custom-fluid
  /// editor draft. Present IFF the editor is open; default nullopt (closed). Non-persisted UI
  /// state: plate.loop.fluid is written only by commitCustomFluid, once the draft is complete
  /// and its verdict passes. 2F.5 resets it on every document replace (afterDocumentReplaced).
  std::optional<CustomFluidDraft> customFluidDraft;
  /// E18 2F.5 (spec 2F, "Custom editor and property preview"): the Fluid section's property
  /// preview: the request it waits for or shows, the worker ticket that answers it and the
  /// preview itself (loop_panel_model's CoolantPreviewState). Display only; never persisted,
  /// never part of an undo step. Reset on every document replace (resetLoopUiOnDocumentReplace).
  CoolantPreviewState coolantPreview;
  /// E18 2F.6 (spec 2F, "Failure handling and web"): the Loop results' "Apply return T and ṁ·cp
  /// to Evaporator part" inline status (presentEvaporatorApplyStatus). nullopt until pressed.
  /// Reset on every document replace (resetLoopUiOnDocumentReplace): a status about design A's
  /// Evaporator never shows under design B.
  std::optional<cryo::app::AppState::ApplyResult> evaporatorApplyStatus;
  /// E18 2F.6: the Evaporator Apply press of this frame. The renderer only requests it
  /// (requestEvaporatorApply); the shell drains it (takeEvaporatorApplyRequest) after every
  /// column has submitted its fields, calls applySecondaryLoopToEvaporator inside the frame's
  /// document transaction and stores the status above. Never persisted.
  bool evaporatorApplyRequested{false};
  PlateLabAdapterState adapter;
};

PlateFieldDraft& plateFieldDraft(PlateLabUiState& state, std::uint32_t fieldId);

/// Begin/end one conditional component domain. Every submitted field is marked seen; end removes
/// drafts for fields omitted by the current branch, mirroring React child unmount.
void beginPlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain);
void endPlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain);

/// Structural replacement changes semantic ownership even when an ImGui/index id is reused.
/// Advancing the generation both discards adapter buffers and gives callers a fresh PushID seed.
void invalidatePlateDraftDomain(PlateLabUiState& state, PlateDraftDomain domain);
std::uint64_t plateDraftGeneration(const PlateLabUiState& state, PlateDraftDomain domain);

enum class LoadMapStructuralKind : std::uint8_t { Replace, Duplicate, Remove, Add };

struct LoadMapStructuralIntent {
  LoadMapStructuralKind kind{LoadMapStructuralKind::Add};
  std::size_t index{0};
  std::vector<cryo::HeatSourceRect> replacement;
};

struct LoadMapStructuralResult {
  bool applied{false};
  std::vector<cryo::HeatSourceRect> sources;
  std::set<int> selected;
};

/// Pure structural transition. `sources` must be the post-blur snapshot, so Duplicate observes the
/// just-committed row and Replace deterministically wins over it.
LoadMapStructuralResult applyLoadMapStructuralIntent(
    const std::vector<cryo::HeatSourceRect>& sources, const std::set<int>& selected,
    const LoadMapStructuralIntent& intent, double plateW, double plateD);

/// Commands emitted by one Plate Lab render pass. The shell drains them only after every column
/// has submitted its fields, matching the browser's blur-before-click ordering across siblings.
struct PlateLabFrameCommands {
  bool runRequested{false};
  /// E13/P2 (D-E13-17): the Loop card's "Run loop" (drained after every column, like runRequested).
  bool loopRunRequested{false};
};

void requestPlateRun(PlateLabFrameCommands& commands);
bool takePlateRunRequest(PlateLabFrameCommands& commands);
void requestPlateLoopRun(PlateLabFrameCommands& commands);
bool takePlateLoopRunRequest(PlateLabFrameCommands& commands);

/// Mirror PlateLabView unmount: discard every component-local panel/editor/draft value. Store
/// state and viewport state are deliberately not arguments and remain untouched.
void plateLabViewUnmounted(PlateLabUiState& state);

/// E18 2F.5 (spec 2F, "Data model and validation", Lifecycle): what 1A's afterDocumentReplaced
/// hook resets so nothing of design A's Loop card survives into design B: the chiller sink
/// stash, the card message, the custom-fluid draft, the Evaporator Apply status and request
/// (E18 2F.6) and the property preview (its pending ticket
/// goes with it, so a preview completion from before the replace is dropped by
/// acceptCoolantPreview). One statement per field, each back to its PlateLabUiState{} default;
/// a new loop UI field adds its own line here and in the plate_lab_view_model test's pin.
void resetLoopUiOnDocumentReplace(PlateLabUiState& state);

/// E17 1B.8 (U3, [F] ruling 49): what the shell runs after every undo and redo. The three lines
/// that say a value was applied to the graph (applyStatus, loopApplyStatus,
/// evaporatorApplyStatus) go back to their defaults: an Apply changes only the graph, so a
/// restore that does not change the plate (and so does not unmount Plate Lab) would otherwise
/// leave "Applied ..." on screen after the Apply was undone. Nothing else is touched.
void clearApplyStatusesAfterRestore(PlateLabUiState& state);

/// E18 2F.6: the Evaporator Apply button. The Loop results renderer requests it; window_app.cpp
/// takes the request once per frame, after every Plate Lab column has drawn (the run-request
/// order), and applies.
void requestEvaporatorApply(PlateLabUiState& state);
bool takeEvaporatorApplyRequest(PlateLabUiState& state);

/// E18 2F.5: one per-frame step of the property preview, given the card's current request
/// (coolantPreviewRequest). An unchanged request does nothing. A changed one becomes `wanted`,
/// drops the shown preview and any pending ticket (a late answer to the old request is then
/// dropped), and returns where the new preview is computed: on the worker (CoolProp and INCOMP)
/// or here on the UI thread (library and custom, CoolProp-free). No request ⇒ None.
enum class CoolantPreviewStep : std::uint8_t { None, SubmitToWorker, ComputeHere };
CoolantPreviewStep stepCoolantPreview(CoolantPreviewState& state,
                                      const std::optional<CoolantPreviewRequest>& current);
/// The worker took the request: remember its ticket (SolverThread::submitCoolantPreview).
void coolantPreviewSubmitted(CoolantPreviewState& state, std::uint64_t ticket);
/// A worker completion (SolverThread::takeCoolantPreview). Shown IFF its ticket is the pending
/// one AND it was computed for exactly `wanted` (fluid, pressure, anchor); otherwise dropped.
/// Returns whether it was shown.
bool acceptCoolantPreview(CoolantPreviewState& state, std::uint64_t ticket, CoolantPreview preview);
/// A preview computed on the UI thread (library and custom fluids): shown IFF it was computed
/// for exactly `wanted` and no worker ticket is pending. Returns whether it was shown.
bool acceptLocalCoolantPreview(CoolantPreviewState& state, CoolantPreview preview);

/// ChannelsResults owns applyStatus on the web. When that conditional child disappears its local
/// status disappears too; retaining the child across one channel result to another retains it.
void setPlateChannelsResultsMounted(PlateLabUiState& state, bool mounted);

}  // namespace cryostudio::ui
