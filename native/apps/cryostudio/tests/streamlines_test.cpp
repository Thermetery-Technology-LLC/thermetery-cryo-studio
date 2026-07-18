// ============================================================================================
// streamlines_test.cpp — heat-flux streamline contract, native half (twin of streamlines.test.ts).
// Uniform gradient → straight lines along the gradient; a void wall blocks/terminates lines; the
// computation is byte-deterministic; the fixed seed lattice covers the slice as specified.
// ============================================================================================
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <functional>
#include <limits>
#include <optional>
#include <vector>

#include "ui/platelab/plate_viewport_model.hpp"
#include "ui/platelab/streamlines.hpp"

namespace {

int failures = 0;

void check(bool condition, const char* message) {
  if (condition) return;
  std::fprintf(stderr, "FAIL: %s\n", message);
  ++failures;
}

cryostudio::ui::PlateSliceData makeSlice(int cols, int rows,
                                         const std::function<float(int, int)>& fn) {
  cryostudio::ui::PlateSliceData s;
  s.cols = cols;
  s.rows = rows;
  s.values.resize(static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows));
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < cols; ++c)
      s.values[static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) +
               static_cast<std::size_t>(c)] = fn(c, r);
  return s;
}

const cryostudio::ui::Streamline* seedLine(const cryostudio::ui::StreamlineField& f, double sx,
                                           double sy) {
  for (const auto& line : f.lines)
    for (const auto& p : line.points)
      if (p[0] == sx && p[1] == sy) return &line;
  return nullptr;
}

}  // namespace

