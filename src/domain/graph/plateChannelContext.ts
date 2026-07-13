/**
 * Pure graph/result selector for the cycle context shown beside a Plate E1
 * channel result.
 *
 * Plate's from-cycle source is the first successful result loop (the low stage
 * in a cascade). The configured expansion device must come from that same
 * compiled loop, matched by the compressor-owned loop id; graph/node order is
 * not an identity relationship.
 */
import type { SystemResult } from '../../engine/types';
import type { PartEdge, PartNode } from '../../store/graphTypes';
import { compileGraph } from './compile';

export interface PlateChannelCycleContext {
  loopId: string;
  loopQevap: number;
  /** null when the coupled loop is unresolved or uses a capillary tube. */
  txvSuperheat: number | null;
}

export function selectPlateChannelCycleContext(
  nodes: readonly PartNode[],
  edges: readonly PartEdge[],
  cycleResult: SystemResult | null,
): PlateChannelCycleContext | null {
  const loop = cycleResult?.ok ? cycleResult.loops[0] : undefined;
  if (!loop) return null;

  // compileGraph owns graph traversal, cascade role ordering, orphan exclusion,
  // and expansion-device selection. Copies only adapt its mutable-array API.
  const compiledLoop = compileGraph([...nodes], [...edges]).spec?.loops.find(
    (candidate) => candidate.id === loop.loopId,
  );

  return {
    loopId: loop.loopId,
    loopQevap: loop.Qevap,
    txvSuperheat:
      compiledLoop?.expansion.kind === 'txv' ? compiledLoop.expansion.superheat : null,
  };
}
