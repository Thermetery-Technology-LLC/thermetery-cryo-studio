// ============================================================================================
// builder_layout_test.cpp (labels cpu;app) — the cryo/app/builder_layout.hpp geometry contract.
//
// Asserts MODEL relationships (not font-specific pixels — a fixed-advance stub measurer stands
// in for ImGui CalcTextSizeA): node min-width + width-grows-with-title; pin polarity/side/height
// for standard + cascadehx; hand-derived smoothStepPoints (4 branches); fitViewTransform vs the
// hand-computed getViewportForBounds (min/max zoom clamps); graphBounds; hitTest priority
// (pins/body/occlusion/edges, zoom scaling); miniMapFit contain math; nodeVisual byte-strings.
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/builder_layout.hpp"
#include "cryo/app/graph_types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;
using cryo::testing::fail;

namespace {

// Fixed-advance stub: width = 0.5 * fontSize * byteCount, height = fontSize (single line).
TextMeasurer stubMeasurer() {
  return [](const std::string& t, double sz) {
    return Vec2{0.5 * sz * static_cast<double>(t.size()), sz};
  };
}

PartNode makeNode(const std::string& id, PartKind kind, Vec2 pos) {
  PartNode n;
  n.id = id;
  n.position = pos;
  n.data = defaultPartData(kind);
  return n;
}

bool approx(double a, double b, double eps = 1e-9) { return std::abs(a - b) < eps; }
bool vApprox(Vec2 a, Vec2 b, double eps = 1e-9) {
  return approx(a.x, b.x, eps) && approx(a.y, b.y, eps);
}

void expectStr(const std::string& actual, const std::string& expected, const std::string& what) {
  check(actual == expected, what, "expected \"" + expected + "\" got \"" + actual + "\"");
}

void expectPoints(const std::vector<Vec2>& got, const std::vector<Vec2>& want,
                  const std::string& what) {
  if (got.size() != want.size()) {
    fail(what, "size " + std::to_string(got.size()) + " != " + std::to_string(want.size()));
    return;
  }
  for (std::size_t i = 0; i < want.size(); ++i) {
    if (!vApprox(got[i], want[i])) {
      fail(what, "point " + std::to_string(i) + " = (" + std::to_string(got[i].x) + "," +
                     std::to_string(got[i].y) + ") want (" + std::to_string(want[i].x) + "," +
                     std::to_string(want[i].y) + ")");
      return;
    }
  }
  check(true, what);
}

bool containsPoint(const std::vector<Vec2>& v, Vec2 p) {
  for (const auto& q : v)
    if (vApprox(q, p)) return true;
  return false;
}

// ---- nodeVisual: byte-verbatim strings ------------------------------------------------------
void nodeVisualStrings() {
  // Title suffix rule /-(\d+)$/.
  expectStr(nodeVisual(makeNode("compressor-3", PartKind::Compressor, {})).title, "Compressor 3",
            "title: numeric suffix");
  expectStr(nodeVisual(makeNode("coldplate", PartKind::Coldplate, {})).title, "Cold plate",
            "title: no suffix -> bare label");
  expectStr(nodeVisual(makeNode("cascadehx-1", PartKind::Cascadehx, {})).title, "Cascade HX 1",
            "title: cascade label");

  // compressor: chip = refrigerant, fig "<cm³> cm³/rev".
  {
    NodeVisual v = nodeVisual(makeNode("compressor-1", PartKind::Compressor, {}));
    check(v.chip.has_value() && *v.chip == "R290", "compressor chip = refrigerant");
    check(v.figs.size() == 1, "compressor one fig");
    expectStr(v.figs[0], "12 cm\xC2\xB3/rev", "compressor displacement fig");
    check(!v.isHx && !v.linked && !v.figHot, "compressor flags");
  }
  // empty refrigerant -> em dash chip.
  {
    PartNode n = makeNode("compressor-2", PartKind::Compressor, {});
    n.data = CompressorData{"", 12e-6, 48.0, 0.88, 0.02, 0.65, 0.1, std::nullopt};
    NodeVisual v = nodeVisual(n);
    check(v.chip.has_value() && *v.chip == "\xE2\x80\x94", "compressor empty refrigerant -> em dash");
  }
  // condenser: fig "UA <fmtUA>".
  expectStr(nodeVisual(makeNode("condenser-1", PartKind::Condenser, {})).figs[0], "UA 120 W/K",
            "condenser UA fig");
  // coldplate: fig fmtQ(Q) [hot]; linked -> extra "⇄ plate lab" fig (accent).
  {
    NodeVisual v = nodeVisual(makeNode("coldplate-1", PartKind::Coldplate, {}));
    check(v.figHot, "coldplate figHot");
    check(v.linked, "coldplate linked (default linkedToPlateLab true)");
    check(v.figs.size() == 2, "coldplate two figs when linked");
    expectStr(v.figs[0], "400 W", "coldplate Q fig");
    expectStr(v.figs[1], "\xE2\x87\x84 plate lab", "coldplate linked chip (native U+21C4)");
  }
  // txv / captube / cascadehx figs.
  expectStr(nodeVisual(makeNode("txv-1", PartKind::Txv, {})).figs[0], "SH 7 K", "txv superheat fig");
  expectStr(nodeVisual(makeNode("captube-1", PartKind::Captube, {})).figs[0],
            "\xE2\x8C\x80"
            "1.3 mm \xC3\x97 2.5 m",
            "captube diameter/length fig");
  {
    NodeVisual v = nodeVisual(makeNode("cascadehx-1", PartKind::Cascadehx, {}));
    check(v.isHx, "cascadehx isHx");
    check(v.figs.size() == 1, "cascadehx keeps a single UA fig");
    expectStr(v.figs[0], "UA 80 W/K", "cascadehx UA fig");
  }
}

// ---- node metrics: min-width + width grows with a long title --------------------------------
void nodeMetrics() {
  auto measure = stubMeasurer();
  // Short content -> min width honored (contentW == kNodeMinWidth, rect.w += 2*border).
  {
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Condenser, {0, 0})}, measure);
    check(g.nodes.size() == 1, "layout one node");
    check(approx(g.nodes[0].rect.w, kNodeMinWidth + 2.0 * kNodeBorder),
          "min-width honored (rect.w = 148 + 2*border)");
  }
  // A long title forces the head width past min-width -> wider node.
  {
    const std::string longId = "compressor-1234567890123456789";  // long numeric suffix
    GraphLayout g = layoutGraph(
        {makeNode("a", PartKind::Compressor, {0, 0}),
         makeNode(longId, PartKind::Compressor, {0, 0})},
        measure);
    check(g.nodes[1].rect.w > g.nodes[0].rect.w, "width grows with a long title");
    // Head-width driven: kIconSize + kHeadGap + titleW + 2*kHeadPadX (+ 2*border).
    const std::string title = nodeVisual(makeNode(longId, PartKind::Compressor, {})).title;
    const double titleW = 0.5 * kTitleFontPx * static_cast<double>(title.size());
    const double headW = kIconSize + kHeadGap + titleW + 2.0 * kHeadPadX;
    check(approx(g.nodes[1].rect.w, headW + 2.0 * kNodeBorder),
          "long-title node width = head width + 2*border");
  }
}

