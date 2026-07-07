// ============================================================================================
// cryo/app/builder_interaction.hpp — Builder canvas interaction state machine (E3/N6.1).
//
// [F]-ONLY CONTRACT FILE. Port modules must not edit it.
//
// Pure and window-free: every event handler is a function (CanvasState&, AppState&, layout,
// event data) -> mutations, so the full interaction contract is ctest-able. The ImGui canvas
// painter (apps/cryostudio/ui/builder/builder_canvas.cpp) only translates ImGui IO into these
// calls and draws the result — it makes NO interaction decisions of its own.
//
// The graph-mutation rules themselves (one-edge-per-handle replacement, delete cascades,
// staleness) live in AppState (ported + tested in N5.0) — this layer decides WHICH store
// action a pointer gesture means, mirroring React Flow's default interaction config as used
// by BuilderView.tsx (panOnDrag, zoomOnScroll, selectNodesOnDrag, connection mode strict,
// deleteKeyCode ['Delete','Backspace'], fitView-on-mount).
//
// Selection model: node selection lives in AppState.selectedNodeId (the Inspector reads it —
// web parity). EDGE selection is React-Flow-internal on the web and therefore lives HERE in
// CanvasState, not in the store. The two are mutually exclusive (selecting one clears the
// other, mirroring RF single-select with multi-select keys unused).
// ============================================================================================
#pragma once

#include <optional>
#include <string>

#include "cryo/app/app_state.hpp"
#include "cryo/app/builder_layout.hpp"
#include "cryo/app/graph_types.hpp"

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// State
// --------------------------------------------------------------------------------------------

enum class DragKind : uint8_t { None, Pan, Node, Wire };

/// An in-flight connection drag (RF connection line). Valid drop = a pin of OPPOSITE polarity
/// (strict mode out->in only, but the drag may START at either end); anything else discards.
struct WireDraft {
  std::string nodeId;
  std::string pinId;
  bool fromOutput{false};  ///< polarity of the ORIGIN pin
  Vec2 flowPos;            ///< current free end, flow coords (painter draws origin->here)
};

struct CanvasState {
  ViewTransform view;
  /// Web parity: BuilderView remounts on every tab switch into Builder and ReactFlow
  /// `fitView` refits then (uiPrefsStore.ts header documents the remount). The shell sets
  /// this on view activation; beginFrame() consumes it. Graph loads while ALREADY on the
  /// Builder tab do NOT refit (web: no remount) — do not "fix" this.
  bool needFitView{true};
  std::optional<std::string> selectedEdgeId;

  DragKind drag{DragKind::None};
  std::string dragNodeId;  ///< Node drag target
  Vec2 dragGrabOffset;     ///< node.position - pointerFlow at grab (flow units)
  std::optional<WireDraft> wire;
  Vec2 lastPointerScreen;
  /// Pan gestures: any nonzero movement suppresses the pane-click (d3-zoom clickDistance 0);
  /// pointer-up on an unmoved pane press IS the pane click (clears both selections).
  bool dragMoved{false};
};

// --------------------------------------------------------------------------------------------
// Frame + pointer events (screen coords are canvas-local px)
// --------------------------------------------------------------------------------------------

/// Consume needFitView: non-empty graph -> view = fitViewTransform(graphBounds, canvasSize)
/// (padding 0.25, maxZoom 1); empty graph -> identity (RF default viewport). Clears the flag.
void beginFrame(CanvasState& cs, const GraphLayout& g, Vec2 canvasSize);

/// Left button down. hitTest at screenPt decides (priority per builder_layout hitTest):
///   Pin  -> start Wire (draft origin = that pin; polarity recorded; flowPos = pin center)
///   Node -> app.setSelectedNode(id), selectedEdgeId cleared, start Node drag
///           (selection happens ON press — RF selectNodesOnDrag default true)
///   Edge -> selectedEdgeId = id, app.setSelectedNode(nullopt)
///   None -> start Pan (click-vs-pan resolved at pointerUp via dragMoved)
void pointerDown(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt);

/// Pointer motion while a button is held (no-op when drag == None).
///   Pan  -> view.x/y += screen delta; dragMoved |= delta != 0
///   Node -> app.moveNode(dragNodeId, screenToFlow(pt) + grabOffset) — per-move commit,
///           position moves never mark the cycle stale (store rule); no grid snap (web has none)
///   Wire -> wire->flowPos = screenToFlow(pt)
void pointerMove(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt);

/// Left button release.
///   Wire -> hitTest; if Pin with polarity OPPOSITE the origin: normalize so the OUTPUT pin is
///           the source — Connection{source, sourceHandle, target, targetHandle} —
///           app.onConnect (store replaces per-handle occupants + marks stale). Self-loops are
///           not rejected here (web has no isValidConnection; the compiler complains instead).
///           Any other drop discards the draft.
///   Pan  -> if !dragMoved: pane click — app.setSelectedNode(nullopt), selectedEdgeId cleared
///   Node -> nothing further (moves were committed per-move)
/// Always resets drag to None.
void pointerUp(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt);

// --------------------------------------------------------------------------------------------
// Zoom / keys / palette
// --------------------------------------------------------------------------------------------

/// Wheel zoom about the cursor: zoom *= 2^(0.2 * wheelSteps) clamped to [kMinZoom, kMaxZoom];
/// the flow point under screenPt stays fixed (d3-zoom wheel behavior; 0.2/step approximates
/// d3's default 100px-notch wheelDelta).
void wheelZoom(CanvasState& cs, Vec2 screenPt, double wheelSteps);

/// Controls buttons (RF <Controls/>): zoom about the canvas CENTER by `factor`
/// (buttons use 1.2 and 1/1.2), same clamp.
void zoomStep(CanvasState& cs, double factor, Vec2 canvasSize);

/// Delete/Backspace (BuilderView deleteKeyCode): selected node -> app.deleteNode (store
/// cascades edges + clears selection); else selected edge -> app.deleteEdge + clear here.
void deleteKey(CanvasState& cs, AppState& app);

/// Escape cancels an in-flight wire draft (RF cancels the connection drag).
void escapeKey(CanvasState& cs);

/// Palette add (Palette.tsx add()): n = app.nodes.size() BEFORE adding; screen point =
/// canvas center + deterministic scatter ((n%3)-1)*48 px, (floor(n/3)%3-1)*40 px; flow pos =
/// screenToFlow; app.addPart(kind, pos) (creates id, selects, marks stale). Returns the id.
std::string addPartFromPalette(CanvasState& cs, AppState& app, PartKind kind, Vec2 canvasSize);

/// Minimap drag (RF pannable): a drag of `miniDelta` px inside the minimap pans the main view
/// by the corresponding flow delta: view.x/y -= (miniDelta / mini.scale) * view.zoom.
void miniMapDrag(CanvasState& cs, Vec2 miniDelta, const MiniMapTransform& mini);

}  // namespace cryo::app
