// ============================================================================================
// builder_layout.cpp — pure geometry for the hand-rolled Builder canvas (E3/N6.1, tier [O]).
//
// Implements the cryo/app/builder_layout.hpp contract:
//   - nodeVisual(): projects a PartNode onto its card strings (nodes.tsx bodies, units.hpp
//     formatters verbatim — byte-for-byte web strings, one recorded native deviation for the
//     coldplate linked chip: U+21C4 substitutes the web U+26D3 that DejaVu lacks).
//   - layoutGraph(): the builder.css box model (constants in the header) measured through the
//     TextMeasurer callback; sizes are native self-goldens, not web-pixel parity.
//   - smoothStepPoints/smoothStepPolyline: 1:1 transliteration of @xyflow/system getPoints /
//     getBend / getSmoothStepPath (offset 20, stepPosition 0.5, borderRadius 5), specialized to
//     the Left/Right handle positions our nodes use (Top/Bottom never occur).
//   - fitViewTransform: 1:1 transliteration of @xyflow/system getViewportForBounds and its
//     parsePaddings/calculateAppliedPaddings helpers (number padding semantics preserved).
//   - hitTest: DOM-order emulation (selected node then reverse array order; pins then body with
//     occlusion; then selected edge then reverse edge order; distance-to-polyline in SCREEN px).
// ============================================================================================
#include "cryo/app/builder_layout.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <variant>

#include "cryo/app/units.hpp"

namespace cryo::app {

namespace {

// .hx-row horizontal flex gap (builder.css .hx-row { gap: 8px }). Vertical row gap is the
// header's kHxRowGap; this within-row gap has no header constant so it lives here.
constexpr double kHxRowHGap = 8.0;

// The cascade-HX side/arrow strings (nodes.tsx). The painter owns drawing them; layout only
// needs to MEASURE them for the node width. Kept in sync with nodes.tsx byte-for-byte.
const char kHxHotRow[] = "HOT \xC2\xB7 low stage";    // "HOT · low stage"
const char kHxColdRow[] = "COLD \xC2\xB7 high stage";  // "COLD · high stage"
const char kHxArrowRight[] = "\xE2\x86\x92";           // "→"
const char kHxArrowLeft[] = "\xE2\x86\x90";            // "←"

// nodes.tsx nodeTitle: trailing /-(\d+)$/ of the id appended to the kind label.
std::string nodeTitleFor(PartKind kind, const std::string& id) {
  std::size_t i = id.size();
  while (i > 0 && id[i - 1] >= '0' && id[i - 1] <= '9') --i;
  const bool hasDigits = i < id.size();
  const bool hasDash = i > 0 && id[i - 1] == '-';
  const std::string label = partLabel(kind);
  if (hasDigits && hasDash) return label + " " + id.substr(i);
  return label;
}

std::vector<PinLayout> makePins(PartKind kind, const Rect& r) {
  std::vector<PinLayout> pins;
  auto add = [&](const char* id, bool isOutput, bool hot, Side side, double frac) {
    PinLayout p;
    p.id = id;
    p.isOutput = isOutput;
    p.hot = hot;
    p.side = side;
    p.pos.x = (side == Side::Left) ? r.x : r.right();
    p.pos.y = r.y + frac * r.h;
    pins.push_back(std::move(p));
  };
  if (kind == PartKind::Cascadehx) {
    // nodes.tsx:155-158 — hot pair @34%, cold pair @82%; note polarity != side for the cold pair.
    add("hot-in", /*out=*/false, /*hot=*/true, Side::Left, 0.34);
    add("hot-out", /*out=*/true, /*hot=*/true, Side::Right, 0.34);
    add("cold-in", /*out=*/false, /*hot=*/false, Side::Right, 0.82);
    add("cold-out", /*out=*/true, /*hot=*/false, Side::Left, 0.82);
  } else {
    add("in", /*out=*/false, /*hot=*/false, Side::Left, 0.5);
    add("out", /*out=*/true, /*hot=*/false, Side::Right, 0.5);
  }
  return pins;
}

double distOf(Vec2 a, Vec2 b) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  return std::sqrt(dx * dx + dy * dy);
}

double clampD(double v, double lo, double hi) { return std::min(std::max(v, lo), hi); }

bool pointInScreenRect(const ViewTransform& v, const Rect& r, Vec2 p) {
  const Vec2 tl = flowToScreen(v, Vec2{r.x, r.y});
  const double w = r.w * v.zoom;
  const double h = r.h * v.zoom;
  return p.x >= tl.x && p.x <= tl.x + w && p.y >= tl.y && p.y <= tl.y + h;
}

// Perpendicular distance from p to segment [a,b] (all screen px).
double pointSegDist(Vec2 p, Vec2 a, Vec2 b) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  const double len2 = dx * dx + dy * dy;
  double t = 0.0;
  if (len2 > 0.0) {
    t = ((p.x - a.x) * dx + (p.y - a.y) * dy) / len2;
    t = clampD(t, 0.0, 1.0);
  }
  const double ex = p.x - (a.x + t * dx), ey = p.y - (a.y + t * dy);
  return std::sqrt(ex * ex + ey * ey);
}

}  // namespace

