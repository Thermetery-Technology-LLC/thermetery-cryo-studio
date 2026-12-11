// ============================================================================================
// cryo/app/app_state.hpp — C++ mirror of the global app-store contract. The public web root is
// src/store/appStore.ts; its contracts and behavior live in appStoreTypes.ts plus the composed
// graph/cycle/plate/persistence modules.
//
// [F]-ONLY CONTRACT FILE (E3/N5.0). Modeled state and ACTION RULES mirror the Zustand store;
// native workerStatus()/cycleRunning() are derived methods matching the web selectors, not raw
// fields or a claim of identical runtime object shape. All state SI. UI-only unit conversion
// lives in cryo/app/units.hpp — never below the presentation boundary.
//
// Async split (binding for the app shell): the web store's async members
// (initEngine/runCycle/runPlate) wrap worker round-trips. Natively the solver thread
// (apps/cryostudio/solver_thread) owns props + solves ("the worker owns props"), and AppState
// holds only PURE, SYNCHRONOUS transitions so every rule is ctest-able without a window.
// Each web async action maps to begin/finish/fail transitions here; the shell wires them to
// the solver-thread mailbox:
//
//   web initEngine()  = boot job    → engineReady(fluids) | engineFailed(message)
//   web runCycle(opts)= beginRunCycle() → [solver: solveSystem + fetch missing domes]
//                       → finishRunCycle(token, result, newDomes, stay) | failRunCycle(token, message)
//   web runPlate()    = beginRunPlate() → [solver: simulatePlate + progress callbacks]
//                       → setPlateProgress(token, pct, note)* → finishRunPlate(token, result) |
//                         failRunPlate(token, message)
//
// Graph-edit staleness rules (graphActions.ts/graphSlice.ts — the ctest contract):
//   - node position moves and selection changes NEVER mark the cycle stale;
//   - node/edge removals, addPart, onConnect, updateNodeData DO;
//   - setEdgeLine deep-equal-no-ops (missing edge or unchanged spec: no stale re-flag, no
//     edges identity churn);
//   - setAmbient marks stale IFF a cycleResult exists;
//   - an error result from failRunCycle is NOT stale when its captured input revision is current.
// Every physics-relevant graph edit also advances cycleInputRevision and plateInputRevision;
// completion/progress publishes only for the owning token and captured revision.
//
// Persistence: AppState owns a DesignFile backing document (document-preserving). loadDesign
// reifies nodes/edges (graph_io) and, since N8, the workshop section (typed reify via
// sanitizeWorkshop) out of it; edits patch back in place on serializeDesign — the workshop
// subtree behind patchWorkshop's sanitize-compare-then-write guard — so unknown node/
// top-level fields and the workshop subtree of designs whose 3D state never changed
// (unvisited designs) round-trip byte-losslessly.
// ============================================================================================
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/engine_coordinator.hpp"
#include "cryo/app/plate_backend_contract.hpp"
#include "cryo/app/graph_types.hpp"
#include "cryo/app/geometry_document.hpp"
#include "cryo/app/plate_channel_context.hpp"
#include "cryo/app/plate_loop_config.hpp"  // E13/P2: persisted plate.loop block + lowering helpers
#include "cryo/app/plate_transient_config.hpp"  // E9/α: persisted transient config (app-level mirror)
#include "cryo/app/workshop_state.hpp"  // N8: WorkshopState member + section types
#include "cryo/plate/cold_plate_generator.hpp"  // E18 2A.2: ColdPlateSpec (the plate.generator block)
#include "cryo/props.hpp"  // SaturationDome, FluidInfo (types only — no CoolProp linkage)
#include "cryo/types.hpp"

namespace cryo {
class DesignFile;  // libs/core/src/design_file.hpp (private core header; impl-only include)
}
namespace cryo::plate {
// Opaque decl (matches cryo/plate/stl.hpp's definition exactly — same underlying type, so the
// two declarations are ODR-compatible): cryo_app's PUBLIC headers do not otherwise depend on
// cryo_plate's include path (only cryo_app's own .cpp files privately link cryo_plate, the
// same boundary loadmap.cpp already relies on for cryo::plate::loadPresets). An opaque
// enum-class declaration is a complete type, sufficient for the FaceRotation member below;
// app_state.cpp includes the real cryo/plate/stl.hpp for the enumerators + mesh functions.
enum class RotAxis : uint8_t;
}  // namespace cryo::plate

