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

  // ---- chart width/height sizing (D-E9-14, the wide-tab preview squeeze) ------------------
  {
    // fitTjChart: below the floor, at/inside the legibility band, and past the ceiling — plus
    // the height always follows the fixed aspect ratio, and uiScale multiplies both bounds.
    TjChartFit tiny = fitTjChart(100.0, 1.0);
    check(approx(tiny.width, kTjChartMinWidthPx), "fitTjChart: floors at kTjChartMinWidthPx");
    check(approx(tiny.height, kTjChartMinWidthPx * kTjChartAspectHOverW),
          "fitTjChart: height follows the fixed aspect ratio at the floor");

    TjChartFit mid = fitTjChart(600.0, 1.0);
    check(approx(mid.width, 600.0), "fitTjChart: passes an in-band width through unchanged");
    check(approx(mid.height, 600.0 * kTjChartAspectHOverW),
          "fitTjChart: height follows the fixed aspect ratio in-band");

    TjChartFit huge = fitTjChart(5000.0, 1.0);
    check(approx(huge.width, kTjChartMaxWidthPx),
          "fitTjChart: ceilings at kTjChartMaxWidthPx (a time series reads no better beyond it)");

    TjChartFit scaled = fitTjChart(5000.0, 2.0);
    check(approx(scaled.width, kTjChartMaxWidthPx * 2.0), "fitTjChart: uiScale scales the ceiling");

    // maxTjChartWidthForReserve: the wide-tab fix itself. Plenty of height on offer => the
    // reserve isn't binding (the cap comes out generous — real panels never hand the chart this
    // much room, so fitTjChart's own ceiling above is what actually governs then).
    const double roomy = maxTjChartWidthForReserve(2000.0, 276.0, 1.0);
    check(roomy > 1500.0, "reserve cap: abundant height => cap not binding");

    // Tight height on offer (the reported bug's regime): the cap must shrink enough that the
    // reserve is actually protected — i.e. (cap * aspect) + reserve never exceeds the total.
    const double tight = maxTjChartWidthForReserve(500.0, 276.0, 1.0);
    check(tight * kTjChartAspectHOverW <= 500.0 - 276.0 + 1e-6,
          "reserve cap: the reserved height is protected");
    check(tight < 400.0, "reserve cap: shrinks under a tight vertical budget");

    // The reserve alone can exceed the whole budget on a very short window — the cap still
    // never crushes the chart below its own floor (callers see the floor via fitTjChart, too).
    const double crushed = maxTjChartWidthForReserve(100.0, 276.0, 1.0);
    check(approx(crushed, kTjChartMinWidthPx),
          "reserve cap: floors at kTjChartMinWidthPx when the reserve exceeds the budget");

    // uiScale scales the floor consistently with fitTjChart.
    const double crushedScaled = maxTjChartWidthForReserve(100.0, 276.0, 2.0);
    check(approx(crushedScaled, kTjChartMinWidthPx * 2.0), "reserve cap: uiScale scales the floor");

    // maxTjChartWidthForColumnHeight (D-E9-15, proportional sharing): the reserve cap above only
    // guarantees a FIXED minimum stays below the chart, so on a tall/wide window it lets the
    // chart grow all the way to its own kTjChartMaxWidthPx ceiling (~1214px tall at a 2000px-wide
    // chart) and leaves the section preview pinned at its floor. This cap instead bounds the
    // chart's HEIGHT to a fraction of the column's available height.
    const double roomyShare =
        maxTjChartWidthForColumnHeight(3000.0, kTjChartMaxHeightShareOfColumn, 1.0);
    check(approx(roomyShare, (3000.0 * kTjChartMaxHeightShareOfColumn) / kTjChartAspectHOverW),
          "column-height cap: width follows height-fraction / aspect");

    // A tall/wide window (the reported bug's regime): the reserve cap alone stays generous (lots
    // of height on offer), but the SHARE cap bites — the chart's height never exceeds its column
    // fraction, so it can no longer crowd out everything stacked below it.
    const double tallWindowReserve = maxTjChartWidthForReserve(1800.0, 276.0, 1.0);
    const double tallWindowShare =
        maxTjChartWidthForColumnHeight(1800.0, kTjChartMaxHeightShareOfColumn, 1.0);
    check(tallWindowShare < tallWindowReserve,
          "column-height cap: on a tall window the share cap is the tighter (binding) one");
    check(tallWindowShare * kTjChartAspectHOverW <= 1800.0 * kTjChartMaxHeightShareOfColumn + 1e-6,
          "column-height cap: the chart height never exceeds its column share");

    // A short window (the narrow-window pin): the FIXED reserve floor+scrubber footprint stays
    // the tighter of the two, so the share cap must never bind there — narrow-window layout stays
    // byte-identical to the e9438ed fix (a caller takes min(reserve, share); this asserts share
    // is not the smaller/binding term at this height).
    const double shortWindowReserve = maxTjChartWidthForReserve(400.0, 276.0, 1.0);
    const double shortWindowShare =
        maxTjChartWidthForColumnHeight(400.0, kTjChartMaxHeightShareOfColumn, 1.0);
    check(shortWindowReserve <= shortWindowShare,
          "column-height cap: on a short window the reserve cap stays tighter — not binding");

    // Degenerate/zero column height floors at kTjChartMinWidthPx, same floor as the reserve cap.
    const double zeroShare =
        maxTjChartWidthForColumnHeight(0.0, kTjChartMaxHeightShareOfColumn, 1.0);
    check(approx(zeroShare, kTjChartMinWidthPx), "column-height cap: floors at kTjChartMinWidthPx");

    // uiScale scales the floor consistently with fitTjChart / the reserve cap.
    const double zeroShareScaled =
        maxTjChartWidthForColumnHeight(0.0, kTjChartMaxHeightShareOfColumn, 2.0);
    check(approx(zeroShareScaled, kTjChartMinWidthPx * 2.0),
          "column-height cap: uiScale scales the floor");
  }

  if (failures != 0) {
    std::cerr << failures << " failure(s)\n";
    return 1;
  }
  std::cout << "tj_chart_model_test: ok\n";
  return 0;
}
