// ============================================================================================
// edit_history.hpp — the document undo history (E17 spec 1B, private to cryo_app).
//
// One linear history for the whole design, generalised from Plate Lab's PlateEditHistory. Each
// state is a DocumentSnapshot of immutable, shared slices; a slice that did not change reuses
// its pointer, so an entry costs only what moved. The slices are documentKey()'s sections:
//
//   graph    nodes + edges by value, with their value key (graph_io::graphKey, positions in)
//   ambient  the bench-room air state
//   plate    the authored plate fields, copied ONLY through copyPlateAuthoring (app_state.cpp,
//            via capturePlateAuthoring): the single plate registry, imported geometry shared
//   doc      (1B.2) the doc companion: copies of the backing document's "nodes", "edges" and
//            "workshop" subtrees, and since 1B.7 its "plate" subtree without the value of
//            plate.geometry. It is the byte backing of the graph, workshop and plate sections,
//            not a new section: it never makes a step and never enters documentKey(). It is
//            copied only when AppState's docGeneration_ moved (serializeDesign, loadDesign), so
//            idle frames copy nothing, and restore writes it back, so a node or a heat source an
//            undo re-adds returns at its old index with the keys the app does not model.
//
//   workshop (1B.3) the part transforms and tube routes (AppState::workshop.transforms and
//            .routes by value, in record order); selection and collisions stay out
//
// Steps 1B.2 (the doc companion) and 1B.3 (workshop) each added one member to DocumentSnapshot
// and one compare/restore arm in AppState; the history bookkeeping here does not change beyond
// counting each new slice's fixed byte estimate in the non-geometry budget. 1B.3 also adds
// settleWorkshopRoutes, which a restore runs so every restored state's edge lines match its
// routes, and moves the label helpers partNoun and nodeNoun here so the Workshop gesture marks
// (interaction.cpp) read like the Builder's. 1B.4 adds physicsKey, the layout-free identity a
// restore compares before against after to decide whether results go stale.
//
// Selection, cameras, collisions, results, revisions and nodeCounter_ never enter a snapshot.
// No clock and no randomness: every bound is a count or a byte estimate fixed at capture.
//
// AppState (app_state.cpp) owns capture, compare and restore, because they read AppState's
// private members and the plate registry; this file owns the entry stacks, the serial, the
// bounds and the statistics.
// ============================================================================================
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/app_state.hpp"

namespace cryo::app {

/// Builder graph slice. `key` is graph_io::graphKey(nodes, edges, includePositions=true), built
/// once at capture, so two slices compare by value without rebuilding either key.
struct GraphSlice {
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  std::string key;
  std::size_t bytes{0};  ///< byte estimate, fixed at capture
};

/// Ambient slice: the two persisted ambient numbers.
struct AmbientSlice {
  double T{0};
  double relHumidity{0};
  static constexpr std::size_t bytes = sizeof(double) * 2;
};

/// Plate slice: authored plate fields only (copyPlateAuthoring). Runtime result, progress,
/// provenance and the derived body meshes stay empty defaults; with a raw import the derived
/// solve mesh is dropped too (rebuilt on restore). Geometry is shared, never copied.
struct PlateSlice {
  PlateLabState authoring;
  std::size_t bytes{0};  ///< byte estimate WITHOUT geometry (geometry has its own budget)
};

/// Doc companion (1B.2): the backing document's top-level "nodes", "edges" and "workshop"
/// subtrees as they stood at the last docGeneration_ the state saw. nullopt = key absent (a
/// restore then erases the key, so a file that never had a workshop section gets none back).
///
/// 1B.7 ([F] ruling 49, U1): `plate` is the "plate" subtree with every member in its place
/// except that plate.geometry's value is a null placeholder. The geometry can be megabytes and
/// its bytes are rebuilt from the shared mesh: a restore keeps the geometry value the backing
/// document holds now, at the placeholder's position, and the next serializeDesign patches its
/// owned members from the restored mesh (patchGeometry), so a restored mesh writes its own
/// positions and the foreign keys of the geometry object stay. Without this the plate section's
/// unknown keys (of a deleted heat source, of a detached generator block) were lost when an
/// undo crossed a save.
struct DocSlice {
  std::optional<nlohmann::ordered_json> nodes;
  std::optional<nlohmann::ordered_json> edges;
  std::optional<nlohmann::ordered_json> workshop;
  std::optional<nlohmann::ordered_json> plate;  ///< 1B.7: geometry's value is a null placeholder
  std::size_t bytes{0};  ///< byte estimate, fixed at capture (plate counted without geometry)
};

/// Workshop slice (1B.3): the part transforms and tube routes, copied by value. No AppState
/// revision covers them, so a slice is compared by value (sameWorkshopValue) on every commit.
struct WorkshopSlice {
  OrderedRecord<PartTransform> transforms;
  OrderedRecord<TubeRoute> routes;
  std::size_t bytes{0};  ///< byte estimate, fixed at capture
};

struct DocumentSnapshot {
  std::shared_ptr<const GraphSlice> graph;
  std::shared_ptr<const AmbientSlice> ambient;
  std::shared_ptr<const WorkshopSlice> workshop;  ///< 1B.3
  std::shared_ptr<const PlateSlice> plate;
  std::shared_ptr<const DocSlice> doc;  ///< 1B.2: the byte backing of graph (and workshop)
};

/// One state of the document in the history. `label` and `view` describe the edit that
/// PRODUCED this state ("" for a baseline state); `serial` is its history identity.
struct HistoryEntry {
  DocumentSnapshot snapshot;
  std::string label;
  AppView view{AppView::Builder};
  uint64_t serial{0};
};

struct DocumentHistory {
  static constexpr std::size_t kMaxEntries = 64;                       // D-E17-3
  static constexpr std::size_t kMaxGeometryBytes = 128u * 1024u * 1024u;  // as trimPlateHistory
  static constexpr std::size_t kMaxOtherBytes = 16u * 1024u * 1024u;      // spec 1B, bounds

