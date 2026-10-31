// ============================================================================================
// slice_heightfield.cpp — see slice_heightfield.hpp. Pure mesh math + a CPU painter's-algorithm
// raster of flat-shaded, opaque heightfield quads through render3d's shared orbit camera.
// ============================================================================================
#include "ui/platelab/slice_heightfield.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include "cryo/plate/viz.hpp"  // tempColor — the SAME ramp the flat section and the legend use

namespace cryostudio::ui {

namespace {

using Vec3 = std::array<double, 3>;

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec3 normalize(const Vec3& a) {
  const double n = std::sqrt(dot(a, a));
  return n > 0 ? Vec3{a[0] / n, a[1] / n, a[2] / n} : Vec3{0, 0, 0};
}

/// Sampled temperature at lattice vertex (c, r); NaN out of range or on a void source cell.
float sampleAt(const HeightfieldMesh& mesh, int c, int r) {
  if (c < 0 || c >= mesh.cols || r < 0 || r >= mesh.rows) return std::nanf("");
  return mesh.temps[static_cast<std::size_t>(r) * static_cast<std::size_t>(mesh.cols) +
                    static_cast<std::size_t>(c)];
}

// One projected, shaded, sortable heightfield triangle. Opaque — the relief is a solid surface,
// so (unlike the translucent CAD raster) nothing is blended and the painter's sort alone resolves
// occlusion between quads that never interpenetrate.
struct HfTri {
  double x0, y0, x1, y1, x2, y2;  // screen
  double centroidDist;            // painter's sort key (far → near)
  std::array<std::uint8_t, 4> color;
};

}  // namespace

int heightfieldStride(int cols, int rows, int maxQuads) {
  const int n = std::max(cols, rows);
  if (n <= 0) return 1;
  const int cap = std::max(1, maxQuads);
  // samples = ceil(n / s) must not exceed cap + 1 quads' worth of vertices; s = ceil(n / (cap+1))
  // is the smallest stride that satisfies it.
  return std::max(1, (n + cap) / (cap + 1));
}

HeightfieldMesh buildSliceHeightfield(const PlateSliceData& slice, int maxQuads,
                                      double plateauFrac) {
  HeightfieldMesh mesh;
  mesh.sourceCols = std::max(0, slice.cols);
  mesh.sourceRows = std::max(0, slice.rows);
  if (mesh.sourceCols <= 0 || mesh.sourceRows <= 0) return mesh;

  const int stride = heightfieldStride(mesh.sourceCols, mesh.sourceRows, maxQuads);
  mesh.stride = stride;
  mesh.cols = (mesh.sourceCols + stride - 1) / stride;
  mesh.rows = (mesh.sourceRows + stride - 1) / stride;

  // Sample every stride-th cell and recompute the finite range over the SAMPLES actually drawn,
  // so the relief's peak/trough are the peak/trough the user can see (a downsampled lattice can
  // miss the section's true extremum, and normalizing to a temperature no vertex carries would
  // leave the plateau permanently unreached).
  mesh.temps.assign(static_cast<std::size_t>(mesh.cols) * static_cast<std::size_t>(mesh.rows),
                    std::nanf(""));
  double lo = 0.0;
  double hi = 0.0;
  bool anyFinite = false;
  for (int r = 0; r < mesh.rows; ++r) {
    for (int c = 0; c < mesh.cols; ++c) {
      const int sc = c * stride;
      const int sr = r * stride;
      const std::size_t src = static_cast<std::size_t>(sr) *
                                  static_cast<std::size_t>(mesh.sourceCols) +
                              static_cast<std::size_t>(sc);
      const float t = src < slice.values.size() ? slice.values[src] : std::nanf("");
      mesh.temps[static_cast<std::size_t>(r) * static_cast<std::size_t>(mesh.cols) +
                 static_cast<std::size_t>(c)] = t;
      if (!std::isfinite(t)) continue;
      const double td = static_cast<double>(t);
      if (!anyFinite) {
        lo = td;
        hi = td;
        anyFinite = true;
      } else {
        lo = std::min(lo, td);
        hi = std::max(hi, td);
      }
    }
  }
  if (anyFinite) mesh.heightRange = std::array<double, 2>{lo, hi};

  // Aspect-preserving in-plane box, largest extent normalized to 1.0, so the camera framing (and
  // therefore the on-screen size of the relief) is identical for every axis and grid resolution.
  const double maxDim = static_cast<double>(std::max(mesh.sourceCols, mesh.sourceRows));
  mesh.footprintX = static_cast<double>(mesh.sourceCols) / maxDim;
  mesh.footprintY = static_cast<double>(mesh.sourceRows) / maxDim;
  mesh.footprintZ = std::max(0.0, plateauFrac) * std::max(mesh.footprintX, mesh.footprintY);
  return mesh;
}

std::array<double, 3> heightfieldVertex(const HeightfieldMesh& mesh, int c, int r) {
  if (mesh.sourceCols <= 0 || mesh.sourceRows <= 0) return {0.0, 0.0, 0.0};
  // Cell CENTERS, exactly like the flat section paint: source cell (c*stride) spans
  // [c*stride, c*stride+1) of sourceCols, and its center is (c*stride + 0.5)/sourceCols.
  const double u = (static_cast<double>(c * mesh.stride) + 0.5) / static_cast<double>(mesh.sourceCols);
  const double v = (static_cast<double>(r * mesh.stride) + 0.5) / static_cast<double>(mesh.sourceRows);
  const double x = (u - 0.5) * mesh.footprintX;
  const double y = (v - 0.5) * mesh.footprintY;

  const float t = sampleAt(mesh, c, r);
  if (!std::isfinite(t) || !mesh.heightRange.has_value())
    return {x, y, std::numeric_limits<double>::quiet_NaN()};
  const double blo = (*mesh.heightRange)[0];
  const double bhi = (*mesh.heightRange)[1];
  // A flat (isothermal) section normalizes to the mid-plateau rather than dividing by zero — the
  // relief goes deliberately flat, which is the honest picture.
  const double span = bhi > blo ? bhi - blo : 0.0;
  const double n = span > 0.0 ? (static_cast<double>(t) - blo) / span : 0.5;
  return {x, y, (n - 0.5) * mesh.footprintZ};
}

std::size_t heightfieldQuadCount(const HeightfieldMesh& mesh) {
  std::size_t count = 0;
  for (int r = 0; r + 1 < mesh.rows; ++r)
    for (int c = 0; c + 1 < mesh.cols; ++c)
      if (std::isfinite(sampleAt(mesh, c, r)) && std::isfinite(sampleAt(mesh, c + 1, r)) &&
          std::isfinite(sampleAt(mesh, c, r + 1)) && std::isfinite(sampleAt(mesh, c + 1, r + 1)))
        ++count;
  return count;
}

cryostudio::OrbitCamera heightfieldCamera(const HeightfieldMesh& mesh, int w, int h,
                                          double azimuthDeg, double elevationDeg) {
  // heightfieldVertex centers the box on the origin in all three axes, so the orbit target is
  // always {0,0,0}; the framed extent is the largest in-plane side (normalized to 1.0 by
  // buildSliceHeightfield), which the plateau is defined as a fraction OF — so it never dominates.
  const double maxExtent = std::max({mesh.footprintX, mesh.footprintY, mesh.footprintZ, 1e-6});
  return cryostudio::makeOrbitCamera({0.0, 0.0, 0.0}, maxExtent, w, h, azimuthDeg, elevationDeg);
}

std::vector<std::array<std::uint8_t, 4>> renderSliceHeightfield(
    const HeightfieldMesh& mesh, const std::optional<std::array<double, 2>>& colorRange, int w,
    int h, double azimuthDeg, double elevationDeg, const cryostudio::OrbitCamera* camera) {
  // The same cleared background renderSurface3D / renderCadPreview3D use, so toggling between the
  // relief and the surface voxels does not flash a different backdrop.
  const std::array<std::uint8_t, 4> bg{28, 28, 34, 255};
  std::vector<std::array<std::uint8_t, 4>> img(static_cast<std::size_t>(std::max(0, w)) *
                                                   static_cast<std::size_t>(std::max(0, h)),
                                               bg);
  if (w <= 0 || h <= 0 || mesh.cols < 2 || mesh.rows < 2 || !mesh.heightRange.has_value())
    return img;

  const cryostudio::OrbitCamera cam = camera ? *camera : heightfieldCamera(mesh, w, h, azimuthDeg, elevationDeg);
  const double clo = colorRange ? (*colorRange)[0] : 0.0;
  const double cspan =
      (colorRange && (*colorRange)[1] > (*colorRange)[0]) ? (*colorRange)[1] - (*colorRange)[0] : 1.0;

  std::vector<HfTri> tris;
  tris.reserve(heightfieldQuadCount(mesh) * 2);
  for (int r = 0; r + 1 < mesh.rows; ++r) {
    for (int c = 0; c + 1 < mesh.cols; ++c) {
      const float t00 = sampleAt(mesh, c, r);
      const float t10 = sampleAt(mesh, c + 1, r);
      const float t01 = sampleAt(mesh, c, r + 1);
      const float t11 = sampleAt(mesh, c + 1, r + 1);
      // Void cells (NaN) are simply ABSENT — a quad needs all four corners, so a channel opening
      // punches a real hole through the relief instead of being bridged by an invented surface.
      if (!std::isfinite(t00) || !std::isfinite(t10) || !std::isfinite(t01) || !std::isfinite(t11))
        continue;
      const Vec3 v00 = heightfieldVertex(mesh, c, r);
      const Vec3 v10 = heightfieldVertex(mesh, c + 1, r);
      const Vec3 v01 = heightfieldVertex(mesh, c, r + 1);
      const Vec3 v11 = heightfieldVertex(mesh, c + 1, r + 1);
      const cryostudio::ScreenPoint p00 = cryostudio::projectScreenPoint(cam, v00, w, h);
      const cryostudio::ScreenPoint p10 = cryostudio::projectScreenPoint(cam, v10, w, h);
      const cryostudio::ScreenPoint p01 = cryostudio::projectScreenPoint(cam, v01, w, h);
      const cryostudio::ScreenPoint p11 = cryostudio::projectScreenPoint(cam, v11, w, h);
      if (!p00.ok || !p10.ok || !p01.ok || !p11.ok) continue;  // straddles the near plane

      // FLAT shading, one normal per QUAD (both triangles share it) so the relief reads as faceted
      // terrain. |n·light| like the CAD raster's DoubleSide, so orbiting under the surface still
      // lights it instead of going black.
      const Vec3 n = normalize(cross(sub(v10, v00), sub(v01, v00)));
      const double shade = 0.35 + 0.65 * std::fabs(dot(n, cam.light));
      const double tMean =
          (static_cast<double>(t00) + t10 + t01 + t11) * 0.25;
      const cryo::plate::viz::Color3 col = cryo::plate::viz::tempColor((tMean - clo) / cspan);
      const std::array<std::uint8_t, 4> rgba{
          static_cast<std::uint8_t>(std::lround(std::clamp(col[0] * shade, 0.0, 1.0) * 255.0)),
          static_cast<std::uint8_t>(std::lround(std::clamp(col[1] * shade, 0.0, 1.0) * 255.0)),
          static_cast<std::uint8_t>(std::lround(std::clamp(col[2] * shade, 0.0, 1.0) * 255.0)),
          255};
      const double quadDist = (p00.dist + p10.dist + p01.dist + p11.dist) * 0.25;
      tris.push_back(HfTri{p00.sx, p00.sy, p10.sx, p10.sy, p11.sx, p11.sy, quadDist, rgba});
      tris.push_back(HfTri{p00.sx, p00.sy, p11.sx, p11.sy, p01.sx, p01.sy, quadDist, rgba});
    }
  }

  // Painter's algorithm, far first — the same resolution the CAD raster uses. Both triangles of a
  // quad carry the quad's distance, so a stable sort keeps them adjacent and never tears a quad.
  std::stable_sort(tris.begin(), tris.end(),
                   [](const HfTri& a, const HfTri& b) { return a.centroidDist > b.centroidDist; });

  for (const HfTri& t : tris) {
    const double area = (t.x1 - t.x0) * (t.y2 - t.y0) - (t.x2 - t.x0) * (t.y1 - t.y0);
    if (std::fabs(area) < 1e-9) continue;  // degenerate on screen
    int minx = static_cast<int>(std::floor(std::min({t.x0, t.x1, t.x2})));
    int maxx = static_cast<int>(std::ceil(std::max({t.x0, t.x1, t.x2})));
    int miny = static_cast<int>(std::floor(std::min({t.y0, t.y1, t.y2})));
    int maxy = static_cast<int>(std::ceil(std::max({t.y0, t.y1, t.y2})));
    minx = std::max(minx, 0);
    miny = std::max(miny, 0);
    maxx = std::min(maxx, w - 1);
    maxy = std::min(maxy, h - 1);
    for (int py = miny; py <= maxy; ++py) {
      for (int px = minx; px <= maxx; ++px) {
        const double cx = px + 0.5, cy = py + 0.5;
        // Edge functions; DoubleSide ⇒ inside when all three share a sign (winding flips as the
        // camera orbits under the relief).
        const double e0 = (t.x2 - t.x1) * (cy - t.y1) - (t.y2 - t.y1) * (cx - t.x1);
        const double e1 = (t.x0 - t.x2) * (cy - t.y2) - (t.y0 - t.y2) * (cx - t.x2);
        const double e2 = (t.x1 - t.x0) * (cy - t.y0) - (t.y1 - t.y0) * (cx - t.x0);
        const bool inside = (e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0);
        if (!inside) continue;
        img[static_cast<std::size_t>(py) * static_cast<std::size_t>(w) +
            static_cast<std::size_t>(px)] = t.color;
      }
    }
  }
  return img;
}

}  // namespace cryostudio::ui