// --------------------------------------------------------------------------------------------
// nodeVisual (nodes.tsx per-kind bodies; formatters via cryo/app/units.hpp verbatim)
// --------------------------------------------------------------------------------------------

NodeVisual nodeVisual(const PartNode& node) {
  NodeVisual v;
  const PartKind kind = kindOf(node.data);
  v.title = nodeTitleFor(kind, node.id);
  switch (kind) {
    case PartKind::Compressor: {
      const auto& d = std::get<CompressorData>(node.data);
      v.chip = d.refrigerant.empty() ? std::string("\xE2\x80\x94") /* "—" */ : d.refrigerant;
      v.figs.push_back(fmt(toCm3(d.displacement), 1) + " cm\xC2\xB3/rev");  // "<n> cm³/rev"
      break;
    }
    case PartKind::Condenser: {
      const auto& d = std::get<CondenserData>(node.data);
      v.figs.push_back("UA " + fmtUA(d.UA, 0));
      break;
    }
    case PartKind::Evaporator: {
      const auto& d = std::get<EvaporatorData>(node.data);
      v.figs.push_back("UA " + fmtUA(d.UA, 0));
      break;
    }
    case PartKind::Coldplate: {
      const auto& d = std::get<ColdPlateData>(node.data);
      v.figHot = true;
      v.figs.push_back(fmtQ(d.Q));
      if (d.linkedToPlateLab) {
        v.linked = true;
        v.figs.push_back("\xE2\x87\x84 plate lab");  // "⇄ plate lab" (native for web "⛓ plate lab")
      }
      break;
    }
    case PartKind::Txv: {
      const auto& d = std::get<TxvData>(node.data);
      v.figs.push_back("SH " + fmtK(d.superheat));
      break;
    }
    case PartKind::Captube: {
      const auto& d = std::get<CapTubeData>(node.data);
      // "⌀<mm> × <length> m"
      v.figs.push_back("\xE2\x8C\x80" + fmtMm(d.diameter, 2) + " \xC3\x97 " + fmt(d.length, 2) +
                       " m");
      break;
    }
    case PartKind::Cascadehx: {
      const auto& d = std::get<CascadeHxData>(node.data);
      v.isHx = true;
      v.figs.push_back("UA " + fmtUA(d.UA, 0));  // painter owns the fixed HOT/COLD rows
      break;
    }
  }
  return v;
}

// --------------------------------------------------------------------------------------------
// layoutGraph (builder.css box model — Model comment in the header is binding)
// --------------------------------------------------------------------------------------------

