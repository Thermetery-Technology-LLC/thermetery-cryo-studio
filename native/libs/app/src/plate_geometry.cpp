// plate_geometry.cpp — plate-lab UI geometry helpers (port of src/ui/platelab/geometry.ts,
// ported subset per plate_geometry.hpp). See the contract header.
#include "cryo/app/plate_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace cryo::app {

namespace {
constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
}  // namespace

// snapM: Math.round(v/step)*step. JS Math.round is half-UP (toward +Inf), NOT
// std::round's half-away-from-zero — implemented as std::floor(q + 0.5) per the contract
// (N6 jsRoundTo precedent). This diverges from std::round for negative-half quotients.
double snapM(double v, double step) {
  const double q = v / step;
  return std::floor(q + 0.5) * step;
}

double clamp(double v, double lo, double hi) { return std::min(hi, std::max(lo, v)); }

double fluxWcm2(double powerW, double wM, double dM) {
  const double areaM2 = wM * dM;
  if (!(areaM2 > 0)) return kNaN;
  return powerW / (areaM2 * 1e4);
}

// E13/P2: the rect overload forwards to the footprint overload — ONE expression, so the body
// meta line and the source meta line can never drift apart.
double fluxWcm2(const cryo::HeatSourceRect& s) { return fluxWcm2(s.power, s.w, s.d); }

double totalPower(const std::vector<cryo::HeatSourceRect>& sources) {
  double acc = 0;
  for (const auto& s : sources) acc += s.power;
  return acc;
}

bool rectsIntersect(const RectXYWD& a, const RectXYWD& b) {
  return a.x <= b.x + b.w && a.x + a.w >= b.x && a.y <= b.y + b.d && a.y + a.d >= b.y;
}

GroupDelta groupMoveDelta(const cryo::HeatSourceRect& anchor,
                          const std::vector<cryo::HeatSourceRect>& members, double dx, double dy,
                          double plateW, double plateD) {
  const double dxSnap = snapM(anchor.x + dx) - anchor.x;
  const double dySnap = snapM(anchor.y + dy) - anchor.y;
  if (members.empty()) return GroupDelta{dxSnap, dySnap};
  double loX = -std::numeric_limits<double>::infinity();
  double hiX = std::numeric_limits<double>::infinity();
  double loY = -std::numeric_limits<double>::infinity();
  double hiY = std::numeric_limits<double>::infinity();
  for (const auto& m : members) {
    loX = std::max(loX, -m.x);
    hiX = std::min(hiX, std::max(0.0, plateW - m.w) - m.x);
    loY = std::max(loY, -m.y);
    hiY = std::min(hiY, std::max(0.0, plateD - m.d) - m.y);
  }
  return GroupDelta{clamp(dxSnap, loX, hiX), clamp(dySnap, loY, hiY)};
}

std::vector<int> marqueeHits(const RectXYWD& band,
                             const std::vector<cryo::HeatSourceRect>& sources, double Dmm) {
  const auto toMmLocal = [](double m) { return m * 1e3; };
  std::vector<int> hits;  // ascending indices (the web Set is insertion-ordered = ascending here)
  for (std::size_t i = 0; i < sources.size(); ++i) {
    const cryo::HeatSourceRect& s = sources[i];
    const RectXYWD rect{
        toMmLocal(s.x),
        Dmm - toMmLocal(s.y + s.d),
        std::max(0.1, toMmLocal(s.w)),
        std::max(0.1, toMmLocal(s.d)),
    };
    if (rectsIntersect(band, rect)) hits.push_back(static_cast<int>(i));
  }
  return hits;
}

CenteredPreset centerPresetSources(const std::vector<cryo::HeatSourceRect>& sources,
                                   double presetW, double presetD, double plateW,
                                   double plateD) {
  const double ox = (plateW - presetW) / 2;
  const double oy = (plateD - presetD) / 2;
  constexpr double eps = 1e-9;
  CenteredPreset out;
  out.sources.reserve(sources.size());
  for (const auto& s : sources) {
    cryo::HeatSourceRect r = s;
    r.x = s.x + ox;
    r.y = s.y + oy;
    out.sources.push_back(std::move(r));
  }
  out.fits = presetW <= plateW + eps && presetD <= plateD + eps;
  return out;
}

