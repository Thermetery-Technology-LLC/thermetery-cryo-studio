// ============================================================================================
// render3d.cpp — see render3d.hpp. CPU painter's-algorithm splat of the surface voxels, plus the
// translucent CAD-surface raster that shares the same orbit camera (E7ζ).
// ============================================================================================
#include "render3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>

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

constexpr double kPi = 3.14159265358979323846;
// Elevation guard: the web OrbitControls permit the full polar range 0..pi (elevation -90..+90),
// stopping a hair short of each pole (its makeSafe EPS). We mirror that "full vertical orbit" with
// a one-degree pole guard: at exactly ±90° the z-up lookAt basis (cross(f, up)) collapses.
constexpr double kMaxElevationDeg = 89.0;

// projectScreenD moved to the exported projectScreenPoint (render3d.hpp) so the section
// heightfield raster shares ONE projection with the CAD raster. The splat path below still
// inlines the same math verbatim, for --dump-3d byte stability.

// The web CAD surface color (viewportRuntime MeshStandardMaterial color 0x64809c) and its two
// opacities (visible 0.55 / hidden ghost 0.12).
constexpr Vec3 kCadColor{100.0 / 255.0, 128.0 / 255.0, 156.0 / 255.0};
constexpr double kCadOpacity = 0.55;
constexpr double kCadGhostOpacity = 0.12;

std::uint8_t toByte(double v) {
  return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 1.0) * 255.0));
}

// Alpha-"over" blend src (premultiplied by shade already applied to rgb) onto dst.
void blendOver(std::array<std::uint8_t, 4>& dst, const Vec3& srcRgb, double alpha) {
  const double a = std::clamp(alpha, 0.0, 1.0);
  const double inv = 1.0 - a;
  dst[0] = toByte(srcRgb[0] * a + dst[0] / 255.0 * inv);
  dst[1] = toByte(srcRgb[1] * a + dst[1] / 255.0 * inv);
  dst[2] = toByte(srcRgb[2] * a + dst[2] / 255.0 * inv);
  dst[3] = 255;
}

// One projected, shaded, sortable CAD triangle.
struct RasterTri {
  double x0, y0, x1, y1, x2, y2;  // screen
  double d0, d1, d2;             // per-vertex view distances (for depth interpolation)
  double centroidDist;          // for painter's sort (far → near)
  Vec3 rgb;                     // base color * shade
  double alpha;
};

