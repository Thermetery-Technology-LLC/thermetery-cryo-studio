// builder_canvas.cpp — N6.2 [S] lane: the hand-rolled Builder node canvas painter (contract in
// the hpp; paint order + colors are specified there verbatim, lifted from builder.css / BuilderView.tsx).
//
// Two-pass frame:
//   (1) INPUT — submit every interactive ImGui item (the 3 control buttons, the minimap drag
//       catcher, then the big background canvas item) BEFORE doing any painting. Submission
//       order doubles as hover priority: imgui.cpp's ItemHoverable() has the FIRST item tested
//       each frame that matches the mouse position claim g.HoveredId; anything submitted after
//       it at the same pixels is blocked (unless it opts into AllowOverlap, which nothing here
//       does). Submitting the small overlays first and the big background canvas item last is
//       exactly "minimap + controls consume clicks before canvas pointerDown" (contract) —
//       achieved via ImGui's own mechanism, with no manual rect hit-testing of our own.
//   (2) PAINT — draw everything with the ImDrawList in the exact order the header comment
//       specifies. Painting order is independent of item submission order (it only appends draw
//       commands), so this pass is free to follow the web's DOM/paint order textually.
//
// Node internals: NodeLayout only exposes the outer rect + pins + visual STRINGS, not internal
// sub-rects (head/body placement) — cryo/app/builder_layout.hpp's "Model" comment is the binding
// formula both layoutGraph (impl) and this painter independently compute from, using the SAME
// TextMeasurer (same font, same raw px sizes) so the two agree pixel-for-pixel.
#include "ui/builder/builder_canvas.hpp"

#include "ui/ui_scale.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/builder_interaction.hpp"
#include "cryo/app/builder_layout.hpp"
#include "ui/builder/part_icons.hpp"

namespace cryostudio::ui {

namespace ca = cryo::app;

namespace {

// ---- src/index.css :root palette (hex-verbatim — the CSS var() fallbacks are dead code; see
// ui/ph_diagram.cpp / ui/results_view.cpp for the established precedent) -----------------------
constexpr ImU32 kBg = IM_COL32(0x0b, 0x0f, 0x14, 255);
constexpr ImU32 kPanel = IM_COL32(0x11, 0x18, 0x23, 255);
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);
constexpr ImU32 kTextCol = IM_COL32(0xd8, 0xe4, 0xef, 255);
constexpr ImU32 kMuted = IM_COL32(0x7e, 0x93, 0xa9, 255);
constexpr ImU32 kAccent = IM_COL32(0x53, 0xd7, 0xf0, 255);
constexpr ImU32 kHot = IM_COL32(0xff, 0x8a, 0x3d, 255);
constexpr ImU32 kDanger = IM_COL32(0xff, 0x5c, 0x5c, 255);
// .react-flow__edge-path: color-mix(in srgb, var(--accent) 55%, var(--border)) — precomputed
// (builder_canvas.hpp header comment gives this exact hex).
constexpr ImU32 kEdgeStroke = IM_COL32(0x3e, 0x8e, 0xa5, 255);

ImU32 withAlpha(ImU32 col, float alpha) {
  ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
  v.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(v);
}
// color-mix(in srgb, a T%, b) where b is an OPAQUE color (not "transparent") — linear per-channel
// blend of the two opaque colors, alpha forced to 1 (matches CSS color-mix in srgb semantics).
ImU32 mixColor(ImU32 a, ImU32 b, float t) {
  const ImVec4 va = ImGui::ColorConvertU32ToFloat4(a);
  const ImVec4 vb = ImGui::ColorConvertU32ToFloat4(b);
  const ImVec4 r(va.x * t + vb.x * (1.0f - t), va.y * t + vb.y * (1.0f - t),
                 va.z * t + vb.z * (1.0f - t), 1.0f);
  return ImGui::ColorConvertFloat4ToU32(r);
}

// Maps an ABSOLUTE flow-space point to screen space via the view transform + canvas origin.
ImVec2 S(ImVec2 origin, const ca::ViewTransform& view, ca::Vec2 p) {
  const ca::Vec2 s = ca::flowToScreen(view, p);
  return ImVec2(origin.x + static_cast<float>(s.x), origin.y + static_cast<float>(s.y));
}

ca::Rect unionRect(ca::Rect a, ca::Rect b) {
  const double x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
  const double x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
  return ca::Rect{x0, y0, x1 - x0, y1 - y0};
}

// Draws a dashed polyline (already in screen space) with a continuous on/off phase across
// segments. Used for the in-flight wire (5-4 * zoom) and the cascadehx mid-row dashed rules.
void drawDashedPolyline(ImDrawList* dl, const std::vector<ImVec2>& pts, ImU32 col, float thickness,
                        float onLen, float offLen) {
  if (pts.size() < 2 || onLen <= 0.0f) return;
  bool on = true;
  float remain = onLen;
  for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
    const ImVec2 a = pts[i], b = pts[i + 1];
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float segLen = std::sqrt(dx * dx + dy * dy);
    if (segLen <= 1e-6f) continue;
    float t = 0.0f;
    while (t < segLen) {
      const float step = std::min(remain, segLen - t);
      const float t0 = t / segLen, t1 = (t + step) / segLen;
      if (on) {
        dl->AddLine(ImVec2(a.x + dx * t0, a.y + dy * t0), ImVec2(a.x + dx * t1, a.y + dy * t1),
                    col, thickness);
      }
      t += step;
      remain -= step;
      if (remain <= 1e-6f) {
        on = !on;
        remain = on ? onLen : offLen;
      }
    }
  }
}
void drawDashedLine(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float thickness, float onLen,
                    float offLen) {
  const std::vector<ImVec2> pts{a, b};
  drawDashedPolyline(dl, pts, col, thickness, onLen, offLen);
}