namespace cryo::app {
struct DocumentHistory;  // libs/app/src/edit_history.hpp (private; E17 1B.1)
struct PlateEditHistoryStats {
  uint64_t captures{0};
  uint64_t jsonComparisons{0};
  uint64_t unchangedCommits{0};
};

/// E17 1B.1: diagnostics of the document undo history, for regression and cost checks. The
/// counters only ever rise (a document replace keeps them); the depths and byte totals describe
/// the history as it stands. No solver state participates.
struct EditHistoryStats {
  uint64_t captures{0};          ///< slice snapshots taken (graph, ambient or plate)
  uint64_t keyBuilds{0};         ///< graph value keys built (graph_io::graphKey)
  uint64_t jsonComparisons{0};   ///< plate authoring JSON comparisons (samePlateAuthoring)
  uint64_t unchangedCommits{0};  ///< commits settled by the cheap check alone
  std::size_t undoDepth{0};
  std::size_t redoDepth{0};
  std::size_t geometryBytes{0};  ///< distinct geometry over undo + redo (128 MiB budget)
  std::size_t otherBytes{0};     ///< estimated non-geometry slices over undo + redo (16 MiB budget)
};

// --------------------------------------------------------------------------------------------
// Enums (mirrors of the appStoreTypes.ts string unions)
// --------------------------------------------------------------------------------------------

enum class AppView : uint8_t { Builder, Workshop, Platelab, Results };

inline constexpr const char* toString(AppView v) {
  switch (v) {
    case AppView::Builder: return "builder";
    case AppView::Workshop: return "workshop";
    case AppView::Platelab: return "platelab";
    case AppView::Results: return "results";
  }
  return "builder";
}

/// E17 1B.1: what one undoEdit or redoEdit restored. All fields are default (false, "",
/// Builder) when there was nothing to restore; the caller checks canUndo / canRedo first.
struct RestoreReport {
  /// The authored plate changed by value (samePlateAuthoring): the plate result was reset and
  /// the shell resets Plate Lab drafts and the transient run.
  bool plateChanged{false};
  /// The physics key (graph_io::graphKey without positions, plus ambient) differs before against
  /// after the restore: results were marked stale and the input revisions advanced (as they are
  /// on plateChanged too). False for a layout-only restore, which bumps nothing.
  bool physicsChanged{false};
  /// The label of the edit undone or redone, e.g. "Delete condenser".
  std::string label;
  /// The view that edit was made in (the shell notices when it differs from the current one).
  AppView view{AppView::Builder};
};

enum class TcoolantMode : uint8_t { FromCycle, Manual };    ///< 'fromCycle' | 'manual'
enum class ChannelsSource : uint8_t { FromCycle, Manual };  ///< 'fromCycle' | 'manual'

// --------------------------------------------------------------------------------------------
// Plate-lab state (mirrors PlateChannelsUI / PlateLabState)
// --------------------------------------------------------------------------------------------

/// E1 per-channel simulation UI state. Mirror of src/store/plateInput.ts PlateChannelsUI;
/// effectiveChannelSpec() assembles the solver input. Defaults mirror plateInput.ts/plateSlice.ts.
struct PlateChannelsUI {
  bool enabled{false};
  /// FromCycle: refrigerant/ṁ/inlet state from cycleResult.loops[0].
  ChannelsSource source{ChannelsSource::FromCycle};
  /// Manual-mode refrigerant; nullopt = first compressor's refrigerant.
  std::optional<std::string> refrigerantManual;
  double mdotManual{0.005};          ///< kg/s
  double inletPressureManual{2e5};   ///< Pa
  /// 0..1; the solver converts quality → enthalpy via the saturation table.
  double inletQualityManual{0.2};
  std::optional<PortRegion> inlet;
  std::optional<PortRegion> outlet;
  BoilingCorrelation correlation{BoilingCorrelation::GungorWinterton};
  /// E7β single-phase waterblock (D-E7-8): TwoPhase (default) ⇒ the E1 boiling march (persisted
  /// keys absent, byte-identical); SinglePhase ⇒ the sensible march on fixed Water with
  /// inletTemperature. Mirror of the web PlateChannelsUI phase/inletTemperature keys.
  ChannelPhase phase{ChannelPhase::TwoPhase};
  double inletTemperature{300.0};  ///< K (single-phase subcooled inlet)
  /// E7ε bath vapor-loop discriminant (D-E7-22). Open (default) ⇒ boil-off leaves the system
  /// (persisted key absent, byte-identical); Closed ⇒ effectiveBathSpec post-assigns loop=Closed.
  BathLoop bathLoop{BathLoop::Open};
  /// E7δ bath family (LN2 pot / dry-ice bath) UI keys. Mirror of the web PlateChannelsUI bath
  /// keys; effectiveBathSpec() re-derives the runtime BathSpec (never a design-file section).
  /// bathPressure ⇒ NucleatePool open-pot pressure; bathTemp ⇒ NaturalConvection bath temp;
  /// bathPouredBasis "volume"|"mass" picks the BathPoured member; bathSeal is the top-seal
  /// PortRegion (D-E7-18), nullopt ⇒ no runnable bath.
  BathFamily bathFamily{BathFamily::NucleatePool};
  std::string bathFluid{"Nitrogen"};
  double bathPressure{101325};        ///< Pa (nucleatePool open-pot pressure)
  double bathTemp{194.7};             ///< K (naturalConvection bath bulk temperature)
  std::string bathPouredBasis{"volume"};  ///< "volume" | "mass"
  double bathPouredValue{1e-5};       ///< m³ (basis "volume") or kg (basis "mass")
  std::optional<PortRegion> bathSeal;
  /// E15/M0 (D-E15-4): the single-phase coolant fluid. Absent (default) ⇒ the shipped fixed-Water
  /// sensible march byte for byte (`spec.refrigerant = "Water"`, no persisted key); present ⇒
  /// effectiveChannelSpec names it and beginRunPlate hands the spec to the worker prep. Persisted
  /// as `channels.fluid` after `inletTemperature`, present-IFF. Declared LAST (the arity rule).
  std::optional<CoolantFluidSpec> fluid;
};

/// E12β/E12γ jet drive discriminant — the UI half of the engine's THREE-way `nozzleVelocity` XOR
/// `volumetricFlow` XOR `fromCycle` rule (D-E12-5, extended by E12γ R1). The state holds BOTH
/// authored numbers so toggling the drive does not destroy the other one; only the selected drive
/// is lowered AND persisted, so the design file and the runtime spec always carry exactly one
/// (supplying two is the spec error that DROPS the credit — the UI must never manufacture that).
///
/// E12γ (R7): `FromCycle` carries NO authored number at all — the array-total flow is resolved in
/// the COUPLED layer from the solved cold loop, and it is selectable only while the pool source is
/// cycle-linked. On a manual pool the spec would reach the plate module unresolved and hard-drop
/// (`fromCycleUnresolved`); the selector prevents authoring that, and the engine's drop stays the
/// backstop for a hand-authored design file.
enum class JetDrive : uint8_t { Velocity, VolumetricFlow, FromCycle };

inline constexpr const char* toString(JetDrive d) {
  switch (d) {
    case JetDrive::Velocity: return "nozzleVelocity";
    case JetDrive::VolumetricFlow: return "volumetricFlow";
    case JetDrive::FromCycle: return "fromCycle";
  }
  return "nozzleVelocity";
}

/// E12β (D-E12-1..6) jet-impingement UI state — the AUTHORING surface for the RUNTIME-ONLY
/// cryo::FloodedJetSpec. Present ⇒ effectiveFloodedSpec() attaches a jet spec to the pool;
/// absent ⇒ NOT ONE BYTE of change (no design key, no input field, the pre-E12 flooded path).
///
/// PERSISTED as the app-owned `plate.jet` design-file block (E12β/2), read straight off the
/// document like `plate.transient` / `plate.meshImport`: cryo_core's DesignFile::PlateView does not
/// model it and cryo::plate::lowerDesign does not consume it (see the recorded CLI-lowering
/// deferral in the commit message). Load-authoritative — a design without the block CLEARS a stale
/// session jet, the ihsBlock/transient rule.
///
/// Defaults are E1's reference array (N = 9, d = 1 mm, pitch 5 mm, H = 4 mm — inside the 6.2·d
/// potential core, so no standoff derate) at 1 m/s. `target` defaults to a ZERO rect: the enable
/// action seeds it from the mesh footprint, because a zero-extent footprint stamps no face and the
/// engine would (correctly) drop the credit.
///
/// VALIDATION IS MINIMAL BY CONTRACT: finite shape values plus an integral jet count inside the
/// shared signed-32-bit authoring domain at the load boundary. The two-class envelope semantics
/// (transfer disclosure, hard drops, the cap and the floor) live in the engine and reach the user
/// as ITS warnings — this layer never duplicates or pre-empts them.
struct PlateJetUI {
  int jets{9};                    ///< Integral count N in [1, cryo::FLOODED_JET_COUNT_MAX].
  double nozzleDiameter{1e-3};    ///< Nozzle exit diameter d, m.
  double pitch{5e-3};             ///< Centre-to-centre jet pitch, m (square array cell).
  double standoff{4e-3};          ///< Nozzle-exit-to-plate standoff H, m.
  cryo::FloodedJetTarget target{};  ///< Footprint the credit applies inside (plate-local, m).
  JetDrive drive{JetDrive::Velocity};
  double nozzleVelocity{1.0};     ///< Nozzle-exit velocity Un, m/s (drive == Velocity).
  double volumetricFlow{1e-5};    ///< ARRAY-TOTAL volumetric flow, m³/s (drive == VolumetricFlow).
  /// E12γ (R7) ADVANCED field, riding the FromCycle drive ONLY: the recirculation ratio the
  /// resolver multiplies the cycle's liquid flow by, `Q = ṁ(1 − x_in)·CR / ρf(P_pool)`. Valid
  /// range [1, 10] — the same closed range all three design-file readers enforce, and an
  /// out-of-range or misplaced value is MALFORMED for the whole block (a CR the user did not mean
  /// resolves a WRONG FLOW, and the engine never sees CR at all).
  ///
  /// nullopt is NOT "1.0 written down": it is the absent key, and the resolver's own 1.0 floor
  /// (direct-fed, the conservative reading) applies. The distinction is kept because
  /// `cryo::plate::lowerDesign`'s reader keeps it, and the two readers are pinned EQUAL on the
  /// same bytes (cryostudio::design_lower_jet).
  std::optional<double> circulationRatio;
  /// D-E12-6 LABELED escape hatch: an explicit multiplier that BYPASSES the correlation (and every
  /// envelope test on its inputs) while keeping the same cap/floor and the same applied labeling.
  /// nullopt ⇒ the correlation path.
  std::optional<double> chfMultiplier;
};

/// E12γ (R7): the closed valid range for `PlateJetUI::circulationRatio`, mirroring the range
/// `cryo::plate::lowerDesign`'s reader enforces. Named here so the UI field's clamp, the design
/// reader's rejection and the panel's copy cannot drift apart silently.
inline constexpr double kJetCirculationRatioMin = 1.0;
inline constexpr double kJetCirculationRatioMax = 10.0;

struct PlateProgress {
  std::optional<double> pct;  ///< nullopt = indeterminate (web pct: null)
  std::string note;
};

/// E5γ (D-E5-6) solve-for-power UI session state. RUNTIME-ONLY — like the runtime `solveFor` on
/// PlateSimInput it derives, it is NEVER serialized into the design file (plateSectionToOjson
/// lists its keys explicitly, so this field is absent by construction ⇒ a saved design is
/// byte-identical whether the toggle is on or off). `label` is the designated HeatSourceRect
/// label (empty ⇒ no source designated); `maxJunctionTemp` is stored SI (K), edited in °C at the
/// units boundary. Mirror of src/store/plateInput.ts SolveForUiState / defaultSolveForUiState.
struct SolveForUiState {
  bool enabled{false};
  std::string label;
  double maxJunctionTemp{358.15};  ///< K (85 °C — a conservative silicon junction default)
};

/// Which mesh face carries the heat load (design v5, E4/P1): baked as a rotation at STL
/// import so that face lands at z-min. NegZ = identity. Mirrors the web LoadFace union.
enum class LoadFace : uint8_t { NegZ, PosZ, NegX, PosX, NegY, PosY };

inline constexpr const char* toString(LoadFace f) {
  switch (f) {
    case LoadFace::NegZ: return "-z";
    case LoadFace::PosZ: return "+z";
    case LoadFace::NegX: return "-x";
    case LoadFace::PosX: return "+x";
    case LoadFace::NegY: return "-y";
    case LoadFace::PosY: return "+y";
  }
  return "-z";
}

inline std::optional<LoadFace> loadFaceFromString(const std::string& s) {
  if (s == "-z") return LoadFace::NegZ;
  if (s == "+z") return LoadFace::PosZ;
  if (s == "-x") return LoadFace::NegX;
  if (s == "+x") return LoadFace::PosX;
  if (s == "-y") return LoadFace::NegY;
  if (s == "+y") return LoadFace::PosY;
  return std::nullopt;
}

/// Mesh-import transform params (design v5, E4/P1; mirrors the web MeshImportSettings).
/// Applied to optional embedded native project geometry, or to a newly imported STL.
/// hiddenBodies indexes the saved raw mesh's connected components; reimport remaps these
/// indices only when exact canonical geometry establishes component identity.
struct MeshImportSettings {
  LoadFace loadFace{LoadFace::NegZ};
  bool center{false};
  std::vector<int> hiddenBodies;
};

/// loadFace → the plate::rotateMesh90 (axis, turns) that brings that face's outward normal
/// to −z (the solver's base = z-min contract is untouched; the rotation moves the load face
/// there). Table pinned by the [F] contract (E4/P1) and by the marker test both sides:
/// -z→(x,0) +z→(x,2) -y→(x,1) +y→(x,3) +x→(y,1) -x→(y,3).
struct FaceRotation {
  cryo::plate::RotAxis axis{};
  int turns{0};
};
FaceRotation loadFaceRotation(LoadFace face);

/// Pure import derivation (web plateMeshState.ts deriveImportedMesh): rotate per loadFace →
/// splitComponents → visible = components not in hiddenBodies (out-of-range indices ignored
/// there, PRESERVED in the settings) → when center, translate ALL components (hidden too —
/// ghosts must line up) so the VISIBLE merged bbox is x/y-centered at 0 with z-min 0 →
/// merged = concat(visible) in component order; empty positions ⇔ nothing visible (the web
/// null). Component indices are stable across loadFace changes (exact-permutation rotation
/// never changes welding), so hiddenBodies survives a face change.
struct DerivedImport {
  std::vector<TriangleMesh> bodies;
  TriangleMesh merged;
};
DerivedImport deriveImportedMesh(const TriangleMesh& raw, const MeshImportSettings& s);

struct PlateResultPresentationProvenance {
  std::vector<HeatSourceRect> loadSources;
  std::optional<BoilingCorrelation> channelsCorrelation;
  /// From-cycle loop/TXV context captured by the accepted Plate solve.
  std::optional<PlateChannelCycleContext> channelCycleContext;
  /// E7ε: the bath fluid this solve ran, so the result titles honestly (empty ⇒ not a bath solve).
  std::string bathFluid;
  /// D-V4-8 (0.4.2 review MAJOR-1): true IFF this solve's POOL state came From cycle — a
  /// floodedPool run whose pool spec RESOLVED off the cycle loop (wettedMode FloodedPool +
  /// channels.source FromCycle + input.flooded present, which on that source branch requires a
  /// solved loop). The solve-for plate-local advisory keys on this; the channels-only
  /// `channelCycleContext` is mutually exclusive with a pool run and must NOT be used for it.
  /// A bath's pool state (bathPressure/bathTemp UI keys) NEVER comes from the cycle — and
  /// channels.source defaults to FromCycle — so a bath solve is always false here. Mirror of
  /// plateMeshState.ts poolFromCycle.
  bool poolFromCycle{false};
  /// E12β: true IFF the accepted run's pool spec CARRIED a jet array (input.flooded->jet). The
  /// input-side fact the result cannot supply: `solveForFloodedChf.jetApplied == false` means
  /// "no credit", which is the same value for "no jet authored" and "jet authored but DROPPED".
  /// The readout must tell those apart, so the presenter keys on this the way the solve-for
  /// advisory keys on `poolFromCycle` (D-V4-8). False on every jet-less run ⇒ no readout at all.
  bool jetRequested{false};
  /// E12β (review A2/A5): the chfMultiplier the accepted run AUTHORED, absent when it ran the
  /// correlation. The stash reports the multiplier the solve USED and whether the cap or the floor
  /// bound it, never WHOSE number was clamped — and describing a clamped authored override as "the
  /// correlation asked for more" is the exact C-3 misattribution the engine's own
  /// jetChfOverrideCapped / jetChfOverrideFloored split exists to kill. Mirror of
  /// plateMeshState.ts `jetOverride`.
  std::optional<double> jetOverride;
  /// Cold-loop duty that supplied a fixed coolant temperature for a forward uniform-h field.
  std::optional<double> fixedCoolantCycleDutyW{};
};

/// E18 / spec 2A (step 2A.2): the persisted `plate.generator` block, the parametric cold plate the
/// plate mesh was generated from. `spec` is set when the block reads as version 1
/// (cryo::plate::parseColdPlateSpec); otherwise `verbatim` holds the block's text, which the
/// writer emits unchanged and which nothing edits (the card is read-only). Compare blocks for
/// dirty, key and undo purposes through their written JSON (plateSectionToOjson), never through
/// ColdPlateSpec values: a Parallel spec does not keep firstPass through write and parse.
struct ColdPlateGeneratorBlock {
  std::optional<cryo::plate::ColdPlateSpec> spec;
  std::string verbatim;
};

struct PlateLabState {
  /// Derived solve geometry; native projects embed the raw import or direct mesh on save.
  std::shared_ptr<const TriangleMesh> mesh;
  std::optional<std::string> meshName;
  int meshTriangles{0};
  /// Mesh bounding box in meters: [min, max].
  std::optional<std::array<std::array<double, 3>, 2>> meshBounds;
  PlateMaterial material{};          ///< default {name:"Copper", k:390} set in app_state.cpp
  double hCoolant{6000};             ///< W/(m²·K)
  TcoolantMode tcoolantMode{TcoolantMode::FromCycle};
  double tcoolantManual{253.15};     ///< K (-20 °C)
  WettedMode wettedMode{};           ///< default internalChannels set in app_state.cpp
  std::optional<DiscretizationSpec> discretization;
  double voxelSize{1e-3};            ///< m
  LoadMap load{};                    ///< default single 30×30 mm 400 W "die" set in app_state.cpp
  std::shared_ptr<const PlateSimResult> result;
  /// Input snapshot paired with `result`; presentation must never mix in later edits.
  std::optional<PlateResultPresentationProvenance> resultPresentationProvenance;
  bool running{false};
  std::optional<PlateProgress> progress;
  /// meshName recorded in the most recently loaded design file when it differs from the
  /// session's current mesh; surfaced as a re-import hint. nullopt = no mismatch.
  std::optional<std::string> expectedMeshName;
  /// E1 per-channel simulation settings (persisted in design v3).
  PlateChannelsUI channels;
  /// floodedPool liquid level as a FRACTION of the solid z-extent, 0..1 (design v5, E4/P1).
  double floodLevel{0.5};
  /// floodedPool vapor-side Robin h above the level, W/(m²·K); 0 = adiabatic (design v5
  /// amendment, E4/P2). Serialized iff > 0 — the canonical form of 0 is an ABSENT key.
  double floodVaporH{0.0};
  /// E12β (D-E12-3) jet-impingement array on the pool. A PERSISTED plate-section field
  /// (`plate.jet`), lowered onto FloodedPoolSpec::jet by effectiveFloodedSpec() in floodedPool
  /// mode. Absent ⇒ no key, no runtime jet ⇒ byte-identical to a pre-E12 design AND to the
  /// byte-frozen jet-absent solve. Load-authoritative (a design without the block CLEARS it).
  std::optional<PlateJetUI> jet;
  /// E5γ solve-for-power UI session state (runtime-only; never serialized).
  SolveForUiState solveFor;
  /// E8/α (D-E8-1/8) meshed-IHS slab. A PERSISTED plate-section field (unlike the runtime-only
  /// solveFor/bath) — round-trips through the design file. Absent ⇒ byte-identical.
  std::optional<IhsBlockSpec> ihsBlock;
  /// E13/P0 (D-E13-9): source bodies + contact interfaces. PERSISTED plate-section arrays
  /// (`plate.sourceBodies[]`, `plate.interfaces[]`) — round-trip through the design file,
  /// load-authoritative. Empty ⇒ no key written, byte-identical.
  std::vector<SourceBodySpec> sourceBodies;
  std::vector<InterfaceSpec> interfaces;
  /// D-V4-2 grid-cell cap. A PERSISTED plate-section field. Absent ⇒ no cap (E19 no-cap; the
  /// frozen web engine keeps its 2,500,000 default). Sanitized at the store boundary (finite
  /// positive integer, floored). An explicit value is enforced as the web enforces it; the UI
  /// differs (native shows the field only while the key is present and clamps at the structural
  /// ceiling, web at 8M — see the controls panel).
  std::optional<int64_t> maxTotalCells;
  /// D-V4-7 solid-cell (solver-unknown) cap. A PERSISTED plate-section field. Absent ⇒ no cap (E19
  /// no-cap; the web keeps its 600,000 default). Sanitized at the store boundary (finite positive
  /// integer, floored). An explicit value is enforced as the web enforces it; the UI differs
  /// (native shows the field only while the key is present and clamps at the structural ceiling,
  /// web at 2M — see the controls panel).
  std::optional<int64_t> maxSolidCells;
  /// E9/α (D-E9-12): native-only transient run spec. A PERSISTED plate-section field
  /// (`plate.transient`) — absent ⇒ no transient config, byte-identical to a pre-E9 design.
  /// App-level mirror of cryo::plate::TransientSpec, lowered at the cryostudio seam (the cryo_plate
  /// PRIVATE boundary — see plate_transient_config.hpp). Load-authoritative (absent CLEARS stale).
  std::optional<PlateTransientConfig> transient;
  /// E9/α (D-E9-7): per-source power profiles, LABEL-keyed (Lane B's SourceProfile binding).
  /// Persisted riding each labeled load source's `powerProfile`. Empty ⇒ every source holds its
  /// static rect power. Load-authoritative (a design without them CLEARS a stale set).
  std::vector<PlateSourcePowerProfile> transientProfiles;
  /// E13/P2 (D-E13-17): the PERSISTED `plate.loop` block — loops of identical plates off ONE
  /// manifold inlet. Load-authoritative (absent CLEARS); presets clear; malformed ⇒ absent.
  /// Native-only (the web preserves the block raw, D-E13-19).
  std::optional<PlateLoopUI> loop;
  /// E13/P2 runtime (never serialized): the last accepted loop result. CLEARED by
  /// finishRunPlate/failRunPlate (a plain plate run supersedes a loop run).
  std::shared_ptr<const PlateLoopResult> loopResult;
  /// Branch-major flat index of the station `plate.result` currently ALIASES into `loopResult`
  /// (0 when absent). Moved by selectLoopStation without a re-solve.
  int loopStationSelected{0};
  /// Per-station presentation provenance, branch-major (each station's SCALED rects). Runtime.
  std::vector<PlateResultPresentationProvenance> loopStationProvenance;
  /// Mesh-import transform params (design v5, E4/P1) — see MeshImportSettings.
  MeshImportSettings meshImport;
  /// E18 / spec 2A: the PERSISTED `plate.generator` block, written after `meshImport` and before
  /// `geometry`, present IFF set (absent ⇒ no key ⇒ byte-identical). Load-authoritative (a design
  /// without the block CLEARS it). On open a supported block with no embedded geometry
  /// regenerates the mesh; embedded geometry wins over the parameters. Part of the plate
  /// authoring registry (copyPlateAuthoring + plateSectionToOjson), so the document key and undo
  /// see it.
  std::optional<ColdPlateGeneratorBlock> generator;
  /// E18 / spec 2A: runtime notice about the generator block (an embedded plate that differs
  /// from its parameters, an unsupported version, parameters that cannot be generated). UI
  /// state: never serialized. copyPlateAuthoring does not copy it and resets it on its target,
  /// so undo, redo, a cancelled edit and New all drop it.
  std::optional<std::string> generatorNotice;
  /// Import pipeline: the post-unit-scale raw mesh is embedded in native projects. This is the
  /// PRE-transform import the derivation re-runs from when meshImport changes, and the
  /// derived per-body split (ALL bodies, final translation applied — hidden ones included so
  /// the Geometry card can list them). rawImport null ⇒ non-import geometry (sample plate /
  /// legacy setPlateMesh); the card hides the body list.
  std::shared_ptr<const TriangleMesh> rawImport;
  std::vector<TriangleMesh> bodies;
  /// Durable geometry metadata; component names follow exact geometry through revisions.
  std::vector<std::string> geometryComponentNames;
  std::vector<GeometryUnresolvedBinding> geometryUnresolvedBindings;
  std::string geometryImportNotice;
  // Publication metadata is runtime only. Last completed immutable physics survives failed,
  // cancelled and obsolete attempts; opening another document clears it authoritatively.
  std::optional<uint64_t> resultInputRevision;
  std::optional<uint64_t> loopResultInputRevision;
  std::shared_ptr<const PlateSimResult> lastCompletedResult;
  std::optional<PlateResultPresentationProvenance> lastCompletedProvenance;
  std::optional<uint64_t> lastCompletedInputRevision;
  std::shared_ptr<const PlateLoopResult> lastCompletedLoopResult;
  std::optional<uint64_t> lastCompletedLoopInputRevision;
  bool preparing{false};
  std::optional<PlatePreparationReport> preparationReport;
  std::optional<uint64_t> preparationInputRevision;
  std::optional<std::string> creationMethodNotice; // runtime scope disclosure, never serialized
};

// --------------------------------------------------------------------------------------------
// E7δ parametric plate DESIGN presets (D-E7-16; mirror of src/domain/plate/designPresets.ts).
// --------------------------------------------------------------------------------------------

/// Top-seal box over a pot's open rim (mirror of designPresets.ts bathPotSeal). The 40×40×24 mm
/// LN2 pot reproduces the α-golden seal exactly.
PortRegion bathPotSeal(double px, double py, double pz, double wall);

/// A parametric design preset: a procedural mesh + the plate config + the channels-UI keys of the
/// preset's wetted mode. `wettedMode` is the discriminant — Bath reads the pot params + bath keys,
/// InternalChannels the waterblock params + channel keys, FloodedPool (E12β) the pool keys and the
/// optional jet array (its geometry is the procedural SAMPLE PLATE, not a parametric generator).
struct PlateDesignPreset {
  std::string id;
  std::string name;
  std::string description;
  std::string meshName;
  double px{0}, py{0}, pz{0}, wall{0}, floor{0};  ///< generateBathPotMesh params
  PlateMaterial material;
  WettedMode wettedMode{WettedMode::Bath};
  LoadMap load;
  BathFamily bathFamily{BathFamily::NucleatePool};
  std::string bathFluid;
  double bathPressure{101325};
  double bathTemp{194.7};
  std::string bathPouredBasis{"volume"};
  double bathPouredValue{1e-5};
  // E7ε vapor-loop discriminant (nucleatePool bath only): Closed seeds channels.bathLoop = Closed
  // (BATH_CONDENSER_ASSUMED). Default Open ⇒ byte-identical to every pre-ε bath preset.
  BathLoop bathLoop{BathLoop::Open};
  // E7β waterblock (Q-E7-3): populated when wettedMode == InternalChannels — the single straight-
  // through-channel mesh params + the channel config the store seeds. `chPhase` selects the march:
  // SinglePhase (default, fixed Water) or Supercritical (E7ζ, fixed R744 — the derive hardcodes the
  // fluid per phase, so no fluid field is needed).
  double wbX{0}, wbY{0}, wbZ{0}, wbChW{0}, wbChX0{0}, wbChX1{0}, wbChZ0{0}, wbChZ1{0};
  ChannelPhase chPhase{ChannelPhase::SinglePhase};
  double chInletTemperature{300}, chMdot{0}, chInletPressure{2e5};
  PortRegion chInlet{PortBox{}}, chOutlet{PortBox{}};
  // E12β FLOODED POOL (the third wettedMode arm): populated when wettedMode == FloodedPool. The
  // geometry is NOT procedural here — a pool preset names the PROCEDURAL SAMPLE PLATE
  // (cryo::plate::kSampleMeshName / generateSamplePlate), the one mesh the standalone lowering
  // rebuilds by itself, so a saved pool design stays solvable on the legacy CLI. The pool source
  // is seeded MANUAL (refrigerant + pressure below) so the preset is self-contained: a fromCycle
  // pool would need a solved builder graph before it could resolve at all.
  std::string poolRefrigerant;      ///< channels.refrigerantManual for the pool source.
  double poolPressure{0};           ///< channels.inletPressureManual, Pa (pool saturation state).
  double floodLevel{0.5};           ///< Liquid level as a fraction of the solid z-extent, 0..1.
  double floodVaporH{0};            ///< Vapor-space Robin h above the level, W/(m²·K); 0 = adiabatic.
  /// E12β (D-E12-3) the OPT-IN jet array a pool preset ships. Seeded UNCONDITIONALLY by
  /// loadPlateDesignPreset (the ihsBlock/transient authoritative-preset discipline), so loading a
  /// jet-less preset CLEARS a previously loaded preset's array instead of letting it ride through.
  std::optional<PlateJetUI> jet;
};

/// The shipped design presets (LN2 pot + dry-ice pot). Registry order mirrors the web.
const std::vector<PlateDesignPreset>& plateDesignPresets();

// --------------------------------------------------------------------------------------------
// AppState
// --------------------------------------------------------------------------------------------

/// Mirror of a React Flow Connection (onConnect input).
struct Connection {
  std::string source;
  std::string target;
  std::optional<std::string> sourceHandle;
  std::optional<std::string> targetHandle;
};

struct CycleRunRequest {
  SystemSpec spec;
  EngineJobToken token;
};

struct PlateRunRequest {
  PlateSimInput input;
  EngineJobToken token;
  /// The live Builder spec for a coupled flooded pool or a uniform-h From-cycle power search.
  /// The worker solves this graph at each trial duty. Commanded charge applies to pools only.
  std::optional<SystemSpec> coupledCycleSpec;
  std::optional<double> commandedChargeKg;
  /// E15/M0 (D-E15-4): the channels card's authored coolant, present IFF the run is single-phase
  /// with a non-default fluid; the submit seam hands it to SolverThread::submitPlateAuto whose
  /// prep builds the table. Absent ⇒ the shipped Water prep, byte-identical. Declared LAST.
  std::optional<CoolantFluidSpec> coolantFluid{};
};

/// E18 2E.2 (spec 2E "Validity"): what AppState::plateRunInputs() returns — every field of a
/// PlateRunRequest except the token, decided by the same rules beginRunPlate applies (beginRunPlate
/// builds its request from this value). 1C's submissionFingerprint field overload takes these four.
struct PlateRunInputs {
  PlateSimInput input;
  std::optional<SystemSpec> coupledCycleSpec;
  std::optional<double> commandedChargeKg;
  std::optional<CoolantFluidSpec> coolantFluid{};
};

/// E13/P2 (D-E13-17): the loop-of-plates run request. A SEPARATE path from PlateRunRequest (which
/// stays textually untouched — the absent ⇒ byte-identical proof) under the SAME
/// EngineJobKind::Plate admission and `activePlateInputRevision_` gate.
struct PlateLoopRunRequest {
  PlateLoopSpec spec;
  EngineJobToken token;
  /// Branch-major, one per station: the station's SCALED rects, so the results card prints the
  /// powers that station actually ran (never the template's).
  std::vector<PlateResultPresentationProvenance> stationProvenance;
  /// E15/M3 (D-E15-7(c)/10): the compiled Builder graph (ambient attached, exactly beginRunCycle's
  /// spec), present IFF the loop's sink is `fromCycle`. The worker's prep anchors the coolant
  /// table from it and the closure re-solves it per iterate. Absent ⇒ the shipped loop paths,
  /// byte-identical. Declared LAST.
  std::optional<SystemSpec> cycleSpec{};
};

// Creation is explicit. Readers, compatibility harnesses and history snapshots keep
// legacy absence semantics; the native shell can opt in after its readiness gate.
enum class PlateCreationPolicy { LegacyUniform, NativeQualifiedDefaults };
struct NativePlateCreationMethod {
  DiscretizationSpec discretization;
  std::optional<std::string> notice;
};
// Initial authored template policy only. Does not rewrite loaded/explicit requests or gate
// general engine capability; UI consumes this decision rather than duplicating its constants.
NativePlateCreationMethod nativePlateTemplateCreationMethod(const PlateSimInput&,const std::string& presetId);

/// E18 2A.7 ([F] amendment 2, rule A2'): one anchor of a coordinate the datum carry moves.
/// `axis` is the coordinate's world axis (0 x, 1 y, 2 z), `base` the coordinate's value when the
/// anchor was made and `anchor` the plate datum (bbox minimum) on that axis at that time. The
/// anchor GIVES, at a datum `d`, `base` when `d` equals `anchor` on its axis bit for bit, else
/// `base - (d - anchor)`.
struct PlateDatumCarryAnchor {
  int axis{0};
  double base{0.0};
  double anchor{0.0};
};
/// E18 2A.7 ([F] amendment 2, rule A2'): the anchors of one carried coordinate, oldest first.
struct PlateDatumCarryEntry {
  std::vector<PlateDatumCarryAnchor> anchors;
};
/// E18 2A.7 ([F] amendments A and 2): the session memo of carryPlateItemsWithDatum (loadmap.hpp),
/// which makes a coordinate return to its exact bits whenever it holds, at the current datum, a
/// value the memo has seen there. One entry per carried coordinate, in the carry's order.
/// Session state only: never saved, exported, snapshotted for undo, or part of any fingerprint or
/// document key. Cleared where the plate is replaced as a whole (setPlateMesh, importPlateMesh, a
/// document replace).
struct PlateDatumCarryMemo {
  std::vector<PlateDatumCarryEntry> entries;
};


class AppState {
 public:
  explicit AppState(PlateCreationPolicy = PlateCreationPolicy::LegacyUniform);
  ~AppState();
  AppState(const AppState&) = delete;
  AppState& operator=(const AppState&) = delete;