// Rasterize the CAD `surfaces` through `cam` into `img`. When `occluderDepth` is non-null (the
// voxel field's per-pixel nearest distance) a fragment more than `depthBias` behind the occluder
// is skipped, so the far side of the translucent shell stays hidden behind the plate. Triangles
// are painter-sorted (far first) so the alpha-over blend composites the translucent surface
// correctly. DoubleSide: faces are lit by |n·light|, drawn regardless of winding.
void rasterizeCadSurfaces(std::vector<std::array<std::uint8_t, 4>>& img, int w, int h,
                          const OrbitCamera& cam, const std::vector<CadSurfaceRef>& surfaces,
                          const std::vector<double>* occluderDepth, double depthBias,
                          std::vector<double>* opaqueDepth = nullptr) {
  if (w <= 0 || h <= 0) return;
  std::vector<RasterTri> tris;
  for (const CadSurfaceRef& s : surfaces) {
    if (!s.positions) continue;
    const std::vector<float>& p = *s.positions;
    const std::size_t triCount = p.size() / 9;
    tris.reserve(tris.size() + triCount);
    // E13/P2 (D-E13-18): a tinted surface (a 3-D source body) carries its own rgb + alpha; an
    // UNTINTED one takes the kCadColor / opacity path unchanged, so every existing probe holds.
    const Vec3 base = s.tint.has_value()
                          ? Vec3{(*s.tint)[0], (*s.tint)[1], (*s.tint)[2]}
                          : kCadColor;
    const double alpha =
        s.tint.has_value() ? (*s.tint)[3] : (s.ghost ? kCadGhostOpacity : kCadOpacity);
    for (std::size_t t = 0; t < triCount; ++t) {
      const std::size_t o = t * 9;
      const Vec3 v0{p[o + 0], p[o + 1], p[o + 2]};
      const Vec3 v1{p[o + 3], p[o + 4], p[o + 5]};
      const Vec3 v2{p[o + 6], p[o + 7], p[o + 8]};
      const ScreenPoint a = projectScreenPoint(cam, v0, w, h);
      const ScreenPoint b = projectScreenPoint(cam, v1, w, h);
      const ScreenPoint c = projectScreenPoint(cam, v2, w, h);
      if (!a.ok || !b.ok || !c.ok) continue;  // no near-plane clipping; skip straddling tris
      const Vec3 n = normalize(cross(sub(v1, v0), sub(v2, v0)));
      const double shade = 0.35 + 0.65 * std::fabs(dot(n, cam.light));
      tris.push_back(RasterTri{a.sx, a.sy, b.sx, b.sy, c.sx, c.sy, a.dist, b.dist, c.dist,
                               (a.dist + b.dist + c.dist) / 3.0,
                               Vec3{base[0] * shade, base[1] * shade, base[2] * shade},
                               alpha});
    }
  }
  // Painter's algorithm: far (largest distance) first, so nearer faces blend on top.
  std::stable_sort(tris.begin(), tris.end(),
                   [](const RasterTri& p, const RasterTri& q) { return p.centroidDist > q.centroidDist; });

  for (const RasterTri& t : tris) {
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
        // Edge functions; sum == 2*signed area. DoubleSide ⇒ inside when all share the sign.
        const double e0 = (t.x2 - t.x1) * (cy - t.y1) - (t.y2 - t.y1) * (cx - t.x1);
        const double e1 = (t.x0 - t.x2) * (cy - t.y2) - (t.y0 - t.y2) * (cx - t.x2);
        const double e2 = (t.x1 - t.x0) * (cy - t.y0) - (t.y1 - t.y0) * (cx - t.x0);
        const bool inside = (e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0);
        if (!inside) continue;
        const std::size_t idx = static_cast<std::size_t>(py) * static_cast<std::size_t>(w) +
                                static_cast<std::size_t>(px);
        if (occluderDepth) {
          const double denom = e0 + e1 + e2;
          if (denom != 0) {
            const double dist = (e0 * t.d0 + e1 * t.d1 + e2 * t.d2) / denom;
            if (dist > (*occluderDepth)[idx] + depthBias) continue;  // behind the opaque field
          }
        }
        if (opaqueDepth) {
          const double denom=e0+e1+e2;
          const double dist=cam.orthographic?(e0*t.d0+e1*t.d1+e2*t.d2)/denom:
              denom/(e0/t.d0+e1/t.d1+e2/t.d2);
          if (!std::isfinite(dist) || dist>=(*opaqueDepth)[idx]) continue;
          (*opaqueDepth)[idx]=dist;
        }
        blendOver(img[idx], t.rgb, t.alpha);
      }
    }
  }
}

}  // namespace

OrbitCamera makeOrbitCamera(const Vec3& center, double maxExtent, int w, int h, double azimuthDeg,
                            double elevationDeg, const OrbitNavigation& navigation) {
  const int hh = std::max(1, h);
  const double aspect = static_cast<double>(std::max(1, w)) / static_cast<double>(hh);
  const double maxExt = maxExtent > 0 ? maxExtent : 1.0;
  const double kDeg = kPi / 180.0;
  const double az = azimuthDeg * kDeg;
  // az=0 looks from -y (the front); elevation is above the xy-plane, now free to go negative so
  // the camera can orbit UNDER the plate to inspect the base/CPU-contact face (BUG 2).
  const double pole = navigation.fitAspect ? 90.0 : kMaxElevationDeg;
  const double el = std::clamp(elevationDeg, -pole, pole) * kDeg;
  const Vec3 dir = normalize({std::sin(az) * std::cos(el), -std::cos(az) * std::cos(el), std::sin(el)});
  const double zoom = std::isfinite(navigation.zoom)
      ? std::clamp(navigation.zoom, kMinOrbitZoom, kMaxOrbitZoom) : 1.0;
  const double aspectFit = navigation.fitAspect ? std::max(1.0, 1.0 / aspect) : 1.0;
  const double dist = 2.3 * maxExt * aspectFit / zoom;
  const Vec3 target{center[0] + navigation.targetOffset[0], center[1] + navigation.targetOffset[1],
                    center[2] + navigation.targetOffset[2]};
  const Vec3 eye{target[0] + dir[0] * dist, target[1] + dir[1] * dist, target[2] + dir[2] * dist};
  const double fovy = 42.0 * kPi / 180.0;
  // At a pole the world-Z up vector is parallel to the view direction. Continue the
  // near-pole screen-up direction so orbiting out of Bottom does not roll the view by 180°.
  const Vec3 up = std::abs(elevationDeg) >= 89.999 && navigation.fitAspect
      ? Vec3{-std::sin(az) * std::sin(el), std::cos(az) * std::sin(el), 0.0}
      : Vec3{0, 0, 1};
  const Mat4 view = lookAt(eye, target, up);
  // Interactive GPU rendering honors clip depth. Scale the near plane with the actual eye
  // distance and retain the model's far extent while zooming into a surface. The historical
  // CLI camera keeps its exact constants and operation order.
  const double nearClip = navigation.fitAspect
      ? std::max(std::numeric_limits<double>::min(), 0.01 * dist) : 1e-4;
  const double farClip = navigation.fitAspect
      ? std::max(10.0 * dist, dist + 10.0 * maxExt + std::hypot(navigation.targetOffset[0],
          navigation.targetOffset[1], navigation.targetOffset[2])) : 10.0 * dist;
  Mat4 proj = perspective(fovy, aspect, nearClip, farClip);
  const Mat4 vp = mul(proj, view);
  const double focalPx = 0.5 * hh / std::tan(fovy * 0.5);
  const double pixelsPerWorld = focalPx / dist;
  if (navigation.orthographic) {
    const double halfHeight = dist * std::tan(fovy * 0.5);
    proj = {1.0 / (halfHeight * aspect), 0, 0, 0, 0, 1.0 / halfHeight, 0, 0,
            0, 0, -2.0 / (farClip - nearClip), -(farClip + nearClip) / (farClip - nearClip),
            0, 0, 0, 1};
  }
  const Vec3 light = normalize({0.4, -0.5, 0.85});
  return OrbitCamera{view, navigation.orthographic ? mul(proj, view) : vp, eye, focalPx, light,
                      target, dist, navigation.orthographic, pixelsPerWorld, nearClip, farClip};
}

void panOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam,
                         double deltaX, double deltaY) {
  const double unitsPerPixel = cam.orthographic ? 1.0 / cam.pixelsPerWorld
                                               : cam.distance / cam.focalPx;
  for (int a = 0; a < 3; ++a)
    navigation.targetOffset[a] +=
        (-cam.view[a] * deltaX + cam.view[4 + a] * deltaY) * unitsPerPixel;
}

void nudgeOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                          int directionX, int directionY) {
  if (w < 1 || h < 1) return;
  const double stepPx = 0.06 * std::min(w, h);
  panOrbitNavigation(navigation, cam, stepPx * std::clamp(directionX, -1, 1),
                     stepPx * std::clamp(directionY, -1, 1));
}

void setOrbitZoom(OrbitNavigation& navigation, double zoom) {
  if (std::isfinite(zoom)) navigation.zoom = std::clamp(zoom, kMinOrbitZoom, kMaxOrbitZoom);
}

void fitOrbitNavigation(OrbitNavigation& navigation) {
  navigation.zoom = 1.0;
  navigation.targetOffset = {};
}

bool frameOrbitSelection(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                         const OrbitBounds& bounds) {
  if (w < 1 || h < 1 || !(cam.distance > 0) || !std::isfinite(cam.distance) ||
      !(cam.focalPx > 0) || !std::isfinite(cam.focalPx) || !std::isfinite(navigation.zoom))
    return false;

  Vec3 offset{}, halfSize{};
  for (int axis = 0; axis < 3; ++axis) {
    const double lo = bounds[0][axis], hi = bounds[1][axis];
    if (!std::isfinite(lo) || !std::isfinite(hi) || lo > hi) return false;
    const double center = std::midpoint(lo, hi);
    offset[axis] = navigation.targetOffset[axis] + (center - cam.target[axis]);
    halfSize[axis] = hi - center;
    if (!std::isfinite(offset[axis])) return false;
  }

  const double radius = std::hypot(halfSize[0], halfSize[1], halfSize[2]);
  // A point (e.g. a port without an extent) gets a repeatable close-up of its surroundings.
  double zoom = 8.0;
  if (radius > 0.0) {
    const double focalRatio = cam.focalPx / (0.425 * std::min(w, h));
    // In perspective the silhouette is tangent to the bounding sphere. In orthographic
    // projection screen radius scales linearly with focal length / camera distance.
    const double distance = radius * (cam.orthographic ? focalRatio : std::hypot(1.0, focalRatio));
    if (!std::isfinite(distance)) return false;
    const double oldZoom = std::clamp(navigation.zoom, kMinOrbitZoom, kMaxOrbitZoom);
    zoom = std::clamp(cam.distance / distance * oldZoom, kMinOrbitZoom, kMaxOrbitZoom);
  }
  navigation.targetOffset = offset;
  setOrbitZoom(navigation, zoom);
  return true;
}

Vec3 orbitAxisInView(const OrbitCamera& cam, int axis) {
  if (axis < 0 || axis > 2) return {};
  return {cam.view[axis], -cam.view[4 + axis], cam.view[8 + axis]};
}

