// ============================================================================================
// ui/transient/tj_chart.cpp — Surface 3: T_j-vs-time chart (NATIVE-ONLY). Adapts the ph_diagram
// pattern: a logical viewBox mapped to the available width, all geometry computed in logical
// space via the pure tj_chart_model (bounds/ticks/peak), then painted with ImDrawList polylines.
// T_max + per-source T_j series, a junction-limit horizontal rule, a peak marker, an optional
// scrub highlight, and a hover readout. See transient_panels.hpp / tj_chart_model.hpp.
// ============================================================================================
#include "ui/transient/transient_panels.hpp"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>
#include <vector>

#include "cryo/app/units.hpp"
#include "ui/platelab/plate_panel_widgets.hpp"
#include "ui/transient/tj_chart_model.hpp"
#include "ui/ui_scale.hpp"

namespace cryostudio::ui {

namespace {
namespace ca = cryo::app;
namespace panel = plate_panel_detail;

// src/index.css :root palette (hex-verbatim; the N5.3 rule — same values ph_diagram uses).
constexpr ImU32 kPanel2 = IM_COL32(0x18, 0x22, 0x30, 255);
constexpr ImU32 kBorder = IM_COL32(0x24, 0x34, 0x4a, 255);
constexpr ImU32 kMuted = IM_COL32(0x7e, 0x93, 0xa9, 255);
constexpr ImU32 kText = IM_COL32(0xd8, 0xe4, 0xef, 255);
constexpr ImU32 kAccent = IM_COL32(0x53, 0xd7, 0xf0, 255);
constexpr ImU32 kHot = IM_COL32(0xff, 0x8a, 0x3d, 255);
constexpr ImU32 kWarn = IM_COL32(0xf0, 0xb4, 0x29, 255);
constexpr ImU32 kOk = IM_COL32(0x43, 0xd1, 0x8a, 255);

// A small cycling palette for the per-source series (T_max is drawn hot separately).
constexpr ImU32 kSeriesPalette[] = {
    IM_COL32(0x53, 0xd7, 0xf0, 255), IM_COL32(0x9d, 0x7c, 0xf5, 255),
    IM_COL32(0x43, 0xd1, 0x8a, 255), IM_COL32(0xf0, 0xb4, 0x29, 255),
    IM_COL32(0xf5, 0x7c, 0xc0, 255),
};

constexpr double W = 560.0;
constexpr double H = 340.0;
constexpr double ML = 58.0, MR = 16.0, MT = 16.0, MB = 34.0;

bool isFin(double v) { return std::isfinite(v); }
}  // namespace

void drawTjChart(const std::vector<double>& timeS, const std::vector<TjChartSeries>& series,
                 std::optional<double> junctionLimitK, std::optional<double> highlightTimeS,
                 const std::vector<std::pair<double, double>>& filmEpisodes) {
  const float us = static_cast<float>(cryostudio::ui::uiScale());
  // Sizing factored into tj_chart_model.hpp (fitTjChart) so transient_view.cpp's reserve-driven
  // wrapper (the wide-tab preview-squeeze fix, D-E9-14) predicts this EXACT width/height instead
  // of duplicating the [kTjChartMinWidthPx, kTjChartMaxWidthPx] clamp + aspect ratio.
  const TjChartFit fit = fitTjChart(ImGui::GetContentRegionAvail().x, us);
  const float itemW = static_cast<float>(fit.width);
  const float itemH = static_cast<float>(fit.height);
  const double scaleF = static_cast<double>(itemW) / W;

  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##tj_chart", ImVec2(itemW, itemH));
  const bool hovered = ImGui::IsItemHovered();
  ImDrawList* dl = ImGui::GetWindowDrawList();

  auto S = [&](double lx, double ly) {
    return ImVec2(static_cast<float>(origin.x + scaleF * lx),
                  static_cast<float>(origin.y + scaleF * ly));
  };
  ImFont* const font = ImGui::GetFont();
  const float fs = std::max(10.0f * us, ImGui::GetFontSize() * 0.85f);
  auto drawText = [&](double lx, double ly, ImU32 col, const std::string& s, bool center = false,
                      bool right = false) {
    const ImVec2 sz = font->CalcTextSizeA(fs, FLT_MAX, 0.0f, s.c_str());
    ImVec2 pos = S(lx, ly);
    if (center) pos.x -= sz.x * 0.5f;
    if (right) pos.x -= sz.x;
    dl->AddText(font, fs, pos, col, s.c_str());
  };

  const double x0 = ML, x1 = W - MR, y0 = MT, y1 = H - MB;

  // Background frame.
  dl->AddRectFilled(S(x0, y0), S(x1, y1), kPanel2);

  // Collect series values for the model.
  std::vector<std::vector<double>> vals;
  vals.reserve(series.size());
  for (const TjChartSeries& s : series) vals.push_back(s.valuesK);

  const bool haveData = !timeS.empty() && !series.empty();
  if (!haveData) {
    dl->AddRect(S(x0, y0), S(x1, y1), kBorder, 0.0f, 0, 1.5f * static_cast<float>(scaleF));
    drawText((x0 + x1) / 2.0, (y0 + y1) / 2.0, kMuted, "Run a march to see T_j(t)", true);
    return;
  }

  const TjChartBounds b = computeTjChartBounds(timeS, vals, junctionLimitK);
  const double tSpan = (b.tMax - b.tMin) > 1e-12 ? (b.tMax - b.tMin) : 1.0;
  const double TSpan = (b.TmaxK - b.TminK) > 1e-12 ? (b.TmaxK - b.TminK) : 1.0;
  auto px = [&](double t) { return x0 + (t - b.tMin) / tSpan * (x1 - x0); };
  auto py = [&](double TK) { return y1 - (TK - b.TminK) / TSpan * (y1 - y0); };

  // E9/γ (D-E9γ-7): film-boiling episode bands — translucent EXPERIMENTAL overlay under the
  // grid and series (empty for every non-γ march; present-IFF the γ film-area series says so).
  for (std::size_t ei = 0; ei < filmEpisodes.size(); ++ei) {
    const double t0 = std::max(filmEpisodes[ei].first, b.tMin);
    const double t1 = std::min(filmEpisodes[ei].second, b.tMax);
    if (!(t1 > t0)) continue;
    constexpr ImU32 kFilmBand = IM_COL32(0xf0, 0xb4, 0x29, 34);  // kWarn at ~13% alpha
    dl->AddRectFilled(S(px(t0), y0), S(px(t1), y1), kFilmBand);
    if (ei == 0)
      drawText((px(t0) + px(t1)) / 2.0, y0 + 3.0, kWarn, "FILM (EXPERIMENTAL)", true);
  }

  // Grid + ticks.
  for (double t : niceTicks(b.tMin, b.tMax, 6)) {
    if (t < b.tMin - 1e-9 || t > b.tMax + 1e-9) continue;
    const double x = px(t);
    dl->AddLine(S(x, y0), S(x, y1), kBorder, 1.0f);
    drawText(x, y1 + 4.0, kMuted, ca::fmt(t, t < 10.0 ? 1 : 0), true);
  }
  for (double T : niceTicks(b.TminK, b.TmaxK, 5)) {
    if (T < b.TminK - 1e-9 || T > b.TmaxK + 1e-9) continue;
    const double y = py(T);
    dl->AddLine(S(x0, y), S(x1, y), kBorder, 1.0f);
    // Ticks labelled in °C (the app's temperature presentation unit).
    drawText(x0 - 5.0, y - fs * 0.5 / scaleF, kMuted, ca::fmt(T - 273.15, 0), false, true);
  }

  // Junction-limit horizontal rule.
  if (junctionLimitK.has_value() && isFin(*junctionLimitK) && *junctionLimitK >= b.TminK &&
      *junctionLimitK <= b.TmaxK) {
    const double y = py(*junctionLimitK);
    // dashed look via short segments.
    for (double x = x0; x < x1; x += 10.0) {
      dl->AddLine(S(x, y), S(std::min(x + 5.0, x1), y), kWarn, 1.5f * static_cast<float>(scaleF));
    }
    drawText(x1 - 2.0, y - fs / scaleF - 1.0, kWarn, "T_j limit", false, true);
  }

  // Series polylines.
  for (std::size_t si = 0; si < series.size(); ++si) {
    const std::vector<double>& v = series[si].valuesK;
    const ImU32 col = series[si].isTmax ? kHot : kSeriesPalette[si % 5];
    std::vector<ImVec2> poly;
    poly.reserve(std::min(v.size(), timeS.size()));
    for (std::size_t i = 0; i < v.size() && i < timeS.size(); ++i) {
      if (!isFin(v[i]) || !isFin(timeS[i])) continue;
      poly.push_back(S(px(timeS[i]), py(v[i])));
    }
    if (poly.size() >= 2) {
      dl->AddPolyline(poly.data(), static_cast<int>(poly.size()), col, 0,
                      (series[si].isTmax ? 2.2f : 1.5f) * static_cast<float>(scaleF));
    }
  }

  // Peak marker.
  if (std::optional<TjPeak> peak = findTjPeak(timeS, vals)) {
    const ImVec2 c = S(px(peak->t), py(peak->TK));
    dl->AddCircleFilled(c, 3.5f * static_cast<float>(scaleF), kHot);
    dl->AddCircle(c, 3.5f * static_cast<float>(scaleF), kPanel2, 0, 1.2f * static_cast<float>(scaleF));
    drawText(px(peak->t), py(peak->TK) - fs / scaleF - 2.0, kHot,
             "peak " + ca::fmtT(peak->TK), true);
  }

  // Scrub highlight (a vertical guide at the shown step's time).
  if (highlightTimeS.has_value() && isFin(*highlightTimeS) && *highlightTimeS >= b.tMin &&
      *highlightTimeS <= b.tMax) {
    const double x = px(*highlightTimeS);
    dl->AddLine(S(x, y0), S(x, y1), kOk, 1.0f * static_cast<float>(scaleF));
  }

  // Axes.
  dl->AddLine(S(x0, y0), S(x0, y1), kBorder, 1.5f * static_cast<float>(scaleF));
  dl->AddLine(S(x0, y1), S(x1, y1), kBorder, 1.5f * static_cast<float>(scaleF));
  drawText((x0 + x1) / 2.0, H - 12.0, kMuted, "t (s)", true);
  drawText(x0 - 52.0, y0 + 2.0, kMuted, "T_j (\xC2\xB0\x43)");

  // Hover readout — nearest sample by x.
  if (hovered) {
    const ImVec2 m = ImGui::GetIO().MousePos;
    const double tHover = b.tMin + (static_cast<double>(m.x - origin.x) / scaleF - x0) /
                                       (x1 - x0) * tSpan;
    // nearest sample index
    std::size_t nearest = 0;
    double bestd = 1e300;
    for (std::size_t i = 0; i < timeS.size(); ++i) {
      const double dd = std::fabs(timeS[i] - tHover);
      if (dd < bestd) {
        bestd = dd;
        nearest = i;
      }
    }
    if (nearest < timeS.size()) {
      const double x = px(timeS[nearest]);
      dl->AddLine(S(x, y0), S(x, y1), kMuted, 0.8f * static_cast<float>(scaleF));
      std::string tip = "t = " + ca::fmt(timeS[nearest], 2) + " s";
      for (std::size_t si = 0; si < series.size(); ++si) {
        if (nearest < series[si].valuesK.size() && isFin(series[si].valuesK[nearest])) {
          tip += "\n" + series[si].label + ": " + ca::fmtT(series[si].valuesK[nearest]);
        }
      }
      ImGui::SetTooltip("%s", tip.c_str());
    }
  }
  (void)kText;
  (void)kAccent;
}

}  // namespace cryostudio::ui
