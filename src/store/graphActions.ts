/** Pure builder-graph transitions used by the Zustand composition root. */
import {
  applyEdgeChanges,
  applyNodeChanges,
  type Connection,
  type EdgeChange,
  type NodeChange,
} from '@xyflow/react';
import type { LineSegment, LineSpec, SystemResult } from '../engine/types';
import {
  defaultPartData,
  type PartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';

export interface GraphActionState {
  nodes: PartNode[];
  edges: PartEdge[];
  selectedNodeId: string | null;
  cycleResult: SystemResult | null;
  cycleStale: boolean;
  compileErrors: string[];
}

export type GraphActionPatch = Partial<GraphActionState>;

export interface NodeIdAllocator {
  next(kind: PartKind): string;
  observe(nodes: readonly PartNode[]): void;
}

const MAX_OBSERVED_NODE_SUFFIX = 1_000_000_000;

/** Deterministic `{kind}-{n}` allocator; loaded ids advance but never rewind it. */
export function createNodeIdAllocator(start = 1): NodeIdAllocator {
  let counter = start;
  return {
    next(kind) {
      return `${kind}-${counter++}`;
    },
    observe(nodes) {
      for (const node of nodes) {
        const match = /-(\d+)$/.exec(node.id);
        if (!match) continue;
        const suffix = Number(match[1]);
        // Mirror native AppState::advanceNodeCounter: hostile/overflow-sized
        // suffixes do not advance the process-lifetime allocator.
        if (Number.isSafeInteger(suffix) && suffix <= MAX_OBSERVED_NODE_SUFFIX) {
          counter = Math.max(counter, suffix + 1);
        }
      }
    },
  };
}

export function changeGraphNodes(
  state: GraphActionState,
  changes: NodeChange<PartNode>[],
): GraphActionPatch {
  const structural = changes.some(
    (change) => change.type === 'add' || change.type === 'replace' || change.type === 'remove',
  );
  const selectionRemoved = changes.some(
    (change) => change.type === 'remove' && change.id === state.selectedNodeId,
  );
  return {
    nodes: applyNodeChanges(changes, state.nodes),
    ...(structural ? { cycleStale: true } : {}),
    ...(selectionRemoved ? { selectedNodeId: null } : {}),
  };
}

export function changeGraphEdges(
  state: GraphActionState,
  changes: EdgeChange<PartEdge>[],
): GraphActionPatch {
  const structural = changes.some(
    (change) => change.type === 'add' || change.type === 'replace' || change.type === 'remove',
  );
  return {
    edges: applyEdgeChanges(changes, state.edges),
    ...(structural ? { cycleStale: true } : {}),
  };
}

export function connectGraph(state: GraphActionState, connection: Connection): GraphActionPatch {
  const edge: PartEdge = {
    id: `e${connection.source}:${connection.sourceHandle ?? 'out'}-${connection.target}:${connection.targetHandle ?? 'in'}`,
    source: connection.source,
    target: connection.target,
    sourceHandle: connection.sourceHandle,
    targetHandle: connection.targetHandle,
  };
  // A handle is single-connection on both sides. A new connection replaces either conflict.
  const edges = state.edges.filter(
    (existing) =>
      !(
        existing.source === edge.source &&
        (existing.sourceHandle ?? 'out') === (edge.sourceHandle ?? 'out')
      ) &&
      !(
        existing.target === edge.target &&
        (existing.targetHandle ?? 'in') === (edge.targetHandle ?? 'in')
      ),
  );
  return { edges: [...edges, edge], cycleStale: true };
}

export function addGraphPart(
  state: GraphActionState,
  kind: PartKind,
  position: { x: number; y: number },
  id: string,
): GraphActionPatch {
  const node: PartNode = { id, type: kind, position, data: defaultPartData(kind) };
  return {
    nodes: [...state.nodes, node],
    selectedNodeId: id,
    cycleStale: true,
  };
}

function sameSegments(a: LineSegment[] | undefined, b: LineSegment[] | undefined): boolean {
  if (a === undefined || b === undefined) return a === b;
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    const left = a[i];
    const right = b[i];
    if (
      left.length !== right.length ||
      left.innerDiameter !== right.innerDiameter ||
      left.bendCount !== right.bendCount ||
      left.totalBendAngle !== right.totalBendAngle ||
      left.heatGain !== right.heatGain
    ) {
      return false;
    }
  }
  return true;
}

function sameLine(a: LineSpec | undefined, b: LineSpec | undefined): boolean {
  if (a === undefined || b === undefined) return a === b;
  return (
    a.length === b.length &&
    a.innerDiameter === b.innerDiameter &&
    a.bendCount === b.bendCount &&
    a.totalBendAngle === b.totalBendAngle &&
    a.heatGain === b.heatGain &&
    sameSegments(a.segments, b.segments)
  );
}

/** Null means a missing edge or a value-identical write: preserve state object identities. */
export function setGraphEdgeLine(
  state: GraphActionState,
  edgeId: string,
  line: LineSpec | undefined,
): GraphActionPatch | null {
  const edge = state.edges.find((candidate) => candidate.id === edgeId);
  if (!edge || sameLine(edge.data?.line, line)) return null;
  return {
    edges: state.edges.map((candidate) => {
      if (candidate.id !== edgeId) return candidate;
      const data = { ...(candidate.data ?? {}) };
      if (line !== undefined) data.line = line;
      else delete data.line;
      return { ...candidate, data };
    }),
    cycleStale: true,
  };
}

export function updateGraphNodeData(
  state: GraphActionState,
  id: string,
  patch: Partial<PartData>,
): GraphActionPatch {
  return {
    nodes: state.nodes.map((node) =>
      node.id === id ? { ...node, data: { ...node.data, ...patch } as PartData } : node,
    ),
    cycleStale: true,
  };
}

export function deleteGraphNode(state: GraphActionState, id: string): GraphActionPatch {
  return {
    nodes: state.nodes.filter((node) => node.id !== id),
    edges: state.edges.filter((edge) => edge.source !== id && edge.target !== id),
    selectedNodeId: state.selectedNodeId === id ? null : state.selectedNodeId,
    cycleStale: true,
  };
}

export function clearGraphState(): GraphActionPatch {
  return { nodes: [], edges: [], cycleResult: null, cycleStale: false, compileErrors: [] };
}

export function replaceGraphState(nodes: PartNode[], edges: PartEdge[]): GraphActionPatch {
  return { nodes, edges, cycleResult: null, cycleStale: false, compileErrors: [] };
}