// ------------------------------------------------------------------------------------------
// Node box model (cryo/app/builder_layout.hpp "Model" comment) — recomputed here (painter side)
// from the SAME TextMeasurer layoutGraph used, so placement agrees with the sizes it computed.
// ------------------------------------------------------------------------------------------

struct HeadMetrics {
  double h{0};
  double titleH{0};
};
HeadMetrics computeHead(const ca::TextMeasurer& measure, const ca::NodeVisual& v) {
  const ca::Vec2 t = measure(v.title, ca::kTitleFontPx);
  const double contentH = std::max(ca::kIconSize, t.y);
  return {contentH + ca::kHeadPadTop + ca::kHeadPadBottom + 1.0, t.y};
}

struct BodyItem {
  bool isChip{false};
  std::string text;
  double w{0}, h{0};
  ImU32 color{0};
  float fontPx{0};
};
struct StdBody {
  std::vector<BodyItem> items;
  double rowH{0};
  double bodyH{0};
};
StdBody computeStdBody(const ca::TextMeasurer& measure, const ca::NodeVisual& v) {
  StdBody b;
  if (v.chip) {
    const ca::Vec2 sz = measure(*v.chip, ca::kChipFontPx);
    BodyItem item;
    item.isChip = true;
    item.text = *v.chip;
    item.w = sz.x + 2.0 * (ca::kChipPadX + ca::kChipBorder);
    item.h = sz.y + 2.0 * (ca::kChipPadY + ca::kChipBorder);
    item.color = kAccent;
    item.fontPx = static_cast<float>(ca::kChipFontPx);
    b.items.push_back(item);
  }
  for (std::size_t i = 0; i < v.figs.size(); ++i) {
    const bool isLast = (i + 1 == v.figs.size());
    const bool linkedFig = v.linked && isLast;
    const double fontPx = linkedFig ? ca::kFigLinkedFontPx : ca::kFigFontPx;  // .fig--linked
    const ca::Vec2 sz = measure(v.figs[i], fontPx);
    BodyItem item;
    item.isChip = false;
    item.text = v.figs[i];
    item.w = sz.x;
    item.h = sz.y;
    item.fontPx = static_cast<float>(fontPx);
    if (i == 0 && v.figHot) {
      item.color = kHot;
    } else if (linkedFig) {
      item.color = kAccent;
    } else {
      item.color = kMuted;
    }
    b.items.push_back(item);
  }
  for (const BodyItem& it : b.items) b.rowH = std::max(b.rowH, it.h);
  b.bodyH = b.rowH + ca::kBodyPadTop + ca::kBodyPadBottom;
  return b;
}

struct HxBody {
  double hxSideH{0};
  double figH{0};
  double midH{0};
  double bodyH{0};
  std::string figText;
};
// nodes.tsx CascadeHxNode literal strings (byte-verbatim).
constexpr const char* kHxHotLabel = "HOT \xC2\xB7 low stage";
constexpr const char* kHxColdLabel = "COLD \xC2\xB7 high stage";
constexpr const char* kHxHotArrow = "\xE2\x86\x92";   // ->
constexpr const char* kHxColdArrow = "\xE2\x86\x90";  // <-

HxBody computeHxBody(const ca::TextMeasurer& measure, const ca::NodeVisual& v) {
  HxBody b;
  b.hxSideH = measure(kHxHotLabel, ca::kHxSideFontPx).y;
  b.figText = v.figs.empty() ? std::string() : v.figs[0];
  b.figH = measure(b.figText, ca::kFigFontPx).y;
  b.midH = b.figH + 4.0 + 2.0;  // 2*2px mid padding + 2*1px dashed borders (border-block)
  b.bodyH = b.hxSideH + b.midH + b.hxSideH + 2.0 * ca::kHxRowGap + ca::kBodyPadTop +
            ca::kBodyPadBottom;
  return b;
}

