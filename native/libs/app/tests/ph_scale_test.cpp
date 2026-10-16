// ============================================================================================
// ph_scale_test.cpp — transliteration of src/ui/results/phScale.test.ts (N5.3), COMPLETE:
// every case, expected values verbatim (toBeCloseTo -> tight epsilon; toBe/toEqual -> exact).
// ============================================================================================
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/ph_scale.hpp"
#include "golden.hpp"

using namespace cryo::app;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kInf = std::numeric_limits<double>::infinity();

bool finiteVal(double v) { return std::isfinite(v); }

// toBeCloseTo(expected, digits): |actual - expected| < 0.5 * 10^-digits
bool closeTo(double actual, double expected, int digits) {
  return std::abs(actual - expected) < 0.5 * std::pow(10, -digits);
}

bool domainEqual(const PhDomain& a, const PhDomain& b) {
  return a.hMin == b.hMin && a.hMax == b.hMax && a.pMin == b.pMin && a.pMax == b.pMax;
}

bool vecEqual(const std::vector<double>& a, const std::vector<double>& b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); i++) {
    if (a[i] != b[i]) return false;
  }
  return true;
}

bool isSorted(const std::vector<double>& v) {
  for (size_t i = 1; i < v.size(); i++) {
    if (v[i - 1] > v[i]) return false;
  }
  return true;
}

bool contains(const std::vector<double>& v, double x) {
  for (double e : v) {
    if (e == x) return true;
  }
  return false;
}

}  // namespace

