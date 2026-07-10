// ============================================================================================
// cryo/app/builder_layout.hpp — pure geometry for the hand-rolled Builder node canvas (E3/N6).
//
// [F]-ONLY CONTRACT FILE (E3/N6.1). Port modules must not edit it.
//
// The web Builder (src/ui/builder/BuilderView.tsx) delegates canvas mechanics to React Flow;
// per plan decision D-E3-1 the native canvas is hand-rolled, so THIS header is the binding
// spec for the mechanics we re-implement. Where a rule mirrors React Flow behavior the source
// of truth is the vendored library itself:
//   node_modules/@xyflow/system/dist/esm/index.mjs   (getSmoothStepPath / getPoints / getBend,
//                                                     getViewportForBounds — transliterate 1:1)
// and where a rule mirrors OUR web code the sources are nodes.tsx / builder.css /
// BuilderView.tsx (metric constants below are lifted from builder.css verbatim).
//
// Coordinate spaces:
//   FLOW   — node.position units, THE persisted design-file numbers (identical to web).
//            Node sizes/pins/edge paths are computed in flow units (CSS px at zoom 1).
//   SCREEN — canvas-local pixels. screen = flow * zoom + (tx, ty).  (React Flow Viewport
//            {x, y, zoom} — the d3-zoom transform.)
//
// Node sizing: React Flow measures rendered DOM; natively we measure text through the
// TextMeasurer callback (ImGui CalcTextSizeA in-app; a fixed-advance stub in ctests). Node
// PROPORTIONS follow the builder.css box model via the constants below, but native sizes are
// NOT expected to byte-match DOM pixels — layout goldens (--dump-graph-layout) are native
// self-goldens against the embedded DejaVu atlas, not web-parity gates.
// ============================================================================================
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"

