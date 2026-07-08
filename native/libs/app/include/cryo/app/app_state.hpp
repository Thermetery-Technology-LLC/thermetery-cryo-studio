// ============================================================================================
// cryo/app/app_state.hpp — C++ mirror of the global app store contract (src/store/appStore.ts).
//
// [F]-ONLY CONTRACT FILE (E3/N5.0). State shape and ACTION RULES mirror the zustand store
// field-for-field; all state SI. UI-only unit conversion lives in cryo/app/units.hpp — never
// below the presentation boundary.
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
//                       → finishRunCycle(result, newDomes, stay) | failRunCycle(message)
//   web runPlate()    = beginRunPlate() → [solver: simulatePlate + progress callbacks]
//                       → setPlateProgress(pct, note)* → finishRunPlate(result) |
//                         failRunPlate(message)
//
// Graph-edit staleness rules (verbatim from appStore.ts — the ctest contract):
//   - node position moves and selection changes NEVER mark the cycle stale;
//   - node/edge removals, addPart, onConnect, updateNodeData DO;
//   - setEdgeLine deep-equal-no-ops (missing edge or unchanged spec: no stale re-flag, no
//     edges identity churn);
//   - setAmbient marks stale IFF a cycleResult exists;
//   - an error result from failRunCycle is NOT stale (produced from the current graph).
//
// Persistence: AppState owns a DesignFile backing document (document-preserving). loadDesign
// reifies nodes/edges out of it (graph_io); edits patch back in place on serializeDesign so
// sections the native app does not model in N5 (workshop transforms/routes until N8, unknown
// node/top-level fields) round-trip byte-losslessly.
// ============================================================================================
#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/props.hpp"  // SaturationDome, FluidInfo (types only — no CoolProp linkage)
#include "cryo/types.hpp"

namespace cryo {
class DesignFile;  // libs/core/src/design_file.hpp (private core header; impl-only include)
}

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// Enums (mirrors of the appStore.ts string unions)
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

enum class WorkerStatus : uint8_t { Booting, Ready, Busy, Error };

inline constexpr const char* toString(WorkerStatus s) {
  switch (s) {
    case WorkerStatus::Booting: return "booting";
    case WorkerStatus::Ready: return "ready";
    case WorkerStatus::Busy: return "busy";
    case WorkerStatus::Error: return "error";
  }
  return "booting";
}

enum class TcoolantMode : uint8_t { FromCycle, Manual };    ///< 'fromCycle' | 'manual'
enum class ChannelsSource : uint8_t { FromCycle, Manual };  ///< 'fromCycle' | 'manual'

// --------------------------------------------------------------------------------------------
// Plate-lab state (mirrors PlateChannelsUI / PlateLabState)
// --------------------------------------------------------------------------------------------

/// E1 per-channel simulation UI state. The solver-facing ChannelFlowSpec is assembled by
/// effectiveChannelSpec() — this holds only what the user set. Display/input only; no
/// property math lives here. Defaults verbatim from appStore.ts defaultChannelsUI.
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
};

struct PlateProgress {
  std::optional<double> pct;  ///< nullopt = indeterminate (web pct: null)
  std::string note;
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
/// Persisted INSTEAD of geometry (mesh positions are never serialized) and re-applied when
/// the named STL is re-imported. hiddenBodies = connected-component indices (deterministic
/// first-triangle order) excluded from the merged solve mesh and the bounding box.
struct MeshImportSettings {
  LoadFace loadFace{LoadFace::NegZ};
  bool center{false};
  std::vector<int> hiddenBodies;
};

struct PlateLabState {
  /// Session geometry — not serialized (v1 contract); shared_ptr for solver-thread handoff.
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
  double voxelSize{1e-3};            ///< m
  LoadMap load{};                    ///< default single 30×30 mm 400 W "die" set in app_state.cpp
  std::shared_ptr<const PlateSimResult> result;
  bool running{false};
  std::optional<PlateProgress> progress;
  /// meshName recorded in the most recently loaded design file when it differs from the
  /// session's current mesh; surfaced as a re-import hint. nullopt = no mismatch.
  std::optional<std::string> expectedMeshName;
  /// E1 per-channel simulation settings (persisted in design v3).
  PlateChannelsUI channels;
  /// floodedPool liquid level as a FRACTION of the solid z-extent, 0..1 (design v5, E4/P1).
  double floodLevel{0.5};
  /// Mesh-import transform params (design v5, E4/P1) — see MeshImportSettings.
  MeshImportSettings meshImport;
};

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

class AppState {
 public:
  AppState();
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
  WorkerStatus workerStatus{WorkerStatus::Booting};
  std::optional<std::string> workerError;
  std::vector<FluidInfo> fluids;
  void engineReady(std::vector<FluidInfo> list);      ///< web initEngine resolve
  void engineFailed(const std::string& message);      ///< web initEngine reject

