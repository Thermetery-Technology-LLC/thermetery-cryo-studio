// ============================================================================================
// workshop/workshop_live.cpp — 1:1 port of src/ui/workshop/bindings/segments.ts (140 lines)
// + liveValues.ts (268 lines) + the useLiveBinding node→loop join (77 lines), lane R2.
//
// classifyEdges adapts the authoritative compiler's edge-role trace. liveEdgeValues joins
// a SystemResult onto the classified edges; partTint picks the single body temperature;
// resolvePartTints flattens the useLiveBinding tintFor/rangeFor join to data (contract
// amendment a0e3f3c) so buildSceneList consumes structs only.
//
// DOUBLE precision, statement order verbatim (web line refs below). Strict SI: K, Pa, kg/s.
// ============================================================================================
#include "cryo/app/workshop/workshop_live.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <unordered_map>
#include <unordered_set>

#include "cryo/app/compile.hpp"

namespace cryo::app::workshop {

namespace {

const double kNaN = std::numeric_limits<double>::quiet_NaN();

}  // namespace

// segments.ts:69-91.
OrderedRecord<EdgeSegment> classifyEdges(const std::vector<PartNode>& nodes,
                                         const std::vector<PartEdge>& edges) {
  OrderedRecord<EdgeSegment> result;
  const CompileGraphTraceResult compiled = compileGraphWithTrace(nodes, edges);

  // The compiler owns traversal and validation; this layer only maps the neutral role enum.
  for (const auto& [edgeId, binding] : compiled.trace.edgeSegments) {
    SegmentRole role = SegmentRole::Suction;
    switch (binding.segment) {
      case GraphSegmentRole::Suction: role = SegmentRole::Suction; break;
      case GraphSegmentRole::Discharge: role = SegmentRole::Discharge; break;
      case GraphSegmentRole::Liquid: role = SegmentRole::Liquid; break;
      case GraphSegmentRole::TwoPhase: role = SegmentRole::TwoPhase; break;
    }
    result.upsert(edgeId, EdgeSegment{binding.loopId, role});
  }
  return result;
}

// --------------------------------------------------------------------------------------------
// State-point access (liveValues.ts:80-177)
// --------------------------------------------------------------------------------------------

namespace {

/// State point by id ('1','2','3','4') on a loop, or nullptr (liveValues.ts:80-82).
const StatePoint* point(const LoopResult& loop, const char* id) {
  for (const StatePoint& p : loop.statePoints) {
    if (p.id == id) return &p;
  }
  return nullptr;
}

/// Finite temperature of a state point, or NaN (liveValues.ts:85-88).
double pointT(const LoopResult& loop, const char* id) {
  const StatePoint* p = point(loop, id);
  return p != nullptr && std::isfinite(p->T) ? p->T : kNaN;
}

// Evaporator-outlet temperature (liveValues.ts:99-104): LoopResult.TevapOut when finite. It
// must NOT be reconstructed as Te + suctionSuperheat — report.ts defines suctionSuperheat at
// the compressor flange (T1 − Te), so that sum is algebraically T1 for every real LoopResult
// and would paint the suction gradient identically flat. Without TevapOut (v1 / no-lines
// result) the outlet genuinely IS state 1.
double evapOutletT(const LoopResult& loop) {
  if (loop.TevapOut.has_value() && std::isfinite(*loop.TevapOut)) {
    return *loop.TevapOut;
  }
  return pointT(loop, "1");
}

// The [Pe/Pc] segment pressure the tooltip shows; flange P1/P2 when present
// (liveValues.ts:107-118).
double segmentPressure(const LoopResult& loop, SegmentRole segment) {
  switch (segment) {
    case SegmentRole::Discharge: return loop.P2.has_value() ? *loop.P2 : loop.Pc;
    case SegmentRole::Liquid: return loop.Pc;
    case SegmentRole::TwoPhase: return loop.Pe;
    case SegmentRole::Suction: return loop.P1.has_value() ? *loop.P1 : loop.Pe;
  }
  return loop.Pe;
}

// The plan's single named state-point id per segment (liveValues.ts:121-132).
const char* pointIdFor(SegmentRole segment) {
  switch (segment) {
    case SegmentRole::Discharge: return "2";
    case SegmentRole::Liquid: return "3";
    case SegmentRole::TwoPhase: return "4";
    case SegmentRole::Suction: return "1";
  }
  return "1";
}

struct Gradient {
  double tStart{0};
  double tEnd{0};
};

// Gradient endpoints (tStart → tEnd, flow direction) for a segment (liveValues.ts:135-154).
Gradient gradient(const LoopResult& loop, SegmentRole segment) {
  const double t1 = pointT(loop, "1");
  const double t2 = pointT(loop, "2");
  const double t3 = pointT(loop, "3");
  const double t4 = pointT(loop, "4");
  switch (segment) {
    case SegmentRole::Discharge:
      // Compressor discharge (2) → condenser inlet (≈2). Flat at the hot state.
      return {t2, t2};
    case SegmentRole::Liquid:
      // Condenser outlet (3) → expansion inlet (≈3). Flat subcooled liquid.
      return {t3, t3};
    case SegmentRole::TwoPhase:
      // Expansion outlet (4) → evaporator inlet (≈4). Flat flash state.
      return {t4, t4};
    case SegmentRole::Suction:
      // Evaporator outlet (TevapOut) → compressor suction (1). Real gradient.
      return {evapOutletT(loop), t1};
  }
  return {t1, t1};
}

// Finite [min,max] over a loop's solved state-point temperatures + evap-outlet
// (liveValues.ts:161-177); nullopt when none finite.
std::optional<LoopTempRange> loopTempRange(const LoopResult& loop) {
  const double all[5] = {pointT(loop, "1"), pointT(loop, "2"), pointT(loop, "3"),
                         pointT(loop, "4"), evapOutletT(loop)};
  std::vector<double> ts;
  for (double t : all) {
    if (std::isfinite(t)) ts.push_back(t);
  }
  if (ts.empty()) return std::nullopt;
  double tMin = ts[0];
  double tMax = ts[0];
  for (double t : ts) {
    if (t < tMin) tMin = t;
    if (t > tMax) tMax = t;
  }
  return LoopTempRange{tMin, tMax};
}

// lineDrops[role] (liveValues.ts:218).
double dropFor(const LineDrops& drops, SegmentRole segment) {
  switch (segment) {
    case SegmentRole::Suction: return drops.suction;
    case SegmentRole::Discharge: return drops.discharge;
    case SegmentRole::Liquid: return drops.liquid;
    case SegmentRole::TwoPhase: return drops.twoPhase;
  }
  return drops.suction;
}

}  // namespace

// liveValues.ts:190-223.
LiveBinding liveEdgeValues(const SystemResult* result,
                           const OrderedRecord<EdgeSegment>& edgeSegments, bool stale) {
  LiveBinding out;
  out.stale = stale;  // threaded straight through (caller passes appStore.cycleStale)
  if (result == nullptr || !result->ok) return out;

  std::unordered_map<std::string, const LoopResult*> loopById;
  for (const LoopResult& l : result->loops) loopById[l.loopId] = &l;
  for (const LoopResult& loop : result->loops) {
    const std::optional<LoopTempRange> range = loopTempRange(loop);
    if (range.has_value()) out.ranges.upsert(loop.loopId, *range);
  }

  for (const auto& [edgeId, es] : edgeSegments) {
    const auto loopIt = loopById.find(es.loopId);
    if (loopIt == loopById.end()) continue;  // this loop didn't solve — leave the tube neutral
    const LoopResult& loop = *loopIt->second;
    const Gradient g = gradient(loop, es.segment);
    SegmentLive seg;
    seg.loopId = es.loopId;
    seg.segment = es.segment;
    seg.tStart = g.tStart;
    seg.tEnd = g.tEnd;
    seg.tPoint = pointT(loop, pointIdFor(es.segment));
    seg.pressure = segmentPressure(loop, es.segment);
    seg.massFlow = std::isfinite(loop.massFlow) ? loop.massFlow : 0;
    if (loop.lineDrops.has_value()) seg.pressureDrop = dropFor(*loop.lineDrops, es.segment);
    out.segments.upsert(edgeId, seg);
  }

  return out;
}

// liveValues.ts:244-268.
double partTint(PartKind kind, const LoopResult* loop) {
  if (loop == nullptr) return kNaN;
  const double t1 = pointT(*loop, "1");
  const double t2 = pointT(*loop, "2");
  const double t3 = pointT(*loop, "3");
  const double t4 = pointT(*loop, "4");
  // mean falls back to the finite operand when one side is NaN (web :250-251).
  const auto mean = [](double a, double b) {
    return std::isfinite(a) && std::isfinite(b) ? (a + b) / 2 : std::isfinite(a) ? a : b;
  };
  switch (kind) {
    case PartKind::Condenser:
      return mean(t2, t3);  // '2' → '3'
    case PartKind::Evaporator:
    case PartKind::Coldplate:
      return mean(t4, t1);  // '4' → '1'
    case PartKind::Compressor:
      return t2;
    case PartKind::Txv:
    case PartKind::Captube:
      return t3;
    case PartKind::Cascadehx: {
      const std::optional<LoopTempRange> r = loopTempRange(*loop);
      return r.has_value() ? (r->tMin + r->tMax) / 2 : kNaN;
    }
  }
  return kNaN;
}

// The useLiveBinding node→loop join flattened to data (useLiveBinding.ts:40-74; the a0e3f3c
// contract amendment). Both endpoints of every classified edge belong to that edge's loop;
// the web Map.set OVERWRITES, so for a node on two loops (the cascade HX) the LAST classified
// edge naming it wins — classification emission order is loop-by-loop, so the high stage
// claims the HX. Lookup only, insertion irrelevant.
OrderedRecord<PartTintInfo> resolvePartTints(const std::vector<PartNode>& nodes,
                                             const std::vector<PartEdge>& edges,
                                             const OrderedRecord<EdgeSegment>& edgeSegments,
                                             const SystemResult* result) {
  OrderedRecord<PartTintInfo> out;

  std::unordered_set<std::string> nodeIds;  // the web nodeById key set
  nodeIds.reserve(nodes.size());
  for (const PartNode& n : nodes) nodeIds.insert(n.id);

  std::unordered_map<std::string, std::string> loopOfNode;
  for (const auto& [edgeId, es] : edgeSegments) {
    const PartEdge* e = nullptr;
    for (const PartEdge& cand : edges) {  // web edges.find(x => x.id === edgeId)
      if (cand.id == edgeId) {
        e = &cand;
        break;
      }
    }
    if (e == nullptr) continue;
    if (nodeIds.count(e->source) != 0) loopOfNode[e->source] = es.loopId;
    if (nodeIds.count(e->target) != 0) loopOfNode[e->target] = es.loopId;
  }

  std::unordered_map<std::string, const LoopResult*> loopById;
  if (result != nullptr && result->ok) {
    for (const LoopResult& l : result->loops) loopById[l.loopId] = &l;
  }

  for (const PartNode& node : nodes) {
    const auto loopIdIt = loopOfNode.find(node.id);
    if (loopIdIt == loopOfNode.end()) continue;  // not on a classified loop → ABSENT
    const auto loopIt = loopById.find(loopIdIt->second);
    if (loopIt == loopById.end()) continue;  // loop didn't solve → ABSENT (authored color)
    const LoopResult& loop = *loopIt->second;
    PartTintInfo info;
    info.tintK = partTint(kindOf(node.data), &loop);
    const std::optional<LoopTempRange> range = loopTempRange(loop);
    // ranges[loopId] can only be absent when the loop has no finite state temperature — the
    // tint is then NaN (neutral) and the range is never consulted; pin the web EMPTY_RANGE
    // fallback {NaN, NaN} for that corner.
    info.range = range.has_value() ? *range : LoopTempRange{kNaN, kNaN};
    out.upsert(node.id, info);
  }
  return out;
}

}  // namespace cryo::app::workshop
