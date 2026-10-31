// ============================================================================================
// pick3d_model.cpp — see pick3d_model.hpp. Pure; ImGui-free; determinism-guarded.
// ============================================================================================
#include "ui/platelab/pick3d_model.hpp"

#include <cmath>

#include "cryo/app/units.hpp"  // fmtMm — the same formatter the shipped hover tooltips use

namespace cryostudio::ui {

namespace {

using Vec3 = std::array<double, 3>;

Vec3 sub3(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot3(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross3(const Vec3& a, const Vec3& b) {
  return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

/// Parallel-rejection floor for Möller–Trumbore. Relative to nothing — the meshes here are in
/// METRES and a plate is ~0.06 m, so 1e-18 m² is far below any real facet while still rejecting
/// the exactly-edge-on case that would otherwise divide by a denormal and fabricate a face.
constexpr double kDetEps = 1e-18;
/// Hits at or behind the ray origin are not hits (the camera is never inside a facet).
constexpr double kMinT = 1e-12;
/// A facet counts as axis-aligned when its two off-axis normal components vanish relative to the
/// dominant one. Box meshes give EXACT zeros here (the cross product of two edges sharing a
/// constant coordinate cancels bit-exactly), so this only tolerates f32 storage noise on meshes
/// that were built axis-aligned and rounded.
constexpr double kAxisRel = 1e-9;

/// U+00B7 MIDDLE DOT, as explicit UTF-8 bytes (the non-ASCII UI-byte rule).
constexpr const char* kSep = " \xC2\xB7 ";

}  // namespace

CadRayHit pickCadSurfaces(const std::vector<CadSurfaceRef>& surfaces, const Vec3& origin,
                          const Vec3& dir, bool includeGhost) {
  CadRayHit best;
  double bestT = 0.0;
  for (std::size_t s = 0; s < surfaces.size(); ++s) {
    const CadSurfaceRef& surface = surfaces[s];
    if (surface.positions == nullptr) continue;
    if (surface.ghost && !includeGhost) continue;
    const std::vector<float>& p = *surface.positions;
    const std::size_t triCount = p.size() / 9;
    for (std::size_t tri = 0; tri < triCount; ++tri) {
      const std::size_t b = tri * 9;
      const Vec3 v0{p[b + 0], p[b + 1], p[b + 2]};
      const Vec3 v1{p[b + 3], p[b + 4], p[b + 5]};
      const Vec3 v2{p[b + 6], p[b + 7], p[b + 8]};
      const Vec3 e1 = sub3(v1, v0);
      const Vec3 e2 = sub3(v2, v0);
      const Vec3 pv = cross3(dir, e2);
      const double det = dot3(e1, pv);
      if (std::fabs(det) < kDetEps) continue;  // parallel / degenerate — never a face
      const double invDet = 1.0 / det;
      const Vec3 tv = sub3(origin, v0);
      const double u = dot3(tv, pv) * invDet;
      if (u < 0.0 || u > 1.0) continue;
      const Vec3 qv = cross3(tv, e1);
      const double vb = dot3(dir, qv) * invDet;
      if (vb < 0.0 || u + vb > 1.0) continue;
      const double t = dot3(e2, qv) * invDet;
      if (t < kMinT) continue;
      // STRICT `<`: an exact tie keeps the lower (surface, triangle), so the walk order IS the
      // tie-break and a rerun is bit-stable.
      if (best.hit && !(t < bestT)) continue;
      // Geometric normal, oriented AGAINST the ray: the face the ray ENTERS through.
      Vec3 n = cross3(e1, e2);
      if (dot3(n, dir) > 0.0) n = {-n[0], -n[1], -n[2]};
      const double nlen = std::sqrt(dot3(n, n));
      best.hit = true;
      best.surface = s;
      best.triangle = tri;
      best.t = t;
      bestT = t;
      best.point = {origin[0] + dir[0] * t, origin[1] + dir[1] * t, origin[2] + dir[2] * t};
      best.normal = nlen > 0 ? Vec3{n[0] / nlen, n[1] / nlen, n[2] / nlen} : Vec3{0, 0, 0};
      // Dominant axis, with the two others required to vanish: a tilted facet gets dir = -1
      // rather than being rounded to the nearest lie.
      int axis = 0;
      for (int a = 1; a < 3; ++a)
        if (std::fabs(n[a]) > std::fabs(n[axis])) axis = a;
      const double dom = std::fabs(n[axis]);
      bool aligned = dom > 0.0;
      for (int a = 0; a < 3; ++a)
        if (a != axis && std::fabs(n[a]) > kAxisRel * dom) aligned = false;
      best.dir = aligned ? static_cast<std::int32_t>(2 * axis + (n[axis] > 0 ? 1 : 0)) : -1;
    }
  }
  return best;
}

std::array<int, 2> loadFaceInPlaneAxes(std::int32_t dir) {
  const int axis = (dir >= 0 && dir < 6) ? static_cast<int>(dir) / 2 : 2;
  // D-E14-7: the two REMAINING world axes, ascending.
  if (axis == 0) return {1, 2};
  if (axis == 1) return {0, 2};
  return {0, 1};
}

char worldAxisChar(int axis) { return axis == 1 ? 'y' : axis == 2 ? 'z' : 'x'; }

Pick3dOwner cadPickOwner(const CadPlan& plan, std::size_t surfaceIndex,
                         const std::vector<cryo::SourceBodySpec>& sourceBodies) {
  if(plan.ihsSurface==surfaceIndex)return {PickOwnerKind::Plate,-1,"IHS slab"};
  Pick3dOwner owner;
  if (surfaceIndex >= plan.surfaces.size()) return owner;
  const CadSurfaceRef& surface = plan.surfaces[surfaceIndex];
  if (surfaceIndex >= plan.sourceBodyFirst) {
    owner.kind = PickOwnerKind::SourceBody;
    owner.index = surface.bodyIndex.value_or(static_cast<int>(surfaceIndex - plan.sourceBodyFirst));
    if (owner.index >= 0 && static_cast<std::size_t>(owner.index) < sourceBodies.size())
      owner.id = sourceBodies[static_cast<std::size_t>(owner.index)].id;
    return owner;
  }
  if (surface.bodyIndex.has_value()) {
    owner.kind = PickOwnerKind::ImportedComponent;
    owner.index = *surface.bodyIndex;
    return owner;
  }
  // The merged solve shell is unattributed — it IS the plate.
  owner.kind = PickOwnerKind::Plate;
  return owner;
}

namespace {

std::string ownerLabel(const Pick3dOwner& owner) {
  switch (owner.kind) {
    case PickOwnerKind::Plate:
      return owner.id.empty()?"plate":owner.id;
    case PickOwnerKind::ImportedComponent:
      return "component " + std::to_string(owner.index);
    case PickOwnerKind::SourceBody:
      return owner.id.empty() ? "body #" + std::to_string(owner.index) : "body " + owner.id;
    case PickOwnerKind::None:
      break;
  }
  return "nothing";
}

/// Fill the (face, u, v, text) half of a readout from a world-space point on face `dir`.
void fillPlacement(Pick3dReadout& out, std::int32_t dir, const Vec3& point, const Vec3& datum) {
  out.ownerText = ownerLabel(out.owner);
  if (dir < 0 || dir > 5) {
    // A tilted facet (or a no-entry-face DDA pick): there is no face to author against, so the
    // readout says exactly that instead of naming a face it had to round to.
    out.valid = false;
    out.faceText = "no face";
    out.text = out.ownerText + kSep + "no axis-aligned face under the cursor";
    return;
  }
  out.dir = dir;
  out.faceText = cryo::toString(static_cast<cryo::LoadFaceDir>(dir));
  const std::array<int, 2> ax = loadFaceInPlaneAxes(dir);
  out.uAxis = worldAxisChar(ax[0]);
  out.vAxis = worldAxisChar(ax[1]);
  const double uM = point[static_cast<std::size_t>(ax[0])] - datum[static_cast<std::size_t>(ax[0])];
  const double vM = point[static_cast<std::size_t>(ax[1])] - datum[static_cast<std::size_t>(ax[1])];
  out.u = uM * 1e3;
  out.v = vM * 1e3;
  out.valid = true;
  out.text = out.ownerText + kSep + out.faceText + kSep + std::string(1, out.uAxis) + " " +
             cryo::app::fmtMm(uM, 1) + ", " + std::string(1, out.vAxis) + " " +
             cryo::app::fmtMm(vM, 1);
}

}  // namespace

const char* pick3dDisabledReason(int cutoff3d) {
  if (cutoff3d < 0) return nullptr;
  // Pinned string (M5 acceptance (v)) — the z-cutoff pick can name a cell the renderer never
  // painted (render3d.hpp), which is tolerable for a tooltip and not for authoring coordinates.
  return "Face pick is off while the z-cutoff is active \xE2\x80\x94 under a cutoff the pick can "
         "name a voxel the view never painted.";
}

int placementPickCutoff(bool cadPreview, int cutoff3d) { return cadPreview ? -1 : cutoff3d; }

Pick3dReadout cadPickReadout(const CadPlan& plan, const CadRayHit& hit,
                             const std::vector<cryo::SourceBodySpec>& sourceBodies,
                             const Vec3& datum) {
  Pick3dReadout out;
  if (!hit.hit) {
    out.text = "";
    return out;
  }
  out.owner = cadPickOwner(plan, hit.surface, sourceBodies);
  fillPlacement(out, hit.dir, hit.point, datum);
  return out;
}

Pick3dReadout voxelPickReadout(const cryo::VoxelGridInfo& grid, const VoxelFacePick& pick,
                               const Vec3& datum, int cutoff3d) {
  Pick3dReadout out;
  if (const char* why = pick3dDisabledReason(cutoff3d)) {
    out.disabledReason = why;
    out.text = why;
    return out;
  }
  if (pick.cell < 0 || grid.nx <= 0 || grid.ny <= 0) return out;
  out.owner.kind = PickOwnerKind::Plate;
  // The face's OUTER surface, not the cell centre: the point a load rect would be authored at.
  const int i = pick.cell % grid.nx;
  const int j = (pick.cell / grid.nx) % grid.ny;
  const int k = pick.cell / (grid.nx * grid.ny);
  Vec3 point{grid.origin[0] + (i + 0.5) * grid.dx, grid.origin[1] + (j + 0.5) * grid.dx,
             grid.origin[2] + (k + 0.5) * grid.dx};
  if (pick.dir >= 0 && pick.dir < 6) {
    const int axis = pick.dir / 2;
    const double half = (pick.dir % 2 == 0) ? -0.5 * grid.dx : 0.5 * grid.dx;
    point[static_cast<std::size_t>(axis)] += half;
  }
  fillPlacement(out, pick.dir, point, datum);
  return out;
}

Pick3dReadout cadPickReadoutFromRay(const CadPlan& plan,
                                    const std::vector<cryo::SourceBodySpec>& sourceBodies,
                                    const Vec3& datum, const Vec3& origin, const Vec3& dir,
                                    int cutoff3d) {
  Pick3dReadout out;
  if (const char* why = pick3dDisabledReason(cutoff3d)) {
    out.disabledReason = why;
    out.text = why;
    return out;
  }
  return cadPickReadout(plan, pickCadSurfaces(plan.surfaces, origin, dir), sourceBodies, datum);
}

}  // namespace cryostudio::ui
