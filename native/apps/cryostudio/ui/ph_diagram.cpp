// ============================================================================================
// ui/ph_diagram.cpp — ImDrawList port of src/ui/results/PhDiagram.tsx (N5.3, D-E3-6).
//
// The web renders an SVG with a 560x420 viewBox scaled to the card width; here we reserve an
// ImGui item of `avail.x` (clamped) at the same 560:420 aspect and paint into the current
// window's draw list with a uniform scale + item origin (the SVG-viewBox mapping). ALL geometry
// is computed in the 560x420 logical space via the already-ported cryo::app ph_scale math — the
// exact same functions PhDiagram.tsx composes — then mapped by (origin + scale * logical). The
// pipeline order (background → grid+ticks → dome → band → cycle → points → axes → note) is the
// web's SVG document order verbatim.
//
// Text: drawn at the results.css .rv-ph-* SVG font sizes (10-11px in viewBox units) scaled by
// the same viewBox->screen factor as the geometry — the web's own rule. (2026-07-11: amends the
// N5.3 DEVIATION that drew at the window font size; that read fine on wide Results cards but
// collided the point/band labels on the 360-px Workshop HUD card. Replacement deviation: a
// 6-CSS-px legibility floor the web does not have.) Anchor math (end/middle/start) is reproduced
// via CalcTextSizeA at the drawn size, then the
// anchor point is mapped to screen space so labels sit where the SVG placed them. Colors are
// hex-verbatim from src/index.css :root (the theme the SVG actually renders under — the same
// values status_bar.cpp / top_bar.cpp already carry; results.css references them via
// var(--accent, …) with the #5fd7ff etc. as mere fallbacks). Numerics stay double throughout
// (the web is JS doubles); we cast to float only when constructing ImVec2.
// ============================================================================================
#include "ph_diagram.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/ph_scale.hpp"
#include "cryo/app/units.hpp"
#include "ui_scale.hpp"

namespace cryostudio::ui {

namespace {

// --- src/index.css :root palette (hex-verbatim; results.css references these via var(--X)). ---
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);  // --panel-2  (.rv-ph-bg fill, pt stroke)
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);  // --border   (.rv-ph-grid / .rv-ph-axis)
constexpr ImU32 kMuted = IM_COL32(0x7e, 0x93, 0xa9, 255);   // --muted    (.rv-ph-tick / axis-label)
constexpr ImU32 kText = IM_COL32(0xd8, 0xe4, 0xef, 255);    // --text     (.rv-ph-pt-label)
constexpr ImU32 kAccent = IM_COL32(0x53, 0xd7, 0xf0, 255);  // --accent   (dome / cycle / pt)
constexpr ImU32 kHot = IM_COL32(0xff, 0x8a, 0x3d, 255);     // --hot      (band / pt-hot)
constexpr ImU32 kWarn = IM_COL32(0xf0, 0xb4, 0x29, 255);    // --warn     (.rv-ph-note)

// results.css :root local fallbacks match, so the above is the single source of truth.

// PhDiagram.tsx:20-23 — the logical SVG canvas.
constexpr double W = 560.0;
constexpr double H = 420.0;
constexpr cryo::app::PlotMargin MARGIN{/*left=*/62, /*right=*/18, /*top=*/26, /*bottom=*/46};
const char* const CYCLE_IDS[] = {"1", "2", "3", "4"};

// results.css fill-opacity/stroke-opacity/stroke-width applied to the base colors above.
ImU32 withAlpha(ImU32 col, float alpha) {
  ImVec4 v = ImGui::ColorConvertU32ToFloat4(col);
  v.w *= alpha;
  return ImGui::ColorConvertFloat4ToU32(v);
}

bool isFin(double v) { return std::isfinite(v); }

}  // namespace

