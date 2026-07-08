// ============================================================================================
// tubes/collision.cpp — 1:1 transliteration of src/ui/workshop/tubes/collision.ts (325 lines).
// See cryo/app/tubes/collision.hpp for the pinned constants/semantics this mirrors. Statement
// order, fold order and tie-break logic preserved verbatim; no re-bracketing.
// ============================================================================================
#include "cryo/app/tubes/collision.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

#include "cryo/app/workshop/parts.hpp"

namespace cryo::app::tubes {

namespace {

// Corners are pushed this far outside the inflated box so detour legs don't graze it.
constexpr double kCornerEps = 1e-3;
constexpr double kTEps = 1e-9;
// Detour recursion bound (obstacles resolved per traverse).
constexpr int kMaxDetourDepth = 6;

// ----------------------------------------------------------------------------------------------
// Slab intersection tests (TU-local, like the web module privates)
// ----------------------------------------------------------------------------------------------

struct Rect {
  double minX;
  double minZ;
  double maxX;
  double maxZ;
};

/// Entry parameter t of the OPEN segment a->b through the rect's interior, or nullopt. Boundary
/// grazes (zero-thickness overlap) are not hits.
std::optional<double> hitRect(const PtXZ& a, const PtXZ& b, const Rect& r) {
  double t0 = 0;
  double t1 = 1;
  const std::array<std::array<double, 4>, 2> axes = {{
      {a.x, b.x - a.x, r.minX, r.maxX},
      {a.z, b.z - a.z, r.minZ, r.maxZ},
  }};
  for (const auto& axis : axes) {
    const double o = axis[0], d = axis[1], lo = axis[2], hi = axis[3];
    if (std::abs(d) < 1e-12) {
      if (o <= lo || o >= hi) return std::nullopt;
      continue;
    }
    const double tA = (lo - o) / d;
    const double tB = (hi - o) / d;
    t0 = std::max(t0, std::min(tA, tB));
    t1 = std::min(t1, std::max(tA, tB));
  }
  return t1 - t0 > kTEps && t1 > kTEps && t0 < 1 - kTEps ? std::optional<double>(std::max(t0, 0.0))
                                                          : std::nullopt;
}

double pathLength(const std::vector<PtXZ>& pts) {
  double len = 0;
  for (std::size_t i = 1; i < pts.size(); ++i) {
    len += std::hypot(pts[i].x - pts[i - 1].x, pts[i].z - pts[i - 1].z);
  }
  return len;
}

std::optional<std::vector<PtXZ>> detour(const PtXZ& a, const PtXZ& b,
                                        const std::vector<Rect>& rects, int depth) {
  struct Hit {
    double t;
    Rect rect;
  };
  std::optional<Hit> first;
  for (const auto& rect : rects) {
    const std::optional<double> t = hitRect(a, b, rect);
    if (t.has_value() && (!first.has_value() || *t < first->t)) first = Hit{*t, rect};
  }
  if (!first.has_value()) return std::vector<PtXZ>{};
  if (depth <= 0) return std::nullopt;

  const Rect g{first->rect.minX - kCornerEps, first->rect.minZ - kCornerEps,
              first->rect.maxX + kCornerEps, first->rect.maxZ + kCornerEps};
  const std::vector<PtXZ> corners = {
      {g.minX, g.minZ},
      {g.minX, g.maxZ},
      {g.maxX, g.minZ},
      {g.maxX, g.maxZ},
  };
  const double dx = b.x - a.x;
  const double dz = b.z - a.z;
  auto sideOf = [&](const PtXZ& c) { return dx * (c.z - a.z) - dz * (c.x - a.x); };
  auto along = [&](const PtXZ& c) { return (c.x - a.x) * dx + (c.z - a.z) * dz; };

  std::vector<PtXZ> sideA;
  std::vector<PtXZ> sideB;
  for (const auto& c : corners) {
    if (sideOf(c) > 0) sideA.push_back(c);
    else sideB.push_back(c);
  }
  auto byAlong = [&](const PtXZ& p, const PtXZ& q) { return along(p) < along(q); };
  std::stable_sort(sideA.begin(), sideA.end(), byAlong);
  std::stable_sort(sideB.begin(), sideB.end(), byAlong);
  const std::array<std::vector<PtXZ>, 2> sides = {sideA, sideB};

  struct Best {
    double len;
    std::vector<PtXZ> interior;
  };
  std::optional<Best> best;
  for (const auto& side : sides) {
    if (side.empty()) continue;
    std::vector<PtXZ> pts;
    pts.push_back(a);
    for (const auto& c : side) pts.push_back(c);
    pts.push_back(b);
    std::vector<PtXZ> interior;
    bool ok = true;
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
      const std::optional<std::vector<PtXZ>> sub = detour(pts[i], pts[i + 1], rects, depth - 1);
      if (!sub.has_value()) {
        ok = false;
        break;
      }
      if (i > 0) interior.push_back(pts[i]);
      for (const auto& c : *sub) interior.push_back(c);
    }
    if (!ok) continue;
    std::vector<PtXZ> full;
    full.push_back(a);
    for (const auto& c : interior) full.push_back(c);
    full.push_back(b);
    const double len = pathLength(full);
    if (!best.has_value() || len < best->len) best = Best{len, interior};
  }
  return best.has_value() ? std::optional<std::vector<PtXZ>>(best->interior) : std::nullopt;
}

}  // namespace