std::optional<ProposedPorts> proposePorts(const std::array<double, 3>& boundsMin,
                                          const std::array<double, 3>& boundsMax) {
  const std::array<double, 3> ext = {
      boundsMax[0] - boundsMin[0],
      boundsMax[1] - boundsMin[1],
      boundsMax[2] - boundsMin[2],
  };
  if (!(ext[0] > 0) && !(ext[1] > 0)) return std::nullopt;
  // longest of the two horizontal axes (x=0, y=1); ties resolve to x
  const int axis = ext[1] > ext[0] ? 1 : 0;
  if (!(ext[static_cast<size_t>(axis)] > 0)) return std::nullopt;
  // plate-local spans the full box from origin to extent on every axis
  std::array<double, 3> localMin = {0, 0, 0};
  std::array<double, 3> localMax = {ext[0], ext[1], ext[2]};
  const double band = ext[static_cast<size_t>(axis)] * kPortBandFrac;
  std::array<double, 3> inletMax = localMax;
  inletMax[static_cast<size_t>(axis)] = localMin[static_cast<size_t>(axis)] + band;  // low end
  std::array<double, 3> outletMin = localMin;
  outletMin[static_cast<size_t>(axis)] = localMax[static_cast<size_t>(axis)] - band;  // high end

  ProposedPorts out;
  out.inlet = cryo::PortBox{localMin, inletMax};
  out.outlet = cryo::PortBox{outletMin, localMax};
  return out;
}

std::vector<JunctionEstimate> junctionEstimates(const cryo::VoxelGridInfo& grid,
                                                const std::vector<uint8_t>& solid,
                                                const std::vector<float>& T,
                                                const std::array<double, 3>& boundsMin,
                                                const std::vector<cryo::HeatSourceRect>& sources) {
  const int nx = grid.nx;
  const int ny = grid.ny;
  const int nz = grid.nz;
  const double dx = grid.dx;
  const auto& origin = grid.origin;
  const bool valid = nx > 0 && ny > 0 && nz > 0 && dx > 0 &&
                      solid.size() == static_cast<size_t>(nx) * static_cast<size_t>(ny) *
                                          static_cast<size_t>(nz);

  std::vector<JunctionEstimate> out;
  out.reserve(sources.size());
  for (size_t si = 0; si < sources.size(); si++) {
    const cryo::HeatSourceRect& s = sources[si];
    JunctionEstimate est;
    est.label = (s.label.has_value() && !s.label->empty())
                    ? *s.label
                    : ("source " + std::to_string(si + 1));
    if (!valid) {
      est.meanT = kNaN;
      est.columns = 0;
      out.push_back(std::move(est));
      continue;
    }
    const double x0 = boundsMin[0] + s.x;
    const double x1 = x0 + s.w;
    const double y0 = boundsMin[1] + s.y;
    const double y1 = y0 + s.d;
    const int i0 = std::max(0, static_cast<int>(std::floor((x0 - origin[0]) / dx)) - 1);
    const int i1 = std::min(nx - 1, static_cast<int>(std::ceil((x1 - origin[0]) / dx)) + 1);
    const int j0 = std::max(0, static_cast<int>(std::floor((y0 - origin[1]) / dx)) - 1);
    const int j1 = std::min(ny - 1, static_cast<int>(std::ceil((y1 - origin[1]) / dx)) + 1);
    double sum = 0;
    int count = 0;
    for (int j = j0; j <= j1; j++) {
      const double cy = origin[1] + (j + 0.5) * dx;
      if (cy < y0 || cy > y1) continue;
      for (int i = i0; i <= i1; i++) {
        const double cx = origin[0] + (i + 0.5) * dx;
        if (cx < x0 || cx > x1) continue;
        for (int k = 0; k < nz; k++) {
          const size_t idx = static_cast<size_t>(i) +
                              static_cast<size_t>(nx) *
                                  (static_cast<size_t>(j) + static_cast<size_t>(ny) * static_cast<size_t>(k));
          if (solid[idx]) {
            const double t = T[idx];
            if (std::isfinite(t)) {
              sum += t;
              count++;
            }
            break;  // lowest solid voxel only
          }
        }
      }
    }
    est.meanT = count > 0 ? sum / count : kNaN;
    est.columns = count;
    out.push_back(std::move(est));
  }
  return out;
}

}  // namespace cryo::app