GraphLayout layoutGraph(const std::vector<PartNode>& nodes, const TextMeasurer& measure) {
  GraphLayout g;
  g.nodes.reserve(nodes.size());
  for (const auto& node : nodes) {
    NodeLayout nl;
    nl.id = node.id;
    nl.kind = kindOf(node.data);
    nl.visual = nodeVisual(node);

    // head: icon + title.
    const Vec2 titleSz = measure(nl.visual.title, kTitleFontPx);
    const double headH = std::max(kIconSize, titleSz.y) + kHeadPadTop + kHeadPadBottom + 1.0;
    const double headW = kIconSize + kHeadGap + titleSz.x + 2.0 * kHeadPadX;

    double bodyW = 0.0;
    double bodyH = 0.0;
    if (nl.visual.isHx) {
      const Vec2 topSz = measure(kHxHotRow, kHxSideFontPx);
      const Vec2 botSz = measure(kHxColdRow, kHxSideFontPx);
      const Vec2 arrRight = measure(kHxArrowRight, kHxSideFontPx);
      const Vec2 arrLeft = measure(kHxArrowLeft, kHxSideFontPx);
      const Vec2 figSz = measure(nl.visual.figs[0], kFigFontPx);
      const double topRowW = topSz.x + kHxRowHGap + arrRight.x;
      const double botRowW = arrLeft.x + kHxRowHGap + botSz.x;
      const double midRowW = figSz.x;
      bodyW = std::max({topRowW, midRowW, botRowW}) + 2.0 * kBodyPadX;
      // mid row: fig + 2px padding block (top+bottom) + 1px dashed border (top+bottom).
      const double midH = figSz.y + 2.0 * 2.0 + 2.0;
      bodyH = topSz.y + midH + botSz.y + 2.0 * kHxRowGap + kBodyPadTop + kBodyPadBottom;
    } else {
      double sumW = 0.0;
      double rowH = 0.0;
      int items = 0;
      if (nl.visual.chip.has_value()) {
        const Vec2 chipSz = measure(*nl.visual.chip, kChipFontPx);
        sumW += chipSz.x + 2.0 * (kChipPadX + kChipBorder);
        rowH = std::max(rowH, chipSz.y + 2.0 * (kChipPadY + kChipBorder));
        ++items;
      }
      for (std::size_t i = 0; i < nl.visual.figs.size(); ++i) {
        // .fig--linked (the coldplate ⇄ chip, always the LAST fig when linked) is 10.5px —
        // measure at the same size the painter draws it (N6 review NOTE fix).
        const bool linkedFig = nl.visual.linked && i + 1 == nl.visual.figs.size();
        const Vec2 figSz = measure(nl.visual.figs[i], linkedFig ? kFigLinkedFontPx : kFigFontPx);
        sumW += figSz.x;
        rowH = std::max(rowH, figSz.y);
        ++items;
      }
      const double gaps = items > 1 ? kBodyGap * static_cast<double>(items - 1) : 0.0;
      bodyW = sumW + gaps + 2.0 * kBodyPadX;
      bodyH = rowH + kBodyPadTop + kBodyPadBottom;
    }

    const double contentW = std::max({kNodeMinWidth, headW, bodyW});
    nl.rect.x = node.position.x;
    nl.rect.y = node.position.y;
    nl.rect.w = contentW + 2.0 * kNodeBorder;
    nl.rect.h = headH + bodyH + 2.0 * kNodeBorder;

    nl.pins = makePins(nl.kind, nl.rect);
    g.nodes.push_back(std::move(nl));
  }
  return g;
}

const NodeLayout* findNode(const GraphLayout& g, const std::string& id) {
  for (const auto& n : g.nodes)
    if (n.id == id) return &n;
  return nullptr;
}

const PinLayout* findPin(const NodeLayout& n, const std::string& pinId) {
  for (const auto& p : n.pins)
    if (p.id == pinId) return &p;
  return nullptr;
}

// --------------------------------------------------------------------------------------------
// Edge geometry — port of @xyflow/system getPoints / getBend / getSmoothStepPath
// --------------------------------------------------------------------------------------------