void paintNode(ImDrawList* dl, const ca::NodeLayout& n, const ca::ViewTransform& view,
              ImVec2 origin, bool selected, const ca::TextMeasurer& measure) {
  const float zoom = static_cast<float>(view.zoom);
  const ImVec2 nodeMin = S(origin, view, {n.rect.x, n.rect.y});
  const ImVec2 nodeMax = S(origin, view, {n.rect.right(), n.rect.bottom()});
  // Node-LOCAL flow-unit offset (lx, ly) -> screen point.
  const auto L = [&](double lx, double ly) {
    return ImVec2(nodeMin.x + static_cast<float>(lx * zoom), nodeMin.y + static_cast<float>(ly * zoom));
  };

  const float radius = static_cast<float>(ca::kNodeRadius) * zoom;
  const float borderW = std::max(1.0f, static_cast<float>(ca::kNodeBorder) * zoom);

  // Card: flat --panel-2 fill (ACCEPTED DEVIATION, recorded in builder_canvas.hpp + the N6 gate
  // ledger: CSS wants a --panel-2 -> --panel vertical gradient via AddRectFilledMultiColor, but
  // ImGui cannot round a multicolor rect's corners; the rounded card silhouette is kept over the
  // near-invisible dark-on-dark gradient) + border (selected: accent + outer glow ring).
  dl->AddRectFilled(nodeMin, nodeMax, kPanel2, radius);
  dl->AddRect(nodeMin, nodeMax, selected ? kAccent : kBorder, radius, borderW);
  if (selected) {
    const float ringPad = std::max(1.0f, zoom);
    dl->AddRect(ImVec2(nodeMin.x - ringPad, nodeMin.y - ringPad),
               ImVec2(nodeMax.x + ringPad, nodeMax.y + ringPad), withAlpha(kAccent, 0.6f),
               radius + ringPad, 1.0f);
  }

  const ca::NodeVisual& v = n.visual;
  const HeadMetrics head = computeHead(measure, v);
  const double headContentH = std::max(ca::kIconSize, head.titleH);

  // head divider (border-bottom, color-mix(border 60%, transparent))
  const float dividerY = static_cast<float>(head.h - 1.0);
  dl->AddLine(L(0.0, dividerY), L(n.rect.w, dividerY), withAlpha(kBorder, 0.6f),
             std::max(1.0f, zoom));

  // icon + title, vertically centered against each other within the head content band.
  const double iconY = ca::kHeadPadTop + (headContentH - ca::kIconSize) / 2.0;
  const ImVec2 iconCenter = L(ca::kHeadPadX + ca::kIconSize / 2.0, iconY + ca::kIconSize / 2.0);
  drawPartIcon(dl, n.kind, iconCenter, static_cast<float>(ca::kIconSize) * zoom,
              partKindColor(n.kind));
  const double titleY = ca::kHeadPadTop + (headContentH - head.titleH) / 2.0;
  const double titleX = ca::kHeadPadX + ca::kIconSize + ca::kHeadGap;
  dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kTitleFontPx) * zoom, L(titleX, titleY),
             kTextCol, v.title.c_str());

  // body
  const double bodyTop = head.h;
  if (v.isHx) {
    const HxBody hb = computeHxBody(measure, v);
    const double row1Y = bodyTop + ca::kBodyPadTop;
    const double midTop = row1Y + hb.hxSideH + ca::kHxRowGap;
    const double row3Y = midTop + hb.midH + ca::kHxRowGap;

    dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kHxSideFontPx) * zoom,
               L(ca::kBodyPadX, row1Y), kHot, kHxHotLabel);
    {
      const ca::Vec2 arrowSz = measure(kHxHotArrow, ca::kTitleFontPx);
      const double arrowY = row1Y + (hb.hxSideH - arrowSz.y) / 2.0;
      dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kTitleFontPx) * zoom,
                 L(n.rect.w - ca::kBodyPadX - arrowSz.x, arrowY), kHot, kHxHotArrow);
    }

    // mid row: dashed borders (top/bottom of the row's inner content width) + centered UA fig.
    const double dashTopY = midTop;
    const double dashBotY = midTop + hb.midH - 1.0;
    const float dashThick = std::max(1.0f, zoom);
    drawDashedLine(dl, L(ca::kBodyPadX, dashTopY), L(n.rect.w - ca::kBodyPadX, dashTopY),
                   withAlpha(kBorder, 0.8f), dashThick, 3.0f * zoom, 2.0f * zoom);
    drawDashedLine(dl, L(ca::kBodyPadX, dashBotY), L(n.rect.w - ca::kBodyPadX, dashBotY),
                   withAlpha(kBorder, 0.8f), dashThick, 3.0f * zoom, 2.0f * zoom);
    {
      const ca::Vec2 figSz = measure(hb.figText, ca::kFigFontPx);
      const double figX = (n.rect.w - figSz.x) / 2.0;
      const double figY = midTop + 1.0 + 2.0;  // 1px dashed border + 2px padding
      dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kFigFontPx) * zoom, L(figX, figY),
                 kMuted, hb.figText.c_str());
    }

    {
      const ca::Vec2 arrowSz = measure(kHxColdArrow, ca::kTitleFontPx);
      const double arrowY = row3Y + (hb.hxSideH - arrowSz.y) / 2.0;
      dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kTitleFontPx) * zoom,
                 L(ca::kBodyPadX, arrowY), kAccent, kHxColdArrow);
    }
    {
      const ca::Vec2 sideSz = measure(kHxColdLabel, ca::kHxSideFontPx);
      dl->AddText(ImGui::GetFont(), static_cast<float>(ca::kHxSideFontPx) * zoom,
                 L(n.rect.w - ca::kBodyPadX - sideSz.x, row3Y), kAccent, kHxColdLabel);
    }
  } else {
    const StdBody sb = computeStdBody(measure, v);
    const double rowTop = bodyTop + ca::kBodyPadTop;
    double x = ca::kBodyPadX;
    for (const BodyItem& item : sb.items) {
      const double y = rowTop + (sb.rowH - item.h) / 2.0;
      if (item.isChip) {
        // .fluid-chip: rounded pill, accent 12% bg / 35% border / accent text.
        const ImVec2 boxMin = L(x, y);
        const ImVec2 boxMax = L(x + item.w, y + item.h);
        const float pillR = (boxMax.y - boxMin.y) * 0.5f;
        dl->AddRectFilled(boxMin, boxMax, withAlpha(kAccent, 0.12f), pillR);
        dl->AddRect(boxMin, boxMax, withAlpha(kAccent, 0.35f), pillR, std::max(1.0f, zoom));
        dl->AddText(ImGui::GetFont(), item.fontPx * zoom,
                   L(x + ca::kChipPadX + ca::kChipBorder, y + ca::kChipPadY + ca::kChipBorder),
                   item.color, item.text.c_str());
      } else {
        dl->AddText(ImGui::GetFont(), item.fontPx * zoom, L(x, y), item.color, item.text.c_str());
      }
      x += item.w + ca::kBodyGap;
    }
  }

  // pins: outer --bg ring + inner accent/hot fill (10px*zoom handle, 2px*zoom border ring).
  for (const ca::PinLayout& pin : n.pins) {
    const ImVec2 c = S(origin, view, pin.pos);
    const float rOuter = static_cast<float>(ca::kPinRadius) * zoom;
    const float rInner = std::max(0.0f, static_cast<float>(ca::kPinRadius - ca::kPinRing) * zoom);
    dl->AddCircleFilled(c, rOuter, kBg);
    dl->AddCircleFilled(c, rInner, pin.hot ? kHot : kAccent);
  }
}