// ---- pins: polarity / side / heights --------------------------------------------------------
void pinLayout() {
  auto measure = stubMeasurer();
  // Standard: 'in' Left @50%, 'out' Right @50%.
  {
    GraphLayout g = layoutGraph({makeNode("c", PartKind::Compressor, {10, 20})}, measure);
    const NodeLayout& n = g.nodes[0];
    const PinLayout* in = findPin(n, "in");
    const PinLayout* out = findPin(n, "out");
    check(in && !in->isOutput && in->side == Side::Left, "'in' is input on the Left");
    check(out && out->isOutput && out->side == Side::Right, "'out' is output on the Right");
    check(in && vApprox(in->pos, Vec2{n.rect.x, n.rect.y + 0.5 * n.rect.h}),
          "'in' at left border @50% height");
    check(out && vApprox(out->pos, Vec2{n.rect.right(), n.rect.y + 0.5 * n.rect.h}),
          "'out' at right border @50% height");
  }
  // cascadehx: hot pair @34% (hot), cold pair @82%; cold-in RIGHT, cold-out LEFT (polarity!=side).
  {
    GraphLayout g = layoutGraph({makeNode("hx", PartKind::Cascadehx, {0, 0})}, measure);
    const NodeLayout& n = g.nodes[0];
    const PinLayout* hotIn = findPin(n, "hot-in");
    const PinLayout* hotOut = findPin(n, "hot-out");
    const PinLayout* coldIn = findPin(n, "cold-in");
    const PinLayout* coldOut = findPin(n, "cold-out");
    check(hotIn && !hotIn->isOutput && hotIn->hot && hotIn->side == Side::Left, "hot-in: in/hot/Left");
    check(hotOut && hotOut->isOutput && hotOut->hot && hotOut->side == Side::Right,
          "hot-out: out/hot/Right");
    check(coldIn && !coldIn->isOutput && !coldIn->hot && coldIn->side == Side::Right,
          "cold-in: INPUT on the RIGHT (polarity != side)");
    check(coldOut && coldOut->isOutput && !coldOut->hot && coldOut->side == Side::Left,
          "cold-out: OUTPUT on the LEFT (polarity != side)");
    check(hotIn && approx(hotIn->pos.y, n.rect.y + 0.34 * n.rect.h), "hot-in @34% height");
    check(hotOut && approx(hotOut->pos.y, n.rect.y + 0.34 * n.rect.h), "hot-out @34% height");
    check(coldIn && approx(coldIn->pos.y, n.rect.y + 0.82 * n.rect.h), "cold-in @82% height");
    check(coldOut && approx(coldOut->pos.y, n.rect.y + 0.82 * n.rect.h), "cold-out @82% height");
    check(hotIn && approx(hotIn->pos.x, n.rect.x), "hot-in on left border");
    check(coldIn && approx(coldIn->pos.x, n.rect.right()), "cold-in on right border");
  }
}