std::vector<Vec2> smoothStepPoints(Vec2 source, Side sourceSide, Vec2 target, Side targetSide) {
  const double offset = kEdgeOffset;
  const double stepPosition = 0.5;
  // handleDirections: Left {-1,0}, Right {1,0}; Top/Bottom never occur → dir.y is always 0 and
  // dirAccessor is always 'x'.
  const double sDirX = (sourceSide == Side::Left) ? -1.0 : 1.0;
  const double tDirX = (targetSide == Side::Left) ? -1.0 : 1.0;
  const Vec2 sourceGapped{source.x + sDirX * offset, source.y};
  const Vec2 targetGapped{target.x + tDirX * offset, target.y};
  // getDirection (sourcePosition Left/Right): source.x < target.x ? {1,0} : {-1,0}.
  const double currDir = (sourceGapped.x < targetGapped.x) ? 1.0 : -1.0;

  std::vector<Vec2> points;
  double sGapOffX = 0.0, tGapOffX = 0.0;

  if (sDirX * tDirX == -1.0) {
    // opposite handle positions (Left vs Right) — default case.
    const double centerX = sourceGapped.x + (targetGapped.x - sourceGapped.x) * stepPosition;
    const double centerY = (sourceGapped.y + targetGapped.y) / 2.0;
    const std::vector<Vec2> verticalSplit = {{centerX, sourceGapped.y}, {centerX, targetGapped.y}};
    const std::vector<Vec2> horizontalSplit = {{sourceGapped.x, centerY}, {targetGapped.x, centerY}};
    points = (sDirX == currDir) ? verticalSplit : horizontalSplit;
  } else {
    // same-side pair (both Left or both Right).
    const std::vector<Vec2> sourceTarget = {{sourceGapped.x, targetGapped.y}};
    const std::vector<Vec2> targetSource = {{targetGapped.x, sourceGapped.y}};
    points = (sDirX == currDir) ? targetSource : sourceTarget;
    // sourcePosition === targetPosition here → the gap-offset guard applies.
    const double diff = std::abs(source.x - target.x);
    if (diff <= offset) {
      const double gapOffset = std::min(offset - 1.0, offset - diff);
      if (sDirX == currDir) {
        sGapOffX = (sourceGapped.x > source.x ? -1.0 : 1.0) * gapOffset;
      } else {
        tGapOffX = (targetGapped.x > target.x ? -1.0 : 1.0) * gapOffset;
      }
    }
    // The mixed-position branch (sourcePosition !== targetPosition) never triggers for Left/Right.
  }

  const Vec2 gappedSource{sourceGapped.x + sGapOffX, sourceGapped.y};
  const Vec2 gappedTarget{targetGapped.x + tGapOffX, targetGapped.y};

  std::vector<Vec2> pathPoints;
  pathPoints.push_back(source);
  if (gappedSource.x != points.front().x || gappedSource.y != points.front().y)
    pathPoints.push_back(gappedSource);
  for (const auto& p : points) pathPoints.push_back(p);
  if (gappedTarget.x != points.back().x || gappedTarget.y != points.back().y)
    pathPoints.push_back(gappedTarget);
  pathPoints.push_back(target);
  return pathPoints;
}

std::vector<Vec2> smoothStepPolyline(Vec2 source, Side sourceSide, Vec2 target, Side targetSide,
                                     int bendSegments) {
  const std::vector<Vec2> pts = smoothStepPoints(source, sourceSide, target, targetSide);
  std::vector<Vec2> poly;
  if (pts.empty()) return poly;
  poly.push_back(pts.front());
  const int n = static_cast<int>(pts.size());
  for (int i = 1; i < n - 1; ++i) {
    const Vec2 a = pts[static_cast<std::size_t>(i - 1)];
    const Vec2 b = pts[static_cast<std::size_t>(i)];
    const Vec2 c = pts[static_cast<std::size_t>(i + 1)];
    const double bendSize = std::min({distOf(a, b) / 2.0, distOf(b, c) / 2.0, kEdgeBendRadius});
    const bool noBend = (a.x == b.x && b.x == c.x) || (a.y == b.y && b.y == c.y);
    if (noBend) {
      poly.push_back(b);
      continue;
    }
    Vec2 p1{}, p2{};
    if (a.y == b.y) {
      // first segment horizontal
      const double xDir = a.x < c.x ? -1.0 : 1.0;
      const double yDir = a.y < c.y ? 1.0 : -1.0;
      p1 = {b.x + bendSize * xDir, b.y};
      p2 = {b.x, b.y + bendSize * yDir};
    } else {
      // first segment vertical
      const double xDir = a.x < c.x ? 1.0 : -1.0;
      const double yDir = a.y < c.y ? -1.0 : 1.0;
      p1 = {b.x, b.y + bendSize * yDir};
      p2 = {b.x + bendSize * xDir, b.y};
    }
    poly.push_back(p1);  // the straight "L" segment up to the bend start
    for (int s = 1; s <= bendSegments; ++s) {
      const double t = static_cast<double>(s) / static_cast<double>(bendSegments);
      const double mt = 1.0 - t;
      Vec2 q;
      q.x = mt * mt * p1.x + 2.0 * mt * t * b.x + t * t * p2.x;
      q.y = mt * mt * p1.y + 2.0 * mt * t * b.y + t * t * p2.y;
      poly.push_back(q);
    }
  }
  poly.push_back(pts.back());
  return poly;
}