  /// The present state as of the last commit, restore or refresh; nullopt until the first
  /// begin after construction or a clear. Its serial is `serial` below.
  std::optional<HistoryEntry> current;
  /// The input revisions `current` was captured or refreshed at (the cheap idle-frame check).
  uint64_t currentCycleRevision{0};
  uint64_t currentPlateRevision{0};
  /// AppState::docGeneration_ as of `current`'s doc companion (1B.2): equal means the backing
  /// document has not been patched or replaced since, so nothing is copied or compared.
  uint64_t currentDocGeneration{0};

  /// The open transaction: the state at begin, its revisions, and the first mark.
  bool pending{false};
  HistoryEntry before;
  uint64_t pendingCycleRevision{0};
  uint64_t pendingPlateRevision{0};
  std::optional<std::string> markLabel;
  AppView markView{AppView::Builder};

  /// Older states (back = the state one undo restores) and undone states (back = next redo).
  std::vector<HistoryEntry> undo;
  std::vector<HistoryEntry> redo;

  /// documentEditSerial(): the identity of the present state. A pushing commit takes a fresh
  /// one from nextSerial; undo and redo restore the stored one; refreshes keep it.
  uint64_t serial{0};
  uint64_t nextSerial{0};

  EditHistoryStats stats;  ///< counters only; depths and bytes are filled by AppState

