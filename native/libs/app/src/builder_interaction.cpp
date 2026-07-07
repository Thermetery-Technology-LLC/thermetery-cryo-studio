// ============================================================================================
// builder_interaction.cpp — Builder canvas interaction state machine (E3/N6.1, tier [O]).
//
// Pure, window-free event handlers per cryo/app/builder_interaction.hpp. Each handler decides
// WHICH AppState action a pointer gesture means (mirroring React Flow's default config as used
// by BuilderView.tsx); the graph-mutation rules themselves live in AppState (N5.0). The ImGui
// painter (apps/cryostudio/ui/builder/builder_canvas.cpp) only translates IO into these calls.
// ============================================================================================
#include "cryo/app/builder_interaction.hpp"

#include <algorithm>
#include <cmath>

namespace cryo::app {

namespace {

double clampD(double v, double lo, double hi) { return std::min(std::max(v, lo), hi); }

PartNode* findAppNode(AppState& app, const std::string& id) {
  for (auto& n : app.nodes)
    if (n.id == id) return &n;
  return nullptr;
}

}  // namespace

// --------------------------------------------------------------------------------------------
// Frame + pointer events
// --------------------------------------------------------------------------------------------

void beginFrame(CanvasState& cs, const GraphLayout& g, Vec2 canvasSize) {
  if (!cs.needFitView) return;
  cs.needFitView = false;
  if (g.nodes.empty()) {
    cs.view = ViewTransform{};  // RF default viewport (identity)
  } else {
    cs.view = fitViewTransform(graphBounds(g), canvasSize);  // padding 0.25, maxZoom 1
  }
}

void pointerDown(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt) {
  cs.lastPointerScreen = screenPt;
  cs.dragMoved = false;
  const HitResult hit =
      hitTest(g, app.edges, cs.view, screenPt, app.selectedNodeId, cs.selectedEdgeId);
  switch (hit.kind) {
    case HitResult::Kind::Pin: {
      const NodeLayout* n = findNode(g, hit.nodeId);
      const PinLayout* p = n ? findPin(*n, hit.pinId) : nullptr;
      WireDraft w;
      w.nodeId = hit.nodeId;
      w.pinId = hit.pinId;
      w.fromOutput = p ? p->isOutput : false;
      w.flowPos = p ? p->pos : screenToFlow(cs.view, screenPt);
      cs.wire = w;
      cs.drag = DragKind::Wire;
      break;
    }
    case HitResult::Kind::Node: {
      app.setSelectedNode(hit.nodeId);  // selection happens ON press (selectNodesOnDrag)
      cs.selectedEdgeId = std::nullopt;
      cs.drag = DragKind::Node;
      cs.dragNodeId = hit.nodeId;
      const Vec2 pf = screenToFlow(cs.view, screenPt);
      const PartNode* pn = findAppNode(app, hit.nodeId);
      cs.dragGrabOffset =
          pn ? Vec2{pn->position.x - pf.x, pn->position.y - pf.y} : Vec2{0.0, 0.0};
      break;
    }
    case HitResult::Kind::Edge: {
      cs.selectedEdgeId = hit.edgeId;
      app.setSelectedNode(std::nullopt);
      cs.drag = DragKind::None;  // edges are not draggable
      break;
    }
    case HitResult::Kind::None:
    default: {
      cs.drag = DragKind::Pan;  // click-vs-pan resolved at pointerUp via dragMoved
      break;
    }
  }
}

void pointerMove(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt) {
  (void)g;
  if (cs.drag == DragKind::None) return;
  const Vec2 delta{screenPt.x - cs.lastPointerScreen.x, screenPt.y - cs.lastPointerScreen.y};
  switch (cs.drag) {
    case DragKind::Pan:
      cs.view.x += delta.x;
      cs.view.y += delta.y;
      if (delta.x != 0.0 || delta.y != 0.0) cs.dragMoved = true;
      break;
    case DragKind::Node: {
      const Vec2 pf = screenToFlow(cs.view, screenPt);
      app.moveNode(cs.dragNodeId, Vec2{pf.x + cs.dragGrabOffset.x, pf.y + cs.dragGrabOffset.y});
      break;
    }
    case DragKind::Wire:
      if (cs.wire.has_value()) cs.wire->flowPos = screenToFlow(cs.view, screenPt);
      break;
    default:
      break;
  }
  cs.lastPointerScreen = screenPt;
}

void pointerUp(CanvasState& cs, AppState& app, const GraphLayout& g, Vec2 screenPt) {
  const DragKind d = cs.drag;
  if (d == DragKind::Wire && cs.wire.has_value()) {
    const HitResult hit =
        hitTest(g, app.edges, cs.view, screenPt, app.selectedNodeId, cs.selectedEdgeId);
    if (hit.kind == HitResult::Kind::Pin) {
      const NodeLayout* n = findNode(g, hit.nodeId);
      const PinLayout* p = n ? findPin(*n, hit.pinId) : nullptr;
      // Valid drop = a pin of OPPOSITE polarity; normalize so the OUTPUT pin is the source.
      if (p != nullptr && p->isOutput != cs.wire->fromOutput) {
        Connection c;
        if (cs.wire->fromOutput) {
          c.source = cs.wire->nodeId;
          c.sourceHandle = cs.wire->pinId;
          c.target = hit.nodeId;
          c.targetHandle = hit.pinId;
        } else {
          c.source = hit.nodeId;
          c.sourceHandle = hit.pinId;
          c.target = cs.wire->nodeId;
          c.targetHandle = cs.wire->pinId;
        }
        app.onConnect(c);  // store replaces per-handle occupants + marks stale
      }
      // Same polarity → discard.
    }
    // Non-pin drop (pane / node / edge) → discard.
    cs.wire = std::nullopt;
  } else if (d == DragKind::Pan) {
    if (!cs.dragMoved) {
      // pane click: clears both selections.
      app.setSelectedNode(std::nullopt);
      cs.selectedEdgeId = std::nullopt;
    }
  }
  // Node: moves were committed per-move; nothing further.
  cs.drag = DragKind::None;
  cs.dragMoved = false;
}

// --------------------------------------------------------------------------------------------
// Zoom / keys / palette
// --------------------------------------------------------------------------------------------

void wheelZoom(CanvasState& cs, Vec2 screenPt, double wheelSteps) {
  const double newZoom = clampD(cs.view.zoom * std::pow(2.0, 0.2 * wheelSteps), kMinZoom, kMaxZoom);
  const Vec2 flowUnder = screenToFlow(cs.view, screenPt);
  cs.view.x = screenPt.x - flowUnder.x * newZoom;
  cs.view.y = screenPt.y - flowUnder.y * newZoom;
  cs.view.zoom = newZoom;
}

void zoomStep(CanvasState& cs, double factor, Vec2 canvasSize) {
  const Vec2 center{canvasSize.x / 2.0, canvasSize.y / 2.0};
  const double newZoom = clampD(cs.view.zoom * factor, kMinZoom, kMaxZoom);
  const Vec2 flowCenter = screenToFlow(cs.view, center);
  cs.view.x = center.x - flowCenter.x * newZoom;
  cs.view.y = center.y - flowCenter.y * newZoom;
  cs.view.zoom = newZoom;
}

void deleteKey(CanvasState& cs, AppState& app) {
  if (app.selectedNodeId.has_value()) {
    app.deleteNode(*app.selectedNodeId);  // store cascades edges + clears selection
  } else if (cs.selectedEdgeId.has_value()) {
    app.deleteEdge(*cs.selectedEdgeId);
    cs.selectedEdgeId = std::nullopt;
  }
}

void escapeKey(CanvasState& cs) {
  cs.wire = std::nullopt;
  if (cs.drag == DragKind::Wire) cs.drag = DragKind::None;
}

std::string addPartFromPalette(CanvasState& cs, AppState& app, PartKind kind, Vec2 canvasSize) {
  const int n = static_cast<int>(app.nodes.size());  // BEFORE adding
  const double sx = canvasSize.x / 2.0 + static_cast<double>((n % 3) - 1) * 48.0;
  const double sy = canvasSize.y / 2.0 + static_cast<double>(((n / 3) % 3) - 1) * 40.0;
  const Vec2 flowPos = screenToFlow(cs.view, Vec2{sx, sy});
  return app.addPart(kind, flowPos);  // creates id, selects, marks stale
}

void miniMapDrag(CanvasState& cs, Vec2 miniDelta, const MiniMapTransform& mini) {
  cs.view.x -= (miniDelta.x / mini.scale) * cs.view.zoom;
  cs.view.y -= (miniDelta.y / mini.scale) * cs.view.zoom;
}

}  // namespace cryo::app