std::optional<EdgeEndpoints> edgeEndpoints(const GraphLayout& g, const PartEdge& e) {
  const std::string sh = e.sourceHandle.value_or("out");
  const std::string th = e.targetHandle.value_or("in");
  const NodeLayout* sn = findNode(g, e.source);
  const NodeLayout* tn = findNode(g, e.target);
  if (sn == nullptr || tn == nullptr) return std::nullopt;
  const PinLayout* sp = findPin(*sn, sh);
  const PinLayout* tp = findPin(*tn, th);
  if (sp == nullptr || tp == nullptr) return std::nullopt;
  EdgeEndpoints ep;
  ep.source = sp->pos;
  ep.sourceSide = sp->side;
  ep.target = tp->pos;
  ep.targetSide = tp->side;
  return ep;
}

// --------------------------------------------------------------------------------------------
// fitView — port of @xyflow/system getViewportForBounds + parsePaddings/calculateAppliedPaddings
// --------------------------------------------------------------------------------------------

Rect graphBounds(const GraphLayout& g) {
  if (g.nodes.empty()) return Rect{0, 0, 0, 0};
  double minX = std::numeric_limits<double>::infinity();
  double minY = minX;
  double maxX = -minX;
  double maxY = -minX;
  for (const auto& n : g.nodes) {
    minX = std::min(minX, n.rect.x);
    minY = std::min(minY, n.rect.y);
    maxX = std::max(maxX, n.rect.right());
    maxY = std::max(maxY, n.rect.bottom());
  }
  return Rect{minX, minY, maxX - minX, maxY - minY};
}

ViewTransform fitViewTransform(Rect bounds, Vec2 viewportSize, double padding, double minZoom,
                               double maxZoom) {
  const double width = viewportSize.x;
  const double height = viewportSize.y;
  // parsePaddings(number, w, h): parsePadding(p, v) = floor((v - v/(1+p)) * 0.5); paddingX uses
  // width, paddingY uses height; p.x = 2*paddingX, p.y = 2*paddingY.
  const double pX = std::floor((width - width / (1.0 + padding)) * 0.5);
  const double pY = std::floor((height - height / (1.0 + padding)) * 0.5);
  const double xZoom = (width - pX * 2.0) / bounds.w;
  const double yZoom = (height - pY * 2.0) / bounds.h;
  const double zoom = std::min(xZoom, yZoom);
  const double clampedZoom = clampD(zoom, minZoom, maxZoom);
  const double boundsCenterX = bounds.x + bounds.w / 2.0;
  const double boundsCenterY = bounds.y + bounds.h / 2.0;
  const double x = width / 2.0 - boundsCenterX * clampedZoom;
  const double y = height / 2.0 - boundsCenterY * clampedZoom;
  // calculateAppliedPaddings: renderer-project the bounds corners at (x, y, clampedZoom).
  const double left = std::floor(bounds.x * clampedZoom + x);
  const double top = std::floor(bounds.y * clampedZoom + y);
  const double right = std::floor(width - ((bounds.x + bounds.w) * clampedZoom + x));
  const double bottom = std::floor(height - ((bounds.y + bounds.h) * clampedZoom + y));
  const double offLeft = std::min(left - pX, 0.0);
  const double offTop = std::min(top - pY, 0.0);
  const double offRight = std::min(right - pX, 0.0);
  const double offBottom = std::min(bottom - pY, 0.0);
  ViewTransform t;
  t.x = x - offLeft + offRight;
  t.y = y - offTop + offBottom;
  t.zoom = clampedZoom;
  return t;
}

