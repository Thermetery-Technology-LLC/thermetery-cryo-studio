// ============================================================================================
// workshop/scene.cpp — buildSceneList → DisplayList: THE DETERMINISM SEAM (U1a). The web has
// no buildSceneList (React assembles the render list); the ordering here is pinned to the
// web's React ordering by the scene.hpp contract:
//   1. parts (nodes order, skip un-seeded) × partPrimitives (JSX child order);
//   2. tubes (edges order; swept mesh, violation overlay arcs, selected tube's waypoint
//      handles in waypoint index order);
//   3. port nubs (nodes order × portAnchors order).
// Bench plane + grid are renderer-only chrome and never appear here.
//
// RECORDED DEVIATIONS (native inventions, judged by the Gate N8 visual review — goldens are
// native self-goldens, never byte-vs-web):
//   - SELECTION look: the web applies a material emissive (intensity 0.6 parts / 0.5 tubes,
//     --accent #53d7f0) that the native Lambert pipeline lacks; pinned here (per the lane
//     brief) as an additive brighten of the resolved instance rgb by 0.25 toward white, for
//     the selected part's primitives and the selected tube's base sweep.
//   - TUBE SWEEP frames: three TubeGeometry uses curve-derivative Frenet frames at uniform u;
//     the native sweep builds PARALLEL-TRANSPORT (rotation-minimizing) frames over the
//     getPointsPath(tubularSegments) samples with three computeFrenetFrames' initial-normal
//     rule (the axis least aligned with the first tangent) and its per-step axis/angle
//     rotation — deterministic, and exact on the polyline-with-fillets geometry.
//   - LIVE PAINT composition (gate adjudication of this lane's stuck-report): the web swaps
//     the tube material (danger > gradient > copper — exactly one paint shows) and the
//     native list mirrors the swap: collided ⇒ danger rgba + NO gradient colors; live ⇒
//     gradient colors + WHITE rgba (vertexColor × white = pure gradient); else copper base.
//   - PORT NUB pending color: SceneInputs carries no pending-connect latch — nubs are
//     emitted with the out/in colors only; the workshop VIEW overlays the pending #53d7f0
//     highlight in 2D over the projected nub (workshop_view.cpp, gate-review fix).
//   - VIOLATION ARC PAIRING (shared latent quirk, gate review): violationArcs skips the arc
//     for bends with radius <= 0, but buildRoute emits no arc for radius <= 1e-9 (its EPS) —
//     a clamped radius in (0, 1e-9] would desynchronize the bend→arc pairing. The web has
//     the IDENTICAL quirk (TubeMesh.tsx:135), so parity holds bug-for-bug; any future fix
//     must land on BOTH sides simultaneously.
//   - VIOLATION ARC sampling: the web sweeps ONE TubeGeometry over a CurvePath of all
//     violating arcs with segs = clamp(arcCount·8, 16, 400); the native list pins one
//     DrawItem PER violating arc (sub = emission index), each sampled with that same
//     clamped division count (recorded pin — avoids the web's connector-tube artifact
//     across disjoint arcs).
// ============================================================================================
// <cstdint> must precede the [F] contract headers: curves.hpp names uint8_t without
// including it (R1 stuckReports precedent — every consumer TU needs this pre-include).
#include <cstdint>

#include "cryo/app/workshop/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

#include "cryo/app/tubes/ArcCurve3.hpp"
#include "cryo/app/tubes/curves.hpp"
#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "cryo/app/workshop/temp_scale.hpp"

#include "euler_xyz.hpp"  // quatFromEulerXYZ (shared with pick.cpp)

