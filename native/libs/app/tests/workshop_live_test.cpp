// ============================================================================================
// workshop_live_test.cpp (labels cpu;app) — transliteration of src/ui/workshop/bindings/
// bindings.test.ts (409 lines) case-for-case, lane R2, PLUS the resolvePartTints join cases
// (contract amendment a0e3f3c — the useLiveBinding tintFor/rangeFor join flattened to data;
// expected values derived from the same fixtures through the web tintFor semantics).
//
// Synthetic SystemResult/LoopResult fixtures mirror the web mocks onto the cryo/types.hpp
// shapes (StatePoint quality: null → nullopt; absent P1/P2/TevapOut/lineDrops → nullopt).
// ============================================================================================
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop/workshop_live.hpp"
#include "cryo/types.hpp"
#include "golden.hpp"

using namespace cryo::app;
using namespace cryo::app::workshop;
using cryo::LineDrops;
using cryo::LoopResult;
using cryo::StatePoint;
using cryo::SystemResult;
using cryo::testing::check;
using cryo::testing::exitCode;

namespace {

// ---------------------------------------------------------------------------
// Graph builders (bindings.test.ts:35-84)
// ---------------------------------------------------------------------------

PartNode node(const std::string& id, PartKind kind) {
  PartNode n;
  n.id = id;
  n.position = Vec2{0, 0};
  n.data = defaultPartData(kind);
  return n;
}

/// Compressor node with an explicit refrigerant (so the loop compiles).
PartNode compressor(const std::string& id, const std::string& refrigerant = "R290") {
  PartNode n = node(id, PartKind::Compressor);
  std::get<CompressorData>(n.data).refrigerant = refrigerant;
  return n;
}

PartEdge edge(const std::string& source, const std::string& target,
              const std::string& sourceHandle = "out", const std::string& targetHandle = "in") {
  PartEdge e;
  e.id = "e:" + source + ":" + sourceHandle + "->" + target + ":" + targetHandle;
  e.source = source;
  e.target = target;
  e.sourceHandle = sourceHandle;
  e.targetHandle = targetHandle;
  return e;
}

struct Graph {
  std::vector<PartNode> nodes;
  std::vector<PartEdge> edges;
  std::string discharge;
  std::string liquid;
  std::string twoPhase;
  std::string suction;
};

/// A minimal valid single loop: comp → cond → txv → evap → comp.
Graph singleLoopGraph() {
  Graph g;
  g.nodes = {compressor("compressor-1"), node("condenser-1", PartKind::Condenser),
             node("txv-1", PartKind::Txv), node("evaporator-1", PartKind::Evaporator)};
  g.edges = {
      edge("compressor-1", "condenser-1"),  // discharge
      edge("condenser-1", "txv-1"),         // liquid
      edge("txv-1", "evaporator-1"),        // twoPhase
      edge("evaporator-1", "compressor-1"), // suction
  };
  g.discharge = g.edges[0].id;
  g.liquid = g.edges[1].id;
  g.twoPhase = g.edges[2].id;
  g.suction = g.edges[3].id;
  return g;
}

// ---------------------------------------------------------------------------
// Mocked cycle result (bindings.test.ts:90-159)
// ---------------------------------------------------------------------------

StatePoint sp(const std::string& id, double T, double P) {
  StatePoint p;
  p.id = id;
  p.label = id;
  p.P = P;
  p.T = T;
  p.h = 0;
  p.s = 0;
  p.rho = 1;
  p.quality = std::nullopt;  // web quality: null
  return p;
}

struct LoopOverrides {
  std::string loopId{"compressor-1"};
  std::string refrigerant{"R290"};
  double Pe{3e5};
  double Pc{15e5};
  double Te{260};
  double suctionSuperheat{7};
  double T1{270};  // suction (Te + SH landing, after suction gain)
  double T2{360};  // discharge (hot)
  double T3{310};  // condenser outlet (subcooled)
  double T4{258};  // evaporator inlet (flash)
  std::optional<double> TevapOut;
  double massFlow{0.02};
  std::optional<double> P1;
  std::optional<double> P2;
  bool withLineDrops{false};
};

/// A LoopResult with controllable state-point temperatures for the binding.
LoopResult mockLoop(const LoopOverrides& o = {}) {
  LoopResult loop;
  loop.loopId = o.loopId;
  loop.refrigerant = o.refrigerant;
  loop.Pe = o.Pe;
  loop.Pc = o.Pc;
  loop.Te = o.Te;
  loop.Tc = 315;
  loop.massFlow = o.massFlow;
  loop.Qevap = 1000;
  loop.Qcond = 1300;
  loop.Wcomp = 300;
  loop.COP = 3.3;
  loop.pressureRatio = o.Pc / o.Pe;
  loop.dischargeT = o.T2;
  loop.suctionSuperheat = o.suctionSuperheat;
  loop.subcooling = 5;
  loop.statePoints = {sp("1", o.T1, o.Pe), sp("2", o.T2, o.Pc), sp("3", o.T3, o.Pc),
                      sp("4", o.T4, o.Pe)};
  if (o.P1.has_value()) loop.P1 = o.P1;
  if (o.P2.has_value()) loop.P2 = o.P2;
  if (o.TevapOut.has_value()) loop.TevapOut = o.TevapOut;
  if (o.withLineDrops) {
    LineDrops drops;
    drops.suction = 1000;
    drops.discharge = 2000;
    drops.liquid = 500;
    drops.twoPhase = 300;
    loop.lineDrops = drops;
  }
  return loop;
}

/// mockLoop with a field patch (the compile_test partWith idiom — designated initializers
/// trip -Wmissing-field-initializers under -Wextra).
template <typename F>
LoopResult mockLoopWith(F patch) {
  LoopOverrides o;
  patch(o);
  return mockLoop(o);
}

SystemResult mockResult(std::vector<LoopResult> loops, bool ok = true) {
  SystemResult r;
  r.ok = ok;
  r.loops = std::move(loops);
  r.netCapacity = 1000;
  r.systemCOP = 3.3;
  r.iterations = 5;
  r.residual = 1e-9;
  return r;
}

bool segEquals(const OrderedRecord<EdgeSegment>& seg, const std::string& edgeId,
               const std::string& loopId, SegmentRole role) {
  const EdgeSegment* es = seg.find(edgeId);
  return es != nullptr && es->loopId == loopId && es->segment == role;
}

}  // namespace