namespace cryo::app {

// --------------------------------------------------------------------------------------------
// Basic geometry
// --------------------------------------------------------------------------------------------

struct Rect {
  double x{0}, y{0}, w{0}, h{0};
  double right() const { return x + w; }
  double bottom() const { return y + h; }
};

/// React Flow Viewport mirror: screen = flow * zoom + (x, y).
struct ViewTransform {
  double x{0};
  double y{0};
  double zoom{1};
};

inline Vec2 flowToScreen(const ViewTransform& t, Vec2 p) {
  return {p.x * t.zoom + t.x, p.y * t.zoom + t.y};
}
inline Vec2 screenToFlow(const ViewTransform& t, Vec2 p) {
  return {(p.x - t.x) / t.zoom, (p.y - t.y) / t.zoom};
}

/// Interactive zoom clamp (ReactFlow props minZoom/maxZoom, BuilderView.tsx:98-99).
inline constexpr double kMinZoom = 0.2;
inline constexpr double kMaxZoom = 2.0;

/// (width, height) of a text run at a font size, flow units. In-app: ImGui CalcTextSizeA on
/// the embedded UI font. In ctests: any deterministic stub (e.g. 0.55*size per char, height =
/// size) — tests assert MODEL relationships, not font-specific numbers.
using TextMeasurer = std::function<Vec2(const std::string& text, double fontSizePx)>;

// --------------------------------------------------------------------------------------------
// Node visuals (nodes.tsx content model — what each card displays, pre-measured for layout)
// --------------------------------------------------------------------------------------------

/// Pure projection of a PartNode onto its card strings (nodes.tsx per-kind bodies; formatting
/// via cryo/app/units.hpp verbatim: fmt/fmtUA/fmtQ/fmtK/fmtMm/toCm3):
///   compressor: chip = refrigerant (empty -> "—"), fig "<cm³> cm³/rev"   (fmt(toCm3(d),1))
///   condenser / evaporator / cascadehx: fig "UA <fmtUA(UA,0)>"
///   coldplate:  fig fmtQ(Q) [hot]; linked -> extra "⇄ plate lab" fig [accent]
///               (web says "⛓ plate lab"; DejaVu Sans lacks U+26D3 CHAINS, so the native
///               string substitutes U+21C4 — documented N6 display deviation)
///   txv:        fig "SH <fmtK(superheat)>"
///   captube:    fig "⌀<fmtMm(diameter,2)> × <fmt(length,2)> m"
/// Title (nodes.tsx nodeTitle): trailing /-(\d+)$/ of the id appended to the kind label —
/// "compressor-3" -> "Compressor 3"; no numeric suffix -> bare label.
struct NodeVisual {
  std::string title;
  std::optional<std::string> chip;  ///< compressor refrigerant pill
  std::vector<std::string> figs;    ///< body figures, display order
  bool figHot{false};               ///< first fig tinted --hot (coldplate Q)
  bool linked{false};               ///< coldplate linkedToPlateLab (last fig is the ⛓ chip, accent)
  bool isHx{false};                 ///< cascadehx: three-row HOT/UA/COLD body instead of figs row
};
NodeVisual nodeVisual(const PartNode& node);

// --------------------------------------------------------------------------------------------
// Node metrics (builder.css .part-node box model, flow units)
// --------------------------------------------------------------------------------------------

inline constexpr double kNodeMinWidth = 148;   // .part-node min-width
inline constexpr double kNodeBorder = 1;       // border (selected ring is paint-only, no layout)
inline constexpr double kNodeRadius = 8;       // var(--radius)
inline constexpr double kHeadPadTop = 7, kHeadPadX = 10, kHeadPadBottom = 5;  // __head padding
inline constexpr double kHeadGap = 7;          // icon-title gap
inline constexpr double kIconSize = 18;        // PartIcon default
inline constexpr double kBodyPadTop = 6, kBodyPadX = 10, kBodyPadBottom = 8;  // __body padding
inline constexpr double kBodyGap = 6;          // fig gap (standard body, horizontal)
inline constexpr double kHxRowGap = 3;         // __body--hx vertical gap
inline constexpr double kTitleFontPx = 12;     // .part-node font-size (title inherits)
inline constexpr double kFigFontPx = 11.5;     // .fig
inline constexpr double kFigLinkedFontPx = 10.5;  // .fig--linked (coldplate ⇄ chip)
inline constexpr double kChipFontPx = 11;      // .fluid-chip
inline constexpr double kChipPadX = 8, kChipPadY = 1, kChipBorder = 1;  // .fluid-chip pill
inline constexpr double kHxSideFontPx = 10;    // .hx-side
inline constexpr double kPinRadius = 5;        // handle 10px box, centered on the node edge
inline constexpr double kPinRing = 2;          // 2px var(--bg) border ring

/// Model (binding for impl + painter agreement):
///   headH = max(kIconSize, titleH) + kHeadPadTop + kHeadPadBottom + 1 (border-bottom)
///   standard bodyH = rowH + kBodyPadTop + kBodyPadBottom, rowH = max over row items
///     (chip box = chipTextH + 2*(kChipPadY+kChipBorder); fig = figTextH)
///   hx bodyH = hxSideH + (figH + 2*2 px mid padding + 2 px dashed borders) + hxSideH
///             + 2*kHxRowGap + kBodyPadTop + kBodyPadBottom
///   width = max(kNodeMinWidth,
///               kIconSize + kHeadGap + titleW + 2*kHeadPadX,
///               standard: sum(item widths) + kBodyGap*(items-1) + 2*kBodyPadX
///               hx:       max(hx row widths) + 2*kBodyPadX) ; heights/widths + 2*kNodeBorder.
/// All figs in one row (web wraps, native single-line — tiny cards, accepted deviation).

// --------------------------------------------------------------------------------------------
// Pins (React Flow handles; polarity from PART_PORTS, geometry from nodes.tsx)
// --------------------------------------------------------------------------------------------

enum class Side : uint8_t { Left, Right };  // (Top/Bottom unused by our nodes)

struct PinLayout {
  std::string id;      ///< 'in' / 'out' / 'hot-in' / 'hot-out' / 'cold-in' / 'cold-out'
  bool isOutput{false};///< PART_PORTS polarity (edge source pins are outputs)
  bool hot{false};     ///< paint: .port--hot (cascadehx hot pair) vs .port--cold
  Side side{Side::Left};
  Vec2 pos;            ///< flow coords of the handle CENTER — on the node border line
};

/// Standard kinds: 'in' Left @ 50% height, 'out' Right @ 50%.
/// cascadehx (nodes.tsx:155-158): 'hot-in' Left @ 34%, 'hot-out' Right @ 34% (hot pair),
/// 'cold-in' RIGHT @ 82%, 'cold-out' LEFT @ 82% (cold pair) — note polarity != side here.

struct NodeLayout {
  std::string id;
  PartKind kind{};
  Rect rect;                    ///< flow units
  std::vector<PinLayout> pins;
  NodeVisual visual;
};

/// Order mirrors the input span (z-order: later nodes paint on top, like DOM order).
struct GraphLayout {
  std::vector<NodeLayout> nodes;
};

GraphLayout layoutGraph(const std::vector<PartNode>& nodes, const TextMeasurer& measure);

const NodeLayout* findNode(const GraphLayout& g, const std::string& id);
const PinLayout* findPin(const NodeLayout& n, const std::string& pinId);

// --------------------------------------------------------------------------------------------
// Edge geometry — React Flow 'smoothstep' (defaultEdgeOptions, BuilderView.tsx:101)
// --------------------------------------------------------------------------------------------

inline constexpr double kEdgeOffset = 20;      // getSmoothStepPath default offset
inline constexpr double kEdgeBendRadius = 5;   // default borderRadius

/// Exact port of @xyflow/system getPoints(): the orthogonal corner points source -> target
/// (both pin centers, sides = handle Position). stepPosition 0.5, no center override.
std::vector<Vec2> smoothStepPoints(Vec2 source, Side sourceSide, Vec2 target, Side targetSide);

/// The rendered polyline: corner points with each bend replaced by its getBend() quadratic
/// (Q control = corner, endpoints bendSize = min(d(a,b)/2, d(b,c)/2, kEdgeBendRadius) along
/// the two segments), flattened at `bendSegments` chords per bend. Painter draws this with
/// AddPolyline; hit-testing measures distance to it.
std::vector<Vec2> smoothStepPolyline(Vec2 source, Side sourceSide, Vec2 target, Side targetSide,
                                     int bendSegments = 8);

/// Resolve an edge's endpoints per the web use-time defaults (sourceHandle ?? 'out',
/// targetHandle ?? 'in'); nullopt when either node/pin is missing (edge not drawable).
struct EdgeEndpoints {
  Vec2 source, target;
  Side sourceSide{Side::Right}, targetSide{Side::Left};
};
std::optional<EdgeEndpoints> edgeEndpoints(const GraphLayout& g, const PartEdge& e);

// --------------------------------------------------------------------------------------------
// fitView (ReactFlow fitViewOptions {padding: 0.25, maxZoom: 1}, BuilderView.tsx:97)
// --------------------------------------------------------------------------------------------

/// Union of node rects; zero rect for an empty graph.
Rect graphBounds(const GraphLayout& g);

/// Port of @xyflow/system getViewportForBounds(bounds, w, h, minZoom, maxZoom, padding):
/// zoom = clamp(min(w / (bw*(1+2*padding-ish...)), ...)) — TRANSLITERATE the vendored function
/// (incl. its padding semantics) rather than this comment. fitView call site uses
/// padding 0.25, minZoom kMinZoom, maxZoom 1.0 (fit never zooms IN past 1).
ViewTransform fitViewTransform(Rect bounds, Vec2 viewportSize, double padding = 0.25,
                               double minZoom = kMinZoom, double maxZoom = 1.0);

// --------------------------------------------------------------------------------------------
// Hit testing (DOM emulation: pins/nodes top-to-bottom with occlusion, then edges)
// --------------------------------------------------------------------------------------------

struct HitResult {
  enum class Kind : uint8_t { None, Node, Pin, Edge };
  Kind kind{Kind::None};
  std::string nodeId;  ///< Node + Pin hits
  std::string pinId;   ///< Pin hits
  std::string edgeId;  ///< Edge hits
};

/// Pin hit radius, SCREEN px: max(kPinRadius * zoom, 6) — handles scale with zoom in the DOM
/// but stay grabbable when zoomed out.
inline constexpr double kPinHitMinScreenPx = 6;
/// Edge hit tolerance, screen px (perpendicular distance to the polyline).
inline constexpr double kEdgeHitScreenPx = 6;

/// Priority: iterate nodes TOP-most first (selectedNodeId first — React Flow
/// elevateNodesOnSelect — then reverse array order); for each node its pins, then its body
/// rect; an occluding node body swallows the point (DOM behavior) even if a lower node's pin
/// is nearer. Then edges (selected edge first, then reverse order). Else None.
HitResult hitTest(const GraphLayout& g, const std::vector<PartEdge>& edges,
                  const ViewTransform& view, Vec2 screenPt,
                  const std::optional<std::string>& selectedNodeId,
                  const std::optional<std::string>& selectedEdgeId);

// --------------------------------------------------------------------------------------------
// Minimap (React Flow <MiniMap pannable zoomable>, 200x150 default element)
// --------------------------------------------------------------------------------------------

inline constexpr double kMiniMapW = 200, kMiniMapH = 150;

/// contain-fit of (graphBounds ∪ current viewport flow-rect) into the minimap element with
/// 10% margin: mini = flow * scale + offset. Painter fills node rects with the per-kind
/// minimap color and masks everything outside the viewport rect (mask rgba(11,15,20,0.72)).
struct MiniMapTransform {
  double scale{1};
  Vec2 offset;
};
MiniMapTransform miniMapFit(Rect contentBounds, Vec2 miniSize);

}  // namespace cryo::app
