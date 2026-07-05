/**
 * React hook: the live-physics binding for the current graph + solve
 * (PLAN-v2 §2.6). Joins appStore's nodes/edges/cycleResult/cycleStale into a
 * {@link LiveBinding} that the tube layer and part meshes read to paint.
 *
 * Recomputes only when its inputs change (a solve completes, the graph edits,
 * or the stale flag flips) — never per frame. Per-frame flow animation is done
 * imperatively in the meshes (materials/makeFlowPaint scroll) off this binding's
 * mass-flow values, keeping the §2.7 transient-update discipline intact.
 */
import { useMemo } from 'react';
import { useAppStore } from '../../../store/appStore';
import { classifyEdges } from './segments';
import { liveEdgeValues, partTint, type LiveBinding, type LoopTempRange } from './liveValues';
import type { LoopResult } from '../../../engine/types';
import type { PartKind } from '../../../store/graphTypes';

export interface LiveBindingView extends LiveBinding {
  /** Tint temperature (K) for a part node — NaN when its loop didn't solve. */
  tintFor(nodeId: string, kind: PartKind): number;
  /** Colormap range for a part node's loop (for normalizing its tint). */
  rangeFor(nodeId: string): LoopTempRange | undefined;
}

/** Empty range fallback (a bench with no solve): neutral, defined, stable. */
const EMPTY_RANGE: LoopTempRange = { tMin: NaN, tMax: NaN };

export function useLiveBinding(): LiveBindingView {
  const nodes = useAppStore((s) => s.nodes);
  const edges = useAppStore((s) => s.edges);
  const result = useAppStore((s) => s.cycleResult);
  const stale = useAppStore((s) => s.cycleStale);

  // Edge → segment role. Depends only on graph topology, so it survives a
  // re-solve without recompute when the graph is unchanged.
  const edgeSegments = useMemo(() => classifyEdges(nodes, edges), [nodes, edges]);

  // Which loop owns a node (compressor id) — needed to tint parts. Derived from
  // the same classified edges so it agrees with the tube segments exactly.
  const loopOfNode = useMemo(() => {
    const map = new Map<string, string>();
    const nodeById = new Map(nodes.map((n) => [n.id, n] as const));
    for (const edgeId of Object.keys(edgeSegments)) {
      const es = edgeSegments[edgeId];
      const e = edges.find((x) => x.id === edgeId);
      if (!e) continue;
      // Both endpoints of a classified edge belong to that loop.
      if (nodeById.has(e.source)) map.set(e.source, es.loopId);
      if (nodeById.has(e.target)) map.set(e.target, es.loopId);
    }
    return map;
  }, [edgeSegments, edges, nodes]);

  const binding = useMemo(
    () => liveEdgeValues(result, edgeSegments, stale),
    [result, edgeSegments, stale],
  );

  return useMemo<LiveBindingView>(() => {
    const loopById = new Map<string, LoopResult>(
      result?.ok ? result.loops.map((l) => [l.loopId, l] as const) : [],
    );
    return {
      ...binding,
      tintFor(nodeId, kind) {
        const loopId = loopOfNode.get(nodeId);
        return partTint(kind, loopId ? loopById.get(loopId) : undefined);
      },
      rangeFor(nodeId) {
        const loopId = loopOfNode.get(nodeId);
        return loopId ? binding.ranges[loopId] : undefined;
      },
    };
  }, [binding, loopOfNode, result]);
}

export { EMPTY_RANGE };