  /// The document was replaced: drop every state, the open transaction and its mark, and take
  /// a fresh serial. Counters and nextSerial survive, so a serial is never reused.
  void clear();
  /// Push `before` (the state the transaction began from) and make `after` the present state
  /// under a fresh serial. Drops the redo branch, then trims.
  void push(HistoryEntry before, HistoryEntry after);
  /// Drop the oldest undo states until at most kMaxEntries remain and both byte budgets hold
  /// (always keeping one undo state, as trimPlateHistory did).
  void trim();
  /// Distinct geometry bytes over the undo and redo states (rawImport, else mesh).
  std::size_t geometryBytes() const;
  /// Distinct non-geometry slice bytes over the undo and redo states, from the estimates.
  std::size_t otherBytes() const;
};

/// Capture the graph slice for `key` (graphKey of exactly these nodes and edges).
std::shared_ptr<const GraphSlice> captureGraphSlice(const std::vector<PartNode>& nodes,
                                                    const std::vector<PartEdge>& edges,
                                                    std::string key);
/// Cheap structural check for idle frames: same node ids and positions and same edge ids, in
/// order. No key is built. Data edits are caught by the caller's revision compare.
bool sameGraphShape(const GraphSlice& slice, const std::vector<PartNode>& nodes,
                    const std::vector<PartEdge>& edges);
/// Bitwise value compare (a NaN equals itself; -0 and +0 differ, as their dumps do).
bool sameAmbientValue(const AmbientSlice& slice, double T, double relHumidity);

/// Physics identity of the cycle's inputs (1B.4, spec 1B "Restore, staleness and solves"):
/// graph_io::graphKey(nodes, edges, includePositions=false), so node positions (layout) never
/// count, plus the two ambient numbers bitwise. Everything else a node or edge carries (data,
/// handles, lines) counts. A restore builds it before it writes anything and again after the
/// settle; a difference is a physics change, which marks results stale and advances the input
/// revisions. Equal keys mean a layout-only restore, which bumps nothing.
struct PhysicsKey {
  std::string graph;
  uint64_t ambientTBits{0};
  uint64_t ambientRelHumidityBits{0};
  bool operator==(const PhysicsKey&) const = default;
};
PhysicsKey physicsKey(const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges,
                      double ambientT, double ambientRelHumidity);
/// Non-geometry byte estimate of an authored plate slice.
std::size_t estimatePlateBytes(const PlateLabState& authoring);

/// Copy the workshop slice (1B.3) with its byte estimate (estimateWorkshopBytes).
std::shared_ptr<const WorkshopSlice> captureWorkshopSlice(
    const OrderedRecord<PartTransform>& transforms, const OrderedRecord<TubeRoute>& routes);
/// Value compare of the slice against the live records: same ids in the same order (order is
/// byte-relevant in a design file), same gauge ids and autoRouted flags, and every double
/// bitwise equal (-0 and +0 differ, a NaN equals itself), as the document key sees them. Not
/// PartTransform's or TubeRoute's operator==, which has the opposite answer on both. Builds no
/// key and copies nothing.
bool sameWorkshopValue(const WorkshopSlice& slice, const OrderedRecord<PartTransform>& transforms,
                       const OrderedRecord<TubeRoute>& routes);
/// Byte estimate of the two records: each struct, each id's length, each route's waypoints and
/// gauge id.
std::size_t estimateWorkshopBytes(const OrderedRecord<PartTransform>& transforms,
                                  const OrderedRecord<TubeRoute>& routes);

/// Settle the Workshop routes (1B.3): re-derive every routed edge's line from its stored route
/// and write it through AppState::setEdgeLine. Unlike workshop_cli.cpp's settleWorkshop it runs
/// WITHOUT syncToGraph (which is mount-only and would prune the routes of an edge a Builder
/// delete removed) and it NEVER re-routes: syncRoutesToEngine is called with
/// regenerateAutoRoutes=false ([F] ruling 35, a restore reproduces the routes its entry holds),
/// so the stored waypoints of an auto-routed tube are used as they are and setRoute (bound,
/// as the args require it) is never called. A local writeback bound to setEdgeLine,
/// syncRoutesToEngine at nowMs 0 with setCollisions bound to app.workshop, then flushAll.
/// Returns at once when app.workshop.routes is empty, so a design whose Workshop was never
/// opened is untouched.
/// Never marks. setEdgeLine is not quiet: a line it rewrites sets cycleStale and advances
/// cycleInputRevision and plateInputRevision; on a settled state it writes nothing.
void settleWorkshopRoutes(AppState& app);

/// Label nouns shared by the Builder and Workshop marks: "Compressor" -> "compressor", "Cold
/// plate" -> "cold plate"; acronyms keep their case ("TXV", "Cascade HX" -> "cascade HX").
/// nodeNoun finds the node by id and falls back to "part".
std::string partNoun(PartKind kind);
std::string nodeNoun(const std::vector<PartNode>& nodes, const std::string& id);

/// Copy the doc companion out of a backing document (1B.2), with its byte estimate.
std::shared_ptr<const DocSlice> captureDocSlice(const nlohmann::ordered_json& document);
/// True when the document's four subtrees equal the slice token for token: same keys in the
/// same order, same JSON types (an integer never equals a double) and bitwise-equal doubles, so
/// a reused slice writes back the exact bytes it was taken from. plate.geometry is compared by
/// presence and position only (1B.7: its value is not in the slice).
bool sameDocSlice(const DocSlice& slice, const nlohmann::ordered_json& document);
/// Write the slice back into the backing document: each present subtree replaces the key's
/// value (an existing key keeps its position), each absent one erases the key. The plate
/// subtree takes the document's present plate.geometry value into its placeholder (1B.7); when
/// the document has none the placeholder stays null, and serializeDesign replaces it in place
/// with the model's geometry or erases it when the model has no mesh.
void writeBackDocSlice(const DocSlice& slice, nlohmann::ordered_json& document);

}  // namespace cryo::app