int main() {
  using cryostudio::ui::computeStreamlines;
  using cryostudio::ui::streamlineSeedSpacing;
  using cryostudio::ui::StreamlineField;

  const double dx = 0.001;
  const double k = 390.0;  // copper

  // ---- deterministic seed spacing --------------------------------------------------------------
  check(streamlineSeedSpacing(66, 66) == 8 && streamlineSeedSpacing(16, 16) == 2 &&
            streamlineSeedSpacing(3, 3) == 2 && streamlineSeedSpacing(80, 24) == 3,
        "seed spacing is a deterministic function of the smaller dimension (min 2)");

  // ---- uniform gradient → straight lines along the gradient axis --------------------------------
  {
    const StreamlineField f =
        computeStreamlines(makeSlice(16, 12, [](int c, int) { return static_cast<float>(c); }), dx, k);
    check(!f.lines.empty() && f.magRange.has_value(), "uniform gradient produces lines + a range");
    check(std::abs((*f.magRange)[0] - k / dx) < 1.0 && std::abs((*f.magRange)[1] - k / dx) < 1.0,
          "flux magnitude is k/dx across a unit-per-cell ramp");
    bool horizontal = true;
    bool monotonic = true;
    for (const auto& line : f.lines) {
      const double y0 = line.points[0][1];
      for (std::size_t i = 0; i < line.points.size(); ++i) {
        if (line.points[i][1] != y0) horizontal = false;
        if (i > 0 && !(line.points[i][0] < line.points[i - 1][0])) monotonic = false;
      }
    }
    check(horizontal, "every streamline stays on its seed row (along the gradient axis)");
    check(monotonic, "a uniform field yields monotonic (non-reversing) lines");
  }

  // ---- a void wall blocks/terminates streamlines ------------------------------------------------
  {
    const int wall = 6;
    const StreamlineField openF =
        computeStreamlines(makeSlice(12, 6, [](int c, int) { return static_cast<float>(c); }), dx, k);
    const StreamlineField walledF = computeStreamlines(
        makeSlice(12, 6,
                  [wall](int c, int) {
                    return c == wall ? std::numeric_limits<float>::quiet_NaN()
                                     : static_cast<float>(c);
                  }),
        dx, k);
    const auto* open = seedLine(openF, 9, 3);
    const auto* blocked = seedLine(walledF, 9, 3);
    check(open != nullptr && blocked != nullptr, "the seed (9,3) line exists with and without the wall");
    if (open && blocked) {
      double openMin = std::numeric_limits<double>::infinity();
      double blockedMin = std::numeric_limits<double>::infinity();
      for (const auto& p : open->points) openMin = std::min(openMin, p[0]);
      for (const auto& p : blocked->points) blockedMin = std::min(blockedMin, p[0]);
      check(openMin < 1.0, "without the wall the line reaches the cold edge");
      check(blockedMin > wall, "flux flowing into the wall terminates before crossing it");
    }
    // No vertex ever lands on a void cell.
    bool anyVoid = false;
    const auto walled = makeSlice(12, 6, [wall](int c, int) {
      return c == wall ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(c);
    });
    for (const auto& line : walledF.lines)
      for (const auto& p : line.points) {
        const int ci = static_cast<int>(std::floor(p[0] + 0.5));
        const int ri = static_cast<int>(std::floor(p[1] + 0.5));
        if (std::isnan(walled.values[static_cast<std::size_t>(ri) * 12 + static_cast<std::size_t>(ci)]))
          anyVoid = true;
      }
    check(!anyVoid, "no streamline vertex lands on a void cell");
  }

  // ---- determinism + seed coverage -------------------------------------------------------------
  {
    const auto slice = makeSlice(20, 14, [](int c, int r) { return static_cast<float>(c * 2 + r); });
    const StreamlineField a = computeStreamlines(slice, dx, k);
    const StreamlineField b = computeStreamlines(slice, dx, k);
    bool identical = a.lines.size() == b.lines.size();
    for (std::size_t i = 0; identical && i < a.lines.size(); ++i) {
      identical = a.lines[i].points.size() == b.lines[i].points.size() &&
                  a.lines[i].seedMag == b.lines[i].seedMag;
      for (std::size_t j = 0; identical && j < a.lines[i].points.size(); ++j)
        identical = a.lines[i].points[j][0] == b.lines[i].points[j][0] &&
                    a.lines[i].points[j][1] == b.lines[i].points[j][1];
    }
    check(identical, "two calls are byte-identical (deterministic)");
  }
  {
    const int cols = 16;
    const int rows = 16;
    const StreamlineField f =
        computeStreamlines(makeSlice(cols, rows, [](int c, int) { return static_cast<float>(c); }), dx, k);
    check(f.seedSpacing == 2, "seed spacing for a 16-cell slice is 2");
    const int offset = f.seedSpacing / 2;
    const int along = (cols - 1 - offset) / f.seedSpacing + 1;
    check(static_cast<int>(f.lines.size()) == along * along,
          "the fixed seed lattice covers the slice at the expected spacing");
  }
  {
    const StreamlineField f = computeStreamlines(makeSlice(10, 10, [](int, int) { return 300.0f; }), dx, k);
    check(f.lines.empty() && f.magRange.has_value() && (*f.magRange)[0] == 0.0 &&
              (*f.magRange)[1] == 0.0,
          "a flat (no-flux) section yields no lines and a [0,0] range");
  }

  // ---- absolute noise floor (kStreamMinSpreadK) — review math MINOR-1 --------------------------
  check(cryostudio::ui::kStreamMinSpreadK == 1e-3, "the absolute spread floor is 1 mK");
  {
    // The reviewer's measured failure: 300 K ± 1 f32 ULP (ULP@300 K ≈ 3.05e-5 K) in a
    // deterministic pattern — spread ≈ 61 µK end-to-end. The relative 1e-6·peak floor let
    // ~60 noise-derived lines through; the absolute spread floor suppresses all.
    const auto noise = makeSlice(64, 64, [](int c, int r) {
      return static_cast<float>(300.0 + (((c * 7 + r * 13) % 3) - 1) * 3.05e-5);
    });
    double lo = std::numeric_limits<double>::infinity();
    double hi = -std::numeric_limits<double>::infinity();
    for (float v : noise.values) {
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
    const double spread = hi - lo;
    check(spread > 0.0 && spread < 1e-4,
          "the noise field is real at f32 storage but micro-Kelvin scale (~61 uK)");
    const StreamlineField f = computeStreamlines(noise, dx, k);
    check(f.lines.empty(), "a section isothermal at the f32 quantization scale renders NO lines");
    check(f.magRange.has_value() && (*f.magRange)[1] > 0.0,
          "the quantization flux is still measured (magRange populated) — only drawing suppressed");
  }
  {
    // A legitimately small but real gradient (10 mK end-to-end) still renders.
    const auto tiny = makeSlice(16, 12, [](int c, int) {
      return static_cast<float>(300.0 + (c * 0.01) / 15.0);
    });
    check(!computeStreamlines(tiny, dx, k).lines.empty(),
          "a 10 mK end-to-end gradient clears the 1 mK floor and renders");
  }

  // ---- arrowhead direction cues (D-V4-3) — twin of streamlines.test.ts -------------------------
  using cryostudio::ui::kStreamArrowSize;
  using cryostudio::ui::kStreamArrowSpacing;
  using cryostudio::ui::StreamArrow;
  using cryostudio::ui::streamlineArrowheads;

  check(kStreamArrowSpacing == 6.0 && kStreamArrowSize == 1.6,
        "arrowhead constants mirror the web twin (spacing 6, size 1.6)");

  // A straight polyline of n unit-spaced points along +x (arc length = n-1).
  const auto straightX = [](int n) {
    std::vector<std::array<double, 2>> pts;
    for (int i = 0; i < n; ++i) pts.push_back({static_cast<double>(i), 0.0});
    return pts;
  };

  {
    // length 24, spacing 6 → floor(24/6)=4 glyphs; centered start=(24-18)/2=3 → 3,9,15,21.
    const std::vector<StreamArrow> a = streamlineArrowheads(straightX(25), kStreamArrowSpacing);
    bool ok = a.size() == 4;
    const double want[4] = {3.0, 9.0, 15.0, 21.0};
    for (std::size_t i = 0; ok && i < a.size(); ++i)
      ok = a[i].pos[0] == want[i] && a[i].pos[1] == 0.0 && a[i].dir[0] == 1.0 && a[i].dir[1] == 0.0;
    for (std::size_t i = 1; ok && i < a.size(); ++i)
      ok = (a[i].pos[0] - a[i - 1].pos[0]) == kStreamArrowSpacing;  // fixed arc-length spacing
    check(ok, "arrowheads at fixed arc-length spacing, centered, oriented along the flow");
  }
  {
    // 100 vertices packed into arc length 3 (< one spacing) → exactly ONE arrowhead at the midpoint.
    std::vector<std::array<double, 2>> dense;
    for (int i = 0; i < 100; ++i) dense.push_back({(i * 3.0) / 99.0, 0.0});
    const std::vector<StreamArrow> a = streamlineArrowheads(dense, kStreamArrowSpacing);
    check(a.size() == 1 && std::abs(a[0].pos[0] - 1.5) < 1e-12,
          "spacing is by ARC LENGTH, not vertex count (dense fan-out does not over-populate)");
  }
  {
    const std::vector<StreamArrow> a = streamlineArrowheads(straightX(3), kStreamArrowSpacing);
    check(a.size() == 1 && a[0].pos[0] == 1.0 && a[0].pos[1] == 0.0 && a[0].dir[0] == 1.0,
          "a line shorter than one spacing interval gets one arrowhead at its midpoint");
  }
  {
    std::vector<std::array<double, 2>> diag;
    for (int i = 0; i < 11; ++i) diag.push_back({static_cast<double>(i), static_cast<double>(i)});
    const std::vector<StreamArrow> a = streamlineArrowheads(diag, kStreamArrowSpacing);
    bool ok = !a.empty();
    for (const auto& arrow : a)
      ok = ok && std::abs(std::sqrt(arrow.dir[0] * arrow.dir[0] + arrow.dir[1] * arrow.dir[1]) - 1.0) <
                     1e-12 &&
           std::abs(arrow.dir[0] - arrow.dir[1]) < 1e-12;
    check(ok, "the tangent is normalized to a unit vector on a diagonal line");
  }
  {
    const bool single = streamlineArrowheads({{3.0, 3.0}}, kStreamArrowSpacing).empty();
    const bool coincident =
        streamlineArrowheads({{3.0, 3.0}, {3.0, 3.0}}, kStreamArrowSpacing).empty();
    const bool empty = streamlineArrowheads({}, kStreamArrowSpacing).empty();
    const bool badSpacing = streamlineArrowheads(straightX(4), 0.0).empty();
    check(single && coincident && empty && badSpacing,
          "degenerate polylines (single/coincident/empty) and non-positive spacing yield none");
  }
  {
    // Coincident vertices interspersed; total length 2, spacing 6 → one arrowhead at the midpoint,
    // tangent taken from a real (positive-length) segment — never 0/0.
    const std::vector<std::array<double, 2>> dupes = {
        {0.0, 0.0}, {0.0, 0.0}, {1.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}};
    const std::vector<StreamArrow> a = streamlineArrowheads(dupes, kStreamArrowSpacing);
    check(a.size() == 1 && a[0].pos[0] == 1.0 && a[0].dir[0] == 1.0 && a[0].dir[1] == 0.0 &&
              !std::isnan(a[0].dir[0]) && !std::isnan(a[0].dir[1]),
          "zero-length segments are skipped when taking the tangent (no 0/0)");
  }

  if (failures == 0) std::printf("streamlines: OK\n");
  return failures == 0 ? 0 : 1;
}
