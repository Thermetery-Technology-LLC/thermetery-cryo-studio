// viz.cpp — 1:1 port of the deterministic viz helpers from src/ui/platelab/geometry.ts. See
// viz.hpp. Pure host-side; the render layer (N4.4) uploads what these produce.
#include "cryo/plate/viz.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cryo::plate::viz {

namespace {
double clamp01(double x) { return std::min(1.0, std::max(0.0, x)); }
constexpr Color3 kGray{0.35, 0.35, 0.4};
}  // namespace

SurfaceVoxels extractSurfaceVoxels(int nx, int ny, int nz, const std::vector<uint8_t>& solid) {
  SurfaceVoxels out;
  out.cumByLayer.push_back(0);
  const std::size_t need = static_cast<std::size_t>(std::max(0, nx)) *
                           static_cast<std::size_t>(std::max(0, ny)) *
                           static_cast<std::size_t>(std::max(0, nz));
  if (nx <= 0 || ny <= 0 || nz <= 0 || solid.size() != need) {
    for (int k = 0; k < std::max(0, nz); ++k) out.cumByLayer.push_back(0);
    return out;
  }
  const auto at = [&](int i, int j, int k) -> uint8_t {
    return solid[static_cast<std::size_t>(i) + static_cast<std::size_t>(nx) *
                                                  (static_cast<std::size_t>(j) +
                                                   static_cast<std::size_t>(ny) * static_cast<std::size_t>(k))];
  };
  for (int k = 0; k < nz; ++k) {
    for (int j = 0; j < ny; ++j) {
      for (int i = 0; i < nx; ++i) {
        const std::size_t idx = static_cast<std::size_t>(i) +
                                static_cast<std::size_t>(nx) *
                                    (static_cast<std::size_t>(j) + static_cast<std::size_t>(ny) * static_cast<std::size_t>(k));
        if (!solid[idx]) continue;
        const bool surf = i == 0 || i == nx - 1 || j == 0 || j == ny - 1 || k == 0 || k == nz - 1 ||
                          !at(i - 1, j, k) || !at(i + 1, j, k) || !at(i, j - 1, k) ||
                          !at(i, j + 1, k) || !at(i, j, k - 1) || !at(i, j, k + 1);
        if (surf) out.indices.push_back(static_cast<int32_t>(idx));
      }
    }
    out.cumByLayer.push_back(static_cast<int32_t>(out.indices.size()));
  }
  return out;
}

std::optional<std::array<double, 2>> finiteTempRange(const std::vector<uint8_t>& solid,
                                                     const std::vector<float>& T) {
  double lo = std::numeric_limits<double>::infinity();
  double hi = -std::numeric_limits<double>::infinity();
  const std::size_t n = std::min(solid.size(), T.size());
  for (std::size_t i = 0; i < n; ++i) {
    if (!solid[i]) continue;
    const double t = T[i];
    if (!std::isfinite(t)) continue;
    if (t < lo) lo = t;
    if (t > hi) hi = t;
  }
  if (hi >= lo) return std::array<double, 2>{lo, hi};
  return std::nullopt;
}

Color3 tempColor(double t) {
  if (!std::isfinite(t)) return kGray;
  const double x = clamp01(t);
  if (x < 1.0 / 3) {
    const double f = x * 3;
    return {0, f, 1};
  }
  if (x < 2.0 / 3) {
    const double f = (x - 1.0 / 3) * 3;
    return {f, 1, 1 - f};
  }
  const double f = (x - 2.0 / 3) * 3;
  return {1, 1 - f, 0};
}

Color3 qualityColor(double x) {
  if (!std::isfinite(x)) return kGray;
  const double t = clamp01(x);
  if (t < 0.5) {
    const double f = t * 2;
    return {f, f, 1};
  }
  const double f = (t - 0.5) * 2;
  return {1, 1 - f, 1 - f};
}

Color3 hslToRgb(double h, double s, double l) {
  if (s <= 0) return {l, l, l};
  const double q = l < 0.5 ? l * (1 + s) : l + s - l * s;
  const double p = 2 * l - q;
  const double hk = std::fmod(std::fmod(h, 1.0) + 1.0, 1.0);
  const double t[3] = {hk + 1.0 / 3, hk, hk - 1.0 / 3};
  const auto conv = [&](double tc) -> double {
    double xx = tc;
    if (xx < 0) xx += 1;
    if (xx > 1) xx -= 1;
    if (xx < 1.0 / 6) return p + (q - p) * 6 * xx;
    if (xx < 1.0 / 2) return q;
    if (xx < 2.0 / 3) return p + (q - p) * (2.0 / 3 - xx) * 6;
    return p;
  };
  return {conv(t[0]), conv(t[1]), conv(t[2])};
}

Color3 channelColor(int id) {
  if (id < 0) return kGray;
  const double hue = std::fmod(static_cast<double>(id) * 0.61803398875, 1.0);
  return hslToRgb(hue, 0.62, 0.55);
}

double channelProfileValue(const std::vector<cryo::ChannelResult>& channels, int channelId,
                           int sBin, char field) {
  if (channelId < 0 || sBin < 0) return std::numeric_limits<double>::quiet_NaN();
  const cryo::ChannelResult* ch = nullptr;
  for (const auto& c : channels)
    if (c.id == channelId) {
      ch = &c;
      break;
    }
  if (ch == nullptr) return std::numeric_limits<double>::quiet_NaN();
  const std::vector<double>& arr = field == 'x' ? ch->x : ch->h;
  if (sBin >= static_cast<int>(arr.size())) return std::numeric_limits<double>::quiet_NaN();
  const double v = arr[static_cast<std::size_t>(sBin)];
  return std::isfinite(v) ? v : std::numeric_limits<double>::quiet_NaN();
}

std::vector<std::array<uint8_t, 4>> buildLut256(Color3 (*ramp)(double)) {
  std::vector<std::array<uint8_t, 4>> lut(256);
  for (int i = 0; i < 256; ++i) {
    const Color3 c = ramp(static_cast<double>(i) / 255.0);
    lut[static_cast<std::size_t>(i)] = {
        static_cast<uint8_t>(std::lround(clamp01(c[0]) * 255.0)),
        static_cast<uint8_t>(std::lround(clamp01(c[1]) * 255.0)),
        static_cast<uint8_t>(std::lround(clamp01(c[2]) * 255.0)), 255};
  }
  return lut;
}

double probePoint(const cryo::VoxelGridInfo& grid, const std::vector<float>& T,
                  const std::array<double, 3>& p) {
  const double kNaN = std::numeric_limits<double>::quiet_NaN();
  if (!(grid.dx > 0) || grid.nx <= 0 || grid.ny <= 0 || grid.nz <= 0) return kNaN;
  const int i = static_cast<int>(std::floor((p[0] - grid.origin[0]) / grid.dx));
  const int j = static_cast<int>(std::floor((p[1] - grid.origin[1]) / grid.dx));
  const int k = static_cast<int>(std::floor((p[2] - grid.origin[2]) / grid.dx));
  if (i < 0 || i >= grid.nx || j < 0 || j >= grid.ny || k < 0 || k >= grid.nz) return kNaN;
  const std::size_t idx = static_cast<std::size_t>(i) +
                          static_cast<std::size_t>(grid.nx) *
                              (static_cast<std::size_t>(j) +
                               static_cast<std::size_t>(grid.ny) * static_cast<std::size_t>(k));
  if (idx >= T.size()) return kNaN;
  const float t = T[idx];
  return std::isfinite(t) ? static_cast<double>(t) : kNaN;
}

}  // namespace cryo::plate::viz
