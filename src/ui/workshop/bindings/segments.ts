/**
 * Edge → refrigerant-segment classification for workshop live bindings.
 *
 * The authoritative graph compiler emits these bindings while it performs its
 * validated loop walk. Keeping this adapter intentionally thin prevents the
 * workshop from growing a second topology traversal and a second copy of the
 * compressor/expansion hop-role rules.
 */
import {
  compileGraphWithTrace,
  type GraphEdgeSegment,
  type GraphSegmentRole,
} from '../../../domain/graph/compile';
import type { PartEdge, PartNode } from '../../../store/graphTypes';

export type SegmentRole = GraphSegmentRole;
export type EdgeSegment = GraphEdgeSegment;

/**
 * Edges outside a successfully compiled loop are absent. A failed compilation
 * deliberately returns an empty trace, matching the historical neutral-tube
 * fallback.
 */
export function classifyEdges(nodes: PartNode[], edges: PartEdge[]): Record<string, EdgeSegment> {
  return compileGraphWithTrace(nodes, edges).trace.edgeSegments;
}