void zoomOrbitNavigation(OrbitNavigation& navigation, const OrbitCamera& cam, int w, int h,
                          double px, double py, double factor, std::optional<Vec3> anchor) {
  if (!(factor > 0.0) || !std::isfinite(factor)) return;
  const double oldZoom = std::clamp(navigation.zoom, kMinOrbitZoom, kMaxOrbitZoom);
  const double newZoom = std::clamp(oldZoom * factor, kMinOrbitZoom, kMaxOrbitZoom);
  if (!anchor) {
    const CursorRay ray = cursorRay(cam, w, h, px, py);
    const Vec3 forward{-cam.view[8], -cam.view[9], -cam.view[10]};
    const double denom = dot(ray.dir, forward);
    if (std::abs(denom) < 1e-12) return;
    const double t = dot(sub(cam.target, ray.origin), forward) / denom;
    anchor = Vec3{ray.origin[0] + t * ray.dir[0], ray.origin[1] + t * ray.dir[1],
                   ray.origin[2] + t * ray.dir[2]};
  }
  const double ratio = oldZoom / newZoom;
  for (int a = 0; a < 3; ++a)
    navigation.targetOffset[a] += ((*anchor)[a] - cam.target[a]) * (1.0 - ratio);
  navigation.zoom = newZoom;
}

ScreenPoint projectScreenPoint(const OrbitCamera& cam, const Vec3& world, int w, int h) {
  const auto vpos = mulVec(cam.view, world, 1.0);
  const double depth = vpos[2];
  if (depth >= -std::min(1e-6, cam.nearClip * 0.1)) return {0, 0, 0, false};
  const auto clip = mulVec(cam.vp, world, 1.0);
  if (clip[3] <= 0) return {0, 0, 0, false};
  const double ndcx = clip[0] / clip[3];
  const double ndcy = clip[1] / clip[3];
  const double sx = (ndcx * 0.5 + 0.5) * w;
  const double sy = (1.0 - (ndcy * 0.5 + 0.5)) * h;
  if (!std::isfinite(sx) || !std::isfinite(sy) || !std::isfinite(depth)) return {0, 0, 0, false};
  return {sx, sy, -depth, true};
}

bool projectToScreen(const OrbitCamera& cam, const Vec3& world, int w, int h, int& px, int& py,
                     double& depth) {
  const ScreenPoint sp = projectScreenPoint(cam, world, w, h);
  if (!sp.ok) return false;
  px = static_cast<int>(sp.sx);
  py = static_cast<int>(sp.sy);
  depth = sp.dist;
  return true;
}

CursorRay cursorRay(const OrbitCamera& cam, int w, int h, double px, double py) {
  const int ww = std::max(1, w);
  const int hh = std::max(1, h);
  // Camera basis, read straight back from the world→view rows (orthonormal): row 0 = right (s),
  // row 1 = up (u), row 2 = -forward, so forward f = -row2. focalPx = 0.5*hh / tan(fovy/2) ⇒ recover
  // tan(fovy/2) without re-hardcoding the fov.
  const Vec3 s{cam.view[0], cam.view[1], cam.view[2]};
  const Vec3 u{cam.view[4], cam.view[5], cam.view[6]};
  const Vec3 f{-cam.view[8], -cam.view[9], -cam.view[10]};
  if (cam.orthographic) {
    const double vx = (px - 0.5 * ww) / cam.pixelsPerWorld;
    const double vy = (0.5 * hh - py) / cam.pixelsPerWorld;
    return CursorRay{{cam.eye[0] + vx * s[0] + vy * u[0],
                       cam.eye[1] + vx * s[1] + vy * u[1],
                       cam.eye[2] + vx * s[2] + vy * u[2]}, f};
  }
  const double tanHalf = cam.focalPx > 0 ? 0.5 * hh / cam.focalPx : 1.0;
  const double aspect = static_cast<double>(ww) / static_cast<double>(hh);
  const double ndcx = (px / ww) * 2.0 - 1.0;
  const double ndcy = 1.0 - (py / hh) * 2.0;  // sy = (1 - (ndcy/2 + 0.5))*h inverted
  const double vx = ndcx * aspect * tanHalf;
  const double vy = ndcy * tanHalf;
  // View-space ray (vx, vy, -1) → world: vx*s + vy*u + f (view -z maps to +forward).
  const Vec3 dir = normalize({vx * s[0] + vy * u[0] + f[0], vx * s[1] + vy * u[1] + f[1],
                              vx * s[2] + vy * u[2] + f[2]});
  return CursorRay{cam.eye, dir};
}

