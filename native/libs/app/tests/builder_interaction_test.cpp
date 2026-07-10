// ============================================================================================
// builder_interaction_test.cpp (labels cpu;app) — the cryo/app/builder_interaction.hpp state
// machine driving a REAL AppState. Pointer sequences (down/move/up), wheel/zoom, keys and the
// palette add are exercised end-to-end; graph mutations are asserted THROUGH the store (the
// interaction layer only picks the action). Ends with the N6.4 round-trip gate: build a ring via
// gestures -> serializeDesign -> loadDesign -> compileGraph both -> identical CompileOutput.
// ============================================================================================
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "cryo/app/builder_interaction.hpp"
#include "cryo/app/compile.hpp"
#include "golden.hpp"
#include "json_adapters.hpp"  // cryo::to_json(SystemSpec) — private core header on the include path

using namespace cryo;
using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

TextMeasurer stubMeasurer() {
  return [](const std::string& t, double sz) {
    return Vec2{0.5 * sz * static_cast<double>(t.size()), sz};
  };
}

bool approx(double a, double b, double eps = 1e-9) { return std::abs(a - b) < eps; }

PartNode makeNode(const std::string& id, PartKind kind, Vec2 pos) {
  PartNode n;
  n.id = id;
  n.position = pos;
  n.data = defaultPartData(kind);
  return n;
}

// Drive a full connect gesture (down on the source pin, up on the target pin) at the current view.
void gestureConnect(CanvasState& cs, AppState& app, const GraphLayout& g, const std::string& srcId,
                    const std::string& srcPin, const std::string& tgtId,
                    const std::string& tgtPin) {
  const NodeLayout* sn = findNode(g, srcId);
  const NodeLayout* tn = findNode(g, tgtId);
  const Vec2 s = flowToScreen(cs.view, findPin(*sn, srcPin)->pos);
  const Vec2 t = flowToScreen(cs.view, findPin(*tn, tgtPin)->pos);
  pointerDown(cs, app, g, s);
  pointerUp(cs, app, g, t);
}

// ---- wire creation + replacement + polarity normalization + invalid drops -------------------
void wireGestures() {
  auto measure = stubMeasurer();
  // out -> in creates the edge (id format e{src}:{sh}-{tgt}:{th}).
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {300, 0})},
                 {});
    CanvasState cs;  // identity view
    GraphLayout g = layoutGraph(app.nodes, measure);
    gestureConnect(cs, app, g, "compressor-1", "out", "condenser-1", "in");
    check(app.edges.size() == 1, "wire out->in creates one edge");
    check(app.edges[0].id == "ecompressor-1:out-condenser-1:in", "onConnect id format",
          app.edges.empty() ? "" : app.edges[0].id);
    check(app.cycleStale, "wiring marks the cycle stale (store rule)");
    check(cs.drag == DragKind::None && !cs.wire.has_value(), "gesture resets drag + clears draft");
  }
  // REPLACEMENT: a second edge from the SAME source handle replaces the first (store rule).
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {300, 0}),
                  makeNode("evaporator-1", PartKind::Evaporator, {0, 300})},
                 {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    gestureConnect(cs, app, g, "compressor-1", "out", "condenser-1", "in");
    gestureConnect(cs, app, g, "compressor-1", "out", "evaporator-1", "in");
    check(app.edges.size() == 1, "same source handle -> single edge after replacement");
    check(app.edges[0].target == "evaporator-1", "the newer edge survives the replacement");
  }
  // Polarity normalization: the drag STARTS at the target ('in') pin, releases on the 'out' pin.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {300, 0})},
                 {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    // start at condenser 'in' (input), release on compressor 'out' (output).
    gestureConnect(cs, app, g, "condenser-1", "in", "compressor-1", "out");
    check(app.edges.size() == 1, "reverse-drag still creates one edge");
    check(app.edges[0].id == "ecompressor-1:out-condenser-1:in",
          "output pin normalized to the source regardless of drag direction",
          app.edges.empty() ? "" : app.edges[0].id);
  }
  // Invalid: drop on the pane (empty space) discards.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0})}, {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    const Vec2 outScreen = findPin(g.nodes[0], "out")->pos;
    pointerDown(cs, app, g, outScreen);
    check(cs.drag == DragKind::Wire && cs.wire.has_value() && cs.wire->fromOutput,
          "pointerDown on the 'out' pin starts a wire from an output");
    pointerUp(cs, app, g, Vec2{5000, 5000});  // pane
    check(app.edges.empty(), "wire dropped on the pane is discarded");
  }
  // Invalid: drop on a SAME-polarity pin discards.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {300, 0})},
                 {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    gestureConnect(cs, app, g, "compressor-1", "out", "condenser-1", "out");  // out -> out
    check(app.edges.empty(), "same-polarity drop (out->out) is discarded");
  }
  // Self-loop is allowed (the compiler complains later, not the interaction layer).
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0})}, {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    gestureConnect(cs, app, g, "compressor-1", "out", "compressor-1", "in");
    check(app.edges.size() == 1, "self-loop wire is created");
    check(app.edges[0].id == "ecompressor-1:out-compressor-1:in", "self-loop id");
  }
  // Escape cancels an in-flight wire.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0})}, {});
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    pointerDown(cs, app, g, findPin(g.nodes[0], "out")->pos);
    check(cs.wire.has_value() && cs.drag == DragKind::Wire, "wire draft in flight");
    escapeKey(cs);
    check(!cs.wire.has_value() && cs.drag == DragKind::None, "escape cancels the wire draft");
  }
}

