// ============================================================================================
// tubes/portPose.cpp — 1:1 port of src/ui/workshop/tubes/portPose.ts (84 lines). Shipped [F]
// at the Wave-1→2 seam: both Wave-2 lanes consume it (R2's routeSync and U1a's scene), so
// the implementation landing orchestrator-side removes the cross-lane link dependency —
// the gauges/parts-data precedent. Lane R2 owns the portPose.test.ts transliteration.
//
// Strict SI: meters, radians.
// ============================================================================================
#include "cryo/app/tubes/portPose.hpp"

#include <cmath>

namespace cryo::app::tubes {

namespace {

/// Rotate a local vector about the vertical Y axis by `rotationY` (rad), into a fresh Vec3.
/// Right-handed rotation about +Y: x' = x·c + z·s, z' = −x·s + z·c (portPose.ts:20-25).
Vec3 rotateY(const Vec3& v, double rotationY) {
  const double c = std::cos(rotationY);
  const double s = std::sin(rotationY);
  return Vec3(v.x * c + v.z * s, v.y, -v.x * s + v.z * c);
}

}  // namespace

PortPose anchorWorldPose(const workshop::PortAnchor& anchor, const PartTransform& t) {
  const Vec3 rotPos = rotateY(anchor.pos, t.rotationY);
  PortPose pose;
  pose.position = Vec3(t.position[0] + rotPos.x, t.position[1] + rotPos.y,
                       t.position[2] + rotPos.z);
  pose.direction = rotateY(anchor.dir, t.rotationY).normalize();
  return pose;
}

std::optional<PortPose> portWorldPose(PartKind kind, const std::string& portId,
                                      const PartTransform& t) {
  const workshop::PortAnchor* a = workshop::portAnchor(kind, portId);
  if (a == nullptr) return std::nullopt;
  return anchorWorldPose(*a, t);
}

std::optional<EdgePorts> edgePorts(const PartEdge& edge, const std::vector<PartNode>& nodes,
                                   const OrderedRecord<PartTransform>& transforms) {
  const PartNode* src = nullptr;
  const PartNode* tgt = nullptr;
  for (const PartNode& n : nodes) {
    if (src == nullptr && n.id == edge.source) src = &n;
    if (tgt == nullptr && n.id == edge.target) tgt = &n;
  }
  if (src == nullptr || tgt == nullptr) return std::nullopt;
  const PartTransform* srcT = transforms.find(edge.source);
  const PartTransform* tgtT = transforms.find(edge.target);
  if (srcT == nullptr || tgtT == nullptr) return std::nullopt;
  // sourceHandle/targetHandle fall back to the plain out/in ids at USE time (web ?? 'out').
  const std::optional<PortPose> start =
      portWorldPose(kindOf(src->data), edge.sourceHandle.value_or("out"), *srcT);
  const std::optional<PortPose> end =
      portWorldPose(kindOf(tgt->data), edge.targetHandle.value_or("in"), *tgtT);
  if (!start.has_value() || !end.has_value()) return std::nullopt;
  return EdgePorts{*start, *end};
}

}  // namespace cryo::app::tubes