std::int32_t pickVoxelRay(const Vec3& origin, const Vec3& dir, const cryo::VoxelGridInfo& grid,
                          const std::vector<std::uint8_t>& solid, int maxLayers) {
  const int nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  if (nx <= 0 || ny <= 0 || nz <= 0 || !(dx > 0)) return -1;
  const Vec3 org{grid.origin[0], grid.origin[1], grid.origin[2]};
  const Vec3 lo{org[0], org[1], org[2]};
  const Vec3 hi{org[0] + nx * dx, org[1] + ny * dx, org[2] + nz * dx};

  // Slab test: clip the ray to the grid AABB, entering at tEntry (>= 0, the ray starts at origin).
  double tEntry = 0.0;
  double tExit = std::numeric_limits<double>::infinity();
  for (int a = 0; a < 3; ++a) {
    if (std::fabs(dir[a]) < 1e-30) {
      if (origin[a] < lo[a] || origin[a] > hi[a]) return -1;  // parallel and outside the slab
    } else {
      double t1 = (lo[a] - origin[a]) / dir[a];
      double t2 = (hi[a] - origin[a]) / dir[a];
      if (t1 > t2) std::swap(t1, t2);
      tEntry = std::max(tEntry, t1);
      tExit = std::min(tExit, t2);
      if (tEntry > tExit) return -1;  // misses the box
    }
  }

  const Vec3 p{origin[0] + dir[0] * tEntry, origin[1] + dir[1] * tEntry,
               origin[2] + dir[2] * tEntry};
  const auto cellOf = [&](double coord, double base, int n) {
    const int c = static_cast<int>(std::floor((coord - base) / dx));
    return std::clamp(c, 0, n - 1);
  };
  int i = cellOf(p[0], org[0], nx);
  int j = cellOf(p[1], org[1], ny);
  int k = cellOf(p[2], org[2], nz);

  const int stepX = dir[0] > 0 ? 1 : (dir[0] < 0 ? -1 : 0);
  const int stepY = dir[1] > 0 ? 1 : (dir[1] < 0 ? -1 : 0);
  const int stepZ = dir[2] > 0 ? 1 : (dir[2] < 0 ? -1 : 0);
  const double inf = std::numeric_limits<double>::infinity();
  const auto firstCrossing = [&](int idx, int step, double o, double d, double base) {
    if (step == 0) return inf;
    const int boundary = step > 0 ? idx + 1 : idx;  // next cell face along the step
    return (base + boundary * dx - o) / d;
  };
  double tMaxX = firstCrossing(i, stepX, origin[0], dir[0], org[0]);
  double tMaxY = firstCrossing(j, stepY, origin[1], dir[1], org[1]);
  double tMaxZ = firstCrossing(k, stepZ, origin[2], dir[2], org[2]);
  const double tDeltaX = stepX != 0 ? dx / std::fabs(dir[0]) : inf;
  const double tDeltaY = stepY != 0 ? dx / std::fabs(dir[1]) : inf;
  const double tDeltaZ = stepZ != 0 ? dx / std::fabs(dir[2]) : inf;

  const int layers = maxLayers < 0 ? nz : std::clamp(maxLayers, 1, nz);
  const std::size_t unx = static_cast<std::size_t>(nx);
  const std::size_t uny = static_cast<std::size_t>(ny);

  for (;;) {
    if (i < 0 || i >= nx || j < 0 || j >= ny || k < 0 || k >= nz) return -1;
    if (k < layers) {  // cells at/above the cutoff are cut away — not pickable
      const std::size_t idx = static_cast<std::size_t>(i) +
                              unx * (static_cast<std::size_t>(j) +
                                     uny * static_cast<std::size_t>(k));
      if (idx < solid.size() && solid[idx] != 0) return static_cast<std::int32_t>(idx);
    }
    if (tMaxX <= tMaxY && tMaxX <= tMaxZ) {
      i += stepX;
      tMaxX += tDeltaX;
    } else if (tMaxY <= tMaxZ) {
      j += stepY;
      tMaxY += tDeltaY;
    } else {
      k += stepZ;
      tMaxZ += tDeltaZ;
    }
  }
}