// ---- node selection + drag + pane click + pan -----------------------------------------------
void selectionAndDrag() {
  auto measure = stubMeasurer();
  // Press selects immediately; a result is not cleared and moves never mark stale.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {10, 10})}, {});
    auto res = std::make_shared<SystemResult>();
    res->ok = true;
    app.cycleResult = res;
    app.cycleStale = false;
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    const Rect& r = g.nodes[0].rect;
    pointerDown(cs, app, g, Vec2{r.x + r.w / 2, r.y + r.h / 2});
    check(app.selectedNodeId == std::optional<std::string>("compressor-1"),
          "node press selects immediately");
    check(cs.drag == DragKind::Node && cs.dragNodeId == "compressor-1", "node drag armed");
    check(app.cycleResult == res, "selecting does not clear an existing cycleResult");
    check(!app.cycleStale, "selecting does not mark the cycle stale");
    // Drag moves the node without marking stale.
    pointerMove(cs, app, g, Vec2{r.x + r.w / 2 + 25, r.y + r.h / 2 + 15});
    const PartNode& moved = app.nodes[0];
    check(approx(moved.position.x, 35.0) && approx(moved.position.y, 25.0),
          "node drag commits the new position (grab-offset preserved)");
    check(!app.cycleStale, "node moves never mark the cycle stale");
  }
  // Pane click clears BOTH node and edge selection.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0})}, {});
    app.setSelectedNode(std::string("compressor-1"));
    CanvasState cs;
    cs.selectedEdgeId = std::string("some-edge");
    GraphLayout g = layoutGraph(app.nodes, measure);
    pointerDown(cs, app, g, Vec2{5000, 5000});  // empty -> Pan
    check(cs.drag == DragKind::Pan, "empty-space press starts a pan");
    pointerUp(cs, app, g, Vec2{5000, 5000});    // no movement -> pane click
    check(!app.selectedNodeId.has_value(), "pane click clears node selection");
    check(!cs.selectedEdgeId.has_value(), "pane click clears edge selection");
  }
  // Pan accumulates and suppresses the pane click.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0})}, {});
    app.setSelectedNode(std::string("compressor-1"));
    CanvasState cs;
    GraphLayout g = layoutGraph(app.nodes, measure);
    pointerDown(cs, app, g, Vec2{500, 500});
    pointerMove(cs, app, g, Vec2{510, 520});  // delta (10,20)
    pointerMove(cs, app, g, Vec2{515, 525});  // delta (5,5)
    check(approx(cs.view.x, 15.0) && approx(cs.view.y, 25.0), "pan accumulates the screen delta");
    check(cs.dragMoved, "any movement sets dragMoved");
    pointerUp(cs, app, g, Vec2{515, 525});
    check(app.selectedNodeId == std::optional<std::string>("compressor-1"),
          "a moved pan does NOT fire the pane click (selection kept)");
  }
}

// ---- edge selection is Canvas-local + mutually exclusive with node selection ----------------
void edgeSelection() {
  auto measure = stubMeasurer();
  AppState app;
  app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                makeNode("condenser-1", PartKind::Condenser, {400, 0})},
               {});
  app.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
  app.setSelectedNode(std::string("compressor-1"));
  CanvasState cs;
  GraphLayout g = layoutGraph(app.nodes, measure);
  // Click a point on the edge in the inter-node gap.
  const auto ep = edgeEndpoints(g, app.edges[0]);
  const auto poly = smoothStepPolyline(ep->source, ep->sourceSide, ep->target, ep->targetSide);
  Vec2 mid{};
  for (const auto& p : poly)
    if (p.x > g.nodes[0].rect.right() + 10 && p.x < g.nodes[1].rect.x - 10) {
      mid = p;
      break;
    }
  pointerDown(cs, app, g, mid);
  check(cs.selectedEdgeId == std::optional<std::string>(app.edges[0].id),
        "clicking an edge selects it (Canvas-local)");
  check(!app.selectedNodeId.has_value(), "selecting an edge clears the node selection");
  check(cs.drag == DragKind::None, "edges are not draggable");
}

