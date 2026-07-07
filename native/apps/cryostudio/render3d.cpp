// ============================================================================================
// render3d.cpp — see render3d.hpp. CPU painter's-algorithm splat of the surface voxels.
// ============================================================================================
#include "render3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "cryo/plate/viz.hpp"  // extractSurfaceVoxels, finiteTempRange, tempColor

namespace cryostudio {

namespace {

using Vec3 = std::array<double, 3>;
using Mat4 = std::array<double, 16>;  // row-major: M[r*4 + c]

Vec3 sub(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
Vec3 normalize(const Vec3& a) {
  const double n = std::sqrt(dot(a, a));
  return n > 0 ? Vec3{a[0] / n, a[1] / n, a[2] / n} : Vec3{0, 0, 0};
}

Mat4 mul(const Mat4& a, const Mat4& b) {
  Mat4 c{};
  for (int r = 0; r < 4; ++r)
    for (int col = 0; col < 4; ++col)
      for (int k = 0; k < 4; ++k) c[r * 4 + col] += a[r * 4 + k] * b[k * 4 + col];
  return c;
}

// Multiply M by (v, w) → (x,y,z,w).
std::array<double, 4> mulVec(const Mat4& m, const Vec3& v, double w) {
  std::array<double, 4> o{};
  for (int r = 0; r < 4; ++r)
    o[r] = m[r * 4 + 0] * v[0] + m[r * 4 + 1] * v[1] + m[r * 4 + 2] * v[2] + m[r * 4 + 3] * w;
  return o;
}

// GL-style lookAt: camera at `eye` looking at `center`, +y up; result maps world → view (camera
// looks down -z).
Mat4 lookAt(const Vec3& eye, const Vec3& center, const Vec3& up) {
  const Vec3 f = normalize(sub(center, eye));
  const Vec3 s = normalize(cross(f, up));
  const Vec3 u = cross(s, f);
  return {s[0],  s[1],  s[2],  -dot(s, eye), u[0], u[1], u[2], -dot(u, eye),
          -f[0], -f[1], -f[2], dot(f, eye),  0,    0,    0,    1};
}

// GL-style perspective; clip.w = -view.z.
Mat4 perspective(double fovyRad, double aspect, double zn, double zf) {
  const double t = 1.0 / std::tan(fovyRad * 0.5);
  return {t / aspect, 0, 0, 0, 0, t, 0, 0, 0, 0, (zf + zn) / (zn - zf), 2 * zf * zn / (zn - zf),
          0,          0, -1, 0};
}

}  // namespace

std::vector<std::array<uint8_t, 4>> renderSurface3D(const cryo::PlateSimResult& r, int w, int h,
                                                    double azimuthDeg, double elevationDeg,
                                                    int maxLayers) {
  const std::array<uint8_t, 4> bg{28, 28, 34, 255};
  std::vector<std::array<uint8_t, 4>> img(static_cast<std::size_t>(std::max(0, w)) *
                                              static_cast<std::size_t>(std::max(0, h)),
                                          bg);
  const int nx = r.grid.nx, ny = r.grid.ny, nz = r.grid.nz;
  if (w <= 0 || h <= 0 || nx <= 0 || ny <= 0 || nz <= 0) return img;

  cryo::plate::viz::SurfaceVoxels sv =
      cryo::plate::viz::extractSurfaceVoxels(nx, ny, nz, r.solid);
  // z-cutoff (web Viewport3D: voxelMesh.count = cumByLayer[layers]) — indices are sorted
  // ascending by layer, so truncating at cumByLayer[layers] keeps exactly the layers below it.
  if (maxLayers >= 0) {
    const int layers = std::clamp(maxLayers, 1, nz);
    if (static_cast<std::size_t>(layers) < sv.cumByLayer.size())
      sv.indices.resize(static_cast<std::size_t>(sv.cumByLayer[layers]));
  }
  if (sv.indices.empty()) return img;
  const auto range = cryo::plate::viz::finiteTempRange(r.solid, r.T);
  const double lo = range ? (*range)[0] : 0.0;
  const double span = (range && (*range)[1] > (*range)[0]) ? (*range)[1] - (*range)[0] : 1.0;

  const double dx = r.grid.dx;
  const Vec3 org{r.grid.origin[0], r.grid.origin[1], r.grid.origin[2]};
  const Vec3 ext{nx * dx, ny * dx, nz * dx};
  const Vec3 center{org[0] + 0.5 * ext[0], org[1] + 0.5 * ext[1], org[2] + 0.5 * ext[2]};
  const double maxExt = std::max({ext[0], ext[1], ext[2]});
  // Orbit camera: azimuth around +z (az=0 looks from -y, the front), elevation above the xy-plane.
  const double kDeg = 3.14159265358979323846 / 180.0;
  const double az = azimuthDeg * kDeg;
  const double el = std::clamp(elevationDeg, 2.0, 88.0) * kDeg;
  const Vec3 dir = normalize({std::sin(az) * std::cos(el), -std::cos(az) * std::cos(el), std::sin(el)});
  const double dist = 2.3 * maxExt;
  const Vec3 eye{center[0] + dir[0] * dist, center[1] + dir[1] * dist, center[2] + dir[2] * dist};
  const double fovy = 42.0 * 3.14159265358979323846 / 180.0;
  const Mat4 view = lookAt(eye, center, {0, 0, 1});
  const Mat4 proj = perspective(fovy, static_cast<double>(w) / static_cast<double>(h), 1e-4, 10.0 * dist);
  const Mat4 vp = mul(proj, view);
  const double focalPx = 0.5 * h / std::tan(fovy * 0.5);
  const Vec3 light = normalize({0.4, -0.5, 0.85});

  struct Splat {
    double depth;  // view-space z (negative in front); sort ascending = far → near
    int cx, cy, half;
    std::array<uint8_t, 4> color;
  };
  std::vector<Splat> splats;
  splats.reserve(sv.indices.size());

  for (const int32_t idx : sv.indices) {
    const int i = idx % nx;
    const int j = (idx / nx) % ny;
    const int k = idx / (nx * ny);
    const Vec3 wc{org[0] + (i + 0.5) * dx, org[1] + (j + 0.5) * dx, org[2] + (k + 0.5) * dx};

    // Outward normal = sum of directions to void / out-of-domain 6-neighbors.
    Vec3 n{0, 0, 0};
    const int nb[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& d : nb) {
      const int ai = i + d[0], aj = j + d[1], ak = k + d[2];
      bool voidNb = ai < 0 || ai >= nx || aj < 0 || aj >= ny || ak < 0 || ak >= nz;
      if (!voidNb) {
        const std::size_t ni = static_cast<std::size_t>(ai) +
                               static_cast<std::size_t>(nx) *
                                   (static_cast<std::size_t>(aj) +
                                    static_cast<std::size_t>(ny) * static_cast<std::size_t>(ak));
        voidNb = ni >= r.solid.size() || r.solid[ni] == 0;
      }
      if (voidNb) { n[0] += d[0]; n[1] += d[1]; n[2] += d[2]; }
    }
    n = normalize(n);
    if (n[0] == 0 && n[1] == 0 && n[2] == 0) n = {0, 0, 1};

    const auto vpos = mulVec(view, wc, 1.0);
    const double depth = vpos[2];
    if (depth >= -1e-6) continue;  // behind the camera

    const auto clip = mulVec(vp, wc, 1.0);
    if (clip[3] <= 0) continue;
    const double ndcx = clip[0] / clip[3];
    const double ndcy = clip[1] / clip[3];
    const int cx = static_cast<int>((ndcx * 0.5 + 0.5) * w);
    const int cy = static_cast<int>((1.0 - (ndcy * 0.5 + 0.5)) * h);
    int half = static_cast<int>(0.5 * dx * focalPx / (-depth) + 0.5);
    if (half < 1) half = 1;

    const double shade = 0.32 + 0.68 * std::max(0.0, dot(n, light));
    const double tN = (static_cast<double>(r.T.size() > static_cast<std::size_t>(idx) ? r.T[static_cast<std::size_t>(idx)] : std::nanf("")) - lo) / span;
    const cryo::plate::viz::Color3 c = cryo::plate::viz::tempColor(tN);
    const std::array<uint8_t, 4> col{
        static_cast<uint8_t>(std::lround(std::clamp(c[0] * shade, 0.0, 1.0) * 255)),
        static_cast<uint8_t>(std::lround(std::clamp(c[1] * shade, 0.0, 1.0) * 255)),
        static_cast<uint8_t>(std::lround(std::clamp(c[2] * shade, 0.0, 1.0) * 255)), 255};
    splats.push_back({depth, cx, cy, half, col});
  }

  // Painter's algorithm: far (most negative depth) first, so nearer voxels overwrite.
  std::stable_sort(splats.begin(), splats.end(),
                   [](const Splat& a, const Splat& b) { return a.depth < b.depth; });

  for (const Splat& s : splats) {
    for (int py = s.cy - s.half; py <= s.cy + s.half; ++py) {
      if (py < 0 || py >= h) continue;
      for (int px = s.cx - s.half; px <= s.cx + s.half; ++px) {
        if (px < 0 || px >= w) continue;
        img[static_cast<std::size_t>(py) * static_cast<std::size_t>(w) + static_cast<std::size_t>(px)] = s.color;
      }
    }
  }
  return img;
}

}  // namespace cryostudio