// ------------------------------------------------------------------------------------------
// Background + edges + in-flight wire
// ------------------------------------------------------------------------------------------

void paintDots(ImDrawList* dl, ImVec2 origin, ImVec2 avail, const ca::ViewTransform& view) {
  const double spacing = 22.0 * view.zoom;
  if (spacing < 0.5) return;  // degenerate guard at extreme zoom-out
  double phaseX = std::fmod(view.x, spacing);
  double phaseY = std::fmod(view.y, spacing);
  if (phaseX < 0) phaseX += spacing;
  if (phaseY < 0) phaseY += spacing;
  const ImU32 dotCol = IM_COL32(126, 163, 201, 71);  // rgba(126,163,201,0.28)
  const float r = static_cast<float>(0.7 * view.zoom);
  for (double y = phaseY - spacing; y <= avail.y + spacing; y += spacing) {
    for (double x = phaseX - spacing; x <= avail.x + spacing; x += spacing) {
      dl->AddCircleFilled(ImVec2(origin.x + static_cast<float>(x), origin.y + static_cast<float>(y)),
                          r, dotCol, 8);
    }
  }
}

void paintEdges(ImDrawList* dl, ImVec2 origin, const ca::ViewTransform& view,
               const ca::GraphLayout& layout, const std::vector<ca::PartEdge>& edges,
               const std::optional<std::string>& selectedEdgeId) {
  const float zoom = static_cast<float>(view.zoom);
  for (const ca::PartEdge& e : edges) {
    const std::optional<ca::EdgeEndpoints> ep = ca::edgeEndpoints(layout, e);
    if (!ep) continue;
    const std::vector<ca::Vec2> poly =
        ca::smoothStepPolyline(ep->source, ep->sourceSide, ep->target, ep->targetSide);
    if (poly.size() < 2) continue;
    std::vector<ImVec2> pts;
    pts.reserve(poly.size());
    for (const ca::Vec2& p : poly) pts.push_back(S(origin, view, p));
    const bool selected = selectedEdgeId.has_value() && *selectedEdgeId == e.id;
    dl->AddPolyline(pts.data(), static_cast<int>(pts.size()), selected ? kAccent : kEdgeStroke,
                   (selected ? 2.2f : 1.8f) * zoom);
  }
}

