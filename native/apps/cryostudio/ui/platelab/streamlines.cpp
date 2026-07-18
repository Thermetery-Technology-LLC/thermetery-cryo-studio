// ============================================================================================
// streamlines.cpp — expression-for-expression twin of src/ui/platelab/streamlines.ts.
// ============================================================================================
#include "ui/platelab/streamlines.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace cryostudio::ui {

namespace {

struct FluxField {
  std::vector<double> qx;
  std::vector<double> qy;
  std::vector<double> mag;
  std::vector<uint8_t> mask;
  std::optional<std::array<double, 2>> magRange;
};

// Build q = -k·∇T per cell (central diff; one-sided when a neighbor is void/border; void masked).
FluxField buildFluxField(const std::vector<float>& values, int cols, int rows, double dx, double k) {
  const std::size_t n = static_cast<std::size_t>(cols) * static_cast<std::size_t>(rows);
  FluxField f;
  f.qx.assign(n, 0.0);
  f.qy.assign(n, 0.0);
  f.mag.assign(n, 0.0);
  f.mask.assign(n, 0);
  double lo = std::numeric_limits<double>::infinity();
  double hi = -std::numeric_limits<double>::infinity();
  const double kNan = std::numeric_limits<double>::quiet_NaN();
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      const std::size_t idx = static_cast<std::size_t>(r) * static_cast<std::size_t>(cols) +
                              static_cast<std::size_t>(c);
      const double t = values[idx];
      if (!std::isfinite(t)) continue;  // void center → masked
      const double left = c > 0 ? static_cast<double>(values[idx - 1]) : kNan;
      const double right = c < cols - 1 ? static_cast<double>(values[idx + 1]) : kNan;
      const bool lf = std::isfinite(left);
      const bool rf = std::isfinite(right);
      double gc;
      if (lf && rf)
        gc = (right - left) / (2 * dx);
      else if (rf)
        gc = (right - t) / dx;
      else if (lf)
        gc = (t - left) / dx;
      else
        gc = 0;
      const double down =
          r > 0 ? static_cast<double>(values[idx - static_cast<std::size_t>(cols)]) : kNan;
      const double up =
          r < rows - 1 ? static_cast<double>(values[idx + static_cast<std::size_t>(cols)]) : kNan;
      const bool df = std::isfinite(down);
      const bool uf = std::isfinite(up);
      double gr;
      if (df && uf)
        gr = (up - down) / (2 * dx);
      else if (uf)
        gr = (up - t) / dx;
      else if (df)
        gr = (t - down) / dx;
      else
        gr = 0;
      const double qxv = -k * gc;
      const double qyv = -k * gr;
      const double m = std::sqrt(qxv * qxv + qyv * qyv);
      f.qx[idx] = qxv;
      f.qy[idx] = qyv;
      f.mag[idx] = m;
      f.mask[idx] = 1;
      if (m < lo) lo = m;
      if (m > hi) hi = m;
    }
  }
  if (hi >= lo) f.magRange = std::array<double, 2>{lo, hi};
  return f;
}

struct Sample {
  double qx;
  double qy;
  double mag;
  bool valid;
};

// Nearest-cell sample of the flux field at continuous cell-coord (x, y); invalid off-field/on void.
Sample sampleField(const FluxField& field, int cols, int rows, double x, double y) {
  const int ci = static_cast<int>(std::floor(x + 0.5));
  const int ri = static_cast<int>(std::floor(y + 0.5));
  if (ci < 0 || ci >= cols || ri < 0 || ri >= rows) return Sample{0, 0, 0, false};
  const std::size_t idx = static_cast<std::size_t>(ri) * static_cast<std::size_t>(cols) +
                          static_cast<std::size_t>(ci);
  if (!field.mask[idx]) return Sample{0, 0, 0, false};
  return Sample{field.qx[idx], field.qy[idx], field.mag[idx], true};
}

// Integrate one direction (sign +1 forward / -1 backward) from a seed; returns points after the seed.
std::vector<std::array<double, 2>> integrate(const FluxField& field, int cols, int rows,
                                             double seedX, double seedY, double sign, int maxSteps,
                                             double low) {
  std::vector<std::array<double, 2>> pts;
  double x = seedX;
  double y = seedY;
  for (int s = 0; s < maxSteps; ++s) {
    const Sample s1 = sampleField(field, cols, rows, x, y);
    if (!s1.valid || s1.mag <= low) break;
    const double inv1 = sign / s1.mag;
    const double k1x = s1.qx * inv1;
    const double k1y = s1.qy * inv1;
    const double mx = x + 0.5 * kStreamStep * k1x;
    const double my = y + 0.5 * kStreamStep * k1y;
    const Sample s2 = sampleField(field, cols, rows, mx, my);
    if (!s2.valid || s2.mag <= low) break;
    const double inv2 = sign / s2.mag;
    const double k2x = s2.qx * inv2;
    const double k2y = s2.qy * inv2;
    const double nx = x + kStreamStep * k2x;
    const double ny = y + kStreamStep * k2y;
    const Sample s3 = sampleField(field, cols, rows, nx, ny);
    if (!s3.valid || s3.mag <= low) break;
    x = nx;
    y = ny;
    pts.push_back({x, y});
  }
  return pts;
}

}  // namespace

