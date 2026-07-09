// ============================================================================================
// workshop/pick.cpp — CPU picking (U1a). The web picks through R3F pointer events over
// three-mesh-bvh raycasts; the native port does EXPLICIT CPU ray tests against geometry
// proxies (contract decision, pick.hpp) — no BVH at bench entity counts.
//
// rayFromCamera transliterates three.js@0.185.1 Raycaster.setFromCamera for a perspective
// camera (core/Raycaster.js:119-126, verified against the pinned node_modules source):
//   origin    = camera position (setFromMatrixPosition(matrixWorld));
//   direction = Vector3(ndcX, ndcY, 0.5).unproject(camera).sub(origin).normalize(),
// with unproject(camera) = applyMatrix4(projectionMatrixInverse).applyMatrix4(matrixWorld)
// (math/Vector3.js:512-515). The camera matrices come from vec_math cameraWorldMatrix /
// perspectiveProjection — the same kernel the dump path uses. NOTE three's matrixWorld goes
// through a quaternion round-trip (Object3D.lookAt → quaternion → compose) that the direct
// lookAt-basis matrix here skips; the results agree to ~1 ulp (pick_test gates against node
// three references at 1e-12).
//
// Geometry proxies (pinned in pick.hpp):
//   - parts: exact OBB in the part-local frame — x/z from partFootprint (centered on the
//     transform origin), per-kind {yMin, yMax} computed ONCE from the partPrimitives
//     tessellated bounds (compressor foot sits at y = 0, condenser core is centered, …).
//     Slab test transliterates three Ray.intersectBox (nearest non-negative t).
//   - tubes: capsule sweep (radius od/2) over the resolved centerline sampled with the SAME
//     sampleCount rule as routeSync: min(120, max(16, floor(len/0.03 + 0.5))).
//   - waypoint handles: spheres radius od*1.6, SELECTED tube only (idle tubes expose no
//     handles, web parity); sphere test mirrors three Ray.intersectSphere.
//   - port nubs: spheres radius 0.012 at anchorWorldPose positions.
// Nearest-t wins ACROSS ALL TARGETS; exact ties break by priority Waypoint > PortNub > Tube
// > Part (pick.hpp).
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (R1 stuckReports precedent — every consumer TU needs this pre-include).
#include <cstdint>

#include "cryo/app/workshop/pick.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "cryo/app/workshop/primitives.hpp"

