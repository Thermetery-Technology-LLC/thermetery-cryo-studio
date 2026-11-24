// ============================================================================================
// routeSync_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/tubes/
// routeSync.test.ts (169 lines), lane R2. The web vi.fn() store mocks become plain lambdas +
// capture vectors; the writeback spy is a RouteWriteback subclass; the injected clock is
// driven explicitly (nowMs = 0 — the pass itself never ticks).
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/tubes/gauges.hpp"
#include "cryo/app/tubes/routeMath.hpp"
#include "cryo/app/tubes/routeSync.hpp"
#include "cryo/app/tubes/writeback.hpp"
#include "cryo/app/workshop_state.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::tubes;
using cryo::LineSpec;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

constexpr double kPi = 3.141592653589793;

PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

const std::vector<PartNode>& benchNodes() {
  static const std::vector<PartNode> kNodes = {node("compressor-1", PartKind::Compressor),
                                               node("condenser-1", PartKind::Condenser)};
  return kNodes;
}

PartEdge edgeBase() {
  PartEdge e;
  e.id = "e1";
  e.source = "compressor-1";
  e.sourceHandle = "out";
  e.target = "condenser-1";
  e.targetHandle = "in";
  return e;
}

OrderedRecord<PartTransform> transformsT0() {
  OrderedRecord<PartTransform> t;
  t.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
  t.upsert("condenser-1", PartTransform{{0.8, 0, 0}, 0});
  return t;
}

/// Condenser moved 1 m further away — every route through it gets longer.
OrderedRecord<PartTransform> transformsMoved() {
  OrderedRecord<PartTransform> t;
  t.upsert("compressor-1", PartTransform{{0, 0, 0}, 0});
  t.upsert("condenser-1", PartTransform{{1.8, 0, 0}, 0});
  return t;
}

struct Scheduled {
  std::string edgeId;
  RouteGeometry geometry;
  TubeGauge gauge;
};

class SpyWriteback final : public RouteWriteback {
 public:
  std::vector<Scheduled> scheduled;
  std::vector<std::string> cancelled;

  void schedule(const std::string& edgeId, const RouteGeometry& geometry, const TubeGauge& gauge,
                double /*nowMs*/) override {
    scheduled.push_back({edgeId, geometry, gauge});
  }
  void tick(double /*nowMs*/) override {}
  void flush(const std::string& /*edgeId*/) override {}
  void flushAll() override {}
  void cancel(const std::string& edgeId) override { cancelled.push_back(edgeId); }
  void dispose() override {}
};

struct PassResult {
  std::vector<Scheduled> scheduled;
  std::vector<std::string> cancelled;
  std::vector<std::pair<std::string, TubeRoute>> setRouteCalls;
};

/// Run one pass and return what got scheduled/cancelled/committed.
PassResult runPass(const PartEdge& edge, const TubeRoute& route,
                   const OrderedRecord<PartTransform>& transforms, bool regenerateAutoRoutes = true) {
  SpyWriteback wb;
  std::vector<std::pair<std::string, TubeRoute>> setRouteCalls;
  const std::vector<PartEdge> edges = {edge};
  OrderedRecord<TubeRoute> routes;
  routes.upsert(edge.id, route);
  RouteSyncArgs args;
  args.edges = &edges;
  args.routes = &routes;
  args.nodes = &benchNodes();
  args.transforms = &transforms;
  args.setRoute = [&](const std::string& id, const TubeRoute& r) {
    setRouteCalls.emplace_back(id, r);
  };
  args.writeback = &wb;
  args.nowMs = 0;
  args.regenerateAutoRoutes = regenerateAutoRoutes;
  // setCollisions left empty — the web suite omits it (optional member).
  syncRoutesToEngine(args);
  return {std::move(wb.scheduled), std::move(wb.cancelled), std::move(setRouteCalls)};
}

