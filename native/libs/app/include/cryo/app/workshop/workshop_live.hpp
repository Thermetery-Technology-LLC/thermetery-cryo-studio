// ============================================================================================
// cryo/app/workshop/workshop_live.hpp — 1:1 mirror of src/ui/workshop/bindings/segments.ts
// (140 lines) + liveValues.ts (268 lines) + the useLiveBinding join (77 lines). N8.0 [F]
// contract; lane R2 implements src/workshop/workshop_live.cpp.
//
// classifyEdges (segments.ts): REPLAYS compile's closed loop walk — compileGraph(nodes,
// edges) must produce a spec (else empty map); per loop (loop id = compressor node id),
// follow out→in edges from the compressor (outEdges keyed "source::handle", handle default
// "out", FIRST edge per key wins, source handle must be a registered output); four-hop rule:
// src compressor → discharge; tgt compressor → suction; tgt expansion (txv/captube) →
// liquid; src expansion → twoPhase; anything else bails defensively. cascadehx out-handle
// for an in-handle: "hot-in" → "hot-out" else "cold-out". Iteration guard nodeCount + 1.
//
// liveEdgeValues (liveValues.ts): per classified edge whose loop solved — gradient
// {discharge: (T2, T2), liquid: (T3, T3), twoPhase: (T4, T4), suction: (TevapOut, T1)};
// TevapOut falls back to T1 when absent/non-finite (NEVER reconstruct as Te + superheat —
// that is algebraically T1); tPoint per role = T of state '2'/'3'/'4'/'1'; pressure =
// {discharge: P2 ?? Pc, liquid: Pc, twoPhase: Pe, suction: P1 ?? Pe}; massFlow (finite else
// 0); pressureDrop = lineDrops[role] iff lineDrops present. ranges: per-loop finite
// [tMin, tMax] over T1/T2/T3/T4/TevapOut (absent when none finite). stale threads through.
//
// partTint (liveValues.ts:244-268): condenser mean(T2, T3); evaporator/coldplate mean(T4,
// T1); compressor T2; txv/captube T3; cascadehx mid of the loop range; no loop → NaN. mean
// falls back to the finite operand when one side is NaN.
//
// The useLiveBinding node→loop join: both endpoints of every classified edge belong to that
// edge's loop (loopOfNode map, insertion irrelevant — lookup only).
// ============================================================================================
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop_state.hpp"
#include "cryo/types.hpp"  // SystemResult, LoopResult

namespace cryo::app::workshop {

enum class SegmentRole : uint8_t { Suction, Discharge, Liquid, TwoPhase };

inline constexpr const char* toString(SegmentRole r) {
  switch (r) {
    case SegmentRole::Suction: return "suction";
    case SegmentRole::Discharge: return "discharge";
    case SegmentRole::Liquid: return "liquid";
    case SegmentRole::TwoPhase: return "twoPhase";
  }
  return "suction";
}

struct EdgeSegment {
  std::string loopId;  ///< compressor node id of the owning loop
  SegmentRole segment{SegmentRole::Suction};
};

/// Edge id → segment binding, in classification emission order (edges absent from any valid
/// loop are absent from the record — callers treat missing as "no live segment").
OrderedRecord<EdgeSegment> classifyEdges(const std::vector<PartNode>& nodes,
                                         const std::vector<PartEdge>& edges);

struct SegmentLive {
  std::string loopId;
  SegmentRole segment{SegmentRole::Suction};
  double tStart{0};
  double tEnd{0};
  double tPoint{0};
  double pressure{0};
  double massFlow{0};
  std::optional<double> pressureDrop;
};

struct LoopTempRange {
  double tMin{0};
  double tMax{0};
};

struct LiveBinding {
  OrderedRecord<SegmentLive> segments;   ///< keyed by edge id
  OrderedRecord<LoopTempRange> ranges;   ///< keyed by loop id
  bool stale{false};
};

LiveBinding liveEdgeValues(const SystemResult* result,
                           const OrderedRecord<EdgeSegment>& edgeSegments, bool stale);

/// Part-body tint temperature, K; NaN when the loop didn't solve.
double partTint(PartKind kind, const LoopResult* loop);

/// Pre-resolved per-node tint + range — the useLiveBinding tintFor/rangeFor join flattened
/// to data so buildSceneList consumes structs only (no cross-module calls at scene time).
struct PartTintInfo {
  double tintK{0};  ///< NaN ⇒ neutral (no live data)
  LoopTempRange range{};  ///< the loop's colormap normalization range
};

/// The useLiveBinding node→loop join (both endpoints of a classified edge belong to that
/// edge's loop) + partTint + ranges lookup, keyed by node id in nodes order. Nodes without
/// a solved loop are ABSENT (callers treat missing as "authored base color"). R2 implements;
/// the workshop view / --dump-workshop call it and hand the record to SceneInputs.
OrderedRecord<PartTintInfo> resolvePartTints(const std::vector<PartNode>& nodes,
                                             const std::vector<PartEdge>& edges,
                                             const OrderedRecord<EdgeSegment>& edgeSegments,
                                             const SystemResult* result);

}  // namespace cryo::app::workshop