void paintWire(ImDrawList* dl, ImVec2 origin, const ca::ViewTransform& view,
              const ca::GraphLayout& layout, const ca::WireDraft& wire) {
  const ca::NodeLayout* node = ca::findNode(layout, wire.nodeId);
  if (!node) return;
  const ca::PinLayout* pin = ca::findPin(*node, wire.pinId);
  if (!pin) return;
  // Free end side = OPPOSITE of the origin pin's side (documented approximation — matches RF's
  // connection-line look closely enough; see builder_canvas.hpp implementation notes).
  const ca::Side targetSide = (pin->side == ca::Side::Left) ? ca::Side::Right : ca::Side::Left;
  const std::vector<ca::Vec2> poly =
      ca::smoothStepPolyline(pin->pos, pin->side, wire.flowPos, targetSide);
  if (poly.size() < 2) return;
  std::vector<ImVec2> pts;
  pts.reserve(poly.size());
  for (const ca::Vec2& p : poly) pts.push_back(S(origin, view, p));
  const float zoom = static_cast<float>(view.zoom);
  drawDashedPolyline(dl, pts, kAccent, 1.8f * zoom, 5.0f * zoom, 4.0f * zoom);
}

// ------------------------------------------------------------------------------------------
// Screen-fixed overlays
// ------------------------------------------------------------------------------------------

void paintEmptyHint(ImDrawList* dl, ImVec2 origin, ImVec2 avail, float s) {
  ImFont* font = ImGui::GetFont();
  // BuilderView.tsx EmptyHint, byte-verbatim ("out -> in" bold approximated: same bytes, no
  // bold font variant wired — same accepted gap as ui/results_view.cpp text weight).
  // CSS px × the session UI scale `s` (explicit-size AddText bypasses FontScaleDpi).
  const char* line1 =
      "Add parts from the palette, then wire them out \xE2\x86\x92 in following the "
      "refrigerant flow:";
  const char* line2 =
      "compressor \xE2\x86\x92 condenser \xE2\x86\x92 TXV / cap tube \xE2\x86\x92 evaporator / "
      "cold plate \xE2\x86\x92 compressor";
  const char* line3 = "\xE2\x80\xA6or load a demo from the top bar.";
  const float kGap = 8.0f * s;
  const ImVec2 sz1 = font->CalcTextSizeA(13.0f * s, FLT_MAX, 0.0f, line1);
  const ImVec2 sz2 = font->CalcTextSizeA(12.0f * s, FLT_MAX, 0.0f, line2);
  const ImVec2 sz3 = font->CalcTextSizeA(13.0f * s, FLT_MAX, 0.0f, line3);
  const float totalH = sz1.y + sz2.y + sz3.y + 2.0f * kGap;
  const float cx = origin.x + avail.x * 0.5f;
  float y = origin.y + (avail.y - totalH) * 0.5f;
  dl->AddText(font, 13.0f * s, ImVec2(cx - sz1.x * 0.5f, y), kMuted, line1);
  y += sz1.y + kGap;
  dl->AddText(font, 12.0f * s, ImVec2(cx - sz2.x * 0.5f, y), kAccent, line2);
  y += sz2.y + kGap;
  dl->AddText(font, 13.0f * s, ImVec2(cx - sz3.x * 0.5f, y), kMuted, line3);
}

void paintCompileIssues(ImDrawList* dl, ImVec2 origin, ImVec2 avail,
                       const std::vector<std::string>& errors, float s) {
  if (errors.empty()) return;
  ImFont* font = ImGui::GetFont();
  // CSS px × the session UI scale `s` (explicit-size AddText bypasses FontScaleDpi).
  const float kFontPx = 12.5f * s;
  const float kInset = 12.0f * s;
  const float maxH = avail.y * 0.34f;
  const float width = std::max(1.0f, avail.x - 2.0f * kInset);
  const float textW = std::max(1.0f, width - 28.0f * s);

  const std::string title =
      std::to_string(errors.size()) + (errors.size() == 1 ? " issue" : " issues");
  const float titleH = font->CalcTextSizeA(kFontPx, FLT_MAX, 0.0f, title.c_str()).y;

  std::vector<std::string> bullets;
  std::vector<ImVec2> sizes;
  float contentH = titleH + 4.0f * s;
  for (const std::string& e : errors) {
    bullets.push_back("\xE2\x80\xA2 " + e);  // U+2022 bullet ~ <li>, approximating list markup
    sizes.push_back(font->CalcTextSizeA(kFontPx, FLT_MAX, textW, bullets.back().c_str()));
    contentH += sizes.back().y + 3.0f * s;
  }
  const float stripH = std::min(maxH, contentH + 20.0f * s);
  const ImVec2 stripMin(origin.x + kInset, origin.y + avail.y - kInset - stripH);
  const ImVec2 stripMax(origin.x + avail.x - kInset, origin.y + avail.y - kInset);

  dl->PushClipRect(stripMin, stripMax, true);
  dl->AddRectFilled(stripMin, stripMax, mixColor(kDanger, kPanel, 0.10f), 8.0f * s);
  dl->AddRect(stripMin, stripMax, mixColor(kDanger, kBorder, 0.40f), 8.0f * s, 1.0f);

  const float x = stripMin.x + 14.0f * s;
  float y = stripMin.y + 10.0f * s;
  dl->AddText(font, kFontPx, ImVec2(x, y), kDanger, title.c_str());
  y += titleH + 4.0f * s;
  for (std::size_t i = 0; i < bullets.size(); ++i) {
    dl->AddText(font, kFontPx, ImVec2(x, y), kTextCol, bullets[i].c_str(), nullptr, textW);
    y += sizes[i].y + 3.0f * s;
  }
  dl->PopClipRect();
}

