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
//
// Steps 1B.2 (the doc companion) and 1B.3 (workshop) each add one member to DocumentSnapshot
// and one compare/restore arm in AppState; the history bookkeeping here does not change.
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

struct DocumentSnapshot {
  std::shared_ptr<const GraphSlice> graph;
  std::shared_ptr<const AmbientSlice> ambient;
  std::shared_ptr<const PlateSlice> plate;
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
/// Non-geometry byte estimate of an authored plate slice.
std::size_t estimatePlateBytes(const PlateLabState& authoring);

}  // namespace cryo::app