// E14/M5 — see render3d.hpp. A SIBLING of pickVoxelRay (D-E14-5's idiom): the same walk, with the
// entered-face axis carried alongside. pickVoxelRay above is deliberately left untouched so its
// shipped answer cannot move; render3d_test gates the two against each other element-for-element.
VoxelFacePick pickVoxelFace(const Vec3& origin, const Vec3& dir, const cryo::VoxelGridInfo& grid,
                            const std::vector<std::uint8_t>& solid, int maxLayers) {
  const int nx = grid.nx, ny = grid.ny, nz = grid.nz;
  const double dx = grid.dx;
  if (nx <= 0 || ny <= 0 || nz <= 0 || !(dx > 0)) return {};
  const Vec3 org{grid.origin[0], grid.origin[1], grid.origin[2]};
  const Vec3 lo{org[0], org[1], org[2]};
  const Vec3 hi{org[0] + nx * dx, org[1] + ny * dx, org[2] + nz * dx};

  // Slab test, verbatim from pickVoxelRay, but recording WHICH axis produced the final tEntry.
  // `> tEntry` reproduces std::max's value exactly while naming the axis; entryAxis stays -1 when
  // no slab entry beat the 0.0 floor — i.e. the origin is already inside the AABB.
  double tEntry = 0.0;
  double tExit = std::numeric_limits<double>::infinity();
  int entryAxis = -1;
  for (int a = 0; a < 3; ++a) {
    if (std::fabs(dir[a]) < 1e-30) {
      if (origin[a] < lo[a] || origin[a] > hi[a]) return {};  // parallel and outside the slab
    } else {
      double t1 = (lo[a] - origin[a]) / dir[a];
      double t2 = (hi[a] - origin[a]) / dir[a];
      if (t1 > t2) std::swap(t1, t2);
      if (t1 > tEntry) {
        tEntry = t1;
        entryAxis = a;
      }
      tExit = std::min(tExit, t2);
      if (tEntry > tExit) return {};  // misses the box
    }
  }

  const Vec3 p{origin[0] + dir[0] * tEntry, origin[1] + dir[1] * tEntry,
               origin[2] + dir[2] * tEntry};
  const auto cellOf = [&](double coord, double base, int n) {
    const int c = static_cast<int>(std::floor((coord - base) / dx));
    return std::clamp(c, 0, n - 1);
  };
  int i = cellOf(p[0], org[0], nx);
  int j = cellOf(p[1], org[1], ny);
  int k = cellOf(p[2], org[2], nz);

  const int stepX = dir[0] > 0 ? 1 : (dir[0] < 0 ? -1 : 0);
  const int stepY = dir[1] > 0 ? 1 : (dir[1] < 0 ? -1 : 0);
  const int stepZ = dir[2] > 0 ? 1 : (dir[2] < 0 ? -1 : 0);
  const double inf = std::numeric_limits<double>::infinity();
  const auto firstCrossing = [&](int idx, int step, double o, double d, double base) {
    if (step == 0) return inf;
    const int boundary = step > 0 ? idx + 1 : idx;  // next cell face along the step
    return (base + boundary * dx - o) / d;
  };
  double tMaxX = firstCrossing(i, stepX, origin[0], dir[0], org[0]);
  double tMaxY = firstCrossing(j, stepY, origin[1], dir[1], org[1]);
  double tMaxZ = firstCrossing(k, stepZ, origin[2], dir[2], org[2]);
  const double tDeltaX = stepX != 0 ? dx / std::fabs(dir[0]) : inf;
  const double tDeltaY = stepY != 0 ? dx / std::fabs(dir[1]) : inf;
  const double tDeltaZ = stepZ != 0 ? dx / std::fabs(dir[2]) : inf;

  // Face of the cell the walk STARTS in. Crossing the low face of axis `a` (dir[a] > 0) enters
  // through the face whose OUTWARD normal is -a ⇒ dir index 2a; the high face ⇒ 2a + 1. Same
  // formula for every DDA step below, with `step` in place of the sign of dir[a].
  const auto faceOf = [](int axis, int step) {
    return static_cast<std::int32_t>(2 * axis + (step > 0 ? 0 : 1));
  };
  std::int32_t curDir =
      entryAxis < 0 ? -1 : faceOf(entryAxis, dir[static_cast<std::size_t>(entryAxis)] > 0 ? 1 : -1);
  double curT = tEntry;

  const int layers = maxLayers < 0 ? nz : std::clamp(maxLayers, 1, nz);
  const std::size_t unx = static_cast<std::size_t>(nx);
  const std::size_t uny = static_cast<std::size_t>(ny);

  for (;;) {
    if (i < 0 || i >= nx || j < 0 || j >= ny || k < 0 || k >= nz) return {};
    if (k < layers) {  // cells at/above the cutoff are cut away — not pickable
      const std::size_t idx =
          static_cast<std::size_t>(i) +
          unx * (static_cast<std::size_t>(j) + uny * static_cast<std::size_t>(k));
      if (idx < solid.size() && solid[idx] != 0)
        return VoxelFacePick{static_cast<std::int32_t>(idx), curDir, curT};
    }
    if (tMaxX <= tMaxY && tMaxX <= tMaxZ) {
      curT = tMaxX;
      curDir = faceOf(0, stepX);
      i += stepX;
      tMaxX += tDeltaX;
    } else if (tMaxY <= tMaxZ) {
      curT = tMaxY;
      curDir = faceOf(1, stepY);
      j += stepY;
      tMaxY += tDeltaY;
    } else {
      curT = tMaxZ;
      curDir = faceOf(2, stepZ);
      k += stepZ;
      tMaxZ += tDeltaZ;
    }
  }
}