  // --- view ---
  AppView view{AppView::Builder};
  void setView(AppView v) { view = v; }

  // --- builder graph ---
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  std::optional<std::string> selectedNodeId;

  /// onNodesChange(position) analogue — never marks stale.
  void moveNode(const std::string& id, Vec2 position);
  /// onEdgesChange(remove) analogue — marks stale.
  void deleteEdge(const std::string& id);
  /// One edge per (source,sourceHandle) AND per (target,targetHandle): replaces existing.
  /// Edge id = `e{source}:{sourceHandle??'out'}-{target}:{targetHandle??'in'}`. Marks stale.
  void onConnect(const Connection& connection);
  /// Creates `{kind}-{counter++}` with defaultPartData, selects it, marks stale. Returns id.
  std::string addPart(PartKind kind, Vec2 position);
  /// Set (or clear, with nullopt) the routed-line spec on an edge. Deep-equal no-op guard
  /// (missing edge / unchanged spec ⇒ no stale re-flag). Marks stale on real change.
  void setEdgeLine(const std::string& edgeId, const std::optional<LineSpec>& line);
  /// Replace the node's data (the web Partial<PartData> patch collapsed — the caller copies
  /// current data and modifies fields; kind must be unchanged). Marks stale.
  void updateNodeData(const std::string& id, const PartData& data);
  void setSelectedNode(const std::optional<std::string>& id) { selectedNodeId = id; }
  /// Removes the node + its edges; clears selection if it pointed here. Marks stale.
  void deleteNode(const std::string& id);
  /// Empty graph; clears cycleResult/stale/compileErrors.
  void clearGraph();
  /// Bulk load (demo loader / tests): advances the node counter past supplied ids; clears
  /// cycleResult/stale/compileErrors.
  void setGraph(std::vector<PartNode> newNodes, std::vector<PartEdge> newEdges);

