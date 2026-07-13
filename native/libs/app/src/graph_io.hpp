// ============================================================================================
// graph_io.hpp — reify the builder graph OUT of a DesignFile document and patch edits BACK in
// place, document-preserving (E3/N5.0). Lib-internal header (lives in src/, not the public
// include tree) — only app_state.cpp consumes it.
//
// Ports the reification half of src/store/designFile.ts parseDesignFile (node/edge sanitization)
// and the serialization half (serializeDesignFile's node/edge/ambient shape). The DesignFile
// already owns, at open() time: app/version validation, the UNKNOWN-KIND rejection and the
// missing-string-id rejection (exact web error strings), dangling-edge drop, per-edge
// data.line sanitization (cleanLineSpec), and the "Infinity" <-> +inf transform. graph_io does
// NOT duplicate any of that — it assumes an already-opened document (all node kinds known, all
// ids valid, edges non-dangling, lines cleaned) and only:
//   readGraph  — applies the sanitizeNode DEFAULTS-OVERLAY (known data keys of the right
//                primitive type, finite numbers except mediumFlowCapacity may be +inf; position
//                finite-or-0) to reify typed PartNode/PartEdge vectors, and reads raw ambient.
//   patchGraph — writes edited/added/removed nodes+edges back into the document IN PLACE:
//                existing objects are field-patched (never rebuilt — unknown/unmodelled keys
//                survive byte-for-byte), new ones appended with the web key order, removed ones
//                erased. The edge line <-> data.line mapping is owned here.
//   patchAmbient — writes ambient.{T,relHumidity}.
//
// SI throughout. See the cryo/types.hpp header block for the mirror conventions.
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo {
class DesignFile;
}

namespace cryo::app::graph_io {

/// Raw ambient block as it sits in the document (v2.1+). Plausibility clamping (T in
/// (200,350), RH in [0,1]) is the caller's job (app_state loadDesign) — graph_io stays raw so
/// the reifier does not silently substitute defaults. Absent members ⇒ the file had none.
struct AmbientRaw {
  std::optional<double> T;
  std::optional<double> relHumidity;
};

/// Result of reifying the graph out of an opened DesignFile. `ok`/`error` mirror the
/// sanitizeNode failure surface for defensiveness, but for a document that already passed
/// DesignFile::open() (kinds/ids validated there) they are always ok — the id/kind rejections
/// are owned by DesignFile, not here.
struct ReadResult {
  bool ok{true};
  std::string error;
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  AmbientRaw ambient;
};

/// Reify PartNode/PartEdge vectors from the (already-opened) document, applying the
/// sanitizeNode defaults-overlay to each node's data and reading the raw ambient block.
ReadResult readGraph(const cryo::DesignFile& df);

/// Patch `nodes`/`edges` back into the document in place: field-patch existing objects (matched
/// by id, unknown keys preserved), append new objects with the web key order, erase objects no
/// longer present. Byte-lossless when the vectors are unchanged from a preceding readGraph.
void patchGraph(cryo::DesignFile& df, const std::vector<PartNode>& nodes,
                const std::vector<PartEdge>& edges);

/// Patch the ambient block (creating it if absent).
void patchAmbient(cryo::DesignFile& df, double T, double relHumidity);

// --------------------------------------------------------------------------------------------
// N8 workshop section (contract in cryo/app/workshop_state.hpp; lane W1 implements in
// workshop_state.cpp or graph_io.cpp — W1's choice, declared here either way)
// --------------------------------------------------------------------------------------------

/// Reify + validate the `workshop` section (workshopState.ts sanitizeWorkshop, rules pinned
/// in workshop_state.hpp): malformed entries dropped SILENTLY; orphans (ids outside
/// nodeIds/edgeIds) dropped; unknown gaugeIds drop the route; autoRouted defaults to
/// waypoints.empty(). A missing/non-object section yields the empty section (v1 files).
WorkshopFileSection sanitizeWorkshop(const cryo::DesignFile& df,
                                     const std::vector<PartNode>& nodes,
                                     const std::vector<PartEdge>& edges);

/// Write the workshop state back with the TWO-STEP GUARD (pinned in workshop_state.hpp):
/// (a) if sanitizeWorkshop(doc-as-is, current graph) == section → subtree UNTOUCHED (keeps
/// unvisited designs byte-identical, incl. malformed-junk fixtures — design_roundtrip_test);
/// (b) else build desired = ojson {"transforms": {...}, "routes": {...}} (records in state
/// insertion order; transform objects {position, rotationY}; route objects {waypoints,
/// gaugeId, autoRouted}) and assign iff doc["workshop"] != desired (nlohmann numeric-aware
/// compare preserves original integer tokens on semantic equality).
void patchWorkshop(cryo::DesignFile& df, const WorkshopFileSection& section,
                   const std::vector<PartNode>& nodes, const std::vector<PartEdge>& edges);

}  // namespace cryo::app::graph_io