// ---- smoothStepPoints: 4 hand-derived branches ----------------------------------------------
void smoothStepPointCases() {
  // (a) Right -> Left, target to the RIGHT of source (simple 3-segment).
  expectPoints(smoothStepPoints({0, 0}, Side::Right, {100, 40}, Side::Left),
               {{0, 0}, {20, 0}, {50, 0}, {50, 40}, {80, 40}, {100, 40}}, "smoothStep (a) R->L right");
  // (b) Right -> Left, target to the LEFT of source (S around).
  expectPoints(smoothStepPoints({100, 0}, Side::Right, {0, 40}, Side::Left),
               {{100, 0}, {120, 0}, {120, 20}, {-20, 20}, {-20, 40}, {0, 40}},
               "smoothStep (b) R->L left (S)");
  // (c) same-side pair (Right -> Right), |delta| > offset (no gap offset).
  expectPoints(smoothStepPoints({0, 0}, Side::Right, {50, 40}, Side::Right),
               {{0, 0}, {20, 0}, {70, 0}, {70, 40}, {50, 40}}, "smoothStep (c) same-side");
  // (d) gap-offset case: sourcePosition == targetPosition and |delta| <= offset.
  expectPoints(smoothStepPoints({0, 0}, Side::Right, {0, 40}, Side::Right),
               {{0, 0}, {20, 0}, {20, 40}, {1, 40}, {0, 40}}, "smoothStep (d) gap-offset");
}

// ---- smoothStepPolyline: endpoints + a rounded corner ---------------------------------------
void polylineShape() {
  const auto poly = smoothStepPolyline({0, 0}, Side::Right, {100, 40}, Side::Left, 8);
  check(!poly.empty(), "polyline non-empty");
  check(vApprox(poly.front(), Vec2{0, 0}), "polyline starts at source");
  check(vApprox(poly.back(), Vec2{100, 40}), "polyline ends at target");
  // First bend at corner (50,0) starts at p1 = (50 - bendSize, 0) = (45,0) (bendSize=5).
  check(containsPoint(poly, Vec2{45, 0}), "polyline carries the getBend horizontal start (45,0)");
  check(poly.size() > 6, "polyline is denser than the corner points (bends flattened)");
}