int main() {
  // ===========================================================================
  // segments.ts — classifyEdges
  // ===========================================================================

  {
    // 'maps each hop of a single loop to its segment, keyed by edge id'
    const Graph g = singleLoopGraph();
    const OrderedRecord<EdgeSegment> seg = classifyEdges(g.nodes, g.edges);
    check(segEquals(seg, g.discharge, "compressor-1", SegmentRole::Discharge),
          "classifyEdges: discharge hop");
    check(segEquals(seg, g.liquid, "compressor-1", SegmentRole::Liquid),
          "classifyEdges: liquid hop");
    check(segEquals(seg, g.twoPhase, "compressor-1", SegmentRole::TwoPhase),
          "classifyEdges: twoPhase hop");
    check(segEquals(seg, g.suction, "compressor-1", SegmentRole::Suction),
          "classifyEdges: suction hop");
    check(seg.size() == 4, "classifyEdges: exactly 4 entries");
  }

  {
    // 'uses the compressor node id as loopId (matches LoopResult.loopId)'
    const std::vector<PartNode> nodes = {compressor("compressor-7"),
                                         node("condenser-1", PartKind::Condenser),
                                         node("captube-1", PartKind::Captube),
                                         node("coldplate-1", PartKind::Coldplate)};
    const std::vector<PartEdge> edges = {
        edge("compressor-7", "condenser-1"), edge("condenser-1", "captube-1"),
        edge("captube-1", "coldplate-1"), edge("coldplate-1", "compressor-7")};
    const OrderedRecord<EdgeSegment> seg = classifyEdges(nodes, edges);
    for (const auto& [edgeId, es] : seg) {
      check(es.loopId == "compressor-7", "classifyEdges: loopId is the compressor id (" +
                                             edgeId + ")");
    }
    // cap tube is an expansion device too — liquid feeds it, twoPhase leaves it.
    check(segEquals(seg, edges[1].id, "compressor-7", SegmentRole::Liquid),
          "classifyEdges: liquid feeds the cap tube");
    check(segEquals(seg, edges[2].id, "compressor-7", SegmentRole::TwoPhase),
          "classifyEdges: twoPhase leaves the cap tube");
  }

  {
    // 'returns an empty map for a graph that does not compile'
    // Missing expansion device → compileGraph returns spec: null.
    const std::vector<PartNode> nodes = {compressor("compressor-1"),
                                         node("condenser-1", PartKind::Condenser),
                                         node("evaporator-1", PartKind::Evaporator)};
    const std::vector<PartEdge> edges = {edge("compressor-1", "condenser-1"),
                                         edge("condenser-1", "evaporator-1"),
                                         edge("evaporator-1", "compressor-1")};
    check(classifyEdges(nodes, edges).empty(), "classifyEdges: non-compiling graph -> empty");
  }

  {
    // 'does not classify a dangling edge not on any loop'
    Graph g = singleLoopGraph();
    g.nodes.push_back(node("condenser-9", PartKind::Condenser));
    g.nodes.push_back(node("txv-9", PartKind::Txv));
    const PartEdge stray = edge("condenser-9", "txv-9");
    g.edges.push_back(stray);
    const OrderedRecord<EdgeSegment> seg = classifyEdges(g.nodes, g.edges);
    check(seg.find(stray.id) == nullptr, "classifyEdges: stray edge not classified");
    check(seg.size() == 4, "classifyEdges: only the loop's 4 edges classified");
  }

  {
    // 'classifies a cascade: two loops through one HX, each hop tagged to its compressor'
    const std::vector<PartNode> nodes = {
        compressor("compressor-lo"),       compressor("compressor-hi", "R507A"),
        node("cascadehx-1", PartKind::Cascadehx), node("txv-lo", PartKind::Txv),
        node("evaporator-1", PartKind::Evaporator), node("condenser-1", PartKind::Condenser),
        node("txv-hi", PartKind::Txv)};
    const std::vector<PartEdge> edges = {
        // low stage
        edge("compressor-lo", "cascadehx-1", "out", "hot-in"),  // discharge (lo)
        edge("cascadehx-1", "txv-lo", "hot-out", "in"),         // liquid (lo)
        edge("txv-lo", "evaporator-1"),                         // twoPhase (lo)
        edge("evaporator-1", "compressor-lo"),                  // suction (lo)
        // high stage
        edge("compressor-hi", "condenser-1"),                   // discharge (hi)
        edge("condenser-1", "txv-hi"),                          // liquid (hi)
        edge("txv-hi", "cascadehx-1", "out", "cold-in"),        // twoPhase (hi)
        edge("cascadehx-1", "compressor-hi", "cold-out", "in"), // suction (hi)
    };
    const OrderedRecord<EdgeSegment> seg = classifyEdges(nodes, edges);

    check(segEquals(seg, edges[0].id, "compressor-lo", SegmentRole::Discharge),
          "cascade: discharge (lo)");
    check(segEquals(seg, edges[1].id, "compressor-lo", SegmentRole::Liquid),
          "cascade: liquid (lo)");
    check(segEquals(seg, edges[2].id, "compressor-lo", SegmentRole::TwoPhase),
          "cascade: twoPhase (lo)");
    check(segEquals(seg, edges[3].id, "compressor-lo", SegmentRole::Suction),
          "cascade: suction (lo)");

    check(segEquals(seg, edges[4].id, "compressor-hi", SegmentRole::Discharge),
          "cascade: discharge (hi)");
    check(segEquals(seg, edges[5].id, "compressor-hi", SegmentRole::Liquid),
          "cascade: liquid (hi)");
    check(segEquals(seg, edges[6].id, "compressor-hi", SegmentRole::TwoPhase),
          "cascade: twoPhase (hi)");
    check(segEquals(seg, edges[7].id, "compressor-hi", SegmentRole::Suction),
          "cascade: suction (hi)");
    check(seg.size() == 8, "cascade: 8 classified edges");
  }

  // ===========================================================================
  // liveValues.ts — liveEdgeValues
  // ===========================================================================

  const Graph g = singleLoopGraph();
  const OrderedRecord<EdgeSegment> edgeSegments = classifyEdges(g.nodes, g.edges);

  {
    // 'maps each segment to its named state point (2/3/4/1)'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.T1 = 270;
      o.T2 = 360;
      o.T3 = 310;
      o.T4 = 258;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    check(b.segments.find(g.discharge) != nullptr &&
              b.segments.find(g.discharge)->tPoint == 360,
          "liveEdgeValues: discharge tPoint '2'");
    check(b.segments.find(g.liquid) != nullptr && b.segments.find(g.liquid)->tPoint == 310,
          "liveEdgeValues: liquid tPoint '3'");
    check(b.segments.find(g.twoPhase) != nullptr && b.segments.find(g.twoPhase)->tPoint == 258,
          "liveEdgeValues: twoPhase tPoint '4'");
    check(b.segments.find(g.suction) != nullptr && b.segments.find(g.suction)->tPoint == 270,
          "liveEdgeValues: suction tPoint '1'");
  }

  {
    // 'paints the suction line as a gradient TevapOut → T1' — a 4 K suction heat gain
    // separates them: TevapOut = 259, T1 = 263 (suctionSuperheat honors SH = T1 − Te).
    const SystemResult res = mockResult(
        {mockLoopWith([](LoopOverrides& o) {
          o.Te = 251;
          o.suctionSuperheat = 263 - 251;
          o.T1 = 263;
          o.TevapOut = 259;
        })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    const SegmentLive* suc = b.segments.find(g.suction);
    check(suc != nullptr, "suction gradient: segment present");
    if (suc != nullptr) {
      check(suc->tStart == 259, "suction gradient: tStart = TevapOut (real outlet)");
      check(suc->tEnd == 263, "suction gradient: tEnd = state 1 (after the heat gain)");
      check(suc->tEnd - suc->tStart > 3, "suction gradient: a real painted span");
    }
  }

  {
    // 'regression: never reconstructs the outlet as Te + suctionSuperheat (≡ T1)'
    const SystemResult flatRes =
        mockResult({mockLoopWith([](LoopOverrides& o) {
          o.Te = 251;
          o.suctionSuperheat = 12;
          o.T1 = 263;
        })});
    const SegmentLive* flatSeg =
        liveEdgeValues(&flatRes, edgeSegments, false).segments.find(g.suction);
    check(flatSeg != nullptr && flatSeg->tStart == 263,
          "no-TevapOut: outlet genuinely IS state 1 (tStart)");
    check(flatSeg != nullptr && flatSeg->tEnd == 263, "no-TevapOut: flat at T1 (tEnd)");

    // With lines active the engine exports TevapOut; the same invariant-true loop must now
    // paint the TevapOut → T1 span instead of collapsing to T1.
    const SystemResult gainedRes = mockResult(
        {mockLoopWith([](LoopOverrides& o) {
          o.Te = 251;
          o.suctionSuperheat = 12;
          o.T1 = 263;
          o.TevapOut = 259;
        })});
    const SegmentLive* seg =
        liveEdgeValues(&gainedRes, edgeSegments, false).segments.find(g.suction);
    check(seg != nullptr && seg->tStart != seg->tEnd, "TevapOut: gradient not collapsed");
    check(seg != nullptr && seg->tStart == 259, "TevapOut: tStart is the exported outlet");
  }

  {
    // 'paints discharge/liquid/twoPhase as flat gradients at their state'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.T2 = 360;
      o.T3 = 310;
      o.T4 = 258;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    const SegmentLive* d = b.segments.find(g.discharge);
    const SegmentLive* l = b.segments.find(g.liquid);
    const SegmentLive* t = b.segments.find(g.twoPhase);
    check(d != nullptr && d->tStart == 360 && d->tEnd == 360, "flat gradient: discharge at T2");
    check(l != nullptr && l->tStart == 310 && l->tEnd == 310, "flat gradient: liquid at T3");
    check(t != nullptr && t->tStart == 258 && t->tEnd == 258, "flat gradient: twoPhase at T4");
  }

  {
    // 'reports segment pressure, preferring flange P1/P2 when present'
    const SystemResult res =
        mockResult({mockLoopWith([](LoopOverrides& o) {
          o.Pe = 3e5;
          o.Pc = 15e5;
          o.P1 = 2.9e5;
          o.P2 = 15.2e5;
        })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    check(b.segments.find(g.discharge)->pressure == 15.2e5, "pressure: discharge = P2");
    check(b.segments.find(g.suction)->pressure == 2.9e5, "pressure: suction = P1");
    check(b.segments.find(g.liquid)->pressure == 15e5, "pressure: liquid = Pc");
    check(b.segments.find(g.twoPhase)->pressure == 3e5, "pressure: twoPhase = Pe");
  }

  {
    // 'falls back to Pe/Pc when no flange pressures were reported'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.Pe = 3e5;
      o.Pc = 15e5;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    check(b.segments.find(g.discharge)->pressure == 15e5, "pressure fallback: discharge = Pc");
    check(b.segments.find(g.suction)->pressure == 3e5, "pressure fallback: suction = Pe");
  }

  {
    // 'carries mass flow and per-segment line drops onto every edge'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.massFlow = 0.031;
      o.withLineDrops = true;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    for (const auto& [edgeId, s] : b.segments) {
      check(s.massFlow == 0.031, "line drops: massFlow on " + edgeId);
    }
    check(b.segments.find(g.suction)->pressureDrop == std::optional<double>(1000),
          "line drops: suction 1000");
    check(b.segments.find(g.discharge)->pressureDrop == std::optional<double>(2000),
          "line drops: discharge 2000");
    check(b.segments.find(g.liquid)->pressureDrop == std::optional<double>(500),
          "line drops: liquid 500");
    check(b.segments.find(g.twoPhase)->pressureDrop == std::optional<double>(300),
          "line drops: twoPhase 300");
  }

  {
    // 'omits pressureDrop when the solve reported no line drops'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.withLineDrops = false;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    check(!b.segments.find(g.suction)->pressureDrop.has_value(),
          "no line drops: pressureDrop absent");
  }

  {
    // 'computes a per-loop temperature range spanning all state points'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.Te = 260;
      o.suctionSuperheat = 7;
      o.T1 = 270;
      o.T2 = 360;
      o.T3 = 310;
      o.T4 = 258;
    })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    const LoopTempRange* r = b.ranges.find("compressor-1");
    // min over {T1,T2,T3,T4, evap outlet (= T1 without TevapOut)} = T4 258; max = T2 360
    check(r != nullptr && r->tMin == 258 && r->tMax == 360, "range: {258, 360}");
  }

  {
    // 'includes TevapOut in the per-loop range when it extends the span'
    const SystemResult res = mockResult(
        {mockLoopWith([](LoopOverrides& o) {
          o.T1 = 270;
          o.T2 = 360;
          o.T3 = 310;
          o.T4 = 258;
          o.TevapOut = 255;
        })});
    const LiveBinding b = liveEdgeValues(&res, edgeSegments, false);
    const LoopTempRange* r = b.ranges.find("compressor-1");
    check(r != nullptr && r->tMin == 255 && r->tMax == 360, "range with TevapOut: {255, 360}");
  }

  {
    // 'passes cycleStale straight through'
    const SystemResult res = mockResult({mockLoop()});
    check(liveEdgeValues(&res, edgeSegments, true).stale, "stale: true passes through");
    check(!liveEdgeValues(&res, edgeSegments, false).stale, "stale: false passes through");
  }

  {
    // 'emits nothing for a null or failed result'
    check(liveEdgeValues(nullptr, edgeSegments, false).segments.empty(),
          "null result: no segments");
    SystemResult failed = mockResult({}, false);
    failed.error = "no convergence";
    check(liveEdgeValues(&failed, edgeSegments, false).segments.empty(),
          "failed result: no segments");
  }

  {
    // 'skips edges whose loop is absent from the result'
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.loopId = "compressor-other";
    })});
    check(liveEdgeValues(&res, edgeSegments, false).segments.empty(),
          "absent loop: none of the single-loop edges belong to compressor-other");
  }

  // ===========================================================================
  // liveValues.ts — partTint
  // ===========================================================================

  {
    const LoopResult loop = mockLoopWith([](LoopOverrides& o) {
      o.T1 = 270;
      o.T2 = 360;
      o.T3 = 310;
      o.T4 = 258;
    });

    // 'tints the condenser at the mean of discharge (2) and outlet (3)'
    check(partTint(PartKind::Condenser, &loop) == (360.0 + 310.0) / 2,
          "partTint: condenser = mean(T2, T3)");

    // 'tints the evaporator/cold plate at the mean of inlet (4) and outlet (1)'
    check(partTint(PartKind::Evaporator, &loop) == (258.0 + 270.0) / 2,
          "partTint: evaporator = mean(T4, T1)");
    check(partTint(PartKind::Coldplate, &loop) == (258.0 + 270.0) / 2,
          "partTint: coldplate = mean(T4, T1)");

    // 'tints the compressor at the discharge state, expansion at the liquid state'
    check(partTint(PartKind::Compressor, &loop) == 360, "partTint: compressor = T2");
    check(partTint(PartKind::Txv, &loop) == 310, "partTint: txv = T3");
    check(partTint(PartKind::Captube, &loop) == 310, "partTint: captube = T3");

    // 'returns NaN when the part has no solved loop'
    check(std::isnan(partTint(PartKind::Condenser, nullptr)),
          "partTint: no solved loop -> NaN");
  }

  // ===========================================================================
  // resolvePartTints — the useLiveBinding join flattened to data (a0e3f3c)
  // ===========================================================================

  {
    // Single loop solved: every loop node present, keyed in nodes order, tint per the web
    // tintFor semantics and range = the loop's colormap range.
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.T1 = 270;
      o.T2 = 360;
      o.T3 = 310;
      o.T4 = 258;
    })});
    const OrderedRecord<PartTintInfo> tints =
        resolvePartTints(g.nodes, g.edges, edgeSegments, &res);
    check(tints.size() == 4, "resolvePartTints: all four loop nodes present");
    const std::vector<std::string> expectedOrder = {"compressor-1", "condenser-1", "txv-1",
                                                    "evaporator-1"};
    std::size_t i = 0;
    for (const auto& [nodeId, info] : tints) {
      (void)info;
      check(i < expectedOrder.size() && nodeId == expectedOrder[i],
            "resolvePartTints: keyed in nodes order (" + nodeId + ")");
      i++;
    }
    const PartTintInfo* comp = tints.find("compressor-1");
    const PartTintInfo* cond = tints.find("condenser-1");
    const PartTintInfo* txv = tints.find("txv-1");
    const PartTintInfo* evap = tints.find("evaporator-1");
    check(comp != nullptr && comp->tintK == 360, "resolvePartTints: compressor tint T2");
    check(cond != nullptr && cond->tintK == (360.0 + 310.0) / 2,
          "resolvePartTints: condenser tint mean(T2, T3)");
    check(txv != nullptr && txv->tintK == 310, "resolvePartTints: txv tint T3");
    check(evap != nullptr && evap->tintK == (258.0 + 270.0) / 2,
          "resolvePartTints: evaporator tint mean(T4, T1)");
    for (const auto& [nodeId, info] : tints) {
      check(info.range.tMin == 258 && info.range.tMax == 360,
            "resolvePartTints: loop range {258, 360} on " + nodeId);
    }
  }

  {
    // No result / failed result → every node ABSENT (authored base color).
    check(resolvePartTints(g.nodes, g.edges, edgeSegments, nullptr).empty(),
          "resolvePartTints: null result -> empty");
    SystemResult failed = mockResult({}, false);
    failed.error = "no convergence";
    check(resolvePartTints(g.nodes, g.edges, edgeSegments, &failed).empty(),
          "resolvePartTints: failed result -> empty");
  }

  {
    // Loop absent from the result → its nodes ABSENT.
    const SystemResult res = mockResult({mockLoopWith([](LoopOverrides& o) {
      o.loopId = "compressor-other";
    })});
    check(resolvePartTints(g.nodes, g.edges, edgeSegments, &res).empty(),
          "resolvePartTints: unsolved loop -> nodes absent");
  }

  {
    // Nodes outside any classified loop are ABSENT even when the loop solved.
    Graph gg = singleLoopGraph();
    gg.nodes.push_back(node("condenser-9", PartKind::Condenser));
    gg.nodes.push_back(node("txv-9", PartKind::Txv));
    gg.edges.push_back(edge("condenser-9", "txv-9"));
    const OrderedRecord<EdgeSegment> es = classifyEdges(gg.nodes, gg.edges);
    const SystemResult res = mockResult({mockLoop()});
    const OrderedRecord<PartTintInfo> tints = resolvePartTints(gg.nodes, gg.edges, es, &res);
    check(tints.size() == 4, "resolvePartTints: orphan nodes absent");
    check(tints.find("condenser-9") == nullptr && tints.find("txv-9") == nullptr,
          "resolvePartTints: stray-edge endpoints absent");
  }

  {
    // Cascade join: each node tinted from ITS loop's result; the shared HX belongs to the
    // loop whose classified edge names it LAST (the web Map.set overwrite — the high stage,
    // since spec.loops = [low, high]) and tints at the mid of that loop's range.
    const std::vector<PartNode> nodes = {
        compressor("compressor-lo"),       compressor("compressor-hi", "R507A"),
        node("cascadehx-1", PartKind::Cascadehx), node("txv-lo", PartKind::Txv),
        node("evaporator-1", PartKind::Evaporator), node("condenser-1", PartKind::Condenser),
        node("txv-hi", PartKind::Txv)};
    const std::vector<PartEdge> edges = {
        edge("compressor-lo", "cascadehx-1", "out", "hot-in"),
        edge("cascadehx-1", "txv-lo", "hot-out", "in"),
        edge("txv-lo", "evaporator-1"),
        edge("evaporator-1", "compressor-lo"),
        edge("compressor-hi", "condenser-1"),
        edge("condenser-1", "txv-hi"),
        edge("txv-hi", "cascadehx-1", "out", "cold-in"),
        edge("cascadehx-1", "compressor-hi", "cold-out", "in"),
    };
    const OrderedRecord<EdgeSegment> es = classifyEdges(nodes, edges);
    // lo: range {228, 320} (evap outlet = T1 = 230); hi: defaults, range {258, 360}.
    const SystemResult res = mockResult(
        {mockLoopWith([](LoopOverrides& o) {
          o.loopId = "compressor-lo";
          o.T1 = 230;
          o.T2 = 320;
          o.T3 = 280;
          o.T4 = 228;
        }),
         mockLoopWith([](LoopOverrides& o) { o.loopId = "compressor-hi"; })});
    const OrderedRecord<PartTintInfo> tints = resolvePartTints(nodes, edges, es, &res);
    check(tints.size() == 7, "cascade join: all seven nodes present");

    const PartTintInfo* lo = tints.find("compressor-lo");
    check(lo != nullptr && lo->tintK == 320 && lo->range.tMin == 228 && lo->range.tMax == 320,
          "cascade join: compressor-lo tints from the low loop");
    const PartTintInfo* evap = tints.find("evaporator-1");
    check(evap != nullptr && evap->tintK == (228.0 + 230.0) / 2,
          "cascade join: evaporator tints mean(T4, T1) of the low loop");
    const PartTintInfo* txvLo = tints.find("txv-lo");
    check(txvLo != nullptr && txvLo->tintK == 280, "cascade join: txv-lo tints T3 (lo)");

    const PartTintInfo* hi = tints.find("compressor-hi");
    check(hi != nullptr && hi->tintK == 360 && hi->range.tMin == 258 && hi->range.tMax == 360,
          "cascade join: compressor-hi tints from the high loop");
    const PartTintInfo* cond = tints.find("condenser-1");
    check(cond != nullptr && cond->tintK == (360.0 + 310.0) / 2,
          "cascade join: condenser tints mean(T2, T3) of the high loop");
    const PartTintInfo* txvHi = tints.find("txv-hi");
    check(txvHi != nullptr && txvHi->tintK == 310, "cascade join: txv-hi tints T3 (hi)");

    // The HX bridges both loops; the join pins it to the HIGH stage (last classified edge
    // wins) and partTint gives the mid of that loop's range.
    const PartTintInfo* hx = tints.find("cascadehx-1");
    check(hx != nullptr && hx->tintK == (258.0 + 360.0) / 2,
          "cascade join: HX tints mid of the high loop's range");
    check(hx != nullptr && hx->range.tMin == 258 && hx->range.tMax == 360,
          "cascade join: HX carries the high loop's range");
  }

  return exitCode();
}
