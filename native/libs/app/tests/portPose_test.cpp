// ============================================================================================
// portPose_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/tubes/
// portPose.test.ts (84 lines), lane R2. Same expected values/tolerances as the web suite;
// the web Map/Record fixtures map to the native vector/OrderedRecord shapes.
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/portPose.hpp"
#include "cryo/app/vec_math.hpp"
#include "cryo/app/workshop/parts.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

const PartTransform kIdentity{{0, 0, 0}, 0};

PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

}  // namespace

int main() {
  // ---- anchorWorldPose -----------------------------------------------------------------

  {
    // 'identity transform passes the anchor through unchanged'
    const workshop::PortAnchor a{"out", Vec3(0.09, 0.15, 0), Vec3(1, 0, 0)};
    const PortPose pose = anchorWorldPose(a, kIdentity);
    check(pose.position.distanceTo(Vec3(0.09, 0.15, 0)) < 1e-12,
          "anchorWorldPose: identity keeps position");
    check(pose.direction.distanceTo(Vec3(1, 0, 0)) < 1e-12,
          "anchorWorldPose: identity keeps direction");
  }

  {
    // 'translation shifts the position but not the direction'
    const workshop::PortAnchor a{"out", Vec3(0.1, 0, 0), Vec3(1, 0, 0)};
    const PortPose pose = anchorWorldPose(a, PartTransform{{1, 0.5, -2}, 0});
    check(pose.position.distanceTo(Vec3(1.1, 0.5, -2)) < 1e-12,
          "anchorWorldPose: translation shifts position");
    check(pose.direction.distanceTo(Vec3(1, 0, 0)) < 1e-12,
          "anchorWorldPose: translation keeps direction");
  }

  {
    // '90° Y rotation maps +x local to −z world (right-handed)'
    const workshop::PortAnchor a{"out", Vec3(0.1, 0, 0), Vec3(1, 0, 0)};
    const double kPi = 3.141592653589793;
    const PortPose pose = anchorWorldPose(a, PartTransform{{0, 0, 0}, kPi / 2});
    // Rx=[x·c + z·s, y, −x·s + z·c]; at 90°: (0.1,0,0) → (0,0,−0.1).
    check(pose.position.distanceTo(Vec3(0, 0, -0.1)) < 1e-12,
          "anchorWorldPose: 90° Y rotation position");
    check(pose.direction.distanceTo(Vec3(0, 0, -1)) < 1e-12,
          "anchorWorldPose: 90° Y rotation direction");
    check(std::abs(pose.direction.length() - 1) < 1e-12,
          "anchorWorldPose: rotated direction stays unit length");
  }

  // ---- portWorldPose -------------------------------------------------------------------

  {
    // 'resolves a known compressor port and matches the anchor pose'
    const std::optional<PortPose> pose =
        portWorldPose(PartKind::Compressor, "out", kIdentity);
    const workshop::PortAnchor* a = workshop::portAnchor(PartKind::Compressor, "out");
    check(a != nullptr, "portWorldPose: compressor 'out' anchor exists");
    check(pose.has_value(), "portWorldPose: compressor 'out' resolves");
    if (pose.has_value() && a != nullptr) {
      check(pose->position.distanceTo(a->pos) < 1e-12,
            "portWorldPose: pose matches the anchor position");
    }
  }

  {
    // 'returns undefined for an unknown port id'
    check(!portWorldPose(PartKind::Compressor, "nope", kIdentity).has_value(),
          "portWorldPose: unknown port id -> nullopt");
  }

  // ---- edgePorts -----------------------------------------------------------------------

  {
    const std::vector<PartNode> nodes = {node("compressor-1", PartKind::Compressor),
                                         node("condenser-1", PartKind::Condenser)};
    OrderedRecord<PartTransform> transforms;
    transforms.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
    transforms.upsert("condenser-1", PartTransform{{0.6, 0, 0}, 0});
    PartEdge edge;
    edge.id = "e1";
    edge.source = "compressor-1";
    edge.sourceHandle = "out";
    edge.target = "condenser-1";
    edge.targetHandle = "in";

    // 'resolves both endpoint poses from transforms + anchors'
    const std::optional<EdgePorts> ports = edgePorts(edge, nodes, transforms);
    check(ports.has_value(), "edgePorts: resolves both endpoint poses");
    if (ports.has_value()) {
      // start = compressor 'out' anchor at origin; end = condenser 'in' + [0.6,0,0]
      const workshop::PortAnchor* outA = workshop::portAnchor(PartKind::Compressor, "out");
      const workshop::PortAnchor* inA = workshop::portAnchor(PartKind::Condenser, "in");
      check(ports->start.position.distanceTo(outA->pos) < 1e-12,
            "edgePorts: start = compressor 'out' anchor");
      check(ports->end.position.distanceTo(inA->pos.clone().add(Vec3(0.6, 0, 0))) < 1e-12,
            "edgePorts: end = condenser 'in' anchor + transform");
    }

    // 'returns undefined when an endpoint transform is missing'
    OrderedRecord<PartTransform> onlySource;
    onlySource.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
    check(!edgePorts(edge, nodes, onlySource).has_value(),
          "edgePorts: missing endpoint transform -> nullopt");
  }

  return exitCode();
}