// ---- zoom: wheel cursor-invariance + clamps; controls zoomStep about center -----------------
void zooming() {
  // Wheel keeps the flow point under the cursor fixed.
  {
    CanvasState cs;
    cs.view = ViewTransform{30, 40, 1};
    const Vec2 cursor{200, 150};
    const Vec2 before = screenToFlow(cs.view, cursor);
    wheelZoom(cs, cursor, 1.0);
    const Vec2 after = screenToFlow(cs.view, cursor);
    check(approx(before.x, after.x) && approx(before.y, after.y),
          "wheelZoom keeps the flow point under the cursor fixed");
    check(approx(cs.view.zoom, std::pow(2.0, 0.2)), "wheelZoom zoom = old * 2^(0.2*steps)");
  }
  // Clamps at [0.2, 2.0].
  {
    CanvasState cs;
    cs.view = ViewTransform{0, 0, 1};
    wheelZoom(cs, Vec2{100, 100}, 50.0);
    check(approx(cs.view.zoom, kMaxZoom), "wheelZoom clamps up to 2.0");
    wheelZoom(cs, Vec2{100, 100}, -50.0);
    check(approx(cs.view.zoom, kMinZoom), "wheelZoom clamps down to 0.2");
  }
  // Controls zoomStep is about the canvas center.
  {
    CanvasState cs;
    cs.view = ViewTransform{10, 20, 1};
    const Vec2 canvas{800, 600};
    const Vec2 center{400, 300};
    const Vec2 before = screenToFlow(cs.view, center);
    zoomStep(cs, 1.2, canvas);
    check(approx(cs.view.zoom, 1.2), "zoomStep applies the factor");
    const Vec2 after = screenToFlow(cs.view, center);
    check(approx(before.x, after.x) && approx(before.y, after.y),
          "zoomStep keeps the canvas-center flow point fixed");
  }
}

// ---- delete key: node cascade + edge branch -------------------------------------------------
void deleteKeys() {
  auto measure = stubMeasurer();
  // Selected node -> deleteNode (store cascades edges + clears selection).
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {400, 0})},
                 {});
    app.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
    app.setSelectedNode(std::string("compressor-1"));
    CanvasState cs;
    deleteKey(cs, app);
    check(app.nodes.size() == 1 && app.nodes[0].id == "condenser-1", "deleteKey removed the node");
    check(app.edges.empty(), "deleteKey cascaded the incident edge (store)");
    check(!app.selectedNodeId.has_value(), "deleteKey cleared the node selection");
  }
  // No node selected, an edge selected -> deleteEdge + clear here.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {400, 0})},
                 {});
    app.onConnect(Connection{"compressor-1", "condenser-1", std::string("out"), std::string("in")});
    app.setSelectedNode(std::nullopt);
    CanvasState cs;
    cs.selectedEdgeId = app.edges[0].id;
    deleteKey(cs, app);
    check(app.edges.empty(), "deleteKey removed the selected edge");
    check(!cs.selectedEdgeId.has_value(), "deleteKey cleared the edge selection");
  }
}

// ---- palette add: scatter formula + selection -----------------------------------------------
void paletteScatter() {
  AppState app;
  CanvasState cs;
  cs.view = ViewTransform{100, 50, 2};  // non-identity: exercises screenToFlow
  const Vec2 canvas{800, 600};
  for (int n = 0; n < 9; ++n) {
    // Palette.tsx: center + ((n%3)-1)*48, ((floor(n/3)%3)-1)*40 screen px, then screenToFlow.
    const double sx = canvas.x / 2.0 + static_cast<double>((n % 3) - 1) * 48.0;
    const double sy = canvas.y / 2.0 + static_cast<double>(((n / 3) % 3) - 1) * 40.0;
    const Vec2 expected = screenToFlow(cs.view, Vec2{sx, sy});
    const std::string id = addPartFromPalette(cs, app, PartKind::Txv, canvas);
    const PartNode& added = app.nodes.back();
    check(approx(added.position.x, expected.x) && approx(added.position.y, expected.y),
          "palette scatter position n=" + std::to_string(n));
    check(app.selectedNodeId == std::optional<std::string>(id),
          "palette add selects the new node n=" + std::to_string(n));
  }
}

