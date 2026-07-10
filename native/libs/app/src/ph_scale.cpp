// ============================================================================================
// ph_scale.cpp — 1:1 transliteration of src/ui/results/phScale.ts (N5.3).
// ============================================================================================
#include "cryo/app/ph_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>

namespace cryo::app {

namespace {

// phScale.ts:44 — const isFin = (v: number): boolean => Number.isFinite(v);
bool isFin(double v) { return std::isfinite(v); }

}  // namespace

// phScale.ts:51-94
PhDomain computePhDomain(const std::vector<double>& hValues, const std::vector<double>& pValues) {
  std::vector<double> hs;
  hs.reserve(hValues.size());
  for (double v : hValues) {
    if (isFin(v)) hs.push_back(v);
  }
  std::vector<double> ps;
  ps.reserve(pValues.size());
  for (double v : pValues) {
    if (isFin(v) && v > 0) ps.push_back(v);
  }

  double hMin;
  double hMax;
  if (hs.empty()) {
    hMin = FALLBACK_DOMAIN.hMin;
    hMax = FALLBACK_DOMAIN.hMax;
  } else {
    hMin = *std::min_element(hs.begin(), hs.end());
    hMax = *std::max_element(hs.begin(), hs.end());
  }
  if (hMax - hMin <= 0) {
    // degenerate: expand around the value
    const double pad = std::max(std::abs(hMin) * 0.1, 2e4);
    hMin -= pad;
    hMax += pad;
  }
  const double hPad = (hMax - hMin) * 0.06;
  hMin -= hPad;
  hMax += hPad;

  double pMin;
  double pMax;
  if (ps.empty()) {
    pMin = FALLBACK_DOMAIN.pMin;
    pMax = FALLBACK_DOMAIN.pMax;
  } else {
    pMin = *std::min_element(ps.begin(), ps.end());
    pMax = *std::max_element(ps.begin(), ps.end());
  }
  if (pMax <= pMin) {
    // degenerate: expand one decade-ish around the value
    pMin /= 2;
    pMax *= 2;
  }
  // multiplicative padding (log axis)
  const double f = std::pow(pMax / pMin, 0.05);
  pMin /= f;
  pMax *= f;

  return PhDomain{hMin, hMax, pMin, pMax};
}

// phScale.ts:97-108
PhDomain sanitizePhDomain(const PhDomain& domain) {
  double hMin = domain.hMin;
  double hMax = domain.hMax;
  double pMin = domain.pMin;
  double pMax = domain.pMax;
  if (!isFin(hMin) || !isFin(hMax) || hMax <= hMin) {
    hMin = FALLBACK_DOMAIN.hMin;
    hMax = FALLBACK_DOMAIN.hMax;
  }
  if (!isFin(pMin) || !isFin(pMax) || pMin <= 0 || pMax <= pMin) {
    pMin = FALLBACK_DOMAIN.pMin;
    pMax = FALLBACK_DOMAIN.pMax;
  }
  return PhDomain{hMin, hMax, pMin, pMax};
}

// phScale.ts:111-132
PhScale makePhScale(const PhDomain& rawDomain, double width, double height,
                     const PlotMargin& margin) {
  const PhDomain domain = sanitizePhDomain(rawDomain);
  const double x0 = margin.left;
  const double x1 = std::max(width - margin.right, x0 + 1);
  const double y0 = margin.top;
  const double y1 = std::max(height - margin.bottom, y0 + 1);
  const double logLo = std::log10(domain.pMin);
  const double logHi = std::log10(domain.pMax);
  const double hSpan = domain.hMax - domain.hMin;
  const double logSpan = logHi - logLo;

  PhScale scale;
  scale.domain = domain;
  scale.plot = PhScale::Plot{x0, x1, y0, y1};
  scale.x = [x0, x1, domain, hSpan](double h) {
    return x0 + ((h - domain.hMin) / hSpan) * (x1 - x0);
  };
  scale.y = [y0, y1, logLo, logSpan](double P) {
    return y1 - ((std::log10(P) - logLo) / logSpan) * (y1 - y0);
  };
  return scale;
}

// phScale.ts:140-163
std::vector<double> pressureTicksBar(double pMinPa, double pMaxPa) {
  if (!isFin(pMinPa) || !isFin(pMaxPa) || pMinPa <= 0 || pMaxPa <= pMinPa) return {};
  const double lo = pMinPa / 1e5;
  const double hi = pMaxPa / 1e5;

  auto collect = [lo, hi](const std::vector<double>& mantissas) {
    std::vector<double> out;
    const int kLo = static_cast<int>(std::floor(std::log10(lo))) - 1;
    const int kHi = static_cast<int>(std::ceil(std::log10(hi))) + 1;
    for (int k = kLo; k <= kHi; k++) {
      const double dec = std::pow(10, k);
      for (double m : mantissas) {
        const double v = m * dec;
        if (v >= lo * (1 - 1e-9) && v <= hi * (1 + 1e-9)) out.push_back(v);
      }
    }
    return out;
  };

  std::vector<double> ticks = collect({1, 2, 5});
  if (ticks.size() < 2) ticks = collect({1, 1.5, 2, 2.5, 3, 4, 5, 6, 7, 8, 9});
  if (ticks.size() < 2) ticks = {lo, hi};

  // [...new Set(ticks)].sort((a, b) => a - b)
  std::set<double> uniq(ticks.begin(), ticks.end());
  return std::vector<double>(uniq.begin(), uniq.end());
}

// phScale.ts:169-187
std::vector<double> enthalpyTicks(double hMin, double hMax, double target) {
  if (!isFin(hMin) || !isFin(hMax) || hMax <= hMin || !(target > 0)) return {};
  const double rawStep = (hMax - hMin) / target;
  const double mag = std::pow(10, std::floor(std::log10(rawStep)));
  double step = mag * 10;
  for (double m : {1.0, 2.0, 2.5, 5.0, 10.0}) {
    if (mag * m >= rawStep) {
      step = mag * m;
      break;
    }
  }
  if (!isFin(step) || step <= 0) return {};
  std::vector<double> ticks;
  const double first = std::ceil(hMin / step) * step;
  int i = 0;
  for (double v = first; v <= hMax + step * 1e-6 && i < 100; v += step, i++) {
    ticks.push_back(v);
  }
  return ticks;
}

// phScale.ts:194-201
std::string svgPath(const std::vector<std::pair<double, double>>& points, bool close) {
  std::vector<std::pair<double, double>> pts;
  pts.reserve(points.size());
  for (const auto& p : points) {
    if (isFin(p.first) && isFin(p.second)) pts.push_back(p);
  }
  if (pts.size() < 2) return "";

  std::string d;
  char buf[64];
  for (size_t i = 0; i < pts.size(); i++) {
    std::snprintf(buf, sizeof(buf), "%s%.2f %.2f", i == 0 ? "M" : "L", pts[i].first,
                  pts[i].second);
    if (i != 0) d += ' ';
    d += buf;
  }
  if (close) d += " Z";
  return d;
}

// phScale.ts:210-218
double domePressureFloor(const std::vector<double>& relevantPs, double factor, double absFloorPa) {
  std::vector<double> ps;
  ps.reserve(relevantPs.size());
  for (double v : relevantPs) {
    if (isFin(v) && v > 0) ps.push_back(v);
  }
  if (ps.empty()) return absFloorPa;
  return std::max(*std::min_element(ps.begin(), ps.end()) / factor, absFloorPa);
}

// phScale.ts:220-235
PhDomeArrays filterDomeToFloor(const PhDomeArrays& dome, double floorPa) {
  std::vector<size_t> keep;
  for (size_t i = 0; i < dome.P.size(); i++) {
    if (dome.P[i] >= floorPa) keep.push_back(i);
  }
  auto pick = [&keep](const std::vector<double>& a) {
    std::vector<double> out;
    out.reserve(keep.size());
    for (size_t i : keep) {
      if (i < a.size() && isFin(a[i])) out.push_back(a[i]);
    }
    return out;
  };

  PhDomeArrays out;
  out.P.reserve(keep.size());
  for (size_t i : keep) out.P.push_back(dome.P[i]);
  out.Tbubble = pick(dome.Tbubble);
  out.Tdew = pick(dome.Tdew);
  out.hLiq = pick(dome.hLiq);
  out.hVap = pick(dome.hVap);
  return out;
}

// phScale.ts:237-251
std::vector<std::pair<double, double>> domeOutlinePoints(const std::vector<double>& P,
                                                           const std::vector<double>& hLiq,
                                                           const std::vector<double>& hVap) {
  const size_t n = std::min({P.size(), hLiq.size(), hVap.size()});
  std::vector<std::pair<double, double>> pts;
  pts.reserve(n * 2);
  for (size_t i = 0; i < n; i++) pts.emplace_back(hLiq[i], P[i]);
  for (size_t i = n; i-- > 0;) pts.emplace_back(hVap[i], P[i]);
  return pts;
}

}  // namespace cryo::app
