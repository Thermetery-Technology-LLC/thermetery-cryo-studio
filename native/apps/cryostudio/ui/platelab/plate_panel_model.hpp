// ============================================================================================
// plate_panel_model.hpp - pure Geometry and Controls/Channels presentation transitions.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <optional>
#include <memory>
#include <string>
#include <vector>

#include "cryo/app/app_state.hpp"
#include "cryo/app/loadmap.hpp"  // E13/P2: BodyInterfaceView (the TIM-half advisory's input)
#include "cryo/app/plate_material.hpp"
#include "cryo/app/voxel_advisor.hpp"  // E14 (D-E14-24): VoxelSizeRecommendation / VoxelCapToRaise
#include "ui/platelab/port_placement_model.hpp"  // E18 2B.5: PortEnd (typed port fields)

namespace cryostudio::ui {

struct PlateDiscretizationPresentation {
  const char* label{"Uniform/manual"};
  bool uniformControls{true};
  bool canSolve{true};
  std::optional<std::string> notice;
};
PlateDiscretizationPresentation plateDiscretizationPresentation(
    const std::optional<cryo::DiscretizationSpec>& spec);
// Select only the authored method; retained manual voxel size and inactive policy never change.
bool applyPlateDiscretizationMode(cryo::app::PlateLabState& plate, cryo::DiscretizationMode mode);

enum class MeshUnit : std::uint8_t { Mm, Inch, M };

const char* meshUnitLabel(MeshUnit unit);
double meshUnitFactor(MeshUnit unit);
const char* loadFaceLabel(cryo::app::LoadFace face);
const char* wettedHelp(cryo::WettedMode mode);
std::optional<double> estimateGridCells(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds,
    double voxelSize);
std::string formatGridCells(double count);
/// D-V4-2: approximate solver working-set memory for `cells` at ~64 B/cell (decimal MB/GB).
std::string formatCellMemory(double cells);
/// D-V4-2: the note against the DEFAULT total-cell cap (2.5M) — the pre-V4 signature (overload).
std::optional<std::string> gridCellCapNote(double count);
/// D-V4-2: the note against an EXPLICIT active cap (maxTotalCells override). Kept as an overload so
/// this header does not pull in cryo/plate/voxelize.hpp (cryo_app PRIVATE-links cryo_plate, so its
/// include dir does not propagate to cryo_app-only translation units); the .cpp resolves the cap.
std::optional<std::string> gridCellCapNote(double count, int64_t cap);
/// D-V4-7 (review MINOR-1): the note against EXPLICIT active total AND solid caps — both branches
/// track the user's overrides. Same overload idiom (defaults resolve in the .cpp, not here).
std::optional<std::string> gridCellCapNote(double count, int64_t cap, int64_t solidCap);
double fromGs(double gramsPerSecond);
std::string portReadout(const std::optional<cryo::PortRegion>& region);

/// E5γ (D-E5-6): the designatable heat-source labels for the solve-for picker — the load-map
/// sources that carry a non-empty label, in load order (unlabeled sources cannot be designated
/// and are omitted; duplicate labels are legal input and stay listed, the engine warns). Mirror
/// of src/store/plateInput.ts solveForSourceLabels.
std::vector<std::string> solveForSourceLabels(const cryo::LoadMap& load);

/// E5β responsive row packing (pure halves of the loadmap editor's wrap-aware rows).
/// ImGui::SameLine never wraps and the platelab-right child has no horizontal scrollbar, so a
/// row wider than the panel silently clips — the E5α R″-cell bug: the x/y/w/d + R″ quartet
/// measured ≈ 565+ px in the 400·uiScale right column (340·uiScale in narrow mode), leaving
/// "d" cut off and the R″ contact cell entirely off-screen. Editors now measure each upcoming
/// label+field+suffix cell and wrap BEFORE it when it will not fit — the workshop
/// chipSameLineWrap idiom (workshop_panel_widgets.cpp). A horizontal scrollbar was considered
/// and REJECTED: a form panel must never hide fields behind a scroll; the web twin wraps via
/// CSS grid rows instead. Width of one cell: label + item spacing + input + suffix gap +
/// suffix (pass 0 for the suffix terms of a suffix-less field).

/// The loadmap editors' fixed NumberField width in CSS px (plateNumberField uiScale-multiplies
/// internally). SINGLE source of truth (Gate-β review ui NOTE-1): numberCellWidth's prediction
/// and every plateNumberField call site share THIS constant — a one-sided width change cannot
/// silently mispredict a cell and reintroduce the clip.
inline constexpr float kLoadMapFieldWidthPx = 64.0f;

float plateRowCellWidth(float labelW, float itemSpacingW, float inputW, float suffixGapW,
                        float suffixW);
/// One ImGui::SmallButton cell: its text plus FramePadding.x on each side (SmallButton zeroes
/// only the vertical padding).
float plateSmallButtonWidth(float textW, float framePaddingX);
/// One ImGui::BeginCombo wide enough for its closed preview: the text, FramePadding.x on each side
/// and the arrow button (one frame height), never below `minW`. ImGui clips the preview with no
/// ellipsis, so a fixed width silently drops the tail of a longer label.
float plateComboWidth(float minW, float textW, float framePaddingX, float frameHeight);
/// Wrap decision: strict — an exactly-fitting cell stays on the line.
bool plateRowWrapBefore(float availW, float nextCellW);

/// Pure twin of the editors' sameLineWrap fold (loadmap_editor.cpp): given the panel width,
/// the SameLine item spacing and the cell widths in draw order, returns each cell's line index
/// (first cell on line 0; each later cell wraps iff the room left after SameLine is smaller
/// than the cell — the exact plateRowWrapBefore decision the editor makes). Single forward
/// pass: an over-wide cell simply takes its own line once and the walk continues (loop-free —
/// no zero-width spin), matching the straight-line ImGui call sequence.
std::vector<int> plateRowWrapPlan(float panelW, float itemSpacingW,
                                  const std::vector<float>& cellWidths);

bool isDefaultMeshImport(const cryo::app::MeshImportSettings& settings);
bool meshImportControlsDisabled(bool hasRawImport,
                                const cryo::app::MeshImportSettings& settings);
std::optional<std::string> savedMeshImportHint(
    bool hasRawImport, const cryo::app::MeshImportSettings& settings);

/// The Geometry card's name for imported body `index` (0-based): "Body 1" for index 0. Every
/// pointer INTO that card (a row label, a note sending the user there) must use it.
std::string geometryBodyLabel(std::size_t index);

struct PlateBodyPresentationRow {
  std::size_t index{0};
  std::string label;
  bool visible{true};
  std::string detail;
};

/// Weak-owner cache for O(vertices) imported-body metadata. The full settings key is deliberate:
/// centering depends on the visible-body set, so a visibility edit can translate every body.
struct PlateBodyPresentationCache {
  std::weak_ptr<const cryo::TriangleMesh> rawOwner;
  cryo::app::MeshImportSettings settings;
  bool keyed{false};
  std::uint64_t generation{0};
  std::vector<PlateBodyPresentationRow> rows;
};

const std::vector<PlateBodyPresentationRow>& presentPlateBodyRowsCached(
    PlateBodyPresentationCache& cache,
    const std::shared_ptr<const cryo::TriangleMesh>& rawImport,
    const std::vector<cryo::TriangleMesh>& bodies,
    const cryo::app::MeshImportSettings& settings);

struct BodyVisibilityIntent {
  std::size_t index{0};
  bool visible{true};
};

struct MeshImportIntent {
  std::optional<cryo::app::LoadFace> loadFace;
  std::optional<bool> center;
  std::optional<BodyVisibilityIntent> bodyVisibility;
};

struct MeshImportTransition {
  cryo::app::MeshImportSettings next;
  bool changed{false};
};

MeshImportTransition reduceMeshImportIntent(const cryo::app::MeshImportSettings& current,
                                            const MeshImportIntent& intent);

/// Leaf edits mounted under the Manual channel-source branch. The nested optional distinguishes
/// "no refrigerant edit" from "clear the manual refrigerant".
struct PlateChannelsValuePatch {
  std::optional<std::optional<std::string>> refrigerantManual;
  std::optional<double> mdotManual;
  std::optional<double> inletPressureManual;
  std::optional<double> inletQualityManual;
  /// E7β single-phase waterblock: the coolant-phase toggle + the single-phase inlet temperature.
  std::optional<cryo::ChannelPhase> phase;
  std::optional<double> inletTemperature;
  /// E15/M0 (D-E15-4): the single-phase coolant fluid. The nested optional distinguishes "no
  /// fluid edit" from "back to the Water default" (inner nullopt), the refrigerantManual pattern.
  std::optional<std::optional<cryo::CoolantFluidSpec>> fluid;
};

struct PlateChannelsValueTransition {
  cryo::app::PlateChannelsUI next;
  bool changed{false};
};

/// Native leaf subset of web reducePlateChannelsPatch. Equality follows Object.is for numbers,
/// so alternate textual spellings that resolve to the effective value preserve result ownership.
PlateChannelsValueTransition reducePlateChannelsValuePatch(
    const cryo::app::PlateChannelsUI& current, const PlateChannelsValuePatch& patch);

struct PlatePortSelection {
  std::optional<cryo::PortRegion> inlet;
  std::optional<cryo::PortRegion> outlet;
};

struct PlateControlSnapshot {
  cryo::PlateMaterial material;
  cryo::app::TcoolantMode tcoolantMode{cryo::app::TcoolantMode::FromCycle};
  cryo::WettedMode wettedMode{cryo::WettedMode::InternalChannels};
  bool channelsEnabled{false};
  cryo::app::ChannelsSource channelsSource{cryo::app::ChannelsSource::FromCycle};
  cryo::BoilingCorrelation correlation{cryo::BoilingCorrelation::GungorWinterton};
  PlatePortSelection ports;
};

struct PlateControlIntent {
  std::optional<cryo::app::PlateMaterialKind> materialKind;
  std::optional<cryo::app::TcoolantMode> tcoolantMode;
  std::optional<cryo::WettedMode> wettedMode;
  std::optional<bool> channelsEnabled;
  std::optional<cryo::app::ChannelsSource> channelsSource;
  std::optional<cryo::BoilingCorrelation> channelsCorrelation;
  std::optional<PlatePortSelection> ports;
};

struct PlateControlTransition {
  PlateControlSnapshot next;
  bool changed{false};
  /// A conditional NumberField subtree changed identity and its native drafts must unmount.
  bool structureChanged{false};
};

PlateControlSnapshot plateControlSnapshot(const cryo::app::PlateLabState& plate);
PlateControlTransition reducePlateControlIntent(const PlateControlSnapshot& current,
                                                const PlateControlIntent& intent);
void applyPlateControlSnapshot(cryo::app::PlateLabState& plate,
                               const PlateControlSnapshot& snapshot);

bool samePortRegion(const std::optional<cryo::PortRegion>& a,
                    const std::optional<cryo::PortRegion>& b);

struct ChannelsCardPresentation {
  bool isFlooded{false};
  /// E7δ: bath mode also bypasses the E1 per-channel march (its controls live in the Plate sim panel).
  bool isBath{false};
  /// E7β: the enabled channels ran the single-phase (fixed-Water) waterblock march, not two-phase.
  bool isSinglePhase{false};
  /// E7ζ: the enabled channels ran the supercritical (fixed-CO₂, EXPERIMENTAL) Jackson march.
  bool isSupercritical{false};
  bool showMissingMeshHint{false};
  bool showSourceMissingHint{false};
  bool showChannelMarchFields{false};
  /// Two-phase manual source fields (refrigerant/ṁ/pressure/quality) — hidden in single-phase.
  bool showTwoPhaseSourceFields{false};
  bool canAutoPropose{false};
  bool canClearPorts{false};
  bool showPortsIncompleteWarning{false};
  /// E18 2B (spec 2B "Generator lock"): the argument echoed. While a 2A generator drives the
  /// plate it is the only port writer, so every port writer below is false.
  bool generatorActive{false};
  /// The typed port fields (and every other port writer) accept edits.
  bool canEditPorts{true};
};

/// `generatorActive` (E18 2B): 2A passes plate.generator.has_value(); until then every call site
/// keeps the default false, so the lock is in place and dormant. When true, canAutoPropose,
/// canClearPorts and canEditPorts are false and every disabled port writer shows
/// kPortGeneratorLockTooltip ("Detach the generator to edit ports").
ChannelsCardPresentation channelsCardPresentation(
    cryo::WettedMode wettedMode, const cryo::app::PlateChannelsUI& channels,
    bool hasMesh, bool hasCycle, bool generatorActive = false);

/// E18 2B.5: one typed port field of the Channels card. Box ports edit min/max x, y, z; sphere
/// ports (old files) edit centre x, y, z and radius. Values are plate-local, typed in mm.
enum class PortField : std::uint8_t {
  MinX, MinY, MinZ, MaxX, MaxY, MaxZ,
  CentreX, CentreY, CentreZ, Radius,
};

struct PortFieldEdit {
  /// intent.ports now carries the edited region (the panel's epilogue publishes it).
  bool applied{false};
  /// The value was refused (max not above min, a radius not above zero, a non-finite value, or a
  /// field of the other port shape): nothing changed and nothing was marked. The card flags it.
  bool rejected{false};
  std::string message;
};

/// The typed-field reducer behind the Channels card's port NumberFields, a user mutator: a
/// change marks the open document transaction (AppState::markUserEdit, "Edit inlet port" /
/// "Edit outlet port") and writes the edited region into `intent.ports`, so the panel's one
/// per-frame publish makes one committed field exactly one undo step. The region edited is
/// `intent.ports` when an earlier field already set it this frame, else the stored port.
/// `valueMm` is millimetres; the store gets `valueMm / 1000.0`. An end without a port, or a value
/// equal to the stored one, is neither applied nor rejected.
PortFieldEdit withPortField(cryo::app::AppState& st, PlateControlIntent& intent, PortEnd end,
                            PortField field, double valueMm);

/// E18 2B.5: a refused typed port value as the Channels card keeps it (PlateLabUiState). It names
/// the plate revision and the stored ports it was refused against, so the card drops it once the
/// ports change by any route: Ctrl+Z / Ctrl+Y, a viewport pick, a design or preset load, as well
/// as an accepted field, Auto-propose or Clear.
struct PortFieldRejection {
  std::string message;
  std::uint64_t plateInputRevision{0};
  std::optional<cryo::PortRegion> inlet;
  std::optional<cryo::PortRegion> outlet;
};

/// The rejection for `edit` against the current store (call it when edit.rejected).
PortFieldRejection portFieldRejection(const cryo::app::AppState& st, const PortFieldEdit& edit);

/// Clears `rejection` when it no longer describes the store: the plate revision moved or either
/// stored port differs from the one it was refused against. Writes no AppState.
void dropStalePortFieldRejection(std::optional<PortFieldRejection>& rejection,
                                 const cryo::app::AppState& st);

// E15/M0 (D-E15-4): the channels-card coolant selector model — every string lives here (the
// renderer owns widget order only). One option per cryo::coolantLibrary() row, Water first with
// `spec` ABSENT (selecting it clears `fluid` ⇒ the shipped path, present-IFF by construction);
// an INCOMP solution row carries the kDefaultSolutionMassFraction. A custom spec (loaded from a
// design file; the editor is M5) is never an option: coolantSelectorLabel names it in the combo
// preview and the options stay selectable to leave it.
struct CoolantSelectorOption {
  std::string label;
  std::optional<cryo::CoolantFluidSpec> spec;  ///< absent ⇒ the Water default (fluid cleared)
};
inline constexpr double kDefaultSolutionMassFraction = 0.3;
std::vector<CoolantSelectorOption> coolantSelectorOptions();
/// The combo preview for the current fluid: the matching option's label, "Custom: <label>" for a
/// custom spec, or the spec's display name when it matches no registry row.
std::string coolantSelectorLabel(const std::optional<cryo::CoolantFluidSpec>& fluid);
/// True IFF `fluid` is an INCOMP solution (the mass-fraction field is mounted).
bool coolantTakesMassFraction(const std::optional<cryo::CoolantFluidSpec>& fluid);
/// The hint under the selector (the Water line keeps the E7β text byte for byte).
std::string coolantSelectorHint(const std::optional<cryo::CoolantFluidSpec>& fluid);

/// E7δ default poured amount (SI: m³ for "volume", kg for "mass") reseeded when the basis toggles
/// (mass↔volume conversion needs the fluid density — solver knowledge, not a UI concern). Mirror
/// of defaultPouredValue in platePanelModel.ts.
double defaultPouredValue(bool massBasis);

/// E7δ/ε bath-selection registry — the byte-twin of platePanelModel.ts BATH_SELECTIONS. ONE row per
/// shipped (family, fluid) bath configuration; the E7ε lane adds a fluid by adding a row here and in
/// the web table. Both the wetted-mode combo (controls_panel) and the bath result title
/// (results_panel_model) derive from this single seam.
struct BathSelection {
  const char* label;
  cryo::BathFamily family;
  const char* fluid;
};
const std::vector<BathSelection>& bathSelections();

/// The bath section/result title for a (family, fluid): the BATH_SELECTIONS label, single-sourced;
/// falls back to the family title when the fluid is unlisted. Mirror of resultsPanelModel bathTitle.
std::string bathSelectionLabel(cryo::BathFamily family, const std::string& fluid);

/// E7ε per-fluid pressure-floor advisory for the bath pressure field (nucleatePool). Uses the engine
/// BATH_FLUIDS registry (imported — no solver knowledge here): below the triple/band floor the pool
/// cannot exist and the engine refuses; within a margin of it the result is near-floor. std::nullopt
/// when comfortably above. Mirror of platePanelModel.ts bathPressureFloorNote.
std::optional<std::string> bathPressureFloorNote(const std::string& fluid, double pressurePa);

/// E12β: checked conversion at the jet-count UI boundary. Returns nullopt unless the value is
/// finite, integral, and inside [1, cryo::FLOODED_JET_COUNT_MAX], so no floating-to-int conversion
/// occurs before the common authored-count domain is proved.
std::optional<int> jetCountFromField(double value);

/// E12β: the plate-COVERING jet target for a mesh bounding box. The target rect is plate-local
/// (mesh-bbox-min origin, the HeatSourceRect convention), so a full cover is {0, 0, W, D}. Without
/// bounds the extents stay 0 — a zero-extent footprint stamps no face, and the panel says so
/// rather than inventing a rect over geometry it does not have.
cryo::FloodedJetTarget plateFootprintTarget(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds);

/// E12β: the jet the enable toggle seeds — PlateJetUI's defaults (E1's reference array: N = 9,
/// d = 1 mm, pitch 5 mm, H = 4 mm at 1 m/s) with the footprint COVERING the plate. A full-cover
/// footprint is the demo-safe choice: on a symmetric rig the peak submerged-face flux is attained
/// on several faces at once, so a proper sub-rect can leave the peak family untouched and the
/// credit then moves nothing at all (E3's recorded reconnaissance finding F-1).
cryo::app::PlateJetUI defaultJetUi(
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds);

/// E12β: geometry-only advisory for the jet target field (nullopt when it is fine). Covers exactly
/// two things the UI can see for itself — a zero-extent footprint, and a footprint reaching past
/// the plate — and nothing else: the jet ENVELOPE (transfer bands, hard drops, the cap, the floor)
/// belongs to the engine and reaches the user as its warnings.
std::optional<std::string> jetFootprintNote(
    const cryo::FloodedJetTarget& target,
    const std::optional<std::array<std::array<double, 3>, 2>>& bounds);

/// E12γ (R7, corrected by the E12γ review — lens 4 finding 1): can the "From cycle" drive be
/// AUTHORED in this session, and what does the panel say about it either way.
///
/// The run resolves the drive only inside runCoupledPlate, and beginRunPlate routes there on a
/// THREE-conjunct predicate (app_state.cpp): the pool source is cycle-linked, the pool spec
/// RESOLVED (effectiveFloodedSpec(), which on this source branch requires a solved loops[0]), and
/// compileGraph yields a spec at submit time.
///
/// Two of those three are knowable while the panel is being authored and are what this gate tracks
/// — `poolFromCycleSource` and `poolSpecResolved`. (`wettedMode == FloodedPool` is the fourth and
/// is structural: the jet group renders only inside that branch.) The third — does the graph still
/// compile RIGHT NOW — cannot be known at authoring time without compiling every frame, so it is
/// NOT a gate conjunct; it keys the advisory instead (jetFromCycleDriveNote, via the conservative
/// `cycleGraphStale` signal AppState already maintains). The engine's `fromCycleUnresolved` hard
/// drop stays the backstop under all of it.
///
/// The original R7 gate read `poolFromCycleSource` alone and its doc claimed to be "the SAME
/// predicate that routes the run" — the review refuted that: a cycle-linked pool with no cycle ever
/// solved offered the option, and a graph broken after a solve offered it with no advisory at all.
///
/// `tooltip` is present in ALL states and states the modeling choice in one sentence (liquid
/// fraction only; the circulation ratio's direct-fed floor of 1), because a reader who cannot pick
/// the option still deserves to know what it would have done. Mirror of platePanelModel.ts
/// jetFromCycleAvailability.
struct JetFromCycleAvailability {
  bool enabled{false};
  std::string tooltip;
};
JetFromCycleAvailability jetFromCycleAvailability(bool poolFromCycleSource, bool poolSpecResolved);

/// E12γ (R7, corrected by the E12γ review — lens 4 finding 1): the advisory for a design whose jet
/// is already from-cycle driven while the run would NOT resolve it. Three reachable causes, one
/// clause each, and every one names the engine's own reason so the pre-solve sentence and the
/// post-solve warning agree:
///
///  1. the pool source is manual — a hand-authored design, or a source switched after authoring;
///  2. the source is cycle-linked but no loop has been solved yet — the state the gate used to
///     offer the option in;
///  3. the loop WAS solved and the graph has changed since — cycleResult survives incremental graph
///     edits by design, so effectiveFloodedSpec() still resolves while compileGraph may no longer
///     produce a spec. This is the residual conjunct the gate cannot carry (see
///     jetFromCycleAvailability); `cycleGraphStale` is a deliberate over-approximation of it (an
///     edit that still compiles also raises it), which is the right direction for an ADVISORY and
///     the wrong one for an enable gate.
///
/// nullopt in every other combination. The engine's `fromCycleUnresolved` hard drop remains the
/// backstop; this note says the same thing BEFORE the solve rather than instead of it. Mirror of
/// platePanelModel.ts jetFromCycleDriveNote.
std::optional<std::string> jetFromCycleDriveNote(cryo::app::JetDrive drive,
                                                bool poolFromCycleSource, bool poolSpecResolved,
                                                bool cycleGraphStale);

/// E7γ default TEC datasheet seed (TEC1-12706 maxima @ Th_ref = 300 K, single module, 3 A drive) —
/// the values LoadMapEditor seeds when a TEC is first toggled on. Byte-pinned twin of the web
/// src/domain/plate/tecDefaults.ts defaultTecStageSpec(); a cross-check test (plate_panel_model_test)
/// pins the six values so a native-only edit fails loudly instead of desyncing from the web (ui#3).
cryo::TecStageSpec defaultTecStageSpec();

/// E14 (D-E14-18): the disabled Run / Auto-propose / Run-loop tooltip when no plate mesh exists —
/// AppState::emptyPlateImportReason when an import left no plate geometry (every visible
/// component hidden or tagged as a source body), otherwise "Load a mesh first".
std::string noPlateTooltip(const cryo::app::AppState& st);
/// The Heat load map card's line while no plate mesh exists: the same reason (then the default
/// footprint the map falls back to) after such an import, otherwise "No mesh loaded — editing on
/// a default 60 × 60 mm footprint."
std::string noPlateLoadMapNote(const cryo::app::AppState& st);
/// The Geometry card's line when it has no mesh to describe: the same reason, otherwise "No mesh
/// loaded. Import an STL (base at z-min carries the heat load)."
std::string noPlateGeometryHint(const cryo::app::AppState& st);
/// The Refrigerant-channels card's hint while no plate mesh exists: the same reason, otherwise
/// "Load a mesh to designate ports and run the per-channel march."
std::string noPlateChannelsHint(const cryo::app::AppState& st);

// --------------------------------------------------------------------------------------------
// E13/P2 (D-E13-18) 3-D source-body ADVISORIES — pre-solve text, never a disabled control.
//
// Every one of these mirrors a rule the engine enforces in simulate_prep.hpp and NAMES the code
// the engine would emit, so the sentence a reader sees while authoring and the warning they see
// after the solve agree. The disable-with-reason class was retired (loadmap.hpp:215-217): the
// controls stay live and the refusal lands in PlateResultsFailedView (results_panel.cpp:224-232)
// — an advisory is a prediction, not a gate, and a wrong prediction must never block authoring.
// NATIVE-ONLY (the web neither authors nor solves bodies — D-E13-19), so there is no
// platePanelModel.ts twin to mirror; the SHAPE follows jetFromCycleDriveNote.
// --------------------------------------------------------------------------------------------

/// The composition refusal (SOURCE_BODY_MODE_UNSUPPORTED, simulate_prep.hpp:496-505): bodies
/// solve on the plain uniform-h base only. nullopt when there are no bodies or no offending arm;
/// otherwise ONE sentence naming every arm in a fixed order (IHS, channels, TEC, solve-for,
/// flooded pool, bath).
std::optional<std::string> sourceBodyModeNote(const cryo::app::PlateLabState& plate);

/// A rect over a body's footprint (SOURCE_BODY_RECT_OVERLAP, simulate_prep.hpp:520-531): the
/// rect would land on the die's BOTTOM face via findLoadedCells, so the solve refuses. Touching
/// edges are SEPARATE (the engine's own `<=` test). First offending rect wins.
std::optional<std::string> sourceBodyRectOverlapNote(
    const cryo::SourceBodySpec& body, const std::vector<cryo::HeatSourceRect>& sources);

/// A body overlapping an EARLIER body (SOURCE_BODY_OVERLAP): the later one is not placed and its
/// power is dropped — a warning, not a refusal. Fires only on the later index, matching the
/// engine's placement order.
std::optional<std::string> sourceBodyOverlapNote(const std::vector<cryo::SourceBodySpec>& bodies,
                                                 std::size_t index);

/// Under two voxel layers tall (SOURCE_BODY_TOO_THIN): through-thickness under-resolved.
std::optional<std::string> sourceBodyThinNote(const cryo::SourceBodySpec& body, double voxelSize);

/// Two bodies sharing an id: interfaces bind by id and the engine's first-wins rule means the
/// second body silently gets none. No engine code — this one is pure UI foresight.
std::optional<std::string> sourceBodyDuplicateIdNote(
    const std::vector<cryo::SourceBodySpec>& bodies, std::size_t index);

/// Exactly one TIM field set (SOURCE_BODY_TIM_IGNORED): the engine drops the whole layer. The
/// editor's "TIM layer" checkbox seeds BOTH fields, so this is reachable only from a
/// hand-authored design file — which is exactly why the note exists.
std::optional<std::string> sourceBodyTimHalfNote(const cryo::app::BodyInterfaceView& view);

/// E14/M6: why a TAGGED component body will not be placed, in the engine's own precedence —
/// the import has no such component (or it is empty), it is hidden (both
/// SOURCE_BODY_COMPONENT_UNRESOLVED), or an EARLIER body already tags it (SOURCE_BODY_OVERLAP:
/// the later body is dropped). These are the RESOLVER's reasons only: nullopt for an analytic
/// body or a component the resolver accepts. The placement-time refusals (NOT_ADJACENT,
/// OUTSIDE_GRID, EMPTY, INTERSECTS_PLATE) need the rasterized part and are not predicted here;
/// they surface as the Failed view's engine message on Solve. A hidden component's note names the
/// Geometry card's row for it (geometryBodyLabel).
std::optional<std::string> sourceBodyComponentNote(const cryo::app::PlateLabState& plate,
                                                   std::size_t index);
/// The closed Geometry combo: "Analytic box", or "Assembly component N" plus " (not placed)"
/// whenever sourceBodyComponentNote has a reason.
std::string sourceBodyGeometryLabel(const cryo::app::PlateLabState& plate, std::size_t index);
/// One open-combo entry for body `index`: "Component N", then " (hidden)" and " (tagged by
/// \"<id>\")" for the first OTHER body already tagging it.
std::string sourceBodyComponentChoice(const cryo::app::PlateLabState& plate, std::size_t index,
                                      std::size_t component);
/// The tooltip on a combo entry whose component is hidden: choosing it un-hides the component
/// (tagSourceBodyComponent), and it names the Geometry card's row. nullopt for a visible component.
std::optional<std::string> sourceBodyComponentChoiceNote(const cryo::app::PlateLabState& plate,
                                                         std::size_t component);
/// The line under a placed component body: its dimensions are the component's bounds, and what
/// "Analytic box" (hide the component, hang a box from the plate underside) and re-selecting do.
const char* sourceBodyComponentBoundsNote();

// --------------------------------------------------------------------------------------------
// E14 (D-E14-24) — the voxel-size advisor's OFFER CARD.
//
// The decision and every string live here; controls_panel.cpp only draws them and reports which
// button was pressed. The numbers come from the pure cryo::app::recommendVoxelSize (its own
// ctest, app::voxel_advisor); this layer decides WHEN to show the offer and HOW it reads.
//
// Three rules from the decision, all enforced here rather than in the panel:
//   * never mid-solve (plate.running);
//   * never on its own — `applyVoxelSize` is only ever written by the user's click, through the
//     ordinary store path (one edit, one markPlateInputChanged());
//   * dismissible FOR THIS EDIT — the panel records plateInputRevision on dismiss, and the next
//     edit to any plate input advances that revision and brings the offer back.
// NATIVE-ONLY (no web twin): the web has no 3-D authoring surface to under-resolve.
// --------------------------------------------------------------------------------------------

struct VoxelAdvisorCard {
  /// Draw nothing unless this is true.
  bool visible{false};
  /// The owner's question, with the recommended size in it.
  std::string question;
  /// Which authored feature forced it (the advisor's `reason` sentence).
  std::string detail;
  /// What the recommended grid would cost: cells, memory at 64 B/cell, solid unknowns.
  std::string projection;
  /// Present IFF the recommendation would cross a cell cap: WHICH cap and BY HOW MUCH, with
  /// raising it offered as an explicit second choice (never done for the user).
  std::optional<std::string> capLine;
  std::string applyLabel;    ///< e.g. "Use 0.4 mm"
  std::string dismissLabel;  ///< e.g. "Keep 1 mm"
  /// The value the apply button writes into plate.voxelSize, METERS. Bit-identical to the size
  /// named in `question` / `applyLabel`.
  double applyVoxelSize{0};
};

/// Pure. `plateInputRevision` is AppState's counter; `dismissedRevision` is the value the panel
/// recorded when the user last dismissed (nullopt = never dismissed).
VoxelAdvisorCard voxelAdvisorCard(const cryo::app::PlateLabState& plate,
                                  std::uint64_t plateInputRevision,
                                  const std::optional<std::uint64_t>& dismissedRevision);

/// Rebuild only when inputs or offer visibility change. The weak mesh owner invalidates a
/// reset document even if its input revision is reused, without retaining the old mesh.
struct VoxelAdvisorPresentationCache {
  std::weak_ptr<const cryo::TriangleMesh> meshOwner;
  std::optional<std::uint64_t> inputRevision;
  bool running{false};
  std::optional<std::uint64_t> dismissedRevision;
  VoxelAdvisorCard card;
};
const VoxelAdvisorCard& cachedVoxelAdvisorCard(VoxelAdvisorPresentationCache& cache,
    const cryo::app::PlateLabState& plate, std::uint64_t plateInputRevision,
    const std::optional<std::uint64_t>& dismissedRevision);

}  // namespace cryostudio::ui
