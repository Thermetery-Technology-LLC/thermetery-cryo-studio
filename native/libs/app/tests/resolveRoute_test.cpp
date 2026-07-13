// ============================================================================================
// resolveRoute_test.cpp (labels cpu;app) — transliteration of the `resolveRoute` describe
// block of src/ui/workshop/tubes/defaultRoute.test.ts (:77-114), lane R2 (the sibling
// `defaultRouteWaypoints` block lives in defaultRoute_test.cpp — lane R3's module).
// ============================================================================================
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/resolveRoute.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

}  // namespace

int main() {
  const std::vector<PartNode> nodes = {node("compressor-1", PartKind::Compressor),
                                       node("condenser-1", PartKind::Condenser)};
  OrderedRecord<PartTransform> transforms;
  transforms.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
  transforms.upsert("condenser-1", PartTransform{{0.8, 0, 0}, 0});
  PartEdge edge;
  edge.id = "e1";
  edge.source = "compressor-1";
  edge.sourceHandle = "out";
  edge.target = "condenser-1";
  edge.targetHandle = "in";

  {
    // 'builds geometry from ports + gauge + waypoints'
    const TubeRoute route{{}, "3/8", true};
    const std::optional<ResolvedRoute> resolved = resolveRoute(edge, route, nodes, transforms);
    check(resolved.has_value(), "resolveRoute: builds geometry from ports + gauge + waypoints");
    if (resolved.has_value()) {
      check(resolved->gauge.id == "3/8", "resolveRoute: gauge id is '3/8'");
      check(resolved->geometry.developedLength > 0, "resolveRoute: developedLength > 0");
    }
  }

  {
    // 'falls back to the declared default gauge for an unknown gaugeId'
    const TubeRoute route{{}, "bogus", true};
    const std::optional<ResolvedRoute> resolved = resolveRoute(edge, route, nodes, transforms);
    check(resolved.has_value(), "resolveRoute: unknown gaugeId still resolves");
    if (resolved.has_value()) {
      check(resolved->gauge.id == "3/8", "resolveRoute: fallback is the declared default");
    }
  }

  {
    // 'returns null when an endpoint transform is missing'
    const TubeRoute route{{}, "3/8", true};
    OrderedRecord<PartTransform> onlySource;
    onlySource.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
    check(!resolveRoute(edge, route, nodes, onlySource).has_value(),
          "resolveRoute: missing endpoint transform -> nullopt");
  }

  return exitCode();
}