// ---- fitViewTransform: hand-computed getViewportForBounds -----------------------------------
void fitView() {
  // maxZoom clamp: tight bounds want zoom 3.2, clamps to 1; centered => symmetric offsets cancel.
  {
    ViewTransform t = fitViewTransform(Rect{0, 0, 100, 100}, Vec2{600, 400});
    check(approx(t.zoom, 1.0) && approx(t.x, 250.0) && approx(t.y, 150.0),
          "fitView maxZoom clamp -> {250,150,1}");
  }
  // minZoom clamp: huge bounds want zoom 0.032, clamps to 0.2.
  {
    ViewTransform t = fitViewTransform(Rect{0, 0, 10000, 10000}, Vec2{600, 400});
    check(approx(t.zoom, 0.2) && approx(t.x, -700.0) && approx(t.y, -800.0),
          "fitView minZoom clamp -> {-700,-800,0.2}");
  }
  // Mid case: zoom 0.5, padding respected exactly (applied padding == required padding).
  {
    ViewTransform t = fitViewTransform(Rect{0, 0, 960, 640}, Vec2{600, 400});
    check(approx(t.zoom, 0.5) && approx(t.x, 60.0) && approx(t.y, 40.0),
          "fitView mid -> {60,40,0.5}");
  }
}

// ---- graphBounds ----------------------------------------------------------------------------
void bounds() {
  auto measure = stubMeasurer();
  check(vApprox(Vec2{graphBounds(GraphLayout{}).x, graphBounds(GraphLayout{}).y}, Vec2{0, 0}) &&
            approx(graphBounds(GraphLayout{}).w, 0.0),
        "empty graphBounds is the zero rect");
  GraphLayout g = layoutGraph({makeNode("a", PartKind::Condenser, {0, 0}),
                               makeNode("b", PartKind::Condenser, {400, 300})},
                              measure);
  Rect gb = graphBounds(g);
  check(approx(gb.x, 0.0) && approx(gb.y, 0.0), "bounds origin at the top-left node");
  check(approx(gb.w, 400.0 + g.nodes[1].rect.w) && approx(gb.h, 300.0 + g.nodes[1].rect.h),
        "bounds span to the bottom-right node's far corner");
}