std::int32_t pickSurfaceVoxel(const OrbitCamera& cam, const cryo::VoxelGridInfo& grid,
                              const std::vector<std::uint8_t>& solid, int w, int h, double px,
                              double py, int maxLayers) {
  const CursorRay ray = cursorRay(cam, w, h, px, py);
  return pickVoxelRay(ray.origin, ray.dir, grid, solid, maxLayers);
}

std::vector<std::array<std::uint8_t, 4>> renderSurface3D(const cryo::PlateSimResult& r, int w,
                                                         int h, double azimuthDeg,
                                                         double elevationDeg, int maxLayers,
                                                         const std::vector<CadSurfaceRef>* cadOverlay,
                                                         const OrbitCamera* camera) {
  const std::array<std::uint8_t, 4> bg{28, 28, 34, 255};
  std::vector<std::array<std::uint8_t, 4>> img(static_cast<std::size_t>(std::max(0, w)) *
                                                   static_cast<std::size_t>(std::max(0, h)),
                                               bg);
  if(r.adaptive && w>0 && h>0 && !r.adaptive->cells.empty()) {
    // Physical adaptive rectangles, with a real depth buffer. This is display
    // geometry only; no uniform temperatures or voxel indices are invented.
    const auto& field=*r.adaptive;
    Vec3 lo=field.cells.front().min,hi=field.cells.front().max;
    double tlo=std::numeric_limits<double>::infinity(),thi=-tlo;
    for(const auto& c:field.cells)if(!c.excluded) {
      for(size_t d=0;d<3;++d){lo[d]=std::min(lo[d],c.min[d]);hi[d]=std::max(hi[d],c.max[d]);}
      if(std::isfinite(c.temperature)){tlo=std::min(tlo,c.temperature);thi=std::max(thi,c.temperature);}
    }
    const double span=thi>tlo?thi-tlo:1;
    std::vector<std::vector<float>> positions;positions.reserve(field.patches.size());
    std::vector<CadSurfaceRef> surfaces;surfaces.reserve(field.patches.size());
    for(const auto& patch:field.patches) {
      if(patch.b>=0 || patch.a>=field.cells.size() || field.cells[patch.a].excluded || patch.axis>=3)continue;
      std::array<size_t,2> tangent{};size_t count=0;
      for(size_t d=0;d<3;++d)if(d!=patch.axis)tangent[count++]=d;
      std::array<Vec3,4> corners{patch.min,patch.min,patch.max,patch.max};
      corners[1][tangent[0]]=patch.max[tangent[0]];
      corners[3][tangent[0]]=patch.min[tangent[0]];
      auto& vertices=positions.emplace_back();vertices.reserve(18);
      for(size_t c:{0U,1U,2U,0U,2U,3U})for(double value:corners[c])vertices.push_back(static_cast<float>(value));
      const auto color=cryo::plate::viz::tempColor((field.cells[patch.a].temperature-tlo)/span);
      CadSurfaceRef surface;surface.positions=&vertices;surface.tint=std::array<float,4>{
          static_cast<float>(color[0]),static_cast<float>(color[1]),static_cast<float>(color[2]),1};
      surfaces.push_back(surface);
    }
    const auto cam=camera?*camera:makeCadPreviewCamera(lo,hi,w,h,azimuthDeg,elevationDeg);
    std::vector<double> depth(img.size(),std::numeric_limits<double>::infinity());
    rasterizeCadSurfaces(img,w,h,cam,surfaces,nullptr,0,&depth);
    if(cadOverlay)rasterizeCadSurfaces(img,w,h,cam,*cadOverlay,&depth,0);
    return img;
  }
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
  const OrbitCamera cam = camera ? *camera : makeOrbitCamera(center, maxExt, w, h, azimuthDeg, elevationDeg);
  const Mat4 view = cam.view;
  const Mat4 vp = cam.vp;
  const double focalPx = cam.focalPx;
  const Vec3 light = cam.light;

  struct Splat {
    double depth;  // view-space z (negative in front); sort ascending = far → near
    int cx, cy, half;
    std::array<std::uint8_t, 4> color;
  };
  std::vector<Splat> splats;
  splats.reserve(sv.indices.size());

  for (const std::int32_t idx : sv.indices) {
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
    if (depth >= -std::min(1e-6, cam.nearClip * 0.1)) continue;

    const auto clip = mulVec(vp, wc, 1.0);
    if (clip[3] <= 0) continue;
    const double ndcx = clip[0] / clip[3];
    const double ndcy = clip[1] / clip[3];
    const int cx = static_cast<int>((ndcx * 0.5 + 0.5) * w);
    const int cy = static_cast<int>((1.0 - (ndcy * 0.5 + 0.5)) * h);
    int half = static_cast<int>(cam.orthographic ? 0.5 * dx * cam.pixelsPerWorld + 0.5
                                                : 0.5 * dx * focalPx / (-depth) + 0.5);
    if (half < 1) half = 1;

    const double shade = 0.32 + 0.68 * std::max(0.0, dot(n, light));
    const double tN = (static_cast<double>(r.T.size() > static_cast<std::size_t>(idx) ? r.T[static_cast<std::size_t>(idx)] : std::nanf("")) - lo) / span;
    const cryo::plate::viz::Color3 c = cryo::plate::viz::tempColor(tN);
    const std::array<std::uint8_t, 4> col{
        static_cast<std::uint8_t>(std::lround(std::clamp(c[0] * shade, 0.0, 1.0) * 255)),
        static_cast<std::uint8_t>(std::lround(std::clamp(c[1] * shade, 0.0, 1.0) * 255)),
        static_cast<std::uint8_t>(std::lround(std::clamp(c[2] * shade, 0.0, 1.0) * 255)), 255};
    splats.push_back({depth, cx, cy, half, col});
  }

  // Painter's algorithm: far (most negative depth) first, so nearer voxels overwrite.
  std::stable_sort(splats.begin(), splats.end(),
                   [](const Splat& a, const Splat& b) { return a.depth < b.depth; });

  // Per-pixel nearest opaque distance (-view.z, > 0), for the optional CAD overlay depth test.
  // Only allocated when an overlay is requested — --dump-3d keeps its exact prior work.
  std::vector<double> zbuf;
  const bool wantDepth = cadOverlay != nullptr && !cadOverlay->empty();
  if (wantDepth)
    zbuf.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h),
                std::numeric_limits<double>::infinity());

  for (const Splat& s : splats) {
    for (int py = s.cy - s.half; py <= s.cy + s.half; ++py) {
      if (py < 0 || py >= h) continue;
      for (int px = s.cx - s.half; px <= s.cx + s.half; ++px) {
        if (px < 0 || px >= w) continue;
        const std::size_t idx =
            static_cast<std::size_t>(py) * static_cast<std::size_t>(w) + static_cast<std::size_t>(px);
        img[idx] = s.color;
        if (wantDepth) zbuf[idx] = -s.depth;  // near overwrites far ⇒ final = nearest distance
      }
    }
  }

  if (wantDepth) rasterizeCadSurfaces(img, w, h, cam, *cadOverlay, &zbuf, dx);
  return img;
}