// --------------------------------------------------------------------------------------------
// Hit testing
// --------------------------------------------------------------------------------------------

HitResult hitTest(const GraphLayout& g, const std::vector<PartEdge>& edges,
                  const ViewTransform& view, Vec2 screenPt,
                  const std::optional<std::string>& selectedNodeId,
                  const std::optional<std::string>& selectedEdgeId) {
  const double pinRadius = std::max(kPinRadius * view.zoom, kPinHitMinScreenPx);

  // Node order: selected node first (RF elevateNodesOnSelect), then reverse array order.
  int selIdx = -1;
  if (selectedNodeId.has_value()) {
    for (int i = 0; i < static_cast<int>(g.nodes.size()); ++i)
      if (g.nodes[static_cast<std::size_t>(i)].id == *selectedNodeId) {
        selIdx = i;
        break;
      }
  }
  std::vector<int> order;
  order.reserve(g.nodes.size());
  if (selIdx >= 0) order.push_back(selIdx);
  for (int i = static_cast<int>(g.nodes.size()) - 1; i >= 0; --i)
    if (i != selIdx) order.push_back(i);

  for (int idx : order) {
    const NodeLayout& n = g.nodes[static_cast<std::size_t>(idx)];
    for (const auto& pin : n.pins) {
      const Vec2 ps = flowToScreen(view, pin.pos);
      const double dx = screenPt.x - ps.x, dy = screenPt.y - ps.y;
      if (std::sqrt(dx * dx + dy * dy) <= pinRadius) {
        HitResult h;
        h.kind = HitResult::Kind::Pin;
        h.nodeId = n.id;
        h.pinId = pin.id;
        return h;
      }
    }
    if (pointInScreenRect(view, n.rect, screenPt)) {
      HitResult h;
      h.kind = HitResult::Kind::Node;
      h.nodeId = n.id;
      return h;  // occluding body swallows the point
    }
  }

  // Edge order: selected edge first, then reverse array order.
  int selE = -1;
  if (selectedEdgeId.has_value()) {
    for (int i = 0; i < static_cast<int>(edges.size()); ++i)
      if (edges[static_cast<std::size_t>(i)].id == *selectedEdgeId) {
        selE = i;
        break;
      }
  }
  std::vector<int> eorder;
  eorder.reserve(edges.size());
  if (selE >= 0) eorder.push_back(selE);
  for (int i = static_cast<int>(edges.size()) - 1; i >= 0; --i)
    if (i != selE) eorder.push_back(i);

  for (int idx : eorder) {
    const PartEdge& e = edges[static_cast<std::size_t>(idx)];
    const auto ep = edgeEndpoints(g, e);
    if (!ep.has_value()) continue;
    const auto poly = smoothStepPolyline(ep->source, ep->sourceSide, ep->target, ep->targetSide);
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t k = 1; k < poly.size(); ++k) {
      const Vec2 a = flowToScreen(view, poly[k - 1]);
      const Vec2 b = flowToScreen(view, poly[k]);
      best = std::min(best, pointSegDist(screenPt, a, b));
    }
    if (best <= kEdgeHitScreenPx) {
      HitResult h;
      h.kind = HitResult::Kind::Edge;
      h.edgeId = e.id;
      return h;
    }
  }
  return HitResult{};
}

// --------------------------------------------------------------------------------------------
// Minimap contain-fit (10% margin on each side)
// --------------------------------------------------------------------------------------------

MiniMapTransform miniMapFit(Rect contentBounds, Vec2 miniSize) {
  constexpr double margin = 0.1;
  const double availW = miniSize.x * (1.0 - 2.0 * margin);
  const double availH = miniSize.y * (1.0 - 2.0 * margin);
  const double scale = std::min(availW / contentBounds.w, availH / contentBounds.h);
  MiniMapTransform m;
  m.scale = scale;
  m.offset.x = miniSize.x / 2.0 - (contentBounds.x + contentBounds.w / 2.0) * scale;
  m.offset.y = miniSize.y / 2.0 - (contentBounds.y + contentBounds.h / 2.0) * scale;
  return m;
}

}  // namespace cryo::app