  // --- engine / simulation ---
  EngineCoordinator engineCoordinator;
  WorkerStatus workerStatus() const { return cryo::app::workerStatus(engineCoordinator); }
  bool cycleRunning() const {
    return engineCoordinator.active.has_value() &&
           engineCoordinator.active->kind == EngineJobKind::Cycle;
  }
  std::optional<std::string> workerError;
  std::vector<FluidInfo> fluids;
  void engineReady(std::vector<FluidInfo> list);      ///< web initEngine resolve
  void engineFailed(const std::string& message);      ///< web initEngine reject

  std::shared_ptr<const SystemResult> cycleResult;
  /// Monotonic ownership version for graph/ambient inputs captured by beginRunCycle().
  uint64_t cycleInputRevision{0};
  /// True when the graph changed after cycleResult was produced — results are stale.
  bool cycleStale{false};
  std::vector<std::string> compileErrors;
  std::map<std::string, SaturationDome> domes;  ///< keyed by refrigerant

  /// Bench-room air state (SI: K, RH fraction). Attached to every SystemSpec at run time;
  /// edited in the Inspector's Environment card. Changing it marks results stale.
  struct Ambient {
    double T{298.15};
    double relHumidity{0.45};
  };
  Ambient ambient;
  void setAmbient(std::optional<double> T, std::optional<double> relHumidity);