namespace cryo::app::workshop {

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();

/// Port nub sphere radius, m (TubesLayer.tsx PortNubs sphereGeometry args [0.012, 14, 10]).
constexpr double kPortNubRadius = 0.012;

/// routeSync.ts sampleCount(len) = min(120, max(16, round(len / 0.03))) with JS Math.round
/// pinned as floor(len/0.03 + 0.5) (routeSync.hpp — half away from zero unreachable, len ≥ 0).
int sampleCount(double developedLength) {
  const double raw = std::floor(developedLength / 0.03 + 0.5);
  return static_cast<int>(std::fmin(120.0, std::fmax(16.0, raw)));
}

/// Rotate a vector about +Y (portPose.ts rotateY: x' = x·c + z·s, z' = −x·s + z·c).
Vec3 rotateY(const Vec3& v, double rotationY) {
  const double c = std::cos(rotationY);
  const double s = std::sin(rotationY);
  return Vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

// ---- part OBB proxy --------------------------------------------------------------------------

/// three.js Quaternion.setFromEuler order 'XYZ' (Quaternion.js) — the primitive tables carry
/// JSX rotation=[x, y, z] Euler XYZ placements (coil/ring/bulb rotations). Local because
/// vec_math ([F]) only ships the workshop's YXZ order.
Quat quatFromEulerXYZ(double ex, double ey, double ez) {
  const double c1 = std::cos(ex / 2), c2 = std::cos(ey / 2), c3 = std::cos(ez / 2);
  const double s1 = std::sin(ex / 2), s2 = std::sin(ey / 2), s3 = std::sin(ez / 2);
  Quat q;
  q.x = s1 * c2 * c3 + c1 * s2 * s3;
  q.y = c1 * s2 * c3 - s1 * c2 * s3;
  q.z = c1 * c2 * s3 + s1 * s2 * c3;
  q.w = c1 * c2 * c3 - s1 * s2 * s3;
  return q;
}

struct YExtent {
  double yMin{0};
  double yMax{0};
};

/// Per-kind vertical extent from the tessellated primitive bounds (computed once — pick.hpp).
const YExtent& partYExtent(PartKind kind) {
  static const std::array<YExtent, PART_KINDS.size()> kTable = [] {
    std::array<YExtent, PART_KINDS.size()> table{};
    for (std::size_t k = 0; k < PART_KINDS.size(); k++) {
      double yMin = kInfinity;
      double yMax = -kInfinity;
      for (const PrimitiveSpec& spec : partPrimitives(PART_KINDS[k])) {
        Mat4 local;
        local.compose(spec.position,
                      quatFromEulerXYZ(spec.rotationXYZ.x, spec.rotationXYZ.y,
                                       spec.rotationXYZ.z),
                      Vec3(1, 1, 1));
        const MeshBuffers mesh = tessellate(spec);
        const auto& e = local.elements;
        for (std::size_t i = 0; i + 2 < mesh.positions.size(); i += 3) {
          const double x = mesh.positions[i];
          const double y = mesh.positions[i + 1];
          const double z = mesh.positions[i + 2];
          const double wy = e[1] * x + e[5] * y + e[9] * z + e[13];
          if (wy < yMin) yMin = wy;
          if (wy > yMax) yMax = wy;
        }
      }
      table[k] = {yMin, yMax};
    }
    return table;
  }();
  return kTable[static_cast<std::size_t>(kind)];
}

/// three.js Ray.intersectBox slab test (math/Ray.js), returning the nearest non-negative t
/// (tmin >= 0 ? tmin : tmax) or nullopt on miss. Origin/direction already in box-local space.
std::optional<double> rayBox(const Vec3& origin, const Vec3& dir, const Vec3& boxMin,
                             const Vec3& boxMax) {
  double tmin, tmax, tymin, tymax, tzmin, tzmax;
  const double invdirx = 1 / dir.x, invdiry = 1 / dir.y, invdirz = 1 / dir.z;
  if (invdirx >= 0) {
    tmin = (boxMin.x - origin.x) * invdirx;
    tmax = (boxMax.x - origin.x) * invdirx;
  } else {
    tmin = (boxMax.x - origin.x) * invdirx;
    tmax = (boxMin.x - origin.x) * invdirx;
  }
  if (invdiry >= 0) {
    tymin = (boxMin.y - origin.y) * invdiry;
    tymax = (boxMax.y - origin.y) * invdiry;
  } else {
    tymin = (boxMax.y - origin.y) * invdiry;
    tymax = (boxMin.y - origin.y) * invdiry;
  }
  if (tmin > tymax || tymin > tmax) return std::nullopt;
  if (tymin > tmin || std::isnan(tmin)) tmin = tymin;
  if (tymax < tmax || std::isnan(tmax)) tmax = tymax;
  if (invdirz >= 0) {
    tzmin = (boxMin.z - origin.z) * invdirz;
    tzmax = (boxMax.z - origin.z) * invdirz;
  } else {
    tzmin = (boxMax.z - origin.z) * invdirz;
    tzmax = (boxMin.z - origin.z) * invdirz;
  }
  if (tmin > tzmax || tzmin > tmax) return std::nullopt;
  if (tzmin > tmin || std::isnan(tmin)) tmin = tzmin;
  if (tzmax < tmax || std::isnan(tmax)) tmax = tzmax;
  if (tmax < 0) return std::nullopt;
  return tmin >= 0 ? tmin : tmax;
}

/// Part OBB hit: transform the ray into the part-local frame (inverse Y rotation about the
/// transform origin) and slab-test the footprint × y-extent box.
std::optional<double> rayPartOBB(const Ray& ray, PartKind kind, const PartTransform& t) {
  const Vec3 worldRel(ray.origin.x - t.position[0], ray.origin.y - t.position[1],
                      ray.origin.z - t.position[2]);
  const Vec3 localOrigin = rotateY(worldRel, -t.rotationY);
  const Vec3 localDir = rotateY(ray.direction, -t.rotationY);
  const PartFootprint& fp = partFootprint(kind);
  const YExtent& ye = partYExtent(kind);
  return rayBox(localOrigin, localDir, Vec3(-fp.width / 2, ye.yMin, -fp.depth / 2),
                Vec3(fp.width / 2, ye.yMax, fp.depth / 2));
}

// ---- sphere / capsule proxies ------------------------------------------------------------------

/// three.js Ray.intersectSphere (math/Ray.js): nearest non-negative t, nullopt on miss.
std::optional<double> raySphere(const Ray& ray, const Vec3& center, double radius) {
  const Vec3 v = center.clone().sub(ray.origin);
  const double tca = v.dot(ray.direction);
  const double d2 = v.dot(v) - tca * tca;
  const double radius2 = radius * radius;
  if (d2 > radius2) return std::nullopt;
  const double thc = std::sqrt(radius2 - d2);
  const double t0 = tca - thc;
  const double t1 = tca + thc;
  if (t1 < 0) return std::nullopt;
  if (t0 < 0) return t1;
  return t0;
}

/// Ray vs capsule [a, b] radius r: analytic infinite-cylinder quadratic restricted to the
/// axial span, plus the two sphere caps; nearest non-negative t. (Native proxy — the web
/// raycasts the actual swept TubeGeometry; a capsule over the same centerline samples is the
/// pinned stand-in.)
std::optional<double> rayCapsule(const Ray& ray, const Vec3& a, const Vec3& b, double r) {
  double best = kInfinity;
  const Vec3 d = b.clone().sub(a);
  const double dd = d.dot(d);
  if (dd > 0) {
    const Vec3 m = ray.origin.clone().sub(a);
    const double md = m.dot(d);
    const double nd = ray.direction.dot(d);
    // Components perpendicular to the axis: solve |mp + t·np|² = r².
    const Vec3 mp = m.clone().addScaledVector(d, -(md / dd));
    const Vec3 np = ray.direction.clone().addScaledVector(d, -(nd / dd));
    const double qa = np.dot(np);
    const double qb = 2 * mp.dot(np);
    const double qc = mp.dot(mp) - r * r;
    if (qa > 0) {
      const double disc = qb * qb - 4 * qa * qc;
      if (disc >= 0) {
        const double sq = std::sqrt(disc);
        for (const double t : {(-qb - sq) / (2 * qa), (-qb + sq) / (2 * qa)}) {
          if (t >= 0) {
            const double s = md + t * nd;  // axis parameter × dd
            if (s >= 0 && s <= dd && t < best) best = t;
          }
        }
      }
    }
  }
  if (const auto t = raySphere(ray, a, r); t.has_value() && *t < best) best = *t;
  if (const auto t = raySphere(ray, b, r); t.has_value() && *t < best) best = *t;
  if (best == kInfinity) return std::nullopt;
  return best;
}

/// Tie-break rank: Waypoint > PortNub > Tube > Part (pick.hpp).
int priorityOf(PickResult::Kind kind) {
  switch (kind) {
    case PickResult::Kind::Waypoint: return 3;
    case PickResult::Kind::PortNub: return 2;
    case PickResult::Kind::Tube: return 1;
    case PickResult::Kind::Part: return 0;
  }
  return 0;
}

}  // namespace

Ray rayFromCamera(const WorkshopCamera& cam, double aspect, double ndcX, double ndcY) {
  const Mat4 world = cameraWorldMatrix(cam.position, cam.target);
  Mat4 projInv = perspectiveProjection(kCameraFovDeg, aspect, kCameraNear, kCameraFar);
  projInv.invert();
  // Raycaster.js:123-124 — direction through the NDC point at z = 0.5, unprojected.
  Vec3 p(ndcX, ndcY, 0.5);
  p = applyMatrix4(p, projInv);
  p = applyMatrix4(p, world);
  Ray ray;
  ray.origin = cam.position;
  ray.direction = p.sub(ray.origin).normalize();
  return ray;
}

std::optional<PickResult> pickScene(const PickInputs& in, const Ray& ray) {
  if (in.nodes == nullptr || in.edges == nullptr || in.workshop == nullptr) return std::nullopt;

  std::optional<PickResult> best;
  const auto consider = [&](PickResult candidate) {
    if (!best.has_value() || candidate.t < best->t ||
        (candidate.t == best->t && priorityOf(candidate.kind) > priorityOf(best->kind))) {
      best = std::move(candidate);
    }
  };
  const auto pointAt = [&](double t) {
    return ray.origin.clone().addScaledVector(ray.direction, t);
  };

  // Parts (nodes order; un-seeded transforms are not on the bench — PartsLayer renders null).
  for (const PartNode& node : *in.nodes) {
    const PartTransform* t = in.workshop->transforms.find(node.id);
    if (t == nullptr) continue;
    if (const auto hit = rayPartOBB(ray, kindOf(node.data), *t); hit.has_value()) {
      PickResult r;
      r.kind = PickResult::Kind::Part;
      r.id = node.id;
      r.t = *hit;
      r.point = pointAt(*hit);
      consider(std::move(r));
    }
  }

  // Tubes (edges order; skip when no stored route or unresolvable — TubeEdge renders null)
  // + the SELECTED tube's waypoint handle spheres.
  const std::optional<WorkshopSelection>& sel = in.workshop->selected;
  for (const PartEdge& edge : *in.edges) {
    const TubeRoute* route = in.workshop->routes.find(edge.id);
    if (route == nullptr) continue;
    const auto resolved = tubes::resolveRoute(edge, *route, *in.nodes, in.workshop->transforms);
    if (!resolved.has_value()) continue;
    const double od = resolved->gauge.od;
    const std::vector<Vec3> samples =
        resolved->geometry.curve.getPointsPath(sampleCount(resolved->geometry.developedLength));
    for (std::size_t i = 0; i + 1 < samples.size(); i++) {
      if (const auto hit = rayCapsule(ray, samples[i], samples[i + 1], od / 2);
          hit.has_value()) {
        PickResult r;
        r.kind = PickResult::Kind::Tube;
        r.id = edge.id;
        r.t = *hit;
        r.point = pointAt(*hit);
        consider(std::move(r));
      }
    }
    // Waypoint handles exist for the selected tube only (TubesLayer renders them only when
    // `selected?.id === edge.id && selected.kind !== 'part'`).
    const bool tubeSelected = sel.has_value() && sel->id == edge.id &&
                              sel->kind != WorkshopSelection::Kind::Part;
    if (tubeSelected) {
      for (std::size_t i = 0; i < route->waypoints.size(); i++) {
        const auto& w = route->waypoints[i];
        if (const auto hit = raySphere(ray, Vec3(w[0], w[1], w[2]), od * 1.6);
            hit.has_value()) {
          PickResult r;
          r.kind = PickResult::Kind::Waypoint;
          r.id = edge.id;
          r.waypointIndex = static_cast<int>(i);
          r.t = *hit;
          r.point = pointAt(*hit);
          consider(std::move(r));
        }
      }
    }
  }

  // Port nubs (nodes order × portAnchors order — PortNubs map order).
  for (const PartNode& node : *in.nodes) {
    const PartTransform* t = in.workshop->transforms.find(node.id);
    if (t == nullptr) continue;
    for (const PortAnchor& anchor : portAnchors(kindOf(node.data))) {
      const tubes::PortPose pose = tubes::anchorWorldPose(anchor, *t);
      if (const auto hit = raySphere(ray, pose.position, kPortNubRadius); hit.has_value()) {
        PickResult r;
        r.kind = PickResult::Kind::PortNub;
        r.id = node.id;
        r.portId = anchor.id;
        r.t = *hit;
        r.point = pointAt(*hit);
        consider(std::move(r));
      }
    }
  }

  return best;
}

}  // namespace cryo::app::workshop