  std::shared_ptr<const SystemResult> cycleResult;
  /// True when the graph changed after cycleResult was produced — results are stale.
  bool cycleStale{false};
  bool cycleRunning{false};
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
  /// nullopt (mirrors the web early return; cycleRunning untouched). On success attaches
  /// ambient to the spec, sets cycleRunning=true / workerStatus=Busy, returns the spec for
  /// the solver thread.
  std::optional<SystemSpec> beginRunCycle();
  /// runCycle success: result + newly fetched domes merge; cycleStale=false; view→Results
  /// unless stay; cycleRunning=false / workerStatus=Ready.
  void finishRunCycle(std::shared_ptr<const SystemResult> result,
                      std::map<std::string, SaturationDome> newDomes, bool stay);
  /// runCycle catch: error-shaped SystemResult (ok=false, message); NOT stale (produced from
  /// the current graph); cycleRunning=false / workerStatus=Ready.
  void failRunCycle(const std::string& message);

  // --- plate lab ---
  PlateLabState plate;
  void setPlateMesh(std::shared_ptr<const TriangleMesh> mesh, std::optional<std::string> name);
  /// runPlate phase 1: nullopt when no mesh (web early return). Sets running + indeterminate
  /// progress ("starting"); assembles PlateSimInput from state (Tcoolant = effectiveTcoolant,
  /// channels = effectiveChannelSpec or absent).
  std::optional<PlateSimInput> beginRunPlate();
  void setPlateProgress(std::optional<double> pct, const std::string& note);
  void finishRunPlate(std::shared_ptr<const PlateSimResult> result);
  /// Error-shaped PlateSimResult (ok=false, message), mirrors the web catch branch.
  void failRunPlate(const std::string& message);

  /// Tcoolant actually used by the plate sim (cycle low-stage Te or manual).
  double effectiveTcoolant() const;
  /// Total power of the current load map, W.
  double totalLoad() const;
  /// E1: assemble the solver-facing ChannelFlowSpec from the UI state and the cycle result.
  /// nullopt when disabled, ports unset, or the source is unavailable.
  std::optional<ChannelFlowSpec> effectiveChannelSpec() const;
  /// E1 "Apply to loop" (user decision 2026-07-05: duty Q + evapDP ONLY). Writes into the
  /// single cold-plate node (unlinks it); marks the cycle stale.
  struct ApplyResult {
    bool ok{false};
    std::string reason;
  };
  ApplyResult applyPlateToLoop();

  // --- persistence ---
  /// v4 design JSON via the DesignFile backing document: graph/ambient/plate patched in
  /// place (graph_io), untouched sections byte-preserved. Mirrors serializeDesign key order.
  std::string serializeDesign() const;
  struct LoadResult {
    bool ok{false};
    std::string error;
  };
  /// DesignFile::open + graph reification (graph_io) + the appStore.ts load rules (plate
  /// patch, expectedMeshName hint, ambient plausibility, counter advance, result/stale/
  /// selection reset). The opened document becomes the new backing document.
  LoadResult loadDesign(const std::string& json);

 private:
  std::unique_ptr<DesignFile> doc_;  ///< backing document (document-preserving)
  int nodeCounter_{1};
  /// Keep the addPart id counter ahead of externally supplied node ids (mirror of
  /// appStore.ts advanceNodeCounter).
  void advanceNodeCounter();
};

}  // namespace cryo::app