  /// runCycle phase 1: compileGraph(nodes, edges) → set compileErrors. On errors returns
  /// nullopt when compilation fails or another job owns the worker. On success attaches
  /// ambient and returns the spec plus its generation-owned claim.
  std::optional<CycleRunRequest> beginRunCycle();
  /// E18 2E.2 (spec 2E "Validity"): what beginRunCycle would compile, without the token:
  /// compileGraph(nodes, edges), with ambient attached to the spec when the graph compiles.
  /// CONST: no engine claim, and compileErrors is not written (beginRunCycle copies `errors`
  /// into it). beginRunCycle builds its request from this value.
  CompileOutput cycleRunInputs() const;
  /// runCycle success: only the owning token with a current captured input revision publishes
  /// result/domes/navigation; an obsolete owner releases without publishing.
  void finishRunCycle(const EngineJobToken& token, std::shared_ptr<const SystemResult> result,
                      std::map<std::string, SaturationDome> newDomes, bool stay);
  /// runCycle catch: error-shaped SystemResult (ok=false, message) only for a current captured
  /// input revision. An obsolete owner releases without publishing.
  void failRunCycle(const EngineJobToken& token, const std::string& message);

  // --- plate lab ---
  PlateLabState plate;
  /// Monotonic ownership version for every input captured by beginRunPlate().
  uint64_t plateInputRevision{0};
  PlateBackendJobModel plateBackendJob;
  /// E19 no-cap: the host memory one run may use, bytes (cryo/app/host_memory.hpp). RUNTIME-ONLY:
  /// not saved, not in the document key. nullopt (the default) means no memory admission, so app
  /// unit tests do not depend on the machine; the window and the solving CLIs set it from
  /// hostRunBudgetFromEnvironment(). plateInput() copies it onto every run.
  std::optional<std::uint64_t> hostMemoryBudget;
  /// E19 no-cap: work on the UI thread is bounded at this many grid cells: a cavity check before
  /// Run (the card, a preset load, apply) defers to Run above it. Not a run cap; Run always
  /// checks. A member so a test can lower it.
  std::int64_t kInteractiveGridCells{10'000'000};
  /// E18 2A.7 ([F] amendments A and 2): the anchors of the datum carry (PlateDatumCarryMemo).
  /// Written only by carryPlateItemsWithDatum; cleared by setPlateMesh, importPlateMesh and
  /// resetForDocumentReplace. Not in the undo history: an undo or a redo restores the plate's
  /// values and leaves this memo as it was, and the next carry finds the anchor that gives the
  /// restored value at the current datum, so the coordinate returns to its exact bits.
  PlateDatumCarryMemo plateDatumCarry;
  bool plateResultCurrent() const;
  bool plateLoopResultCurrent() const;
  /// Native panels edit typed plate fields directly; call once for each committed input edit.
  void markPlateInputChanged() { ++plateInputRevision; }
  void setPlateMesh(std::shared_ptr<const TriangleMesh> mesh, std::optional<std::string> name);
  /// E7δ: seed the plate slice (mesh + config + channels-UI bath keys) from a parametric design
  /// preset by id (mirror of the web loadPlateDesignPreset store action). Unknown id ⇒ no-op.
  void loadPlateDesignPreset(const std::string& id,
      PlateCreationPolicy = PlateCreationPolicy::LegacyUniform);
  /// STL import: unique exact component matches preserve names, visibility and source-body
  /// associations across filenames and triangle/component reorderings. Missing or changed
  /// associations become durable review records and block solving until explicitly resolved.
  /// Raw SI geometry is embedded on save; reopening needs no external source file.
  void importPlateMesh(std::shared_ptr<const TriangleMesh> mesh, const std::string& name);
  /// E18 / spec 2A (step 2A.3): "New cold plate". A user mutator (it marks through
  /// markUserEdit, so inside a transaction it is one undo step). Seeds the plate once from
  /// defaultColdPlateSpec(pattern) through setPlateMesh: wettedMode InternalChannels, Manual
  /// single-phase water at 300 K, 0.02 kg/s and 2e5 Pa, the derived inlet and outlet bands, a
  /// centred 20 x 20 mm 200 W "die" when the plate has no load, and the creation method of
  /// nativePlateTemplateCreationMethod (both patterns Uniform at 0.5 mm with a notice:
  /// "cold-plate-serpentine" by D-E18-5, "cold-plate-parallel" by E17 1D.9). Loads are not carried.
  void createColdPlate(cryo::plate::ColdPlatePattern pattern);
  /// E18 / spec 2A (step 2A.3): one committed generator edit. A user mutator (marks through
  /// markUserEdit). An invalid spec never replaces the plate: the validation error is returned
  /// and nothing changes. Otherwise the plate is regenerated through setPlateMesh (one
  /// plateInputRevision bump, no second one), the block and the derived port bands are assigned,
  /// and top- and bottom-face loads, the IHS block and analytic source bodies keep their offset
  /// from the plate centre (carryFootprintByCentre, D-E18-1); generatorNotice names loads that
  /// now overhang the plate and side-face loads that were not moved. wettedMode and the channel
  /// settings other than the ports are never touched. Under Uniform with InternalChannels the
  /// generalised void invariant (channelCount components for Parallel, 1 for Serpentine) runs,
  /// and a failure sets the failed-result refusal.
  std::optional<cryo::plate::ColdPlateSpecError> applyColdPlateGenerator(
      const cryo::plate::ColdPlateSpec& spec);
  /// E18 / spec 2A (step 2A.4): "Detach". A user mutator (marks through markUserEdit). Drops
  /// plate.generator and generatorNotice and keeps everything else: the mesh, its name, the loads
  /// and the ports, which become ordinary authored ports again (2B's tools return, starting from
  /// the derived bands). The solve input does not change; plateInputRevision still advances once,
  /// as for every authored plate write. Does nothing when no generator block is set.
  void detachColdPlateGenerator();
  /// E18 / spec 2A (step 2A.4): "Regenerate", offered when the plate differs from its parameters
  /// (an embedded mesh that loadDesign kept, or the procedural sample a design names). A user
  /// mutator (marks through markUserEdit). Rebuilds the plate from the readable block exactly as
  /// applyColdPlateGenerator does; both measure the footprint change from the mesh in place
  /// (E18 2A.7), so loads keep their offset from the centre of the plate they were placed on
  /// (carryFootprintByCentre, D-E18-1). Returns the validation error, and changes
  /// nothing, when the parameters cannot be generated; does nothing and returns nullopt when no
  /// readable block is set.
  std::optional<cryo::plate::ColdPlateSpecError> regenerateColdPlate();
  /// E18 / spec 2A (step 2A.4, E18 [F] ruling 35): the shell's sample staging (--plate-demo,
  /// --plate-use-sample). Makes the procedural sample the plate through setPlateMesh, except when
  /// a generator block is set and the plate already is the sample under its sentinel name: that
  /// is a design that names the sample and embeds no geometry, which loadDesign has staged, and
  /// staging it again would only drop the block. Then nothing changes and the block is kept and
  /// written back on save.
  void stageSamplePlate();
  /// E18 / spec 2A (step 2A.4): what the card shows and Run needs to know about the generator.
  struct ColdPlateGeneratorStatus {
    /// The block reads as version 1 (plate.generator->spec is set).
    bool readable{false};
    /// The plate is the one its parameters generate (no import, positions byte-equal).
    bool matchesParameters{false};
    /// The generalised void invariant's refusal on the current state (spec 2A: channelCount
    /// enclosed cavities for Parallel, one for Serpentine, with the bands as seals). Set only for
    /// a plate that matches its parameters, under Uniform with InternalChannels and both ports.
    std::optional<std::string> voidRefusal;
    /// E19 no-cap: the card's text when the check was deferred to Run (the grid is estimated
    /// above kInteractiveGridCells and is not voxelized here); voidRefusal is then empty.
    std::optional<std::string> voidCheckDeferred;
  };
  /// Derived from the current state alone (no cache, no history), so the card and Run agree after
  /// undo, redo and a change of the cell size or method. Generates the plate when a readable block
  /// is set and voxelizes it when the invariant applies. All false and empty without a generator.
  /// E19 no-cap: `atRun` is a Run's check (Run, the sweep, the window's transient Run): a grid
  /// over hostMemoryBudget holds, so the solve gives the memory refusal.
  ColdPlateGeneratorStatus coldPlateGeneratorStatus(bool atRun = false) const;
  /// Explicitly acknowledge a source-body remap (empty id acknowledges revised visibility).
  void resolveGeometryBinding(const std::string& bodyId);
  /// Preserve pending geometry review through an authored source-body rename or duplicate.
  /// Call after storing the body edit; retain the old review while that id still exists.
  void carryGeometryBindingReview(const std::string& oldId, const std::string& newId);
  bool hasUnresolvedGeometryBindings() const;
  /// UI transaction boundary: begin once per gesture, commit when the gesture ends. Authored
  /// physics writes must advance plateInputRevision (the existing store mutation contract).
  /// Unchanged frames reuse a snapshot; geometry names/review metadata are compared directly.
  /// History contains authored state and shared immutable geometry, never solver results.
  /// E17 1B.1: these are wrappers over the document history below (begin/commit/undo/redo/can*
  /// are beginDocumentEdit, commitDocumentEdit, undoEdit, redoEdit, canUndo and canRedo), so a
  /// marked graph edit inside the same transaction is part of the same step. cancelPlateEdit
  /// stays plate-only: it restores the plate fields the transaction began with and closes it.
  void beginPlateEdit();
  bool commitPlateEdit();
  void cancelPlateEdit();
  bool undoPlateEdit();
  bool redoPlateEdit();
  bool canUndoPlateEdit() const;
  bool canRedoPlateEdit() const;
  /// Lightweight diagnostics for regression/performance checks; no solver state participates.
  PlateEditHistoryStats plateEditHistoryStats() const;