// ----------------------------------------------------------------------------------------------
// Obstacle boxes
// ----------------------------------------------------------------------------------------------

std::vector<ObstacleBox> partObstacles(const std::vector<PartNode>& nodes,
                                       const OrderedRecord<PartTransform>& transforms) {
  std::vector<ObstacleBox> out;
  for (const auto& node : nodes) {
    const PartTransform* t = transforms.find(node.id);
    if (t == nullptr) continue;
    const workshop::PartFootprint& fp = workshop::partFootprint(kindOf(node.data));
    const double c = std::abs(std::cos(t->rotationY));
    const double s = std::abs(std::sin(t->rotationY));
    const double ex = (c * fp.width + s * fp.depth) / 2;
    const double ez = (s * fp.width + c * fp.depth) / 2;
    const double x = t->position[0];
    const double z = t->position[2];
    ObstacleBox box;
    box.nodeId = node.id;
    box.min = {x - ex, 0, z - ez};
    box.max = {x + ex, fp.height, z + ez};
    out.push_back(std::move(box));
  }
  return out;
}

// ----------------------------------------------------------------------------------------------
// 3D segment vs AABB
// ----------------------------------------------------------------------------------------------

bool segmentHitsBox(const Vec3& p, const Vec3& q, const ObstacleBox& box, double inflate) {
  double t0 = 0;
  double t1 = 1;
  const std::array<double, 3> o = {p.x, p.y, p.z};
  const std::array<double, 3> d = {q.x - p.x, q.y - p.y, q.z - p.z};
  for (std::size_t i = 0; i < 3; ++i) {
    const double lo = box.min[i] - inflate;
    const double hi = box.max[i] + inflate;
    if (std::abs(d[i]) < 1e-12) {
      if (o[i] <= lo || o[i] >= hi) return false;
      continue;
    }
    const double tA = (lo - o[i]) / d[i];
    const double tB = (hi - o[i]) / d[i];
    t0 = std::max(t0, std::min(tA, tB));
    t1 = std::min(t1, std::max(tA, tB));
  }
  return t1 - t0 > kTEps && t1 > kTEps && t0 < 1 - kTEps;
}

// ----------------------------------------------------------------------------------------------
// Plan-view detour (avoidance)
// ----------------------------------------------------------------------------------------------

std::vector<PtXZ> traverseDetourXZ(const PtXZ& a, const PtXZ& b, double deck,
                                   const std::vector<ObstacleBox>& obstacles, double tubeRadius) {
  const double inflate = tubeRadius + kAvoidClearance;
  std::vector<Rect> rects;
  for (const auto& o : obstacles) {
    if (deck > o.max[1] + inflate || deck < o.min[1] - inflate) continue;  // never reaches deck
    rects.push_back(Rect{o.min[0] - inflate, o.min[2] - inflate, o.max[0] + inflate,
                         o.max[2] + inflate});
  }
  if (rects.empty()) return {};
  const std::optional<std::vector<PtXZ>> result = detour(a, b, rects, kMaxDetourDepth);
  return result.has_value() ? *result : std::vector<PtXZ>{};
}

// ----------------------------------------------------------------------------------------------
// Detection
// ----------------------------------------------------------------------------------------------