// E14/M5: hoisted verbatim out of renderCadPreview3D so the pre-solve PICK and the pre-solve
// RASTER cannot drift apart — a hover readout built from a second copy of this framing would
// name a face the user is not pointing at. Same expressions, same order.
OrbitCamera makeCadPreviewCamera(const Vec3& boundsMin, const Vec3& boundsMax, int w, int h,
                                 double azimuthDeg, double elevationDeg) {
  const Vec3 center{0.5 * (boundsMin[0] + boundsMax[0]), 0.5 * (boundsMin[1] + boundsMax[1]),
                    0.5 * (boundsMin[2] + boundsMax[2])};
  const double maxExt = std::max({boundsMax[0] - boundsMin[0], boundsMax[1] - boundsMin[1],
                                  boundsMax[2] - boundsMin[2], 1e-4});
  return makeOrbitCamera(center, maxExt, w, h, azimuthDeg, elevationDeg);
}

std::vector<std::array<std::uint8_t, 4>> renderCadPreview3D(
    const std::vector<CadSurfaceRef>& surfaces, const Vec3& boundsMin, const Vec3& boundsMax,
    int w, int h, double azimuthDeg, double elevationDeg, const OrbitCamera* camera) {
  const std::array<std::uint8_t, 4> bg{28, 28, 34, 255};
  std::vector<std::array<std::uint8_t, 4>> img(static_cast<std::size_t>(std::max(0, w)) *
                                                   static_cast<std::size_t>(std::max(0, h)),
                                               bg);
  if (w <= 0 || h <= 0 || surfaces.empty()) return img;
  const OrbitCamera cam = camera ? *camera :
      makeCadPreviewCamera(boundsMin, boundsMax, w, h, azimuthDeg, elevationDeg);
  rasterizeCadSurfaces(img, w, h, cam, surfaces, nullptr, 0.0);
  return img;
}

}  // namespace cryostudio
