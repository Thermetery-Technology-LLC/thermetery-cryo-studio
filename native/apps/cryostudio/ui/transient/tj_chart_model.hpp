// ============================================================================================
// ui/transient/tj_chart_model.hpp — pure axis/scale/peak math for the Tj-vs-time chart
// (NATIVE-ONLY). ImGui-free so the ctest can pin the tick selection + bounds + peak search; the
// painter (tj_chart.cpp) adapts the ph_diagram logical-viewBox → ImDrawList polyline pattern
// and consumes these. ctest-pinned by tests/tj_chart_model_test.cpp.
// ============================================================================================
#pragma once

#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace cryostudio::ui {

struct TjChartBounds {
  double tMin{0.0};
  double tMax{1.0};
  double TminK{0.0};
  double TmaxK{1.0};
};

/// Data bounds for the chart. Time spans [0, max(timeS)]; temperature spans the finite extent of
/// every series plus the junction limit (when set), padded so the curves never touch the frame.
/// Degenerate inputs (empty / all-equal / all-non-finite) return a sane non-empty box.
TjChartBounds computeTjChartBounds(const std::vector<double>& timeS,
                                   const std::vector<std::vector<double>>& seriesK,
                                   std::optional<double> junctionLimitK);

/// 1-2-5 "nice" tick positions covering [lo, hi] with roughly `target` intervals. Returns an
/// ascending list including the rounded endpoints; degenerate ranges (hi <= lo) return {lo}.
std::vector<double> niceTicks(double lo, double hi, int target);

struct TjPeak {
  std::size_t seriesIndex{0};
  std::size_t sampleIndex{0};
  double t{0.0};
  double TK{0.0};
};

/// The hottest finite sample across every series (for the peak marker). nullopt when no series
/// carries a finite value or `timeS` is shorter than a series.
std::optional<TjPeak> findTjPeak(const std::vector<double>& timeS,
                                 const std::vector<std::vector<double>>& seriesK);

/// E9/γ (D-E9γ-7): contiguous film-boiling episode spans {tStart, tEnd} from the γ film-area
/// series (aligned 1:1 to timeS; a sample > 0 means some submerged area rides the post-CHF
/// curve). An episode still open at the series end closes at the last time. Non-finite samples
/// are treated as 0; empty/mismatched inputs return {}.
std::vector<std::pair<double, double>> filmEpisodeSpans(
    const std::vector<double>& timeS, const std::vector<double>& filmAreaFrac);

// --------------------------------------------------------------------------------------------
// Chart-width layout (D-E9-14, the wide-"Transient load"-tab preview squeeze). tj_chart.cpp
// paints its viewBox at a FIXED aspect ratio, so a chart width that simply tracks the available
// width also drags the chart's HEIGHT up on a wide tab — on the "Transient load" window
// (transient_view.cpp) that steals the vertical room the section-preview viewport + its
// temperature-gradient legend + the scrub timeline need, even though they are stacked BELOW the
// chart (same column) rather than competing with it for width. These are exposed (not just
// applied inside tj_chart.cpp) so transient_view.cpp's reserve-driven cap uses the EXACT same
// bounds/ratio tj_chart.cpp draws with, and the two can never drift apart. ctest-pinned by
// tests/tj_chart_model_test.cpp.
// --------------------------------------------------------------------------------------------

/// tj_chart.cpp's fixed logical viewBox aspect ratio (height / width; mirrors its H/W).
inline constexpr double kTjChartAspectHOverW = 340.0 / 560.0;

/// The chart's own legibility bounds on its drawn width. A T_j(t) trace is a time series — past
/// kTjChartMaxWidthPx it reads no better; below kTjChartMinWidthPx the axes/labels stop being
/// legible. Both are pre-uiScale() units (a caller multiplies, same as every other native
/// absolute-px constant — see ui_scale.hpp), which is why fitTjChart / maxTjChartWidthForReserve
/// below take `uiScale` explicitly rather than baking it in.
inline constexpr double kTjChartMinWidthPx = 240.0;
inline constexpr double kTjChartMaxWidthPx = 1000.0;

struct TjChartFit {
  double width{0.0};
  double height{0.0};
};

/// tj_chart.cpp's own itemW/itemH sizing, factored out so other layout code can predict it
/// exactly: clamps `availWidthPx` into [kTjChartMinWidthPx, kTjChartMaxWidthPx] * `uiScale`, and
/// returns the resulting {width, height} the chart will actually paint at (height derived via
/// kTjChartAspectHOverW). `availWidthPx` and the result are in the same ui-scaled unit
/// ImGui::GetContentRegionAvail() already returns.
TjChartFit fitTjChart(double availWidthPx, double uiScale);

/// Layout guard: the widest the chart may be drawn at (ui-scaled px, like fitTjChart) without
/// eating into `minReserveH` — the ui-scaled vertical room that must stay available, below the
/// chart's separator, for whatever is stacked under it. `belowSeparatorAvailH` is the ui-scaled
/// content height on offer at that point. Floors at kTjChartMinWidthPx * uiScale so the chart is
/// never crushed to nothing on a very short window — callers additionally run the result through
/// fitTjChart, which applies the chart's own [min, max] width bounds on top.
double maxTjChartWidthForReserve(double belowSeparatorAvailH, double minReserveH, double uiScale);

/// D-E9-15 (proportional sharing, the e9438ed follow-up): maxTjChartWidthForReserve alone only
/// guarantees a FIXED minimum floor stays below the chart — on a tall/wide window (4K full-width)
/// the chart is free to eat every pixel above that floor, so it grows to its own
/// kTjChartMaxWidthPx ceiling (H = W·kTjChartAspectHOverW, ~1214px tall at a 2000px-wide chart)
/// while the section preview stacked below it is left with whatever sliver remains, often still
/// pinned at its own floor. This is the complementary cap: the chart's HEIGHT may never exceed
/// `heightFraction` (e.g. 0.45) of `columnAvailH` — the ui-scaled height on offer in the right
/// column, measured ONCE at the top of that column (BEFORE the chart is drawn), the same "stable
/// snapshot" `maxTjChartWidthForReserve`'s caller already takes for `belowSeparatorAvailH`. A
/// caller combines both caps (this one AND maxTjChartWidthForReserve, taking the smaller of the
/// two widths) so neither guard regresses the other: the fixed floor+scrubber reserve stays
/// protected on a short window (where it is the tighter of the two and this cap is a no-op —
/// pinned by tj_chart_model_test), and the proportional share caps the chart on a tall window
/// (where THIS cap is tighter), leaving the majority of the column for whatever is stacked below.
/// Same floor as maxTjChartWidthForReserve (kTjChartMinWidthPx * uiScale) so the chart is never
/// crushed to nothing.
double maxTjChartWidthForColumnHeight(double columnAvailH, double heightFraction, double uiScale);

/// The chart's height share of the right column (D-E9-15) — see maxTjChartWidthForColumnHeight.
inline constexpr double kTjChartMaxHeightShareOfColumn = 0.45;

}  // namespace cryostudio::ui