  // --- document edit history (E17 1B.1, spec 1B "Undo and redo in every view") ---
  // One linear history for the whole design (graph, ambient and plate slices, and since 1B.2
  // the doc companion: the backing document's nodes, edges and workshop subtrees, and since
  // 1B.7 its plate subtree without the geometry value, copied only when docGeneration_ moved
  // and written back on restore, so an undo returns the saved bytes; 1B.3 adds the workshop
  // slice). The shell opens a transaction per frame and commits it when no gesture is in
  // progress. Headless paths open none, so nothing records.
  //
  // Recording rule: user mutators call markUserEdit themselves (moveNode, deleteNode,
  // deleteEdge, onConnect, addPart, updateNodeData, setAmbient, and first thing in the three
  // apply methods); derived writers never do (setEdgeLine, setGraph, routeSync, writeback,
  // finishRun*, the Plate Lab load mirror into a linked cold plate). A commit pushes one step
  // when a mark is set and the graph, ambient or workshop changed by value, or when the
  // authored plate changed (samePlateAuthoring, the Plate Lab rule, mark or not). The graph and
  // the plate are compared by value only past their cheap gates: the graph when
  // cycleInputRevision moved or its node ids, positions or edge ids changed; the plate when
  // plateInputRevision moved or samePlateMetadata fails. So every write of graph data advances
  // cycleInputRevision and every write of a persisted plate field advances plateInputRevision
  // (markPlateInputChanged), or joins samePlateMetadata (E17 1B.7, [F] ruling 49 H3). Any
  // other change refreshes the present state in place and pushes nothing; a plate write that
  // passes both plate gates is not even refreshed, and the next plate step's undo reverts it.
  //
  // History never feeds dirty: documentDirty() is the only dirty signal, and the history never
  // calls markDocumentSaved or markDocumentUnsaved. Every document replace (loadDesign,
  // newDesign) clears it; setGraph alone neither marks nor clears. Bounds: 64 undo steps,
  // 128 MiB of distinct geometry and 16 MiB of other slices (byte estimates fixed at capture).

