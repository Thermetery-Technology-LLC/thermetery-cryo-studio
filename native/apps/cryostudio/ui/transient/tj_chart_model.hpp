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

}  // namespace cryostudio::ui
