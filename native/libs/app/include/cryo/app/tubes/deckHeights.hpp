// ============================================================================================
// cryo/app/tubes/deckHeights.hpp — 1:1 mirror of src/ui/workshop/tubes/deckHeights.ts (58
// lines). N8.0 [F] contract; lane R2 implements src/tubes/deckHeights.cpp.
//
// One deck height per (segment role, loop): liquid 0, twoPhase 1, suction 2, discharge 3
// (ROLE_LAYER); deck = kDeckHeight + role·LAYER_STEP + loopIndex·LOOP_STEP. Loop order =
// FIRST APPEARANCE of the loop id in EDGE ITERATION ORDER (golden-relevant). Edges without a
// classified segment fall back to kDeckHeight. Depends on workshop_live's classifyEdges.
// LAYER_STEP = 0.06, LOOP_STEP = 0.03.
// ============================================================================================
#pragma once

#include <vector>

#include "cryo/app/graph_types.hpp"
#include "cryo/app/workshop_state.hpp"

namespace cryo::app::tubes {

inline constexpr double kLayerStep = 0.06;
inline constexpr double kLoopStep = 0.03;

/// Deck height per edge id, in edges order (OrderedRecord mirrors the web Record's
/// edge-iteration insertion order).
OrderedRecord<double> assignDeckHeights(const std::vector<PartNode>& nodes,
                                        const std::vector<PartEdge>& edges);

}  // namespace cryo::app::tubes