  /// Open a transaction (no-op while one is open). Refreshes the present state in place first,
  /// so changes made outside any transaction never become part of the next step.
  void beginDocumentEdit();
  /// Close the open transaction. Returns true iff it pushed an undo step (which drops redo).
  bool commitDocumentEdit();
  /// Name the open transaction's step: the first label and the current view win. Outside a
  /// transaction it does nothing.
  void markUserEdit(const std::string& label);
  /// A transaction is open and carries a mark.
  bool hasPendingUserEdit() const;
  /// Commit the open transaction, then restore the state before the last step: plate first,
  /// then graph, ambient, workshop and doc slices, then the settle, then staleness once. Results
  /// are never revived: on a physics or plate change (RestoreReport) both input revisions
  /// advance and the cycle result, if any, is marked stale; a restored plate resets the plate
  /// result. A layout-only restore bumps nothing, so a running solve still publishes.
  RestoreReport undoEdit();
  /// Commit the open transaction (a new step drops the redo branch), then re-apply the last
  /// undone step.
  RestoreReport redoEdit();
  /// An undo step exists, or the open transaction would push one.
  bool canUndo() const;
  bool canRedo() const;
  /// Label of the step undoEdit / redoEdit would act on ("" when none).
  std::string undoLabel() const;
  std::string redoLabel() const;
  /// History identity of the present state: a pushing commit creates one, undo and redo restore
  /// the stored one, derived refreshes keep it, a document replace creates one. It is NOT a
  /// dirty signal (documentDirty() is).
  uint64_t documentEditSerial() const;
  EditHistoryStats editHistoryStats() const;

  /// Web setMeshImport: sanitizeMeshImport field rules on the merged patch, then re-derive
  /// from rawImport when present (the re-derivation also resets result — the merged solve
  /// mesh changed); without rawImport stores the settings only (they apply at the next
  /// import) and leaves the current mesh untouched. A changed hidden list also carries every
  /// plate-local item (ports, bath seal, loads, IHS block, analytic bodies, jet target) with the
  /// plate's bbox minimum, so each keeps its world position (carryPlateItemsWithDatum, D-E14-7,
  /// E18 2A.7).
  void setMeshImport(const MeshImportSettings& next);
  /// Refresh the plate-only mesh/datum after component tagging (or a tag-driven hide/show): a
  /// re-derive from rawImport with the current meshImport. Keeps imported component indices
  /// stable; does not advance the input revision itself.
  void refreshSourceBodyGeometry();
  /// E14 (D-E14-18, refuse loudly): a live import can leave NO plate geometry although a mesh is
  /// loaded — every visible component hidden or tagged as a source body. plateInput() is then
  /// nullopt exactly as with no mesh, so the run surfaces show THIS reason instead of "load a
  /// mesh". Empty when a plate mesh exists or nothing was imported.
  std::string emptyPlateImportReason() const;
  /// Pure plate-input derivation used by beginRunPlate and direct truth-table tests.
  std::optional<PlateSimInput> plateInput() const;
  /// Whether the selected inverse search needs the refrigeration cycle at each trial load.
  bool platePowerSearchUsesCycle() const;
  /// The first reason the active inverse search cannot be submitted, shared with its controls.
  std::optional<std::string> platePowerSearchBlocker() const;
  /// A detailed channel run needs resolvable ports and flow before its input can be lowered.
  std::optional<std::string> singlePhaseChannelSetupBlocker(bool transient) const;
  /// The inputs and routing beginRunPlate would submit, or nullopt for a refused submission.
  std::optional<PlateRunInputs> plateRunInputs() const;
  /// runPlate phase 1: nullopt when no mesh or another job owns the worker. Sets running +
  /// indeterminate progress and returns plateRunInputs() plus its generation-owned claim.
  /// E18 2A.4: also nullopt, with the refusal published as the failed plate.result, when a
  /// generated plate fails the void invariant (coldPlateGeneratorStatus().voidRefusal).
  std::optional<PlateRunRequest> beginRunPlate();
  std::optional<PlateRunRequest> beginPreparePlate();
  bool finishPreparePlate(const EngineJobToken&, PlatePreparationReport);
  /// Publish progress only while `token` owns the plate generation and its input revision matches.
  void setPlateProgress(const EngineJobToken& token, std::optional<double> pct,
                        const std::string& note,
                        std::optional<PlateBackendJobPhase> phase = std::nullopt);
  // Publication cancellation is generation scoped. A worker may finish its current atomic
  // solve, but that completion cannot replace the retained result or a newer job's result.
  bool cancelRunPlate(const EngineJobToken& token);
  /// The owner always releases; returns true only when its current input revision published.
  bool finishRunPlate(const EngineJobToken& token, std::shared_ptr<const PlateSimResult> result);
  /// Error-shaped PlateSimResult (ok=false, message) publishes only for a current input revision;
  /// the owner still clears progress/running and releases when obsolete.
  void failRunPlate(const EngineJobToken& token, const std::string& message);

  /// Tcoolant actually used by the plate sim (cycle low-stage Te or manual).
  double effectiveTcoolant() const;
  /// Total power of the current load map, W: rects plus source bodies (totalPlatePower).
  double totalLoad() const;
  /// E1: assemble the solver-facing ChannelFlowSpec from the UI state and the cycle result.
  /// nullopt when disabled, ports unset, or the source is unavailable.
  std::optional<ChannelFlowSpec> effectiveChannelSpec() const;
  /// E4: assemble the flooded-pool source from the shared channels source controls and cycle
  /// result. nullopt outside floodedPool mode or when the selected source is unavailable.
  /// chargeInverse is present only for a from-cycle source with both commanded compressor
  /// charge and a solved loop charge inventory.
  std::optional<FloodedPoolSpec> effectiveFloodedSpec() const;

  /// E9/β (D-E9β-6, NATIVE-ONLY — the transient orchestration has no web twin): the compiled
  /// cycle spec for a DYNAMIC-pool transient march. Present when wettedMode floodedPool ∧ the
  /// pool spec resolves (manual OR fromCycle — a manual pressure is the dynamic march's
  /// INITIAL condition, the attached graph still pumps the pool) ∧ the graph compiles; ambient
  /// attached exactly as beginRunPlate does. CONST: no engine claim, no state change — the
  /// transient pipeline stays outside the coordinator (recorded α posture).
  std::optional<SystemSpec> transientCycleSpec() const;
  /// E7δ: assemble the bath source (LN2 pot / dry-ice bath) from the channels UI bath keys.
  /// nullopt outside bath mode or when no seal is set (mirror of selectEffectiveBathSpec).
  std::optional<BathSpec> effectiveBathSpec() const;
  /// E1 "Apply to loop" (user decision 2026-07-05: duty Q + evapDP ONLY). Writes into the
  /// single cold-plate node (unlinks it); marks the cycle stale.
  struct ApplyResult {
    bool ok{false};
    std::string reason;
  };
  ApplyResult applyPlateToLoop();

  // --- E13/P2 loops of plates (D-E13-17) -----------------------------------------------------
  /// The engine-facing manifold inlet. FromCycle ⇒ loops[0].refrigerant/massFlow + state point
  /// '4' P/h + temperature = loops[0].Te (the FromCycle rule); Manual ⇒ the manual keys with
  /// enthalpy 0 and quality|temperature carried for the worker prep to resolve. nullopt ⇒
  /// unresolvable (no solved cycle / no p4 / non-positive ṁ or P).
  std::optional<PlateLoopInlet> effectiveLoopInlet() const;
  /// Why a loop run cannot start (nullopt ⇒ it can). The Loop card shows it as an ADVISORY; the
  /// run itself refuses. Strings are pinned by app_state_test.
  std::optional<std::string> loopRunBlocker() const;
  /// E18 2F.1: the secondary-loop issues of `plate.loop` (cryo::app::secondaryLoopIssues), with
  /// the context built from `cycleResult` and the cached graph compile. Empty without a loop block
  /// or without a sink. loopRunBlocker's secondary branch returns the first issue's text.
  std::vector<LoopIssue> secondaryLoopIssues() const;
  /// runPlateLoop phase 1: nullopt when loopRunBlocker() fires, the inlet does not resolve, or
  /// the coordinator refuses. Claims the SAME EngineJobKind::Plate slot as beginRunPlate.
  /// E18 2A.4: refuses a generated plate that fails the void invariant as beginRunPlate does.
  std::optional<PlateLoopRunRequest> beginRunPlateLoop();
  /// The owner always releases; publishes only for the captured input revision. On publish the
  /// HOTTEST station is selected and `plate.result` is ALIASED into it (shared_ptr aliasing).
  bool finishRunPlateLoop(const EngineJobToken& token,
                          std::shared_ptr<const PlateLoopResult> result);
  /// Error-shaped loop result (ok=false, message); publishes only for a current input revision.
  void failRunPlateLoop(const EngineJobToken& token, const std::string& message);
  /// Re-point `plate.result` (and its presentation provenance) at another station. Clamped to
  /// [0, stations); no re-solve, no revision bump.
  void selectLoopStation(int flatIndex);
  /// "Apply to loop" for a loop result: Q = totalDuty, evapDP = dPCommon into the single
  /// cold-plate node (unlink it). Refusal strings are byte-verbatim from applyPlateToLoop.
  ApplyResult applyPlateLoopToLoop();
  /// E15/M3 (D-E15-10): a SECONDARY loop result into the graph's single thermal Evaporator part:
  /// `mediumInletT = T_ret` and `mediumFlowCapacity = sinkCapacityRate` (`\dot m \bar c_p`),
  /// EXACTLY the realized values; the part's UA and every cold-plate node are untouched; marks the
  /// cycle stale (updateNodeData). Refuses without a converged secondary result that carries a
  /// capacity rate (an evaporatorUA or fromCycle sink), with no / multiple Evaporator parts. The
  /// DX apply paths above stay textually untouched (they serve DX cold plates).
  ApplyResult applySecondaryLoopToEvaporator();

