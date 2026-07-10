// ============================================================================================
// tubes/deckHeights.cpp — 1:1 port of src/ui/workshop/tubes/deckHeights.ts (58 lines), lane
// R2. Z-layered tube decks: one deck height per (segment role, loop) so auto-routed tubes
// that cross in plan view pass OVER each other. Layer order follows bench practice: liquid
// lowest, twoPhase, suction, then discharge on top; loops offset within a role layer by
// first-seen order of their loop ids in EDGE ITERATION ORDER (golden-relevant).
//
// DOUBLE precision, fold order verbatim. Strict SI: meters.
// ============================================================================================
#include "cryo/app/tubes/deckHeights.hpp"

#include "cryo/app/tubes/defaultRoute.hpp"      // kDeckHeight
#include "cryo/app/workshop/workshop_live.hpp"  // classifyEdges

namespace cryo::app::tubes {

namespace {

// ROLE_LAYER (web :23-28): liquid 0, twoPhase 1, suction 2, discharge 3.
int roleLayer(workshop::SegmentRole r) {
  switch (r) {
    case workshop::SegmentRole::Liquid: return 0;
    case workshop::SegmentRole::TwoPhase: return 1;
    case workshop::SegmentRole::Suction: return 2;
    case workshop::SegmentRole::Discharge: return 3;
  }
  return 0;
}

}  // namespace

// web :34-58. Edges outside a valid loop fall back to kDeckHeight.
OrderedRecord<double> assignDeckHeights(const std::vector<PartNode>& nodes,
                                        const std::vector<PartEdge>& edges) {
  const OrderedRecord<workshop::EdgeSegment> segments = workshop::classifyEdges(nodes, edges);

  // Stable loop ordering: first appearance in edge iteration order (web :41-45).
  OrderedRecord<int> loopOrder;
  for (const PartEdge& edge : edges) {
    const workshop::EdgeSegment* seg = segments.find(edge.id);
    if (seg != nullptr && !loopOrder.contains(seg->loopId)) {
      loopOrder.upsert(seg->loopId, static_cast<int>(loopOrder.size()));
    }
  }

  OrderedRecord<double> decks;
  for (const PartEdge& edge : edges) {
    const workshop::EdgeSegment* seg = segments.find(edge.id);
    if (seg == nullptr) {
      decks.upsert(edge.id, kDeckHeight);
    } else {
      const int* loopIdx = loopOrder.find(seg->loopId);
      decks.upsert(edge.id, kDeckHeight + roleLayer(seg->segment) * kLayerStep +
                                (loopIdx != nullptr ? *loopIdx : 0) * kLoopStep);
    }
  }
  return decks;
}

}  // namespace cryo::app::tubes
