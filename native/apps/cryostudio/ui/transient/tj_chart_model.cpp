// ============================================================================================
// ui/transient/tj_chart_model.cpp — see tj_chart_model.hpp. ImGui-free.
// ============================================================================================
#include "ui/transient/tj_chart_model.hpp"

#include <algorithm>
#include <cmath>

namespace cryostudio::ui {

namespace {
bool isFin(double v) { return std::isfinite(v); }

// Standard "nice number" rounding (Graphics Gems). `round` snaps to the nearest 1/2/5/10;
// otherwise it takes the ceiling into that set.
double niceNum(double range, bool round) {
  if (!(range > 0.0)) return 1.0;
  const double exp = std::floor(std::log10(range));
  const double frac = range / std::pow(10.0, exp);
  double nice;
  if (round) {
    nice = frac < 1.5 ? 1.0 : frac < 3.0 ? 2.0 : frac < 7.0 ? 5.0 : 10.0;
  } else {
    nice = frac <= 1.0 ? 1.0 : frac <= 2.0 ? 2.0 : frac <= 5.0 ? 5.0 : 10.0;
  }
  return nice * std::pow(10.0, exp);
}
}  // namespace

TjChartBounds computeTjChartBounds(const std::vector<double>& timeS,
                                   const std::vector<std::vector<double>>& seriesK,
                                   std::optional<double> junctionLimitK) {
  TjChartBounds b;

  // Time: marches start at t = 0.
  double tMax = 0.0;
  for (double t : timeS) {
    if (isFin(t)) tMax = std::max(tMax, t);
  }
  b.tMin = 0.0;
  b.tMax = tMax > 0.0 ? tMax : 1.0;

  // Temperature: finite extent of every series + the junction limit.
  double lo = 0.0;
  double hi = 0.0;
  bool any = false;
  for (const std::vector<double>& s : seriesK) {
    for (double v : s) {
      if (!isFin(v)) continue;
      if (!any) {
        lo = hi = v;
        any = true;
      } else {
        lo = std::min(lo, v);
        hi = std::max(hi, v);
      }
    }
  }
  if (junctionLimitK.has_value() && isFin(*junctionLimitK)) {
    if (!any) {
      lo = hi = *junctionLimitK;
      any = true;
    } else {
      lo = std::min(lo, *junctionLimitK);
      hi = std::max(hi, *junctionLimitK);
    }
  }
  if (!any) {
    lo = 250.0;
    hi = 350.0;
  }
  if (hi - lo < 1e-9) {
    lo -= 1.0;
    hi += 1.0;
  }
  const double pad = (hi - lo) * 0.08;  // keep curves off the frame
  b.TminK = lo - pad;
  b.TmaxK = hi + pad;
  return b;
}

std::vector<double> niceTicks(double lo, double hi, int target) {
  std::vector<double> ticks;
  if (!(hi > lo) || !isFin(lo) || !isFin(hi)) {
    ticks.push_back(lo);
    return ticks;
  }
  if (target < 2) target = 2;
  const double range = niceNum(hi - lo, false);
  const double spacing = niceNum(range / (target - 1), true);
  if (!(spacing > 0.0)) {
    ticks.push_back(lo);
    return ticks;
  }
  const double niceMin = std::floor(lo / spacing) * spacing;
  const double niceMax = std::ceil(hi / spacing) * spacing;
  int guard = 0;
  for (double v = niceMin; v <= niceMax + spacing * 0.5 && guard < 10000; v += spacing, ++guard) {
    ticks.push_back(v);
  }
  return ticks;
}

std::optional<TjPeak> findTjPeak(const std::vector<double>& timeS,
                                 const std::vector<std::vector<double>>& seriesK) {
  std::optional<TjPeak> best;
  for (std::size_t si = 0; si < seriesK.size(); ++si) {
    const std::vector<double>& s = seriesK[si];
    for (std::size_t i = 0; i < s.size() && i < timeS.size(); ++i) {
      if (!isFin(s[i])) continue;
      if (!best.has_value() || s[i] > best->TK) {
        best = TjPeak{si, i, timeS[i], s[i]};
      }
    }
  }
  return best;
}

std::vector<std::pair<double, double>> filmEpisodeSpans(
    const std::vector<double>& timeS, const std::vector<double>& filmAreaFrac) {
  std::vector<std::pair<double, double>> spans;
  if (timeS.empty() || filmAreaFrac.size() != timeS.size()) return spans;
  bool open = false;
  double start = 0.0;
  for (std::size_t i = 0; i < timeS.size(); ++i) {
    const double f = isFin(filmAreaFrac[i]) ? filmAreaFrac[i] : 0.0;
    if (f > 0.0 && !open) {
      open = true;
      start = timeS[i];
    } else if (f <= 0.0 && open) {
      open = false;
      spans.emplace_back(start, timeS[i]);
    }
  }
  if (open) spans.emplace_back(start, timeS.back());
  return spans;
}

TjChartFit fitTjChart(double availWidthPx, double uiScale) {
  const double lo = kTjChartMinWidthPx * uiScale;
  const double hi = std::max(lo, kTjChartMaxWidthPx * uiScale);
  const double w = std::clamp(availWidthPx, lo, hi);
  return TjChartFit{w, w * kTjChartAspectHOverW};
}

double maxTjChartWidthForReserve(double belowSeparatorAvailH, double minReserveH,
                                 double uiScale) {
  const double maxChartH = std::max(0.0, belowSeparatorAvailH - minReserveH);
  return std::max(kTjChartMinWidthPx * uiScale, maxChartH / kTjChartAspectHOverW);
}

double maxTjChartWidthForColumnHeight(double columnAvailH, double heightFraction,
                                      double uiScale) {
  const double maxChartH = std::max(0.0, columnAvailH) * std::max(0.0, heightFraction);
  return std::max(kTjChartMinWidthPx * uiScale, maxChartH / kTjChartAspectHOverW);
}

}  // namespace cryostudio::ui