// ---- hitTest --------------------------------------------------------------------------------
void hitTesting() {
  auto measure = stubMeasurer();
  const std::optional<std::string> noNode;
  const std::optional<std::string> noEdge;
  const ViewTransform identity;

  // Pin hit at the exact pin center.
  {
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0})}, measure);
    const Vec2 outPos = findPin(g.nodes[0], "out")->pos;
    HitResult h = hitTest(g, {}, identity, outPos, noNode, noEdge);
    check(h.kind == HitResult::Kind::Pin && h.nodeId == "a" && h.pinId == "out",
          "hitTest returns the 'out' pin");
  }
  // Body hit at the rect center; miss far away.
  {
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0})}, measure);
    const Rect& r = g.nodes[0].rect;
    HitResult body = hitTest(g, {}, identity, Vec2{r.x + r.w / 2, r.y + r.h / 2}, noNode, noEdge);
    check(body.kind == HitResult::Kind::Node && body.nodeId == "a", "hitTest body -> Node");
    HitResult miss = hitTest(g, {}, identity, Vec2{5000, 5000}, noNode, noEdge);
    check(miss.kind == HitResult::Kind::None, "hitTest empty space -> None");
  }
  // Occlusion: a node whose body covers a lower node's pin swallows the point.
  {
    GraphLayout base = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0})}, measure);
    const Vec2 outPos = findPin(base.nodes[0], "out")->pos;
    // Node "c" placed so its body rect covers a's 'out' pin; it is later in the array (on top).
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0}),
                                 makeNode("c", PartKind::Condenser, {outPos.x - 5, outPos.y - 5})},
                                measure);
    HitResult h = hitTest(g, {}, identity, outPos, noNode, noEdge);
    check(h.kind == HitResult::Kind::Node && h.nodeId == "c",
          "occluding body swallows the lower node's pin");
  }
  // Selected node is elevated above array order.
  {
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0}),
                                 makeNode("b", PartKind::Compressor, {0, 0})},
                                measure);
    const Rect& r = g.nodes[0].rect;  // a and b coincide
    const Vec2 c{r.x + r.w / 2, r.y + r.h / 2};
    HitResult top = hitTest(g, {}, identity, c, noNode, noEdge);
    check(top.kind == HitResult::Kind::Node && top.nodeId == "b",
          "later array node paints on top by default");
    HitResult sel = hitTest(g, {}, identity, c, std::optional<std::string>("a"), noEdge);
    check(sel.kind == HitResult::Kind::Node && sel.nodeId == "a",
          "selected node is elevated to the top");
  }
  // Edge hit/miss + zoom scaling of the tolerance.
  {
    GraphLayout g = layoutGraph({makeNode("a", PartKind::Compressor, {0, 0}),
                                 makeNode("b", PartKind::Condenser, {400, 0})},
                                measure);
    PartEdge e;
    e.id = "ea:out-b:in";
    e.source = "a";
    e.target = "b";
    std::vector<PartEdge> edges = {e};
    const auto ep = edgeEndpoints(g, e);
    check(ep.has_value(), "edge endpoints resolve");
    const auto poly = smoothStepPolyline(ep->source, ep->sourceSide, ep->target, ep->targetSide);
    // Pick a polyline vertex in the empty gap between the two nodes (x between a.right & b.left).
    Vec2 mid{};
    bool found = false;
    for (const auto& p : poly) {
      if (p.x > g.nodes[0].rect.right() + 10 && p.x < g.nodes[1].rect.x - 10) {
        mid = p;
        found = true;
        break;
      }
    }
    check(found, "found an edge vertex in the inter-node gap");
    HitResult onEdge = hitTest(g, edges, identity, mid, noNode, noEdge);
    check(onEdge.kind == HitResult::Kind::Edge && onEdge.edgeId == "ea:out-b:in",
          "hitTest on the edge -> Edge");
    // 10 flow px away, zoom 1 -> 10 screen px > 6 tolerance -> miss.
    HitResult off = hitTest(g, edges, identity, Vec2{mid.x, mid.y + 10}, noNode, noEdge);
    check(off.kind == HitResult::Kind::None, "10px off the edge at zoom 1 -> miss");
    // Pin radius scales with zoom: at zoom 2, radius = max(5*2,6)=10, so 8px screen is a hit.
    const Vec2 outPos = findPin(g.nodes[0], "out")->pos;
    ViewTransform z2;
    z2.zoom = 2.0;
    const Vec2 pinScreen = flowToScreen(z2, outPos);
    HitResult near2 =
        hitTest(g, edges, z2, Vec2{pinScreen.x + 8, pinScreen.y}, noNode, noEdge);
    check(near2.kind == HitResult::Kind::Pin && near2.pinId == "out",
          "pin radius scales up with zoom (8px hit at zoom 2)");
    // At zoom 1 the same 8px offset outside the body is beyond the 6px radius -> not a pin.
    const Vec2 pinScreen1 = flowToScreen(identity, outPos);
    HitResult near1 =
        hitTest(g, edges, identity, Vec2{pinScreen1.x + 8, pinScreen1.y}, noNode, noEdge);
    check(near1.kind != HitResult::Kind::Pin, "pin radius does not over-reach at zoom 1");
  }
}

// ---- miniMapFit -----------------------------------------------------------------------------
void miniMap() {
  MiniMapTransform m = miniMapFit(Rect{0, 0, 400, 300}, Vec2{kMiniMapW, kMiniMapH});
  check(approx(m.scale, 0.4), "miniMapFit scale (contain, 10% margin) = 0.4");
  check(approx(m.offset.x, 20.0) && approx(m.offset.y, 15.0), "miniMapFit centers the content");
  // The content center maps to the mini element center.
  const double cx = 200.0 * m.scale + m.offset.x;
  const double cy = 150.0 * m.scale + m.offset.y;
  check(approx(cx, kMiniMapW / 2) && approx(cy, kMiniMapH / 2),
        "content center maps to mini center");
}

void run() {
  nodeVisualStrings();
  nodeMetrics();
  pinLayout();
  smoothStepPointCases();
  polylineShape();
  fitView();
  bounds();
  hitTesting();
  miniMap();
}

}  // namespace

int main() {
  run();
  return exitCode();
}