  // --- workshop 3D (N8; contract in cryo/app/workshop_state.hpp, W1 implements) ---
  /// The workshop sub-store mirror. loadDesign reifies it via graph_io sanitizeWorkshop;
  /// serializeDesign writes it back via graph_io::patchWorkshop with the two-step guard
  /// (state == reify(doc subtree) ⇒ subtree untouched — unvisited designs stay
  /// byte-identical incl. the malformed-junk roundtrip fixture; else compare-then-write).
  /// syncToGraph(workshop, nodes, edges) runs only while the Workshop view is mounted (or
  /// from the pinned workshop CLI modes) — never inside loadDesign.
  WorkshopState workshop;

  // --- persistence ---
  /// v5 design JSON via the DesignFile backing document: graph/ambient/plate/workshop
  /// patched in place (graph_io), untouched sections byte-preserved. Mirrors serializeDesign
  /// key order. It PATCHES doc_ and advances docGeneration_: call it only where the bytes are
  /// the new saved file (a successful save, a CLI writing its output). A save that can fail goes
  /// through writeDesignWith; anything else that only needs the bytes uses serializeDesignCopy.
  std::string serializeDesign() const;
  /// E17 1B.7 ([F] ruling 49, K1): the bytes serializeDesign() would return now, made from a copy
  /// of the backing document. doc_ and docGeneration_ are not touched, so the undo history and
  /// every later save are exactly as if it had never run. 1A.4's autosave MUST use this and never
  /// serializeDesign(): an autosave must never patch the backing document (it amends ruling 36
  /// on that point). It still reads the state and doc_, so it runs on the UI thread, which hands
  /// the bytes to the writer's worker (ruling 36).
  std::string serializeDesignCopy() const;
  /// E17 1B.7 (K1): serializeDesign() made transactional on the backing document. Patches a copy
  /// of doc_, passes the bytes to `write`, and adopts the copy (doc_ and docGeneration_ then
  /// stand as serializeDesign() leaves them) only when `write` returns true. When it returns
  /// false or throws, doc_ and docGeneration_ are as they were, so documentDirty(), an undo and
  /// the next save see no trace of the attempt. saveDesignFileAtomic saves through it. Returns
  /// what `write` returned.
  bool writeDesignWith(const std::function<bool(const std::string& bytes)>& write) const;
  struct LoadResult {
    bool ok{false};
    std::string error;
  };
  /// DesignFile::open + graph reification (graph_io) + the designFile.ts/designAdoption.ts load rules (plate
  /// patch, expectedMeshName hint, ambient plausibility, counter advance, result/stale/
  /// selection reset). The opened document becomes the new backing document. With a live import
  /// whose name differs from the file's meshName the file's source-body `component` tags are
  /// released (the importPlateMesh rule, other door): they index a different mesh.
  LoadResult loadDesign(const std::string& json);

  // --- document state (E17 1A.1, spec 1A "Data model") ---
  /// One canonical JSON string of exactly what serializeDesign writes, in four named sections:
  /// graph (graph_io::graphKey, positions included), ambient, workshop
  /// (graph_io::workshopSectionToOjson) and plate (plateDocumentKey: the plate authoring key
  /// without the never-saved _solveFor and _geometryNotice; geometry enters as a pointer token,
  /// rawImport else mesh). A pure function of the document values: nothing is cached, and it
  /// never reads or bumps cycleInputRevision / plateInputRevision.
  std::string documentKey() const;
  /// Remember documentKey() as the saved state (and keep the saved geometry's identity so a
  /// recycled allocation address can never read clean). loadDesign and newDesign call it; the
  /// shell calls it after a successful save.
  void markDocumentSaved();
  /// Forget the saved state: documentDirty() is true until the next markDocumentSaved. For a
  /// recovered autosave, whose bytes were never saved to its own path. (A fresh AppState is not
  /// in this state: the constructor takes the baseline.)
  void markDocumentUnsaved();
  /// documentKey() != the key at the last markDocumentSaved (always true after
  /// markDocumentUnsaved and until the next markDocumentSaved). A freshly constructed AppState
  /// reads clean: the constructor takes the baseline, like newDesign. The tie that binds the design:
  /// documentDirty() equals (serializeDesign() != the bytes at the last save). Solver runs,
  /// view changes and selection changes do not change the key.
  bool documentDirty() const;
  /// Replace the open design with an empty one built under `creationPolicy`: nodes, edges,
  /// ambient, Workshop, the backing document and the plate authoring fields come from a fresh
  /// AppState; derived plate state (bodies, results, provenance) is dropped; revisions advance,
  /// job tokens and history reset, nodeCounter_ returns to 1. Like loadDesign it keeps
  /// engineCoordinator, fluids and plate.running, so a late finishRunPlate for a run started
  /// before the call is rejected. The new design reads clean (markDocumentSaved).
  void newDesign(PlateCreationPolicy creationPolicy);

 private:
  std::unique_ptr<DesignFile> doc_;  ///< backing document (document-preserving)
  /// E17 1B.2: advances whenever doc_ may have changed: serializeDesign (which patches it, hence
  /// mutable), loadDesign and newDesign (which replace it), and a history restore (which writes
  /// the doc companion back). The history copies doc_'s subtrees only when it moved.
  mutable uint64_t docGeneration_{0};
  /// E17 1B.1: the document undo history (always allocated; empty until the first begin).
  std::unique_ptr<DocumentHistory> history_;
  /// Shared body of undoEdit and redoEdit.
  RestoreReport restoreFromHistory(bool redo);
  int nodeCounter_{1};
  /// documentKey() at the last markDocumentSaved, taken at the end of construction; nullopt only
  /// after markDocumentUnsaved (no saved state: always dirty).
  std::optional<std::string> savedKey_;
  /// The geometry object the saved key's pointer token names (rawImport else mesh). Weak, so it
  /// keeps no memory alive; if it has expired the token's address may have been recycled and
  /// the document reads dirty even when the key strings match.
  std::weak_ptr<const TriangleMesh> savedGeometry_;
  bool savedHadGeometry_{false};
  /// The part of loadDesign's tail that only RESETS state (results, stale flags, selection,
  /// input revisions, job tokens, edit history), shared by loadDesign and newDesign. It adopts
  /// nothing: the caller has already installed the new nodes, edges, ambient, Workshop and
  /// doc_. It does not touch nodeCounter_ (newDesign sets it; loadDesign only raises it).
  void resetForDocumentReplace();
  uint64_t activeCycleInputRevision_{0};
  uint64_t activePlateInputRevision_{0};
  std::optional<PlateBackendJobToken> activePlateBackendToken_;
  void completePlateBackendPublication(const EngineJobToken&, const PlateSimResult*);
  /// E15/M3: the graph compile the fromCycle loop admission reads, cached on cycleInputRevision
  /// (loopRunBlocker is polled per frame by the Loop card; every physics-relevant graph edit
  /// advances the revision, so a stale cache is impossible by the header's own rule).
  mutable uint64_t loopCompileRevision_{~uint64_t{0}};
  mutable std::optional<CompileOutput> loopCompile_;
  const CompileOutput& compiledGraphForLoop() const;
  std::optional<PlateRunInputs> assemblePlateRunInputs(bool preparing, std::string* refusal) const;
  std::optional<PlateRunRequest> beginPlateJob(bool preparing);
  std::optional<PlateResultPresentationProvenance> activePlatePresentationProvenance_;
  /// E13/P2: the per-station provenance captured by beginRunPlateLoop, branch-major. Published
  /// into `plate.loopStationProvenance` by finishRunPlateLoop for the accepted revision.
  std::vector<PlateResultPresentationProvenance> activeLoopStationProvenance_;
  /// E13/P2: form `plate.result`'s alias into the SELECTED station of `plate.loopResult` (the
  /// shared_ptr aliasing constructor) and adopt that station's presentation provenance.
  void aliasSelectedLoopStation();
  /// E13/P2: drop the loop readout wherever `plate.result` is dropped (a loop result whose
  /// stations were solved on a superseded mesh/document must not keep printing).
  void resetLoopResult() {
    plate.loopResult.reset();
    plate.loopResultInputRevision.reset();
    plate.loopStationProvenance.clear();
    plate.loopStationSelected = 0;
  }
  void invalidateGraphInputs() {
    ++cycleInputRevision;
    ++plateInputRevision;
  }
  /// v0.5 (D-V5-1): the commanded charge (kg) of the cold loop's compressor for the coupled
  /// per-candidate chargeInverse — mirror of effectiveFloodedSpec's compressor source (the loop id
  /// IS the owning compressor id). nullopt when there is no solved cold loop or the compressor
  /// carries no positive commanded charge.
  std::optional<double> commandedChargeKgForColdLoop() const;
  /// Keep the addPart id counter ahead of externally supplied node ids (mirror of
  /// graphActions.ts allocator.observe).
  void advanceNodeCounter();
};

}  // namespace cryo::app