// ---- beginFrame consumes needFitView --------------------------------------------------------
void beginFrameFit() {
  auto measure = stubMeasurer();
  const Vec2 canvas{800, 600};
  // Non-empty graph -> fitViewTransform.
  {
    AppState app;
    app.setGraph({makeNode("compressor-1", PartKind::Compressor, {0, 0}),
                  makeNode("condenser-1", PartKind::Condenser, {400, 200})},
                 {});
    GraphLayout g = layoutGraph(app.nodes, measure);
    CanvasState cs;  // needFitView = true
    beginFrame(cs, g, canvas);
    const ViewTransform want = fitViewTransform(graphBounds(g), canvas);
    check(!cs.needFitView, "beginFrame clears needFitView");
    check(approx(cs.view.x, want.x) && approx(cs.view.y, want.y) && approx(cs.view.zoom, want.zoom),
          "beginFrame fits a non-empty graph");
  }
  // Empty graph -> identity.
  {
    CanvasState cs;
    cs.view = ViewTransform{123, 456, 1.7};  // dirty
    beginFrame(cs, GraphLayout{}, canvas);
    check(!cs.needFitView && approx(cs.view.x, 0.0) && approx(cs.view.y, 0.0) &&
              approx(cs.view.zoom, 1.0),
          "beginFrame resets an empty graph to the identity viewport");
  }
  // needFitView already false -> no change.
  {
    CanvasState cs;
    cs.needFitView = false;
    cs.view = ViewTransform{5, 6, 1.5};
    beginFrame(cs, GraphLayout{}, canvas);
    check(approx(cs.view.x, 5.0) && approx(cs.view.y, 6.0) && approx(cs.view.zoom, 1.5),
          "beginFrame is a no-op when needFitView is false");
  }
}

// ---- minimap drag pans the main view --------------------------------------------------------
void miniMapDragging() {
  CanvasState cs;
  cs.view = ViewTransform{100, 200, 1.5};
  MiniMapTransform mini;
  mini.scale = 0.4;
  miniMapDrag(cs, Vec2{20, 10}, mini);
  check(approx(cs.view.x, 100.0 - (20.0 / 0.4) * 1.5), "miniMapDrag pans x by (delta/scale)*zoom");
  check(approx(cs.view.y, 200.0 - (10.0 / 0.4) * 1.5), "miniMapDrag pans y by (delta/scale)*zoom");
}

// ---- N6.4 round-trip gate -------------------------------------------------------------------
void roundTripGate() {
  AppState app;
  CanvasState cs;  // identity view; no beginFrame refit
  const Vec2 canvas{800, 600};
  const std::string comp = addPartFromPalette(cs, app, PartKind::Compressor, canvas);
  const std::string cond = addPartFromPalette(cs, app, PartKind::Condenser, canvas);
  const std::string evap = addPartFromPalette(cs, app, PartKind::Evaporator, canvas);
  const std::string txv = addPartFromPalette(cs, app, PartKind::Txv, canvas);
  // Spread the parts so their pins do not occlude during gesture wiring.
  app.moveNode(comp, Vec2{0, 0});
  app.moveNode(cond, Vec2{300, 0});
  app.moveNode(txv, Vec2{300, 220});
  app.moveNode(evap, Vec2{0, 220});
  GraphLayout g = layoutGraph(app.nodes, stubMeasurer());
  // Wire the single-stage ring: compressor -> condenser -> txv -> evaporator -> compressor.
  gestureConnect(cs, app, g, comp, "out", cond, "in");
  gestureConnect(cs, app, g, cond, "out", txv, "in");
  gestureConnect(cs, app, g, txv, "out", evap, "in");
  gestureConnect(cs, app, g, evap, "out", comp, "in");
  check(app.edges.size() == 4, "round-trip: four edges wired via pointer gestures");

  const std::string json = app.serializeDesign();
  AppState app2;
  const auto lr = app2.loadDesign(json);
  check(lr.ok, "round-trip: loadDesign accepts the serialized design", lr.error);
  check(app2.nodes.size() == 4 && app2.edges.size() == 4,
        "round-trip: the second store carries the same graph");

  const CompileOutput o1 = compileGraph(app.nodes, app.edges);
  const CompileOutput o2 = compileGraph(app2.nodes, app2.edges);
  check(o1.errors == o2.errors, "round-trip: identical compile errors");
  check(o1.spec.has_value() == o2.spec.has_value(), "round-trip: identical spec presence");
  check(o1.spec.has_value(), "round-trip: the wired ring compiles to a spec (no errors)");
  if (o1.spec.has_value() && o2.spec.has_value()) {
    nlohmann::json j1;
    nlohmann::json j2;
    cryo::to_json(j1, *o1.spec);
    cryo::to_json(j2, *o2.spec);
    check(j1 == j2, "round-trip: canonical SystemSpec JSON is identical");
  }
}

void run() {
  wireGestures();
  selectionAndDrag();
  edgeSelection();
  zooming();
  deleteKeys();
  paletteScatter();
  beginFrameFit();
  miniMapDragging();
  roundTripGate();
}

}  // namespace

int main() {
  run();
  return exitCode();
}