int main() {
  const PlotMargin MARGIN{/*left=*/62, /*right=*/18, /*top=*/26, /*bottom=*/46};

  // ============================================================================
  // describe('computePhDomain')
  // ============================================================================
  {
    // 'autoscales to cover all samples with padding'
    PhDomain d = computePhDomain({100e3, 450e3}, {1e5, 20e5});
    check(d.hMin < 100e3, "computePhDomain autoscale: hMin < 100e3");
    check(d.hMax > 450e3, "computePhDomain autoscale: hMax > 450e3");
    check(d.pMin > 0, "computePhDomain autoscale: pMin > 0");
    check(d.pMin < 1e5, "computePhDomain autoscale: pMin < 1e5");
    check(d.pMax > 20e5, "computePhDomain autoscale: pMax > 20e5");
  }
  {
    // 'ignores NaN, Infinity and non-positive pressures'
    PhDomain d = computePhDomain({kNaN, 200e3, kInf, 300e3},
                                  {-5, 0, kNaN, 2e5, kInf, 8e5});
    check(finiteVal(d.hMin), "computePhDomain ignoreNaN: hMin finite");
    check(finiteVal(d.hMax), "computePhDomain ignoreNaN: hMax finite");
    check(d.hMin < 200e3, "computePhDomain ignoreNaN: hMin < 200e3");
    check(d.hMax > 300e3, "computePhDomain ignoreNaN: hMax > 300e3");
    check(d.pMin > 0, "computePhDomain ignoreNaN: pMin > 0");
    check(d.pMin < 2e5, "computePhDomain ignoreNaN: pMin < 2e5");
    check(d.pMax > 8e5, "computePhDomain ignoreNaN: pMax > 8e5");
    check(finiteVal(d.pMax), "computePhDomain ignoreNaN: pMax finite");
  }
  {
    // 'falls back to a sane finite domain when no data exists'
    PhDomain d = computePhDomain({}, {});
    check(finiteVal(d.hMin), "computePhDomain fallback: hMin finite");
    check(d.hMax > d.hMin, "computePhDomain fallback: hMax > hMin");
    check(d.pMin > 0, "computePhDomain fallback: pMin > 0");
    check(d.pMax > d.pMin, "computePhDomain fallback: pMax > pMin");
  }
  {
    // 'expands degenerate single-point domains'
    PhDomain d = computePhDomain({250e3, 250e3}, {4e5, 4e5});
    check(d.hMax > d.hMin, "computePhDomain degenerate: hMax > hMin");
    check(d.pMax > d.pMin, "computePhDomain degenerate: pMax > pMin");
    check(d.hMin < 250e3, "computePhDomain degenerate: hMin < 250e3");
    check(d.hMax > 250e3, "computePhDomain degenerate: hMax > 250e3");
    check(d.pMin < 4e5, "computePhDomain degenerate: pMin < 4e5");
    check(d.pMax > 4e5, "computePhDomain degenerate: pMax > 4e5");
  }
  {
    // 'handles all-zero enthalpy without collapsing'
    PhDomain d = computePhDomain({0, 0}, {1e5});
    check(d.hMax > d.hMin, "computePhDomain all-zero h: hMax > hMin");
  }

  // ============================================================================
  // describe('sanitizePhDomain')
  // ============================================================================
  {
    // 'repairs non-finite and inverted domains to the fallback'
    PhDomain d = sanitizePhDomain(PhDomain{kNaN, 10, -1, 0});
    check(domainEqual(d, FALLBACK_DOMAIN), "sanitizePhDomain repairs to FALLBACK_DOMAIN");
  }
  {
    // 'keeps valid domains untouched'
    PhDomain good{1e5, 5e5, 1e5, 30e5};
    PhDomain d = sanitizePhDomain(good);
    check(domainEqual(d, good), "sanitizePhDomain keeps valid domain untouched");
  }

  // ============================================================================
  // describe('makePhScale')
  // ============================================================================
  {
    const PhDomain domain{100e3, 500e3, 1e5, 100e5};
    const PhScale s = makePhScale(domain, 560, 420, MARGIN);

    // 'maps domain corners to the plot rectangle'
    check(closeTo(s.x(domain.hMin), MARGIN.left, 6), "makePhScale x(hMin) == left");
    check(closeTo(s.x(domain.hMax), 560 - MARGIN.right, 6), "makePhScale x(hMax) == width-right");
    check(closeTo(s.y(domain.pMax), MARGIN.top, 6), "makePhScale y(pMax) == top");
    check(closeTo(s.y(domain.pMin), 420 - MARGIN.bottom, 6), "makePhScale y(pMin) == height-bottom");

    // 'is logarithmic in pressure'
    {
      const double y1 = s.y(1e5);
      const double y10 = s.y(10e5);
      const double y100 = s.y(100e5);
      check(closeTo(y1 - y10, y10 - y100, 6), "makePhScale log-axis equidistant decades");
    }

    // 'is monotonic and finite for in-range values'
    check(s.y(2e5) > s.y(10e5), "makePhScale monotonic y");
    check(finiteVal(s.x(300e3)), "makePhScale finite x(300e3)");
    check(finiteVal(s.y(5e5)), "makePhScale finite y(5e5)");

    // 'never divides by zero on a garbage domain'
    const PhScale bad = makePhScale(PhDomain{5, 5, 0, 0}, 560, 420, MARGIN);
    check(finiteVal(bad.x(1e5)), "makePhScale garbage domain finite x");
    check(finiteVal(bad.y(1e5)), "makePhScale garbage domain finite y");
  }

  // ============================================================================
  // describe('pressureTicksBar')
  // ============================================================================
  {
    // 'produces the canonical 1-2-5 series across a typical dome range'
    std::vector<double> ticks = pressureTicksBar(0.4e5, 60e5);
    for (double expected : {0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0}) {
      check(contains(ticks, expected), "pressureTicksBar canonical contains " + std::to_string(expected));
    }
    for (double t : ticks) {
      check(t >= 0.4 * 0.999, "pressureTicksBar canonical: t >= lo bound");
      check(t <= 60 * 1.001, "pressureTicksBar canonical: t <= hi bound");
    }
    check(isSorted(ticks), "pressureTicksBar canonical sorted ascending");
  }
  {
    // 'falls back to a finer grid for narrow ranges' (6..9 bar contains no 1-2-5 tick)
    std::vector<double> ticks = pressureTicksBar(6e5, 9e5);
    check(ticks.size() >= 2, "pressureTicksBar narrow: length >= 2");
    for (double t : ticks) {
      check(t >= 6 * 0.999, "pressureTicksBar narrow: t >= lo bound");
      check(t <= 9 * 1.001, "pressureTicksBar narrow: t <= hi bound");
    }
  }
  {
    // 'returns endpoints for ultra-narrow ranges'
    std::vector<double> ticks = pressureTicksBar(1.02e5, 1.08e5);
    check(ticks.size() >= 2, "pressureTicksBar ultra-narrow: length >= 2");
    check(closeTo(ticks.front(), 1.02, 6), "pressureTicksBar ultra-narrow: first == 1.02");
    check(closeTo(ticks.back(), 1.08, 6), "pressureTicksBar ultra-narrow: last == 1.08");
  }
  {
    // 'returns [] for invalid input'
    check(pressureTicksBar(kNaN, 5e5).empty(), "pressureTicksBar invalid: NaN lo");
    check(pressureTicksBar(2e5, 1e5).empty(), "pressureTicksBar invalid: lo > hi");
    check(pressureTicksBar(0, 5e5).empty(), "pressureTicksBar invalid: lo == 0");
    check(pressureTicksBar(1e5, kInf).empty(), "pressureTicksBar invalid: hi Infinity");
  }

  // ============================================================================
  // describe('enthalpyTicks')
  // ============================================================================
  {
    // 'produces nice in-range ticks near the target count'
    std::vector<double> ticks = enthalpyTicks(120e3, 480e3, 6);
    check(ticks.size() >= 3, "enthalpyTicks nice: length >= 3");
    check(ticks.size() <= 10, "enthalpyTicks nice: length <= 10");
    for (double t : ticks) {
      check(t >= 120e3, "enthalpyTicks nice: t >= hMin");
      check(t <= 480e3 + 1, "enthalpyTicks nice: t <= hMax+1");
    }
    // evenly spaced
    if (ticks.size() >= 2) {
      const double step = ticks[1] - ticks[0];
      for (size_t i = 2; i < ticks.size(); i++) {
        check(closeTo(ticks[i] - ticks[i - 1], step, 3), "enthalpyTicks nice: even spacing");
      }
    }
  }
  {
    // 'returns [] for degenerate or invalid ranges'
    check(enthalpyTicks(5, 5).empty(), "enthalpyTicks degenerate: hMin==hMax");
    check(enthalpyTicks(10, 2).empty(), "enthalpyTicks degenerate: hMin>hMax");
    check(enthalpyTicks(kNaN, 100).empty(), "enthalpyTicks degenerate: NaN hMin");
    check(enthalpyTicks(0, kInf).empty(), "enthalpyTicks degenerate: Infinity hMax");
  }

  // ============================================================================
  // describe('svgPath')
  // ============================================================================
  {
    // 'builds an M/L path from points'
    std::string d = svgPath({{0, 0}, {10, 20}, {30, 40}});
    check(d == "M0.00 0.00 L10.00 20.00 L30.00 40.00", "svgPath M/L build: got \"" + d + "\"");
  }
  {
    // 'closes the path when asked'
    std::string d = svgPath({{0, 0}, {10, 0}, {10, 10}}, true);
    check(d.size() >= 2 && d.compare(d.size() - 2, 2, " Z") == 0, "svgPath close: ends with ' Z'");
  }
  {
    // 'drops non-finite points instead of emitting NaN'
    std::string d = svgPath({{0, 0}, {kNaN, 5}, {10, kInf}, {20, 20}});
    check(d == "M0.00 0.00 L20.00 20.00", "svgPath drops non-finite: got \"" + d + "\"");
    check(d.find("NaN") == std::string::npos, "svgPath drops non-finite: no NaN substring");
  }
  {
    // 'returns empty string when fewer than 2 valid points remain'
    check(svgPath({}) == "", "svgPath empty: no points");
    check(svgPath({{1, 2}}) == "", "svgPath empty: single point");
    check(svgPath({{1, 2}, {kNaN, kNaN}}) == "", "svgPath empty: one valid + one NaN point");
  }

  // ============================================================================
  // describe('domeOutlinePoints')
  // ============================================================================
  {
    // 'walks the bubble line up and the dew line back down, joined at the top'
    const std::vector<double> P{1e5, 5e5, 10e5};
    const std::vector<double> hLiq{100e3, 150e3, 200e3};
    const std::vector<double> hVap{500e3, 450e3, 400e3};
    std::vector<std::pair<double, double>> pts = domeOutlinePoints(P, hLiq, hVap);
    check(pts.size() == 6, "domeOutlinePoints: length 6");
    check(pts.size() > 0 && pts[0] == std::make_pair(100e3, 1e5),
          "domeOutlinePoints: bubble start (low P)");
    check(pts.size() > 2 && pts[2] == std::make_pair(200e3, 10e5),
          "domeOutlinePoints: bubble end (top)");
    check(pts.size() > 3 && pts[3] == std::make_pair(400e3, 10e5),
          "domeOutlinePoints: dew top joined at same P");
    check(pts.size() > 5 && pts[5] == std::make_pair(500e3, 1e5),
          "domeOutlinePoints: dew end (low P)");
  }
  {
    // 'tolerates mismatched array lengths'
    std::vector<std::pair<double, double>> pts =
        domeOutlinePoints({1e5, 2e5}, {1, 2, 3}, {9});
    check(pts.size() == 2, "domeOutlinePoints mismatched lengths: min length 1 -> 2 points");
  }

  // ============================================================================
  // describe('domePressureFloor / filterDomeToFloor')
  // ============================================================================
  {
    PhDomeArrays dome;
    dome.P = {1e-4, 10, 2000, 5e4, 1.2e5, 8e5, 30e5};
    dome.Tbubble = {80, 100, 150, 200, 230, 280, 330};
    dome.Tdew = {80, 100, 150, 200, 231, 281, 331};
    dome.hLiq = {1e3, 5e3, 2e4, 8e4, 1.2e5, 2.4e5, 4e5};
    dome.hVap = {4e5, 4.2e5, 4.5e5, 5e5, 5.2e5, 5.6e5, 5.8e5};

    // 'anchors the floor a factor below the lowest relevant pressure'
    check(closeTo(domePressureFloor({1.2e5, 10e5}), 1.2e5 / 6, 6),
          "domePressureFloor anchors factor below lowest");

    // 'falls back to the absolute floor with no cycle pressures'
    check(domePressureFloor({}) == 2000, "domePressureFloor: empty -> 2000");
    check(domePressureFloor({kNaN, -1, 0}) == 2000, "domePressureFloor: all invalid -> 2000");

    // 'never returns below the absolute floor (nano-bar EOS tails)'
    check(domePressureFloor({3000}) == 2000, "domePressureFloor: 3000/6 < floor -> 2000");

    // 'filters all dome arrays consistently'
    {
      PhDomeArrays f = filterDomeToFloor(dome, 1.2e5 / 6);
      check(vecEqual(f.P, {5e4, 1.2e5, 8e5, 30e5}), "filterDomeToFloor: P filtered");
      check(vecEqual(f.hLiq, {8e4, 1.2e5, 2.4e5, 4e5}), "filterDomeToFloor: hLiq filtered");
      check(vecEqual(f.hVap, {5e5, 5.2e5, 5.6e5, 5.8e5}), "filterDomeToFloor: hVap filtered");
      check(vecEqual(f.Tdew, {200, 231, 281, 331}), "filterDomeToFloor: Tdew filtered");
    }

    // 'keeps ticks sane after clipping a propane-like dome'
    {
      PhDomeArrays f = filterDomeToFloor(dome, domePressureFloor({1.4e5, 10.3e5}));
      std::vector<double> hAll(f.hLiq);
      hAll.insert(hAll.end(), f.hVap.begin(), f.hVap.end());
      std::vector<double> pAll(f.P);
      pAll.push_back(1.4e5);
      pAll.push_back(10.3e5);
      PhDomain d = computePhDomain(hAll, pAll);
      std::vector<double> ticks = pressureTicksBar(d.pMin, d.pMax);
      check(!ticks.empty() && ticks.front() >= 0.2, "propane-like dome: ticks[0] >= 0.2");
      check(ticks.size() < 12, "propane-like dome: ticks.length < 12");
    }
  }

  return exitCode();
}