int streamlineSeedSpacing(int cols, int rows) {
  return std::max(2, static_cast<int>(std::lround(std::min(cols, rows) / 8.0)));
}

StreamlineField computeStreamlines(const PlateSliceData& slice, double dx, double k) {
  const int cols = slice.cols;
  const int rows = slice.rows;
  StreamlineField out;
  out.seedSpacing = streamlineSeedSpacing(cols, rows);
  if (cols <= 0 || rows <= 0 || !(dx > 0)) return out;

  const FluxField field = buildFluxField(slice.values, cols, rows, dx, k);
  if (!field.magRange) return out;
  out.magRange = field.magRange;

  // Absolute noise floor: below kStreamMinSpreadK of finite temperature spread the section is
  // isothermal at the f32-quantization scale — draw nothing (mirrors web computeStreamlines).
  double tLo = std::numeric_limits<double>::infinity();
  double tHi = -std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < slice.values.size(); ++i) {
    const double t = slice.values[i];
    if (std::isfinite(t)) {
      if (t < tLo) tLo = t;
      if (t > tHi) tHi = t;
    }
  }
  if (!(tHi - tLo >= kStreamMinSpreadK)) {
    return out;
  }

  const double low = kStreamMinMagFrac * (*field.magRange)[1];
  const int maxSteps = 4 * (cols + rows);
  const int offset = out.seedSpacing / 2;

  for (int r0 = offset; r0 < rows; r0 += out.seedSpacing) {
    for (int c0 = offset; c0 < cols; c0 += out.seedSpacing) {
      const std::size_t idx = static_cast<std::size_t>(r0) * static_cast<std::size_t>(cols) +
                              static_cast<std::size_t>(c0);
      if (!field.mask[idx] || field.mag[idx] <= low) continue;
      const std::vector<std::array<double, 2>> fwd =
          integrate(field, cols, rows, c0, r0, 1.0, maxSteps, low);
      const std::vector<std::array<double, 2>> bwd =
          integrate(field, cols, rows, c0, r0, -1.0, maxSteps, low);
      std::vector<std::array<double, 2>> points;
      for (std::size_t i = bwd.size(); i-- > 0;) points.push_back(bwd[i]);
      points.push_back({static_cast<double>(c0), static_cast<double>(r0)});
      for (const auto& p : fwd) points.push_back(p);
      if (points.size() >= 2) {
        Streamline line;
        line.points = std::move(points);
        line.seedMag = field.mag[idx];
        out.lines.push_back(std::move(line));
      }
    }
  }
  return out;
}

namespace {

// Interpolate one arrowhead (position + unit tangent) at arc length `s` along the polyline.
StreamArrow arrowAt(const std::vector<std::array<double, 2>>& points,
                    const std::vector<double>& cumLen, double s) {
  const std::size_t n = points.size();
  // First positive-length segment whose far end reaches `s`. Zero-length segments (coincident
  // vertices) are skipped so the tangent is always taken from a real segment — never 0/0.
  std::size_t i = 0;
  while (i < n - 1) {
    if (cumLen[i + 1] - cumLen[i] > 0 && cumLen[i + 1] >= s) break;
    ++i;
  }
  if (i > n - 2) i = n - 2;
  const double segLen = cumLen[i + 1] - cumLen[i];
  const double t = segLen > 0 ? (s - cumLen[i]) / segLen : 0;
  const double ax = points[i][0];
  const double ay = points[i][1];
  const double bx = points[i + 1][0];
  const double by = points[i + 1][1];
  const double dxs = bx - ax;
  const double dys = by - ay;
  const double len = std::sqrt(dxs * dxs + dys * dys);
  StreamArrow arrow;
  arrow.pos = {ax + dxs * t, ay + dys * t};
  arrow.dir = len > 0 ? std::array<double, 2>{dxs / len, dys / len} : std::array<double, 2>{0, 0};
  return arrow;
}

}  // namespace

std::vector<StreamArrow> streamlineArrowheads(const std::vector<std::array<double, 2>>& points,
                                              double spacing) {
  std::vector<StreamArrow> arrows;
  const std::size_t n = points.size();
  if (n < 2 || !(spacing > 0)) return arrows;

  std::vector<double> cumLen(n, 0.0);
  for (std::size_t i = 1; i < n; ++i) {
    const double dx = points[i][0] - points[i - 1][0];
    const double dy = points[i][1] - points[i - 1][1];
    cumLen[i] = cumLen[i - 1] + std::sqrt(dx * dx + dy * dy);
  }
  const double total = cumLen[n - 1];
  if (!(total > 0)) return arrows;  // all-coincident polyline: no direction to show, skip cleanly

  const long count = static_cast<long>(std::floor(total / spacing));
  if (count <= 0) {
    arrows.push_back(arrowAt(points, cumLen, total / 2));
  } else {
    const double start = (total - static_cast<double>(count - 1) * spacing) / 2;
    for (long i = 0; i < count; ++i)
      arrows.push_back(arrowAt(points, cumLen, start + static_cast<double>(i) * spacing));
  }
  return arrows;
}

}  // namespace cryostudio::ui