namespace cryo::app::workshop {

namespace {

// JS Math.PI bit pattern (primitives.cpp convention); kTwoPi = kPi * 2 (exact).
constexpr double kPi = 3.141592653589793;
constexpr double kTwoPi = kPi * 2.0;
// JS Number.EPSILON (three computeFrenetFrames' parallel-axis guard).
constexpr double kJsEpsilon = 2.220446049250313e-16;

// Materials constants (inventory §6; materials/index.ts + TubeMesh.tsx + TubesLayer.tsx).
constexpr uint32_t kTubeBaseColor = 0xb08d57;       // --accent-2 fallback (TubeMesh baseMat)
constexpr uint32_t kDangerColor = 0xff5c5c;         // --danger (src/index.css :root — the
                                                    // gate review caught the N8.0 contract
                                                    // pinning the materials HEADLESS fallback
                                                    // 0xe5484d instead of the CSS var)
constexpr uint32_t kWaypointActiveColor = 0x53d7f0; // TubesLayer handle active
constexpr uint32_t kWaypointIdleColor = 0xf2b134;   // TubesLayer handle idle
constexpr uint32_t kNubOutColor = 0x7ad17a;         // PortNubs output
constexpr uint32_t kNubInColor = 0xd17a7a;          // PortNubs input
// materials/index.ts STALE_MIX / STALE_GRAY.
constexpr double kStaleMix = 0.5;
constexpr RGB kStaleGray{0.35, 0.35, 0.4};
// Native selection brighten factor (recorded deviation — see file header).
constexpr double kSelectionBrighten = 0.25;

// TubeMesh.tsx tessellation constants (§3.2).
constexpr int kRadialSegments = 12;
constexpr int kMinTubular = 16;
constexpr int kMaxTubular = 400;

/// TubeMesh.tsx tubularSegments(len, od) = clamp(ceil(len / max(od, 1e-6)) · 2, 16, 400).
int tubularSegmentsFor(double developedLength, double od) {
  const double raw = std::ceil(developedLength / std::fmax(od, 1e-6)) * 2.0;
  return static_cast<int>(std::fmin(static_cast<double>(kMaxTubular),
                                    std::fmax(static_cast<double>(kMinTubular), raw)));
}

/// 0xRRGGBB → linear rgba (channel/255; the resolved-color convention of DrawItem.rgba —
/// no sRGB transfer, uniformly applied so the double-run byte gate holds).
std::array<double, 4> rgbaFromHex(uint32_t c) {
  return {static_cast<double>((c >> 16) & 0xffu) / 255.0,
          static_cast<double>((c >> 8) & 0xffu) / 255.0,
          static_cast<double>(c & 0xffu) / 255.0, 1.0};
}

/// Stale desaturation: lerp 0.5 toward gray (0.35, 0.35, 0.4) — materials/index.ts
/// tempPaintColor / makeFlowGradientTexture.
RGB staleMix(const RGB& rgb) {
  return {rgb[0] + (kStaleGray[0] - rgb[0]) * kStaleMix,
          rgb[1] + (kStaleGray[1] - rgb[1]) * kStaleMix,
          rgb[2] + (kStaleGray[2] - rgb[2]) * kStaleMix};
}

/// Native selection encode: brighten the resolved rgb toward white (recorded deviation).
void applySelectionBrighten(std::array<double, 4>& rgba) {
  rgba[0] += kSelectionBrighten * (1.0 - rgba[0]);
  rgba[1] += kSelectionBrighten * (1.0 - rgba[1]);
  rgba[2] += kSelectionBrighten * (1.0 - rgba[2]);
}

/// three.js Matrix4.makeRotationAxis (Rodrigues) — verbatim element formulas, column-major.
Mat4 makeRotationAxis(const Vec3& axis, double angle) {
  const double c = std::cos(angle);
  const double s = std::sin(angle);
  const double t = 1 - c;
  const double x = axis.x, y = axis.y, z = axis.z;
  const double tx = t * x, ty = t * y;
  Mat4 m;
  auto& te = m.elements;
  te[0] = tx * x + c;      te[4] = tx * y - s * z;  te[8] = tx * z + s * y;  te[12] = 0;
  te[1] = tx * y + s * z;  te[5] = ty * y + c;      te[9] = ty * z - s * x;  te[13] = 0;
  te[2] = tx * z - s * y;  te[6] = ty * z + s * x;  te[10] = t * z * z + c;  te[14] = 0;
  te[3] = 0;               te[7] = 0;               te[11] = 0;              te[15] = 1;
  return m;
}

/// Sphere PrimitiveSpec with the three SphereGeometry defaults the JSX never overrides
/// (phiStart 0, phiLength 2π, thetaStart 0, thetaLength π).
PrimitiveSpec sphereSpec(double radius, double widthSegments, double heightSegments) {
  PrimitiveSpec s;
  s.geom = PrimitiveSpec::Geom::Sphere;
  s.p0 = radius;
  s.p1 = widthSegments;
  s.p2 = heightSegments;
  s.p3 = 0;
  s.p4 = kTwoPi;
  s.p5 = 0;
  s.p6 = kPi;
  return s;
}

Mat4 translationMatrix(const Vec3& p) {
  Mat4 m;
  m.setPosition(p);
  return m;
}

/// Per-kind tessellated part-primitive meshes, computed ONCE (pick.cpp partYExtent pattern).
/// buildSceneList re-tessellated these per part INSTANCE; the geometry is a pure function of
/// the kind's PrimitiveSpec table, so it is cached here (the --dump-workshop byte-golden pins
/// this parity — a divergence trips the mesh-buffer hashes). Indexed by PartKind == PART_KINDS
/// order == enum order (graph_types.hpp contract).
const std::vector<MeshBuffers>& partPrimitiveMeshes(PartKind kind) {
  static const std::array<std::vector<MeshBuffers>, PART_KINDS.size()> kTable = [] {
    std::array<std::vector<MeshBuffers>, PART_KINDS.size()> table;
    for (std::size_t k = 0; k < PART_KINDS.size(); k++) {
      const std::vector<PrimitiveSpec>& prims = partPrimitives(PART_KINDS[k]);
      table[k].reserve(prims.size());
      for (const PrimitiveSpec& spec : prims) table[k].push_back(tessellate(spec));
    }
    return table;
  }();
  return kTable[static_cast<std::size_t>(kind)];
}

/// Parallel-transport tube sweep over centerline samples (see the file-header deviation):
/// ring construction mirrors three TubeGeometry.generateSegment (sin = sin(v), cos = -cos(v),
/// vertex = P + radius·(cos·N + sin·B)) and generateIndices; frames mirror three
/// computeFrenetFrames' initial normal + axis/angle propagation, applied to the samples.
MeshBuffers sweepTube(const std::vector<Vec3>& points, double radius) {
  MeshBuffers out;
  const std::size_t n = points.size();
  if (n < 2) return out;

  // Tangents: central differences over the samples (one-sided at the ends).
  std::vector<Vec3> tangents(n);
  tangents[0] = points[1].clone().sub(points[0]).normalize();
  for (std::size_t i = 1; i + 1 < n; i++) {
    tangents[i] = points[i + 1].clone().sub(points[i - 1]).normalize();
  }
  tangents[n - 1] = points[n - 1].clone().sub(points[n - 2]).normalize();

  // Initial normal: the world axis least aligned with the first tangent (three
  // computeFrenetFrames' min-component rule, ties resolved in x → y → z order).
  Vec3 axisPick;
  {
    double min = std::numeric_limits<double>::max();
    const double tx = std::abs(tangents[0].x);
    const double ty = std::abs(tangents[0].y);
    const double tz = std::abs(tangents[0].z);
    if (tx <= min) {
      min = tx;
      axisPick.set(1, 0, 0);
    }
    if (ty <= min) {
      min = ty;
      axisPick.set(0, 1, 0);
    }
    if (tz <= min) {
      axisPick.set(0, 0, 1);
    }
  }
  std::vector<Vec3> normals(n);
  std::vector<Vec3> binormals(n);
  const Vec3 vec0 = Vec3().crossVectors(tangents[0], axisPick).normalize();
  normals[0] = Vec3().crossVectors(tangents[0], vec0);
  binormals[0] = Vec3().crossVectors(tangents[0], normals[0]);

  // Rotation-minimizing propagation (three computeFrenetFrames step).
  for (std::size_t i = 1; i < n; i++) {
    normals[i] = normals[i - 1].clone();
    Vec3 v = Vec3().crossVectors(tangents[i - 1], tangents[i]);
    if (v.length() > kJsEpsilon) {
      v.normalize();
      const double theta =
          std::acos(std::fmax(-1.0, std::fmin(1.0, tangents[i - 1].dot(tangents[i]))));
      normals[i] = transformPoint(makeRotationAxis(v, theta), normals[i]);
    }
    binormals[i] = Vec3().crossVectors(tangents[i], normals[i]);
  }

  // Rings — three TubeGeometry.generateSegment vertex/normal layout (seam duplicated:
  // radialSegments + 1 vertices per ring).
  out.positions.reserve(n * (kRadialSegments + 1) * 3);
  out.normals.reserve(n * (kRadialSegments + 1) * 3);
  for (std::size_t i = 0; i < n; i++) {
    for (int j = 0; j <= kRadialSegments; j++) {
      const double v = static_cast<double>(j) / kRadialSegments * kTwoPi;
      const double sinv = std::sin(v);
      const double cosv = -std::cos(v);
      Vec3 normal(cosv * normals[i].x + sinv * binormals[i].x,
                  cosv * normals[i].y + sinv * binormals[i].y,
                  cosv * normals[i].z + sinv * binormals[i].z);
      normal.normalize();
      out.normals.push_back(static_cast<float>(normal.x));
      out.normals.push_back(static_cast<float>(normal.y));
      out.normals.push_back(static_cast<float>(normal.z));
      out.positions.push_back(static_cast<float>(points[i].x + radius * normal.x));
      out.positions.push_back(static_cast<float>(points[i].y + radius * normal.y));
      out.positions.push_back(static_cast<float>(points[i].z + radius * normal.z));
    }
  }

  // Indices — three TubeGeometry.generateIndices quad pattern per ring pair.
  for (std::size_t j = 1; j < n; j++) {
    for (int i = 1; i <= kRadialSegments; i++) {
      const uint32_t a =
          static_cast<uint32_t>((kRadialSegments + 1) * (j - 1) + static_cast<std::size_t>(i - 1));
      const uint32_t b =
          static_cast<uint32_t>((kRadialSegments + 1) * j + static_cast<std::size_t>(i - 1));
      const uint32_t c =
          static_cast<uint32_t>((kRadialSegments + 1) * j + static_cast<std::size_t>(i));
      const uint32_t d =
          static_cast<uint32_t>((kRadialSegments + 1) * (j - 1) + static_cast<std::size_t>(i));
      out.indices.push_back(a);
      out.indices.push_back(b);
      out.indices.push_back(d);
      out.indices.push_back(b);
      out.indices.push_back(c);
      out.indices.push_back(d);
    }
  }
  return out;
}

/// TubeMesh.tsx violationArcs: the ArcCurve3 sub-curves of clamped (not-ok) bends, in route
/// order — a bend produces an arc only when its radius is > 0.
std::vector<const tubes::ArcCurve3*> violationArcs(const tubes::RouteGeometry& geometry) {
  std::vector<const tubes::ArcCurve3*> arcs;
  for (const auto& curve : geometry.curve.curves()) {
    if (curve->type() == tubes::Curve::Type::Arc) {
      arcs.push_back(static_cast<const tubes::ArcCurve3*>(curve.get()));
    }
  }
  std::vector<const tubes::ArcCurve3*> out;
  std::size_t ai = 0;
  for (const auto& b : geometry.bends) {
    if (b.radius <= 0) continue;  // no arc emitted for this bend
    const tubes::ArcCurve3* arc = ai < arcs.size() ? arcs[ai++] : nullptr;
    if (arc != nullptr && !b.ok) out.push_back(arc);
  }
  return out;
}

}  // namespace

// The three scene sections (internal linkage; defined below), appended in the contract order.
static void appendParts(const SceneInputs& in, DisplayList& out);
static void appendTubes(const SceneInputs& in, DisplayList& out);
static void appendPortNubs(const SceneInputs& in, DisplayList& out);

DisplayList buildSceneList(const SceneInputs& in) {
  DisplayList out;
  if (in.nodes == nullptr || in.edges == nullptr || in.workshop == nullptr) return out;
  appendParts(in, out);
  appendTubes(in, out);
  appendPortNubs(in, out);
  return out;
}

// ---- 1. parts: nodes order × partPrimitives child order -------------------------------------
static void appendParts(const SceneInputs& in, DisplayList& out) {
  for (const PartNode& node : *in.nodes) {
    const PartTransform* t = in.workshop->transforms.find(node.id);
    if (t == nullptr) continue;  // un-seeded: PartsLayer renders null until syncToGraph seeds
    const PartKind kind = kindOf(node.data);
    Mat4 world;
    world.compose(Vec3(t->position[0], t->position[1], t->position[2]),
                  Quat().setFromEulerYXZ(0, t->rotationY, 0), Vec3(1, 1, 1));
    const bool selected = !in.selectedNodeId.empty() && node.id == in.selectedNodeId;
    const PartTintInfo* tint = in.partTints != nullptr ? in.partTints->find(node.id) : nullptr;
    const std::vector<PrimitiveSpec>& prims = partPrimitives(kind);
    const std::vector<MeshBuffers>& meshes = partPrimitiveMeshes(kind);
    for (std::size_t p = 0; p < prims.size(); p++) {
      const PrimitiveSpec& spec = prims[p];
      DrawItem item;
      item.kind = DrawItem::Kind::PartPrimitive;
      item.id = node.id;
      item.sub = static_cast<int>(p);
      item.mesh = meshes[p];
      Mat4 local;
      local.compose(spec.position,
                    quatFromEulerXYZ(spec.rotationXYZ.x, spec.rotationXYZ.y, spec.rotationXYZ.z),
                    Vec3(1, 1, 1));
      item.transform.multiplyMatrices(world, local);
      // Color: live tint on Tint-source primitives (finite tintK), else the table color;
      // stale mixes the TINT toward gray (applyTint parity — authored colors stay put).
      std::array<double, 4> rgba = rgbaFromHex(spec.color);
      if (spec.colorSource == ColorSource::Tint && tint != nullptr &&
          std::isfinite(tint->tintK)) {
        RGB rgb = tempToRGB(tint->tintK, tint->range.tMin, tint->range.tMax);
        if (in.stale) rgb = staleMix(rgb);
        rgba = {rgb[0], rgb[1], rgb[2], 1.0};
      }
      if (selected) applySelectionBrighten(rgba);
      item.rgba = rgba;
      out.items.push_back(std::move(item));
    }
  }
}

// ---- 2. tubes: edges order — sweep, violation arcs, selected tube's handles -----------------
static void appendTubes(const SceneInputs& in, DisplayList& out) {
  for (const PartEdge& edge : *in.edges) {
    const TubeRoute* route = in.workshop->routes.find(edge.id);
    if (route == nullptr) continue;
    const auto resolved = tubes::resolveRoute(edge, *route, *in.nodes, in.workshop->transforms);
    if (!resolved.has_value()) continue;  // web TubeEdge renders null when unresolvable
    const double od = resolved->gauge.od;
    const bool tubeSelected = in.workshop->selected.has_value() &&
                              in.workshop->selected->id == edge.id &&
                              in.workshop->selected->kind != WorkshopSelection::Kind::Part;
    bool collided = false;
    for (const TubeCollision& c : in.workshop->collisions) {
      if (c.edgeId == edge.id) {
        collided = true;
        break;
      }
    }

    const std::vector<Vec3> samples = resolved->geometry.curve.getPointsPath(
        tubularSegmentsFor(resolved->geometry.developedLength, od));
    if (samples.size() >= 2) {
      DrawItem item;
      item.kind = DrawItem::Kind::Tube;
      item.id = edge.id;
      item.sub = 0;
      item.mesh = sweepTube(samples, od / 2);
      // Live temperature gradient — MATERIAL-SWAP mirror (gate adjudication of the U1a
      // stuck-report): the web TubeMesh swaps materials, danger > gradient > copper, so
      // exactly one paint shows. Native: collided ⇒ danger rgba and NO gradient colors;
      // live ⇒ gradient colors with WHITE rgba (vertexColor × white = pure gradient);
      // else copper base. The original contract literal (gradient × copper multiply) would
      // have rendered darkened brown gradients — web look wins for the PrintWindow review.
      const SegmentLive* seg =
          (!collided && in.live != nullptr) ? in.live->segments.find(edge.id) : nullptr;
      if (seg != nullptr) {
        const LoopTempRange* range = in.live->ranges.find(seg->loopId);
        const double tMin = range != nullptr ? range->tMin
                                             : std::numeric_limits<double>::quiet_NaN();
        const double tMax = range != nullptr ? range->tMax
                                             : std::numeric_limits<double>::quiet_NaN();
        item.mesh.colors.reserve(samples.size() * (kRadialSegments + 1) * 3);
        for (std::size_t i = 0; i < samples.size(); i++) {
          const double f = static_cast<double>(i) / (static_cast<double>(samples.size()) - 1);
          const double T = seg->tStart + (seg->tEnd - seg->tStart) * f;
          RGB rgb = tempToRGB(T, tMin, tMax);  // non-finite T → neutral gray (web parity)
          if (in.stale) rgb = staleMix(rgb);
          for (int j = 0; j <= kRadialSegments; j++) {
            item.mesh.colors.push_back(static_cast<float>(rgb[0]));
            item.mesh.colors.push_back(static_cast<float>(rgb[1]));
            item.mesh.colors.push_back(static_cast<float>(rgb[2]));
          }
        }
      }
      std::array<double, 4> rgba = collided ? rgbaFromHex(kDangerColor)
                                   : seg != nullptr
                                       ? std::array<double, 4>{1, 1, 1, 1}
                                       : rgbaFromHex(kTubeBaseColor);
      if (tubeSelected) applySelectionBrighten(rgba);
      item.rgba = rgba;
      out.items.push_back(std::move(item));

      // Violation overlay arcs — after the base sweep, in arc order, od/2·1.12, one item per
      // violating arc (see file-header recorded pin), divisions = clamp(arcCount·8, 16, 400).
      const std::vector<const tubes::ArcCurve3*> arcs = violationArcs(resolved->geometry);
      if (!arcs.empty()) {
        const int arcSegs = std::min(
            kMaxTubular, std::max(kMinTubular, static_cast<int>(arcs.size()) * 8));
        for (std::size_t ai = 0; ai < arcs.size(); ai++) {
          DrawItem arcItem;
          arcItem.kind = DrawItem::Kind::ViolationArc;
          arcItem.id = edge.id;
          arcItem.sub = static_cast<int>(ai);
          arcItem.mesh = sweepTube(arcs[ai]->getPoints(arcSegs), (od / 2) * 1.12);
          arcItem.rgba = rgbaFromHex(kDangerColor);
          out.items.push_back(std::move(arcItem));
        }
      }
    }

    // Waypoint handle spheres — selected tube only, waypoint index order (TubesLayer).
    if (tubeSelected) {
      const MeshBuffers handleMesh = tessellate(sphereSpec(od * 1.6, 16, 12));
      for (std::size_t i = 0; i < route->waypoints.size(); i++) {
        const auto& w = route->waypoints[i];
        const bool active = in.workshop->selected->kind == WorkshopSelection::Kind::Waypoint &&
                            in.workshop->selected->waypointIndex.has_value() &&
                            *in.workshop->selected->waypointIndex == static_cast<int>(i);
        DrawItem item;
        item.kind = DrawItem::Kind::WaypointHandle;
        item.id = edge.id;
        item.sub = static_cast<int>(i);
        item.mesh = handleMesh;
        item.transform = translationMatrix(Vec3(w[0], w[1], w[2]));
        item.rgba = rgbaFromHex(active ? kWaypointActiveColor : kWaypointIdleColor);
        out.items.push_back(std::move(item));
      }
    }
  }
}

// ---- 3. port nubs: nodes order × portAnchors order ------------------------------------------
static void appendPortNubs(const SceneInputs& in, DisplayList& out) {
  // Pending-connect coloring is U1b's (SceneInputs carries no latch — recorded gap): out/in
  // colors only. Sphere [0.012, 14, 10] (TubesLayer PortNubs).
  static const MeshBuffers kNubMesh = tessellate(sphereSpec(0.012, 14, 10));
  for (const PartNode& node : *in.nodes) {
    const PartTransform* t = in.workshop->transforms.find(node.id);
    if (t == nullptr) continue;
    const PartKind kind = kindOf(node.data);
    const PartPorts& ports = partPorts(kind);
    const std::vector<PortAnchor>& anchors = portAnchors(kind);
    for (std::size_t ai = 0; ai < anchors.size(); ai++) {
      const PortAnchor& anchor = anchors[ai];
      bool isOutput = false;
      for (const std::string& id : ports.outputs) {
        if (id == anchor.id) {
          isOutput = true;
          break;
        }
      }
      const tubes::PortPose pose = tubes::anchorWorldPose(anchor, *t);
      DrawItem item;
      item.kind = DrawItem::Kind::PortNub;
      item.id = node.id;
      item.sub = static_cast<int>(ai);
      item.mesh = kNubMesh;
      item.transform = translationMatrix(pose.position);
      item.rgba = rgbaFromHex(isOutput ? kNubOutColor : kNubInColor);
      out.items.push_back(std::move(item));
    }
  }
}

}  // namespace cryo::app::workshop