TubeRoute manualRoute() { return TubeRoute{{{0.4, 0.35, 0}}, "3/8", false}; }
TubeRoute autoRoute() { return TubeRoute{{}, "3/8", true}; }

/// The LineSpec syncRoutesToEngine derives for (route, transforms) right now.
LineSpec derivedSpec(const TubeRoute& route, const OrderedRecord<PartTransform>& transforms) {
  const PassResult r = runPass(edgeBase(), route, transforms);
  check(r.scheduled.size() == 1, "derivedSpec: edge without line always schedules");
  if (r.scheduled.size() != 1) return LineSpec{};
  return deriveLineSpec(r.scheduled[0].geometry, r.scheduled[0].gauge);
}

/// The auto route after its dogleg has been regenerated + committed once.
TubeRoute settledAuto(const OrderedRecord<PartTransform>& transforms) {
  const PassResult r = runPass(edgeBase(), autoRoute(), transforms);
  check(r.setRouteCalls.size() == 1, "settledAuto: dogleg committed exactly once");
  if (r.setRouteCalls.size() != 1) return autoRoute();
  return r.setRouteCalls[0].second;
}

}  // namespace

int main() {
  // ---- syncRoutesToEngine — manual routes follow part moves -------------------------------

  {
    // 'schedules a writeback for a manual route whose endpoint part moved'
    const LineSpec before = derivedSpec(manualRoute(), transformsT0());
    // Edge carries the pre-move spec (as if the debounce already flushed).
    PartEdge edge = edgeBase();
    edge.line = before;

    // Same pose ⇒ no write. Moved pose ⇒ manual route must write back.
    check(runPass(edge, manualRoute(), transformsT0()).scheduled.empty(),
          "manual: same pose schedules nothing");
    const PassResult moved = runPass(edge, manualRoute(), transformsMoved());
    check(moved.scheduled.size() == 1, "manual: moved part schedules a writeback");
    // Waypoints are the user's — a manual route is never regenerated…
    check(moved.setRouteCalls.empty(), "manual: setRoute never called");
    // …but the re-terminated geometry is longer and reaches the engine.
    if (moved.scheduled.size() == 1) {
      const LineSpec after = deriveLineSpec(moved.scheduled[0].geometry, moved.scheduled[0].gauge);
      check(after.length > before.length + 0.5, "manual: re-terminated geometry is longer");
      check(!lineSpecEquals(after, before), "manual: derived spec differs after the move");
    }
  }

  // ---- syncRoutesToEngine — steady state schedules nothing (loop breaker) -----------------

  {
    // 'skips the write and cancels pending when the derived spec equals edge.data.line'
    const TubeRoute route = settledAuto(transformsT0());
    const LineSpec spec = derivedSpec(route, transformsT0());
    PartEdge edge = edgeBase();
    edge.line = spec;
    const PassResult r = runPass(edge, route, transformsT0());
    check(r.scheduled.empty(), "steady state: no redundant setEdgeLine -> no loop");
    check(r.cancelled == std::vector<std::string>{"e1"},
          "steady state: any pending stale write is dropped");
    check(r.setRouteCalls.empty(), "steady state: dogleg unchanged -> no store churn");
  }

  {
    // 'converges after one write: pass 2 with the written spec is silent'
    // Pass 1: fresh edge (no line) → exactly one scheduled write.
    const LineSpec spec = derivedSpec(autoRoute(), transformsMoved());
    // Pass 2: the debounced write landed on the edge → nothing to do.
    PartEdge edge = edgeBase();
    edge.line = spec;
    check(runPass(edge, autoRoute(), transformsMoved()).scheduled.empty(),
          "convergence: pass 2 with the written spec is silent");
  }

  {
    // 'still schedules for an auto route when the part actually moved'
    const LineSpec spec = derivedSpec(autoRoute(), transformsT0());
    PartEdge edge = edgeBase();
    edge.line = spec;
    const PassResult r = runPass(edge, autoRoute(), transformsMoved());
    check(r.scheduled.size() == 1, "auto move: schedules a writeback");
    check(r.setRouteCalls.size() == 1, "auto move: dogleg regenerated + committed");
  }

  {
    // E17 [F] ruling 35: regenerateAutoRoutes=false keeps a stale auto route's waypoints and
    // never calls setRoute, yet the rest of the pass runs (a differing line is still written,
    // a matching one is cancelled).
    const TubeRoute stale = settledAuto(transformsT0());  // doglegged for T0, auto-routed
    check(stale.autoRouted && !stale.waypoints.empty(), "ruling 35: fixture is a settled auto route");
    PartEdge edge = edgeBase();
    edge.line = derivedSpec(stale, transformsT0());

    // The flag defaults to true and then regenerates (the existing behaviour).
    check(RouteSyncArgs{}.regenerateAutoRoutes, "ruling 35: the flag defaults to true");
    check(runPass(edge, stale, transformsMoved()).setRouteCalls.size() == 1,
          "ruling 35: default regenerates the stale auto route");

    // Flag false, condenser moved: waypoints stay, setRoute is not called, the line that
    // differs from the stored route's derived line is still scheduled.
    const PassResult kept = runPass(edge, stale, transformsMoved(), false);
    check(kept.setRouteCalls.empty(), "ruling 35: false keeps the stale waypoints, no setRoute");
    check(kept.scheduled.size() == 1, "ruling 35: false still schedules a differing line");
    // The scheduled line is the one derived from the STORED waypoints (the manual-route twin).
    TubeRoute frozen = stale;
    frozen.autoRouted = false;
    const PassResult twin = runPass(edge, frozen, transformsMoved());
    if (kept.scheduled.size() == 1 && twin.scheduled.size() == 1) {
      check(lineSpecEquals(deriveLineSpec(kept.scheduled[0].geometry, kept.scheduled[0].gauge),
                           deriveLineSpec(twin.scheduled[0].geometry, twin.scheduled[0].gauge)),
            "ruling 35: false derives the line from the stored waypoints");
    }

    // Flag false, unmoved: the line already matches the stored route, so it is cancelled.
    const PassResult same = runPass(edge, stale, transformsT0(), false);
    check(same.scheduled.empty() && same.setRouteCalls.empty() &&
              same.cancelled == std::vector<std::string>{"e1"},
          "ruling 35: false with a matching line cancels and writes nothing");
  }

  // ---- lineSpecEquals ----------------------------------------------------------------------

  {
    // 'equal fields compare equal; any field difference breaks it'
    LineSpec a;
    a.length = 1.5;
    a.innerDiameter = 0.008;
    a.bendCount = 2;
    a.totalBendAngle = kPi;
    check(lineSpecEquals(a, a), "lineSpecEquals: equal fields compare equal");
    LineSpec b = a;
    b.length = 1.5000001;
    check(!lineSpecEquals(a, b), "lineSpecEquals: length difference breaks it");
    b = a;
    b.innerDiameter = 0.01;
    check(!lineSpecEquals(a, b), "lineSpecEquals: innerDiameter difference breaks it");
    b = a;
    b.bendCount = 3;
    check(!lineSpecEquals(a, b), "lineSpecEquals: bendCount difference breaks it");
    b = a;
    b.totalBendAngle = 1;
    check(!lineSpecEquals(a, b), "lineSpecEquals: totalBendAngle difference breaks it");
    check(!lineSpecEquals(a, std::nullopt), "lineSpecEquals: value vs nullopt -> false");
    check(!lineSpecEquals(std::nullopt, a), "lineSpecEquals: nullopt vs value -> false");
    check(lineSpecEquals(std::nullopt, std::nullopt),
          "lineSpecEquals: nullopt vs nullopt -> true");

    // 'ignores heatGain (router never derives it; must not defeat the skip)'
    b = a;
    b.heatGain = 50;
    check(lineSpecEquals(a, b), "lineSpecEquals: heatGain ignored");
  }

  return exitCode();
}
