// ============================================================================================
// tests/tj_chart_model_test.cpp — ctest for the Tj-chart pure model (bounds, 1-2-5 ticks, peak).
// ============================================================================================
#include "ui/transient/tj_chart_model.hpp"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool cond, const std::string& msg) {
  if (!cond) {
    std::cerr << "FAIL: " << msg << '\n';
    ++failures;
  }
}
bool approx(double a, double b, double tol = 1e-6) { return std::fabs(a - b) <= tol; }
}  // namespace

int main() {
  using namespace cryostudio::ui;

  // ---- bounds -----------------------------------------------------------------------------
  {
    const std::vector<double> t = {0.0, 5.0, 10.0};
    const std::vector<std::vector<double>> s = {{300.0, 310.0, 320.0}};
    TjChartBounds b = computeTjChartBounds(t, s, std::nullopt);
    check(approx(b.tMin, 0.0) && approx(b.tMax, 10.0), "bounds: time span [0, max]");
    check(b.TminK < 300.0 && b.TmaxK > 320.0, "bounds: temp padded beyond data");

    b = computeTjChartBounds(t, s, 358.0);
    check(b.TmaxK > 358.0, "bounds: junction limit expands the top");

    b = computeTjChartBounds({}, {}, std::nullopt);
    check(b.tMax > b.tMin && b.TmaxK > b.TminK, "bounds: empty inputs stay non-degenerate");

    // All-equal series still gives a non-zero-height box.
    b = computeTjChartBounds({0.0, 1.0}, {{300.0, 300.0}}, std::nullopt);
    check(b.TmaxK - b.TminK > 0.0, "bounds: flat series expanded");
  }

  // ---- nice ticks -------------------------------------------------------------------------
  {
    const std::vector<double> ticks = niceTicks(0.0, 10.0, 6);
    check(!ticks.empty(), "ticks: non-empty");
    check(approx(ticks.front(), 0.0), "ticks: starts at 0");
    check(ticks.back() >= 10.0 - 1e-9, "ticks: covers the top");
    // Uniform 1-2-5 spacing.
    bool uniform = true;
    for (std::size_t i = 2; i < ticks.size(); ++i)
      if (!approx(ticks[i] - ticks[i - 1], ticks[1] - ticks[0])) uniform = false;
    check(uniform, "ticks: uniform spacing");

    const std::vector<double> degenerate = niceTicks(5.0, 5.0, 6);
    check(degenerate.size() == 1 && approx(degenerate[0], 5.0), "ticks: degenerate range → {lo}");
  }

  // ---- peak -------------------------------------------------------------------------------
  {
    const std::vector<double> t = {0.0, 1.0, 2.0};
    const std::vector<std::vector<double>> s = {{300.0, 320.0, 310.0}, {305.0, 315.0, 325.0}};
    std::optional<TjPeak> peak = findTjPeak(t, s);
    check(peak.has_value(), "peak: found");
    check(peak->seriesIndex == 1 && peak->sampleIndex == 2, "peak: hottest series/sample");
    check(approx(peak->TK, 325.0) && approx(peak->t, 2.0), "peak: value + time");

    check(!findTjPeak({}, {}).has_value(), "peak: empty → none");

    // Non-finite samples are skipped.
    const std::vector<std::vector<double>> withNan = {{std::nan(""), 400.0}};
    std::optional<TjPeak> p2 = findTjPeak({0.0, 1.0}, withNan);
    check(p2.has_value() && approx(p2->TK, 400.0), "peak: skips non-finite");
  }

  // ---- E9/γ film-episode spans (D-E9γ-7) ---------------------------------------------------
  {
    const std::vector<double> t = {0.0, 1.0, 2.0, 3.0, 4.0, 5.0};
    // One interior episode: opens at t=1, closes at t=3 (first zero after the run).
    auto spans = filmEpisodeSpans(t, {0.0, 0.3, 0.5, 0.0, 0.0, 0.0});
    check(spans.size() == 1 && approx(spans[0].first, 1.0) && approx(spans[0].second, 3.0),
          "film spans: one interior episode");
    // Two episodes; the second still open at the end closes at the last time.
    spans = filmEpisodeSpans(t, {0.0, 0.2, 0.0, 0.0, 0.1, 0.4});
    check(spans.size() == 2 && approx(spans[0].first, 1.0) && approx(spans[0].second, 2.0) &&
              approx(spans[1].first, 4.0) && approx(spans[1].second, 5.0),
          "film spans: open episode closes at the series end");
    // All-zero series (the sub-CHF γ march) → no bands; NaN treated as 0.
    check(filmEpisodeSpans(t, {0, 0, 0, 0, 0, 0}).empty(), "film spans: all-zero → none");
    spans = filmEpisodeSpans(t, {0.0, std::nan(""), 0.5, 0.0, 0.0, 0.0});
    check(spans.size() == 1 && approx(spans[0].first, 2.0), "film spans: NaN reads as 0");
    // Degenerate inputs refuse quietly.
    check(filmEpisodeSpans({}, {}).empty() && filmEpisodeSpans(t, {1.0}).empty(),
          "film spans: empty/mismatched → none");
  }

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "tj_chart_model_test: ok\n";
  return 0;
}