struct ControlsHover {
  bool zoomIn{false}, zoomOut{false}, fit{false};
};

void paintControls(ImDrawList* dl, ImVec2 rectMin, float btnSize, ControlsHover hv, float s) {
  ImFont* font = ImGui::GetFont();
  const ImVec2 rectMax(rectMin.x + btnSize, rectMin.y + btnSize * 3.0f);
  dl->AddRectFilled(rectMin, rectMax, kPanel, 8.0f * s);
  dl->AddRect(rectMin, rectMax, kBorder, 8.0f * s, 1.0f);
  dl->AddLine(ImVec2(rectMin.x, rectMin.y + btnSize), ImVec2(rectMax.x, rectMin.y + btnSize),
             kBorder, 1.0f);
  dl->AddLine(ImVec2(rectMin.x, rectMin.y + 2.0f * btnSize),
             ImVec2(rectMax.x, rectMin.y + 2.0f * btnSize), kBorder, 1.0f);

  // ASCII-safe glyph substitutes (RF's zoom-in/out/fit-view icons are SVG, not text; '-' stands
  // in for the real minus sign U+2212 and "[]" for the fit-view frame icon '⛶' — neither is in
  // the embedded font's glyph ranges; see builder_canvas.hpp implementation notes).
  const char* glyphs[3] = {"+", "-", "[]"};
  const bool hovers[3] = {hv.zoomIn, hv.zoomOut, hv.fit};
  for (int row = 0; row < 3; ++row) {
    const ImVec2 cellMin(rectMin.x, rectMin.y + btnSize * static_cast<float>(row));
    const ImVec2 cellMax(cellMin.x + btnSize, cellMin.y + btnSize);
    if (hovers[row]) dl->AddRectFilled(cellMin, cellMax, kPanel2);
    // 13 CSS px at the 26-px button = btnSize/2 — btnSize already carries the UI scale.
    const float glyphPx = btnSize * 0.5f;
    const ImVec2 sz = font->CalcTextSizeA(glyphPx, FLT_MAX, 0.0f, glyphs[row]);
    dl->AddText(font, glyphPx,
               ImVec2(cellMin.x + (btnSize - sz.x) * 0.5f, cellMin.y + (btnSize - sz.y) * 0.5f),
               kMuted, glyphs[row]);
  }
}

void paintMiniMap(ImDrawList* dl, ImVec2 rectMin, ImVec2 rectSize, const ca::GraphLayout& layout,
                 const ca::MiniMapTransform& mini, const ca::Rect& viewportFlowRect, float s) {
  const ImVec2 rectMax(rectMin.x + rectSize.x, rectMin.y + rectSize.y);
  dl->AddRectFilled(rectMin, rectMax, kPanel, 8.0f * s);
  dl->PushClipRect(rectMin, rectMax, true);

  // `mini` maps flow → CSS minimap px (miniMapFit ran on the CSS kMiniMapW/H); ×s lands it in
  // physical px inside the s-scaled rect. miniMapDrag's input divides by s symmetrically.
  const auto M = [&](ca::Vec2 p) {
    return ImVec2(rectMin.x + static_cast<float>(p.x * mini.scale + mini.offset.x) * s,
                 rectMin.y + static_cast<float>(p.y * mini.scale + mini.offset.y) * s);
  };
  for (const ca::NodeLayout& n : layout.nodes) {
    dl->AddRectFilled(M({n.rect.x, n.rect.y}), M({n.rect.right(), n.rect.bottom()}),
                     partMiniMapColor(n.kind));
  }

  ImVec2 vpMin = M({viewportFlowRect.x, viewportFlowRect.y});
  ImVec2 vpMax = M({viewportFlowRect.right(), viewportFlowRect.bottom()});
  vpMin.x = std::clamp(vpMin.x, rectMin.x, rectMax.x);
  vpMin.y = std::clamp(vpMin.y, rectMin.y, rectMax.y);
  vpMax.x = std::clamp(vpMax.x, rectMin.x, rectMax.x);
  vpMax.y = std::clamp(vpMax.y, rectMin.y, rectMax.y);
  const ImU32 mask = IM_COL32(11, 15, 20, 184);  // rgba(11,15,20,0.72)
  dl->AddRectFilled(ImVec2(rectMin.x, rectMin.y), ImVec2(rectMax.x, vpMin.y), mask);      // top
  dl->AddRectFilled(ImVec2(rectMin.x, vpMax.y), ImVec2(rectMax.x, rectMax.y), mask);      // bottom
  dl->AddRectFilled(ImVec2(rectMin.x, vpMin.y), ImVec2(vpMin.x, vpMax.y), mask);          // left
  dl->AddRectFilled(ImVec2(vpMax.x, vpMin.y), ImVec2(rectMax.x, vpMax.y), mask);          // right

  dl->PopClipRect();
  dl->AddRect(rectMin, rectMax, kBorder, 8.0f * s, 1.0f);
}

}  // namespace

