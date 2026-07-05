/**
 * Edge → refrigerant-segment classification (PLAN-v2 §2.6, §3.5) — pure, no
 * React, no three.js.
 *
 * Maps each graph edge that participates in a solved loop to
 *   { loopId, segment: 'discharge' | 'liquid' | 'twoPhase' | 'suction' }
 * so the tube layer can paint each routed tube with that segment's live state
 * (temperature gradient, flow direction, pressure). `loopId` is the compressor
 * node id (LoopResult.loopId === compressor node id — verified in compile.ts and
 * asserted by test), which is how a segment is joined to its LoopResult.
 *
 * HOP-ROLE REUSE (task requirement — do not duplicate compile.ts's rules): the
 * four hops of every valid loop are exactly the ones compile.ts assigns to
 * `LoopSpec.lines` in `classifyLoop`:
 *
 *     comp → rejecter        → discharge     (source is the compressor)
 *     rejecter → expansion   → liquid        (target is the expansion device)
 *     expansion → absorber   → twoPhase      (source is the expansion device)
 *     absorber → comp        → suction       (target is the compressor)
 *
 * (cascade maps identically, with the cascade HX in the rejecter/absorber
 * roles). We DERIVE segments from that authority rather than re-stating the loop
 * classification: `compileGraph` performs the single walk that validates the
 * graph and names each loop; here we only *replay the same closed walk* over the
 * edges to attach the segment role to the edge id. The role predicate for a hop
 * is read off the compressor / expansion-device endpoints — the same anchors
 * compile.ts uses — so a change to the loop topology rules lives in compile.ts,
 * not here. See `contractIssues` in the task report: compile.ts could export the
 * edge→segment map directly to remove even this replay.
 */
import type { SystemSpec } from '../../../engine/types';
import { compileGraph } from '../../builder/compile';
import { PART_PORTS, type PartEdge, type PartKind, type PartNode } from '../../../store/graphTypes';

/** One of the four refrigerant line segments a routed tube can carry. */
export type SegmentRole = 'suction' | 'discharge' | 'liquid' | 'twoPhase';

/** The segment binding for a single edge. */
export interface EdgeSegment {
  /** Compressor node id of the owning loop (LoopResult.loopId). */
  loopId: string;
  /** Which refrigerant line this edge carries. */
  segment: SegmentRole;
}

/** Expansion-device kinds — the liquid/twoPhase hinge (mirrors compile.ts). */
const EXPANSION_KINDS: readonly PartKind[] = ['txv', 'captube'];

/** The out-handle refrigerant leaves a node through, given the handle it entered. */
function outHandleFor(node: PartNode, inHandle: string): string {
  if (node.data.kind === 'cascadehx') return inHandle === 'hot-in' ? 'hot-out' : 'cold-out';
  return 'out';
}

/**
 * Classify every edge that lies on a valid loop into its segment role, keyed by
 * edge id. Edges not on a valid loop (dangling, orphaned, or in a graph that
 * doesn't compile) are simply absent from the map — callers treat a missing
 * entry as "no live segment" and fall back to a neutral tube.
 *
 * The result is derived by:
 *   1. `compileGraph(nodes, edges)` — the authoritative walk. A valid `spec`
 *      means every loop closed; `spec.loops[i].id` is the compressor node id.
 *   2. For each loop id, replay the closed out→in walk from that compressor and
 *      tag each traversed edge by the four-hop rule above.
 * Only edges on a successfully-compiled loop are emitted, so the map never
 * misattributes an edge from a broken sub-graph.
 */
export function classifyEdges(nodes: PartNode[], edges: PartEdge[]): Record<string, EdgeSegment> {
  const { spec } = compileGraph(nodes, edges);
  if (!spec) return {};

  const nodeById = new Map(nodes.map((n) => [n.id, n] as const));
  // One out-edge per (source handle) — matches compile.ts's outEdges index and
  // the store invariant (onConnect replaces any existing edge on a handle).
  const outEdges = new Map<string, PartEdge>();
  for (const e of edges) {
    if (!nodeById.has(e.source) || !nodeById.has(e.target)) continue;
    const sh = e.sourceHandle ?? 'out';
    const src = nodeById.get(e.source)!;
    if (!PART_PORTS[src.data.kind].outputs.includes(sh)) continue;
    const key = `${e.source}::${sh}`;
    if (!outEdges.has(key)) outEdges.set(key, e);
  }

  const result: Record<string, EdgeSegment> = {};
  for (const loop of spec.loops) {
    walkLoop(loop, nodeById, outEdges, result);
  }
  return result;
}

/**
 * Replay one loop's closed walk (compressor → … → compressor) and tag its edges.
 * `loop.id` is the compressor node id; the walk follows the same out→in edges
 * compile.ts followed, so the tagged edges are exactly the hops it assigned to
 * `LoopSpec.lines`. Defensive against malformed input (missing nodes / open
 * walk): stops and leaves already-tagged edges in place rather than throwing —
 * a spec from compileGraph guarantees closure, but replay stays total.
 */
function walkLoop(
  loop: SystemSpec['loops'][number],
  nodeById: ReadonlyMap<string, PartNode>,
  outEdges: ReadonlyMap<string, PartEdge>,
  out: Record<string, EdgeSegment>,
): void {
  const comp = nodeById.get(loop.id);
  if (!comp || comp.data.kind !== 'compressor') return;

  let cur = comp;
  let outHandle = 'out';
  // Guard iterations to the node count; a compiled loop closes well within it.
  for (let guard = 0; guard <= nodeById.size + 1; guard++) {
    const edge = outEdges.get(`${cur.id}::${outHandle}`);
    if (!edge) return; // open walk (shouldn't happen for a compiled spec)
    const next = nodeById.get(edge.target);
    if (!next) return;

    const srcIsComp = cur.data.kind === 'compressor';
    const tgtIsComp = next.data.kind === 'compressor';
    const srcIsExpansion = EXPANSION_KINDS.includes(cur.data.kind);
    const tgtIsExpansion = EXPANSION_KINDS.includes(next.data.kind);

    // Four-hop rule (compile.ts authority). The compressor and the expansion
    // device are the only role anchors needed to name every hop of a valid loop.
    let segment: SegmentRole;
    if (srcIsComp) segment = 'discharge'; // comp → rejecter
    else if (tgtIsComp) segment = 'suction'; // absorber → comp
    else if (tgtIsExpansion) segment = 'liquid'; // rejecter → expansion
    else if (srcIsExpansion) segment = 'twoPhase'; // expansion → absorber
    else return; // a valid loop has no other hop kind — bail defensively

    out[edge.id] = { loopId: loop.id, segment };

    if (tgtIsComp) return; // closed back into the compressor
    const inHandle = edge.targetHandle ?? 'in';
    outHandle = outHandleFor(next, inHandle);
    cur = next;
  }
}