/// Closest distance between segments p1->q1 and p2->q2 (Ericson Sec 5.1.9).
double segSegDistance(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2) {
  const double d1x = q1.x - p1.x, d1y = q1.y - p1.y, d1z = q1.z - p1.z;
  const double d2x = q2.x - p2.x, d2y = q2.y - p2.y, d2z = q2.z - p2.z;
  const double rx = p1.x - p2.x, ry = p1.y - p2.y, rz = p1.z - p2.z;
  const double A = d1x * d1x + d1y * d1y + d1z * d1z;
  const double E = d2x * d2x + d2y * d2y + d2z * d2z;
  const double F = d2x * rx + d2y * ry + d2z * rz;
  double s = 0;
  double t = 0;
  if (A <= 1e-18 && E <= 1e-18) {
    // both degenerate: point-point
  } else if (A <= 1e-18) {
    t = std::min(1.0, std::max(0.0, F / E));
  } else {
    const double C = d1x * rx + d1y * ry + d1z * rz;
    if (E <= 1e-18) {
      s = std::min(1.0, std::max(0.0, -C / A));
    } else {
      const double B = d1x * d2x + d1y * d2y + d1z * d2z;
      const double denom = A * E - B * B;
      s = denom > 1e-18 ? std::min(1.0, std::max(0.0, (B * F - C * E) / denom)) : 0.0;
      t = (B * s + F) / E;
      if (t < 0) {
        t = 0;
        s = std::min(1.0, std::max(0.0, -C / A));
      } else if (t > 1) {
        t = 1;
        s = std::min(1.0, std::max(0.0, (B - C) / A));
      }
    }
  }
  const double cx = p1.x + d1x * s - (p2.x + d2x * t);
  const double cy = p1.y + d1y * s - (p2.y + d2y * t);
  const double cz = p1.z + d1z * s - (p2.z + d2z * t);
  return std::hypot(cx, cy, cz);
}

/// All tube-part and tube-tube collisions over the sampled routes. Tube pairs report one entry
/// per participant so paint is a per-edge set lookup.
std::vector<TubeCollision> detectCollisions(const std::vector<TubeSample>& tubes,
                                            const std::vector<ObstacleBox>& obstacles) {
  std::vector<TubeCollision> out;

  for (const auto& tube : tubes) {
    for (const auto& box : obstacles) {
      if (tube.endpointNodeIds[0] == box.nodeId || tube.endpointNodeIds[1] == box.nodeId) continue;
      const double inflate = tube.radius + kDetectClearance;
      bool hit = false;
      for (std::size_t i = 0; i + 1 < tube.points.size() && !hit; ++i) {
        hit = segmentHitsBox(tube.points[i], tube.points[i + 1], box, inflate);
      }
      if (hit) out.push_back(TubeCollision{tube.edgeId, TubeCollision::Kind::Part, box.nodeId});
    }
  }

  for (std::size_t i = 0; i < tubes.size(); ++i) {
    for (std::size_t j = i + 1; j < tubes.size(); ++j) {
      const TubeSample& a = tubes[i];
      const TubeSample& b = tubes[j];
      // Tubes that share an endpoint part converge on the same manifold by design (e.g. the
      // cascade HX's four ports) — their port-adjacent runs are legitimately close, so the
      // pair is exempt. Mid-run crossings of sibling tubes are already prevented by the
      // per-role deck layering.
      bool sharesEndpoint = false;
      for (const auto& aId : a.endpointNodeIds) {
        for (const auto& bId : b.endpointNodeIds) {
          if (aId == bId) sharesEndpoint = true;
        }
      }
      if (sharesEndpoint) continue;
      const double threshold = a.radius + b.radius + kDetectClearance;
      bool collided = false;
      for (std::size_t m = 0; m + 1 < a.points.size() && !collided; ++m) {
        for (std::size_t n = 0; n + 1 < b.points.size() && !collided; ++n) {
          collided = segSegDistance(a.points[m], a.points[m + 1], b.points[n], b.points[n + 1]) <
                     threshold;
        }
      }
      if (collided) {
        out.push_back(TubeCollision{a.edgeId, TubeCollision::Kind::Tube, b.edgeId});
        out.push_back(TubeCollision{b.edgeId, TubeCollision::Kind::Tube, a.edgeId});
      }
    }
  }
  return out;
}

}  // namespace cryo::app::tubes