void drawBuilderCanvas(cryo::app::AppState& app, BuilderUiState& ui) {
  ImVec2 avail = ImGui::GetContentRegionAvail();
  avail.x = std::max(1.0f, avail.x);
  avail.y = std::max(1.0f, avail.y);
  // Session UI scale (fix 2026-07-11): the canvas VIEW (ui.canvas.view), canvasSizeScreen,
  // and every interaction coordinate stay in CSS space — identical to the web, where the
  // browser multiplies by devicePixelRatio at raster time. Painting goes through `paintView`
  // (x·s, y·s, zoom·s) below, which scales nodes/text/pins/edges/dots uniformly; pointer
  // input divides by s on the way in. The layout measurer stays UNSCALED — flow units are
  // what zoom multiplies, and the headless --dump-graph-layout byte golden shares that
  // measurer (headless uiScale() == 1.0, ui_scale.hpp).
  const float s = uiScale();
  ui.canvasSizeScreen = {static_cast<double>(avail.x / s), static_cast<double>(avail.y / s)};
  const ImVec2 origin = ImGui::GetCursorScreenPos();

  // Layout built ONCE/frame; beginFrame consumes needFitView (contract: called first).
  const ca::TextMeasurer measure = [](const std::string& text, double fontSizePx) -> ca::Vec2 {
    const ImVec2 sz =
        ImGui::GetFont()->CalcTextSizeA(static_cast<float>(fontSizePx), FLT_MAX, 0.0f, text.c_str());
    return {sz.x, sz.y};
  };
  const ca::GraphLayout layout = ca::layoutGraph(app.nodes, measure);
  ca::beginFrame(ui.canvas, layout, ui.canvasSizeScreen);
  const ca::ViewTransform paintView{ui.canvas.view.x * s, ui.canvas.view.y * s,
                                    ui.canvas.view.zoom * s};

  // Overlay rects, computed once so the input pass and the paint pass agree on geometry.
  // CSS px × s, the drawPlateLegend convention.
  const float kMargin = 12.0f * s;
  const float kBtnSize = 26.0f * s;
  const ImVec2 controlsMin(origin.x + kMargin, origin.y + avail.y - kMargin - kBtnSize * 3.0f);
  const ImVec2 miniSize(static_cast<float>(ca::kMiniMapW) * s,
                        static_cast<float>(ca::kMiniMapH) * s);
  const ImVec2 miniMin(origin.x + avail.x - kMargin - miniSize.x,
                      origin.y + avail.y - kMargin - miniSize.y);

  // Minimap transform: needed by BOTH miniMapDrag (input) and the painter.
  const ca::Vec2 vpTL = ca::screenToFlow(ui.canvas.view, {0.0, 0.0});
  const ca::Vec2 vpBR = ca::screenToFlow(ui.canvas.view, ui.canvasSizeScreen);
  const ca::Rect viewportFlowRect{vpTL.x, vpTL.y, vpBR.x - vpTL.x, vpBR.y - vpTL.y};
  const ca::Rect contentBounds = unionRect(ca::graphBounds(layout), viewportFlowRect);
  const ca::MiniMapTransform mini = ca::miniMapFit(contentBounds, {ca::kMiniMapW, ca::kMiniMapH});

  // ============================================================================================
  // PASS 1 — items. Overlays submitted FIRST so they steal hover/clicks from the background
  // canvas item (see the file header comment for why this works).
  // ============================================================================================
  ImGuiIO& io = ImGui::GetIO();

  ImGui::SetCursorScreenPos(ImVec2(controlsMin.x, controlsMin.y));
  ImGui::InvisibleButton("##builder_zoom_in", ImVec2(kBtnSize, kBtnSize));
  const bool hoverIn = ImGui::IsItemHovered();
  const bool clickIn = ImGui::IsItemClicked();
  ImGui::SetCursorScreenPos(ImVec2(controlsMin.x, controlsMin.y + kBtnSize));
  ImGui::InvisibleButton("##builder_zoom_out", ImVec2(kBtnSize, kBtnSize));
  const bool hoverOut = ImGui::IsItemHovered();
  const bool clickOut = ImGui::IsItemClicked();
  ImGui::SetCursorScreenPos(ImVec2(controlsMin.x, controlsMin.y + kBtnSize * 2.0f));
  ImGui::InvisibleButton("##builder_fit", ImVec2(kBtnSize, kBtnSize));
  const bool hoverFit = ImGui::IsItemHovered();
  const bool clickFit = ImGui::IsItemClicked();

  ImGui::SetCursorScreenPos(miniMin);
  ImGui::InvisibleButton("##builder_minimap", miniSize);
  const bool miniHovered = ImGui::IsItemHovered();
  const bool miniActive = ImGui::IsItemActive();

  ImGui::SetCursorScreenPos(origin);
  ImGui::InvisibleButton("##builder_canvas_main", avail);
  const bool canvasHovered = ImGui::IsItemHovered();
  const bool canvasClicked = ImGui::IsItemClicked();

  // ---- apply input --------------------------------------------------------------------------
  if (clickIn) ca::zoomStep(ui.canvas, 1.2, ui.canvasSizeScreen);
  if (clickOut) ca::zoomStep(ui.canvas, 1.0 / 1.2, ui.canvasSizeScreen);
  if (clickFit) ui.canvas.needFitView = true;

  if (miniActive && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
    // miniMapDrag converts minimap px → flow via mini.scale, which is CSS-space — divide the
    // physical mouse delta by s to match.
    ca::miniMapDrag(ui.canvas,
                    {static_cast<double>(io.MouseDelta.x / s),
                     static_cast<double>(io.MouseDelta.y / s)},
                    mini);
  }
  if (miniHovered && io.MouseWheel != 0.0f) {
    // Anchor about the canvas center (matching the +/- controls) — the minimap's own coordinate
    // space isn't a canvas screenPt, so this is a documented approximation of RF's <MiniMap
    // zoomable> anchor semantics.
    const ca::Vec2 center{ui.canvasSizeScreen.x * 0.5, ui.canvasSizeScreen.y * 0.5};
    ca::wheelZoom(ui.canvas, center, static_cast<double>(io.MouseWheel));
  }

  const ca::Vec2 localMouse{static_cast<double>((io.MousePos.x - origin.x) / s),
                            static_cast<double>((io.MousePos.y - origin.y) / s)};
  if (canvasClicked) ca::pointerDown(ui.canvas, app, layout, localMouse);
  if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && ui.canvas.drag != ca::DragKind::None) {
    ca::pointerMove(ui.canvas, app, layout, localMouse);
  }
  if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ui.canvas.drag != ca::DragKind::None) {
    ca::pointerUp(ui.canvas, app, layout, localMouse);
  }
  if (canvasHovered && io.MouseWheel != 0.0f) {
    ca::wheelZoom(ui.canvas, localMouse, static_cast<double>(io.MouseWheel));
  }
  if (canvasHovered || ui.canvas.drag != ca::DragKind::None) {
    if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
      ca::deleteKey(ui.canvas, app);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ca::escapeKey(ui.canvas);
  }

  // ============================================================================================
  // PASS 2 — paint, in the exact order builder_canvas.hpp specifies.
  // ============================================================================================
  ImDrawList* dl = ImGui::GetWindowDrawList();
  dl->PushClipRect(origin, ImVec2(origin.x + avail.x, origin.y + avail.y), true);

  paintDots(dl, origin, avail, paintView);
  paintEdges(dl, origin, paintView, layout, app.edges, ui.canvas.selectedEdgeId);
  if (ui.canvas.wire) paintWire(dl, origin, paintView, layout, *ui.canvas.wire);

  // Nodes: array order, selected node LAST (paints on top, mirrors DOM z-order on select).
  for (const ca::NodeLayout& n : layout.nodes) {
    const bool selected = app.selectedNodeId.has_value() && *app.selectedNodeId == n.id;
    if (!selected) paintNode(dl, n, paintView, origin, false, measure);
  }
  if (app.selectedNodeId) {
    const ca::NodeLayout* sel = ca::findNode(layout, *app.selectedNodeId);
    if (sel) paintNode(dl, *sel, paintView, origin, true, measure);
  }

  if (app.nodes.empty()) paintEmptyHint(dl, origin, avail, s);
  if (!app.compileErrors.empty()) paintCompileIssues(dl, origin, avail, app.compileErrors, s);
  paintControls(dl, controlsMin, kBtnSize, ControlsHover{hoverIn, hoverOut, hoverFit}, s);
  paintMiniMap(dl, miniMin, miniSize, layout, mini, viewportFlowRect, s);

  dl->PopClipRect();
}

}  // namespace cryostudio::ui
