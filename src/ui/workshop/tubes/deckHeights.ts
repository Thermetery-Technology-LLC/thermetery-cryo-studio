/**
 * Z-layered tube decks: one deck height per (segment role, loop) so auto-routed
 * tubes that cross in plan view pass OVER each other instead of intersecting.
 *
 * Layer order follows bench practice: liquid lowest, two-phase, suction, then
 * discharge on top (hot gas up high, away from hands and cold lines). Loops are
 * offset within a role layer by first-seen order of their loop ids in the
 * classification, so a cascade's two suction lines don't share a deck either.
 *
 * Separation: LAYER_STEP 0.06 m between roles, LOOP_STEP 0.03 m between loops
 * of the same role — the tightest possible pair of decks is 0.03 m apart,
 * comfortably more than one 7/8" tube diameter (0.0222 m), so two tubes at
 * adjacent decks can cross in plan view with clear daylight between them.
 * (Same-deck tubes are the same role of the same loop — a single edge — so
 * they cannot cross themselves at deck level by construction.)
 *
 * Strict SI: meters.
 */
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import { classifyEdges, type SegmentRole } from '../bindings/segments';
import { DECK_HEIGHT } from './defaultRoute';

const ROLE_LAYER: Record<SegmentRole, number> = {
  liquid: 0,
  twoPhase: 1,
  suction: 2,
  discharge: 3,
};

export const LAYER_STEP = 0.06;
export const LOOP_STEP = 0.03;

/** Deck height per edge id; edges outside a valid loop fall back to DECK_HEIGHT. */
export function assignDeckHeights(
  nodes: readonly PartNode[],
  edges: readonly PartEdge[],
): Record<string, number> {
  const segments = classifyEdges(nodes as PartNode[], edges as PartEdge[]);

  // Stable loop ordering: first appearance in edge iteration order.
  const loopOrder = new Map<string, number>();
  for (const edge of edges) {
    const seg = segments[edge.id];
    if (seg && !loopOrder.has(seg.loopId)) loopOrder.set(seg.loopId, loopOrder.size);
  }

  const decks: Record<string, number> = {};
  for (const edge of edges) {
    const seg = segments[edge.id];
    decks[edge.id] =
      seg === undefined
        ? DECK_HEIGHT
        : DECK_HEIGHT +
          ROLE_LAYER[seg.segment] * LAYER_STEP +
          (loopOrder.get(seg.loopId) ?? 0) * LOOP_STEP;
  }
  return decks;
}