void drawPhDiagram(const cryo::LoopResult& loop, const cryo::SaturationDome* dome,
                   const OtherLoopBand* otherBand) {
  namespace app = cryo::app;

  // ---- reserve the item: avail width (clamped) at the 560:420 viewBox aspect --------------------
  const double us = static_cast<double>(uiScale());
  double itemW = ImGui::GetContentRegionAvail().x;
  itemW = std::clamp(itemW, 240.0 * us, W * 2.0 * us);  // sane [240, 1120] CSS-px range, scaled
  const double itemH = itemW * H / W;          // uniform SVG-viewBox scale
  const double scaleF = itemW / W;             // logical(560x420) -> screen pixels

  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##ph_diagram",
                         ImVec2(static_cast<float>(itemW), static_cast<float>(itemH)));

  ImDrawList* dl = ImGui::GetWindowDrawList();

  // Map a logical (560x420-space) point to screen space.
  auto S = [&](double lx, double ly) {
    return ImVec2(static_cast<float>(origin.x + scaleF * lx),
                  static_cast<float>(origin.y + scaleF * ly));
  };

  // results.css .rv-ph-* font sizes (viewBox units) mapped by the same scale as the geometry,
  // floored at 6 CSS px so degenerate-narrow cards stay legible (the web has NO floor — recorded
  // deviation; below the floor the text proportions gently diverge from the SVG).
  ImFont* const font = ImGui::GetFont();
  const auto phTextPx = [&](double svgPx) {
    return static_cast<float>(std::max(svgPx * scaleF, 6.0 * us));
  };

  // ---- pts = statePoints filtered to CYCLE_IDS in order, finite h & P, P>0 (TSX:41-44) ----------
  std::vector<const cryo::StatePoint*> pts;
  for (const char* id : CYCLE_IDS) {
    const cryo::StatePoint* found = nullptr;
    for (const cryo::StatePoint& p : loop.statePoints) {
      if (p.id == id) { found = &p; break; }
    }
    if (found && isFin(found->h) && isFin(found->P) && found->P > 0) pts.push_back(found);
  }

  // ---- clip dome low-P tail (TSX:47-54) ---------------------------------------------------------
  std::vector<double> relevantPs;
  for (const cryo::StatePoint* p : pts) relevantPs.push_back(p->P);
  if (otherBand) { relevantPs.push_back(otherBand->Pe); relevantPs.push_back(otherBand->Pc); }
  const double pFloor = app::domePressureFloor(relevantPs);

  app::PhDomeArrays clippedDome;
  bool haveClipped = false;
  if (dome != nullptr) {
    app::PhDomeArrays domeArr;
    domeArr.P = dome->P;
    domeArr.Tbubble = dome->Tbubble;
    domeArr.Tdew = dome->Tdew;
    domeArr.hLiq = dome->hLiq;
    domeArr.hVap = dome->hVap;
    clippedDome = app::filterDomeToFloor(domeArr, pFloor);
    haveClipped = true;
  }
  const bool domeOk = haveClipped && clippedDome.P.size() >= 2;

  // ---- hSamples / pSamples EXACTLY as the web (TSX:56-62) ----------------------------------------
  std::vector<double> hSamples;
  std::vector<double> pSamples;
  for (const cryo::StatePoint* p : pts) hSamples.push_back(p->h);
  for (const cryo::StatePoint* p : pts) pSamples.push_back(p->P);
  if (domeOk) {
    hSamples.insert(hSamples.end(), clippedDome.hLiq.begin(), clippedDome.hLiq.end());
    hSamples.insert(hSamples.end(), clippedDome.hVap.begin(), clippedDome.hVap.end());
    pSamples.insert(pSamples.end(), clippedDome.P.begin(), clippedDome.P.end());
  }
  if (otherBand) { pSamples.push_back(otherBand->Pe); pSamples.push_back(otherBand->Pc); }

  // ---- domain + scale (TSX:64-66) ---------------------------------------------------------------
  const app::PhDomain domain = app::computePhDomain(hSamples, pSamples);
  const app::PhScale scale = app::makePhScale(domain, W, H, MARGIN);
  const double x0 = scale.plot.x0;
  const double x1 = scale.plot.x1;
  const double y0 = scale.plot.y0;
  const double y1 = scale.plot.y1;
  const double xMid = (x0 + x1) / 2.0;

  // ==== 1. plot background (TSX:106; .rv-ph-bg) ==================================================
  dl->AddRectFilled(S(x0, y0), S(x1, y1), kPanel2);

  // ==== 2. grid + ticks (TSX:109-132) ============================================================
  // .rv-ph-grid: --border, width 1, dash 2 4 — ImDrawList has no native dashes, so a solid thin
  // line stands in (color/placement are the load-bearing parity; the dash is decorative).
  const std::vector<double> pTicks = app::pressureTicksBar(domain.pMin, domain.pMax);
  for (double bar : pTicks) {
    const double y = scale.y(bar * 1e5);
    if (!isFin(y) || y < y0 - 0.5 || y > y1 + 0.5) continue;
    dl->AddLine(S(x0, y), S(x1, y), kBorder, 1.0f);
    // fmtBarTick (TSX:38): bar<1 ? fmt(bar,2) : fmt(bar,0)
    const std::string label = bar < 1.0 ? app::fmt(bar, 2) : app::fmt(bar, 0);
    // textAnchor="end" at (x0-7, y+3): right-anchor, +3 baseline nudge in logical units.
    const float fs = phTextPx(10.0);  // .rv-ph-tick
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label.c_str());
    const ImVec2 anchor = S(x0 - 7.0, y + 3.0);
    // The SVG y is a text baseline; ImGui pos is the text top. Shift up by the ascent (~size)
    // so the glyph sits on the same visual line the SVG baseline implies.
    const ImVec2 pos(anchor.x - tsz.x, anchor.y - fs);
    dl->AddText(font, fs, pos, kMuted, label.c_str());
  }

  const std::vector<double> hTicks = app::enthalpyTicks(domain.hMin, domain.hMax, 6);
  for (double h : hTicks) {
    const double x = scale.x(h);
    if (!isFin(x) || x < x0 - 0.5 || x > x1 + 0.5) continue;
    dl->AddLine(S(x, y0), S(x, y1), kBorder, 1.0f);
    // textAnchor="middle" at (x, y1+15): fmt(toKJkg(h), 0)
    const std::string label = app::fmt(app::toKJkg(h), 0);
    const float fs = phTextPx(10.0);  // .rv-ph-tick
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label.c_str());
    const ImVec2 anchor = S(x, y1 + 15.0);
    const ImVec2 pos(anchor.x - tsz.x * 0.5f, anchor.y - fs);
    dl->AddText(font, fs, pos, kMuted, label.c_str());
  }

  // ==== 3. saturation dome (TSX:69-75, 135-136) ==================================================
  if (domeOk) {
    const std::vector<std::pair<double, double>> outline =
        app::domeOutlinePoints(clippedDome.P, clippedDome.hLiq, clippedDome.hVap);
    // Map (h, P) -> screen; drop non-finite points (svgPath's isFin filter, TSX:70/195).
    std::vector<ImVec2> poly;
    poly.reserve(outline.size());
    for (const auto& hp : outline) {
      const double px = scale.x(hp.first);
      const double py = scale.y(hp.second);
      if (isFin(px) && isFin(py)) poly.push_back(S(px, py));
    }
    if (poly.size() >= 2) {
      // .rv-ph-dome-fill: --accent @ fill-opacity 0.06 — closed NON-convex outline.
      dl->AddConcavePolyFilled(poly.data(), static_cast<int>(poly.size()),
                               withAlpha(kAccent, 0.06f));
      // .rv-ph-dome-line: --accent @ stroke-opacity 0.55, width 1.5. The web strokes svgPath(_,
      // false) — an OPEN polyline (the outline's two branches already join at both ends, so it
      // does NOT re-close the last->first segment). Match that: no ImDrawFlags_Closed.
      dl->AddPolyline(poly.data(), static_cast<int>(poly.size()), withAlpha(kAccent, 0.55f), 0,
                      1.5f * static_cast<float>(scaleF));
    }
  }

  // ==== 4. other-loop pressure band (cascade overlap) (TSX:82-91, 139-148) ========================
  bool bandOk = false;
  double bandTop = 0.0;
  double bandBot = 0.0;
  if (otherBand && isFin(otherBand->Pe) && isFin(otherBand->Pc)) {
    const double pHi = std::max(otherBand->Pe, otherBand->Pc);
    const double pLo = std::min(otherBand->Pe, otherBand->Pc);
    if (pLo > 0) {
      const double top = std::max(scale.y(pHi), y0);
      const double bot = std::min(scale.y(pLo), y1);
      if (isFin(top) && isFin(bot) && bot - top > 2.0) {
        bandOk = true;
        bandTop = top;
        bandBot = bot;
      }
    }
  }
  if (bandOk && otherBand) {
    // .rv-ph-band: --hot @ fill-opacity 0.07
    dl->AddRectFilled(S(x0, bandTop), S(x1, bandBot), withAlpha(kHot, 0.07f));
    // .rv-ph-band-edge: --hot @ stroke-opacity 0.4, width 1, dash 5 4 (dash decorative).
    dl->AddLine(S(x0, bandTop), S(x1, bandTop), withAlpha(kHot, 0.4f), 1.0f);
    dl->AddLine(S(x0, bandBot), S(x1, bandBot), withAlpha(kHot, 0.4f), 1.0f);
    // .rv-ph-band-label: --hot @ fill-opacity 0.75; textAnchor="end" at
    // (x1-6, min(bot-5, y1-5)).
    const std::string& label = otherBand->label;
    const float fs = phTextPx(10.0);  // .rv-ph-band-label
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label.c_str());
    const double ly = std::min(bandBot - 5.0, y1 - 5.0);
    const ImVec2 anchor = S(x1 - 6.0, ly);
    const ImVec2 pos(anchor.x - tsz.x, anchor.y - fs);
    dl->AddText(font, fs, pos, withAlpha(kHot, 0.75f), label.c_str());
  }

  // ==== 5. cycle overlay 1→2→3→4→1 (TSX:78-79, 151, 152-166) ======================================
  // cyclePx in logical space.
  std::vector<std::pair<double, double>> cyclePx;
  cyclePx.reserve(pts.size());
  for (const cryo::StatePoint* p : pts) cyclePx.emplace_back(scale.x(p->h), scale.y(p->P));

  // Closed cycle path (only when >=2 pts) — .rv-ph-cycle: --accent, width 2, linejoin round.
  if (cyclePx.size() >= 2) {
    std::vector<ImVec2> poly;
    poly.reserve(cyclePx.size());
    bool allFin = true;
    for (const auto& c : cyclePx) {
      if (!isFin(c.first) || !isFin(c.second)) { allFin = false; break; }
      poly.push_back(S(c.first, c.second));
    }
    // svgPath drops non-finite points then needs >=2; matched by requiring all finite here (the
    // cycle points came from finite pts, so this is belt-and-suspenders).
    if (allFin && poly.size() >= 2) {
      dl->AddPolyline(poly.data(), static_cast<int>(poly.size()), kAccent, ImDrawFlags_Closed,
                      2.0f * static_cast<float>(scaleF));
    }
  }

  // Per-point circle + label (TSX:152-166).
  const double pLabelMid = std::sqrt(domain.pMin * domain.pMax);
  for (std::size_t i = 0; i < cyclePx.size(); ++i) {
    const cryo::StatePoint* p = pts[i];
    const double px = cyclePx[i].first;
    const double py = cyclePx[i].second;
    if (!isFin(px) || !isFin(py)) continue;

    // circle r=4, fill --accent (or --hot for id "2"), stroke --panel-2 width 1.5.
    const bool hot = (p->id == "2");
    const ImVec2 center = S(px, py);
    const float r = 4.0f * static_cast<float>(scaleF);
    dl->AddCircleFilled(center, r, hot ? kHot : kAccent);
    dl->AddCircle(center, r, kPanel2, 0, 1.5f * static_cast<float>(scaleF));

    // label "<id> · <fmtT(T)>" byte-verbatim (U+00B7 middle dot). fmtT(T) = "<C> °C".
    const std::string label = std::string(p->id) + " \xC2\xB7 " + app::fmtT(p->T);
    const bool isUpper = p->P >= pLabelMid;
    const bool anchorEnd = px > xMid;                 // 'end' vs 'start'
    const double lx = anchorEnd ? px - 7.0 : px + 7.0;
    double ly = isUpper ? py - 8.0 : py + 15.0;
    ly = std::min(std::max(ly, y0 + 10.0), y1 - 4.0);  // clamp to [y0+10, y1-4]

    const float fs = phTextPx(11.0);  // .rv-ph-pt-label
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, label.c_str());
    const ImVec2 anchor = S(lx, ly);
    const float tx = anchorEnd ? anchor.x - tsz.x : anchor.x;
    const ImVec2 pos(tx, anchor.y - fs);
    // .rv-ph-pt-label paints a --panel-2 stroke halo (paint-order: stroke) behind --text glyphs
    // for legibility over the plot; ImDrawList text has no stroke, so we skip the halo (color +
    // placement are the parity) — recorded as a DEVIATION.
    dl->AddText(font, fs, pos, kText, label.c_str());
  }

  // ==== 6. axes (TSX:169-182) ====================================================================
  // .rv-ph-axis: --border, width 1.5. left + bottom.
  dl->AddLine(S(x0, y0), S(x0, y1), kBorder, 1.5f * static_cast<float>(scaleF));
  dl->AddLine(S(x0, y1), S(x1, y1), kBorder, 1.5f * static_cast<float>(scaleF));

  // x-axis label "h — kJ/kg" (U+2014 em-dash) centered at (xMid, H-10).
  {
    const char* xlabel = "h \xE2\x80\x94 kJ/kg";
    const float fs = phTextPx(11.0);  // .rv-ph-axis-label
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, xlabel);
    const ImVec2 anchor = S(xMid, H - 10.0);
    const ImVec2 pos(anchor.x - tsz.x * 0.5f, anchor.y - fs);
    dl->AddText(font, fs, pos, kMuted, xlabel);
  }

  // y-axis label "P — bar (log)": the SVG rotates it -90°. DEVIATION (pre-approved by [F]):
  // ImDrawList cannot rotate text, so render it HORIZONTALLY at the top-left of the canvas,
  // small + muted. Placed just inside the top-left margin corner.
  {
    const char* ylabel = "P \xE2\x80\x94 bar (log)";
    const ImVec2 pos = S(4.0, 12.0);
    dl->AddText(font, phTextPx(11.0) /* .rv-ph-axis-label */, pos, kMuted, ylabel);
  }

  // ==== 7. no-dome note (TSX:184-188) ============================================================
  if (!domeOk) {
    const std::string note =
        "No saturation dome for " + loop.refrigerant + " \xE2\x80\x94 showing cycle only";
    const float fs = phTextPx(11.0);  // .rv-ph-note
    const ImVec2 tsz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, note.c_str());
    const ImVec2 anchor = S(xMid, y0 + 16.0);
    const ImVec2 pos(anchor.x - tsz.x * 0.5f, anchor.y - fs);
    dl->AddText(font, fs, pos, kWarn, note.c_str());
  }
}

}  // namespace cryostudio::ui
