import { describe, expect, it } from 'vitest';
import type { EdgeChange, NodeChange } from '@xyflow/react';
import type { LineSegment, LineSpec } from '../engine/types';
import {
  addGraphPart,
  changeGraphEdges,
  changeGraphNodes,
  clearGraphState,
  connectGraph,
  createNodeIdAllocator,
  deleteGraphNode,
  replaceGraphState,
  setGraphEdgeLine,
  updateGraphNodeData,
  type GraphActionPatch,
  type GraphActionState,
} from './graphActions';
import {
  defaultPartData,
  type PartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from './graphTypes';

function node(
  id: string,
  kind: PartKind = 'compressor',
  position = { x: 0, y: 0 },
): PartNode {
  return { id, type: kind, position, data: defaultPartData(kind) };
}

function edge(
  id: string,
  source: string,
  target: string,
  sourceHandle: string | null = 'out',
  targetHandle: string | null = 'in',
): PartEdge {
  return { id, source, target, sourceHandle, targetHandle };
}

function state(overrides: Partial<GraphActionState> = {}): GraphActionState {
  return {
    nodes: [],
    edges: [],
    selectedNodeId: null,
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
    ...overrides,
  };
}

function applyPatch(current: GraphActionState, patch: GraphActionPatch): GraphActionState {
  return { ...current, ...patch };
}

describe('createNodeIdAllocator', () => {
  it('allocates one deterministic sequence shared by every part kind', () => {
    const ids = createNodeIdAllocator();

    expect(ids.next('compressor')).toBe('compressor-1');
    expect(ids.next('txv')).toBe('txv-2');
    expect(ids.next('coldplate')).toBe('coldplate-3');
  });

  it('observes the maximum trailing numeric suffix and ignores other id shapes', () => {
    const ids = createNodeIdAllocator();
    ids.observe([
      node('demo1-comp'),
      node('compressor-7'),
      node('condenser-11', 'condenser'),
      node('txv-5-tail', 'txv'),
    ]);

    expect(ids.next('captube')).toBe('captube-12');
  });

  it('never rewinds after observing lower ids or clearing graph state', () => {
    const ids = createNodeIdAllocator(4);
    ids.observe([node('compressor-9')]);
    expect(ids.next('txv')).toBe('txv-10');

    ids.observe([node('compressor-2')]);
    clearGraphState();
    expect(ids.next('condenser')).toBe('condenser-11');
  });

  it('accepts the native suffix boundary and ignores larger or overflow-sized suffixes', () => {
    const ids = createNodeIdAllocator();
    ids.observe([
      node('compressor-1000000001'),
      node('condenser-999999999999999999999999999999', 'condenser'),
      node('txv-1000000000', 'txv'),
    ]);

    expect(ids.next('evaporator')).toBe('evaporator-1000000001');
  });
});

describe('changeGraphNodes', () => {
  it('applies dimensions, position, and selection changes without marking the cycle stale', () => {
    const original = node('compressor-1');
    const base = state({ nodes: [original] });

    const dimensions = changeGraphNodes(base, [
      {
        id: original.id,
        type: 'dimensions',
        dimensions: { width: 120, height: 80 },
        resizing: true,
        setAttributes: true,
      },
    ]);
    expect(dimensions).not.toHaveProperty('cycleStale');
    expect(dimensions.nodes?.[0]).toMatchObject({
      measured: { width: 120, height: 80 },
      width: 120,
      height: 80,
      resizing: true,
    });

    const position = changeGraphNodes(base, [
      { id: original.id, type: 'position', position: { x: 4, y: 5 }, dragging: true },
    ]);
    expect(position).not.toHaveProperty('cycleStale');
    expect(position.nodes?.[0]).toMatchObject({ position: { x: 4, y: 5 }, dragging: true });

    const selection = changeGraphNodes(base, [
      { id: original.id, type: 'select', selected: true },
    ]);
    expect(selection).not.toHaveProperty('cycleStale');
    expect(selection.nodes?.[0].selected).toBe(true);
  });

  it('applies add, replace, and remove changes and marks each solver-relevant variant stale', () => {
    const first = node('compressor-1');
    const added = node('condenser-2', 'condenser');
    const replacement = node('compressor-1', 'compressor', { x: 9, y: 8 });
    const base = state({ nodes: [first] });

    const addChange: NodeChange<PartNode>[] = [{ type: 'add', item: added, index: 0 }];
    const add = changeGraphNodes(base, addChange);
    expect(add.cycleStale).toBe(true);
    expect(add.nodes?.map((item) => item.id)).toEqual(['condenser-2', 'compressor-1']);

    const replaceChange: NodeChange<PartNode>[] = [
      { id: first.id, type: 'replace', item: replacement },
    ];
    const replace = changeGraphNodes(base, replaceChange);
    expect(replace.cycleStale).toBe(true);
    expect(replace.nodes?.[0]).toEqual(replacement);

    const removeChange: NodeChange<PartNode>[] = [{ id: first.id, type: 'remove' }];
    const remove = changeGraphNodes(base, removeChange);
    expect(remove.cycleStale).toBe(true);
    expect(remove.nodes).toEqual([]);
  });

  it('clears selectedNodeId when React Flow removes that node', () => {
    const selected = node('compressor-1');
    const base = state({ nodes: [selected], selectedNodeId: selected.id });

    const patch = changeGraphNodes(base, [{ id: selected.id, type: 'remove' }]);
    const next = applyPatch(base, patch);

    expect(next.selectedNodeId).toBeNull();
    expect(next.cycleStale).toBe(true);
  });

  it('keeps an unrelated selectedNodeId when another node is removed', () => {
    const selected = node('compressor-1');
    const removed = node('condenser-2', 'condenser');
    const base = state({ nodes: [selected, removed], selectedNodeId: selected.id });

    const patch = changeGraphNodes(base, [{ id: removed.id, type: 'remove' }]);
    const next = applyPatch(base, patch);

    expect(next.selectedNodeId).toBe(selected.id);
  });

  it('marks a mixed batch stale when any change is solver-relevant', () => {
    const first = node('compressor-1');
    const changes: NodeChange<PartNode>[] = [
      { id: first.id, type: 'position', position: { x: 2, y: 3 } },
      { type: 'add', item: node('condenser-2', 'condenser') },
    ];

    expect(changeGraphNodes(state({ nodes: [first] }), changes).cycleStale).toBe(true);
  });
});

describe('changeGraphEdges', () => {
  it('applies selection without marking the cycle stale', () => {
    const first = edge('e1', 'compressor-1', 'condenser-1');
    const patch = changeGraphEdges(state({ edges: [first] }), [
      { id: first.id, type: 'select', selected: true },
    ]);

    expect(patch).not.toHaveProperty('cycleStale');
    expect(patch.edges?.[0].selected).toBe(true);
  });

  it('applies add, replace, and remove changes and marks each solver-relevant variant stale', () => {
    const first = edge('e1', 'compressor-1', 'condenser-1');
    const added = edge('e2', 'condenser-1', 'txv-1');
    const replacement = edge('e1-new', 'compressor-2', 'condenser-1');
    const base = state({ edges: [first] });

    const addChange: EdgeChange<PartEdge>[] = [{ type: 'add', item: added, index: 0 }];
    const add = changeGraphEdges(base, addChange);
    expect(add.cycleStale).toBe(true);
    expect(add.edges?.map((item) => item.id)).toEqual(['e2', 'e1']);

    const replaceChange: EdgeChange<PartEdge>[] = [
      { id: first.id, type: 'replace', item: replacement },
    ];
    const replace = changeGraphEdges(base, replaceChange);
    expect(replace.cycleStale).toBe(true);
    expect(replace.edges?.[0]).toEqual(replacement);

    const removeChange: EdgeChange<PartEdge>[] = [{ id: first.id, type: 'remove' }];
    const remove = changeGraphEdges(base, removeChange);
    expect(remove.cycleStale).toBe(true);
    expect(remove.edges).toEqual([]);
  });

  it('marks a mixed batch stale when any change is solver-relevant', () => {
    const first = edge('e1', 'compressor-1', 'condenser-1');
    const changes: EdgeChange<PartEdge>[] = [
      { id: first.id, type: 'select', selected: true },
      { type: 'add', item: edge('e2', 'condenser-1', 'txv-1') },
    ];

    expect(changeGraphEdges(state({ edges: [first] }), changes).cycleStale).toBe(true);
  });
});

describe('connectGraph', () => {
  it('uses default handles in the deterministic id while preserving absent handles', () => {
    const patch = connectGraph(state(), {
      source: 'compressor-1',
      target: 'condenser-1',
      sourceHandle: null,
      targetHandle: null,
    });

    expect(patch).toEqual({
      edges: [
        {
          id: 'ecompressor-1:out-condenser-1:in',
          source: 'compressor-1',
          target: 'condenser-1',
          sourceHandle: null,
          targetHandle: null,
        },
      ],
      cycleStale: true,
    });
  });

  it('replaces conflicts on either source handle or target handle', () => {
    const sourceConflict = edge('source-conflict', 'compressor-1', 'condenser-old');
    const targetConflict = edge('target-conflict', 'compressor-old', 'condenser-1');
    const unrelated = edge('unrelated', 'evaporator-1', 'compressor-2');
    const patch = connectGraph(state({ edges: [sourceConflict, unrelated, targetConflict] }), {
      source: 'compressor-1',
      target: 'condenser-1',
      sourceHandle: 'out',
      targetHandle: 'in',
    });

    expect(patch.edges?.map((item) => item.id)).toEqual([
      'unrelated',
      'ecompressor-1:out-condenser-1:in',
    ]);
  });

  it('allows distinct handles on a multi-port component to coexist', () => {
    const hot = edge('hot', 'compressor-1', 'cascadehx-1', 'out', 'hot-in');
    const patch = connectGraph(state({ edges: [hot] }), {
      source: 'compressor-2',
      target: 'cascadehx-1',
      sourceHandle: 'out',
      targetHandle: 'cold-in',
    });

    expect(patch.edges?.map((item) => item.id)).toEqual([
      'hot',
      'ecompressor-2:out-cascadehx-1:cold-in',
    ]);
  });
});

describe('addGraphPart', () => {
  it('uses default data, selects the new part, and marks the cycle stale', () => {
    const existing = node('compressor-1');
    const patch = addGraphPart(state({ nodes: [existing] }), 'txv', { x: 10, y: 20 }, 'txv-2');

    expect(patch).toEqual({
      nodes: [
        existing,
        {
          id: 'txv-2',
          type: 'txv',
          position: { x: 10, y: 20 },
          data: defaultPartData('txv'),
        },
      ],
      selectedNodeId: 'txv-2',
      cycleStale: true,
    });
  });
});

const SEGMENT: LineSegment = {
  length: 1.5,
  innerDiameter: 0.008,
  bendCount: 1,
  totalBendAngle: Math.PI / 2,
  heatGain: 2,
};

const LINE: LineSpec = {
  length: 1.5,
  innerDiameter: 0.008,
  bendCount: 1,
  totalBendAngle: Math.PI / 2,
  heatGain: 2,
  segments: [SEGMENT],
};

describe('setGraphEdgeLine', () => {
  it('returns null for a missing edge, an absent clear, and a deep-equal write', () => {
    const emptyLineEdge = edge('empty', 'a', 'b');
    const linedEdge = { ...edge('lined', 'b', 'c'), data: { line: LINE } };
    const base = state({ edges: [emptyLineEdge, linedEdge] });

    expect(setGraphEdgeLine(base, 'missing', LINE)).toBeNull();
    expect(setGraphEdgeLine(base, emptyLineEdge.id, undefined)).toBeNull();
    expect(
      setGraphEdgeLine(base, linedEdge.id, {
        ...LINE,
        segments: LINE.segments?.map((segment) => ({ ...segment })),
      }),
    ).toBeNull();
    expect(base.edges).toEqual([emptyLineEdge, linedEdge]);
  });

  it.each([
    ['length', { ...LINE, length: 1.6 }],
    ['innerDiameter', { ...LINE, innerDiameter: 0.009 }],
    ['bendCount', { ...LINE, bendCount: 2 }],
    ['totalBendAngle', { ...LINE, totalBendAngle: Math.PI }],
    ['heatGain', { ...LINE, heatGain: 3 }],
  ] satisfies Array<[string, LineSpec]>)('treats a different %s scalar as a real write', (_name, next) => {
    const lined = { ...edge('e1', 'a', 'b'), data: { line: LINE } };
    const patch = setGraphEdgeLine(state({ edges: [lined] }), lined.id, next);

    expect(patch).not.toBeNull();
    expect(patch?.cycleStale).toBe(true);
    expect(patch?.edges?.[0].data?.line).toBe(next);
  });

  it('treats undefined segments and an empty segment array as different', () => {
    const lumped = { ...LINE };
    delete lumped.segments;
    const lined = { ...edge('e1', 'a', 'b'), data: { line: lumped } };

    expect(setGraphEdgeLine(state({ edges: [lined] }), lined.id, { ...lumped, segments: [] })).not.toBeNull();
  });

  it.each([
    ['length', { length: 1.6 }],
    ['innerDiameter', { innerDiameter: 0.009 }],
    ['bendCount', { bendCount: 2 }],
    ['totalBendAngle', { totalBendAngle: Math.PI }],
    ['heatGain', { heatGain: 3 }],
  ] satisfies Array<[string, Partial<LineSegment>]>)('treats a different segment %s as a real write', (_name, segmentPatch) => {
    const lined = { ...edge('e1', 'a', 'b'), data: { line: LINE } };
    const next = { ...LINE, segments: [{ ...SEGMENT, ...segmentPatch }] };

    expect(setGraphEdgeLine(state({ edges: [lined] }), lined.id, next)).not.toBeNull();
  });

  it('sets and clears a line without dropping other edge data or replacing untouched edges', () => {
    const target = { ...edge('target', 'a', 'b'), data: { note: 'keep-me' } };
    const untouched = edge('untouched', 'b', 'c');
    const base = state({ edges: [target, untouched] });

    const setPatch = setGraphEdgeLine(base, target.id, LINE);
    expect(setPatch?.cycleStale).toBe(true);
    expect(setPatch?.edges?.[0].data).toEqual({ note: 'keep-me', line: LINE });
    expect(setPatch?.edges?.[1]).toBe(untouched);

    const withLine = applyPatch(base, setPatch!);
    const clearPatch = setGraphEdgeLine(withLine, target.id, undefined);
    expect(clearPatch?.edges?.[0].data).toEqual({ note: 'keep-me' });
    expect(clearPatch?.edges?.[0].data).not.toHaveProperty('line');
    expect(clearPatch?.edges?.[1]).toBe(untouched);
  });
});

describe('updateGraphNodeData', () => {
  it('merges the patch while preserving the node type and extension data', () => {
    const original = node('compressor-1');
    original.data = { ...original.data, vendorTag: 'OEM' } as PartData;
    const patch = updateGraphNodeData(state({ nodes: [original] }), original.id, {
      speed: 60,
    });
    const updated = patch.nodes?.[0];

    expect(patch.cycleStale).toBe(true);
    expect(updated?.type).toBe('compressor');
    expect(updated?.data).toMatchObject({ kind: 'compressor', speed: 60, vendorTag: 'OEM' });
  });

  it('preserves the current/native contract that a missing id still marks stale', () => {
    const original = node('compressor-1');
    const patch = updateGraphNodeData(state({ nodes: [original] }), 'missing', { speed: 60 });

    expect(patch.cycleStale).toBe(true);
    expect(patch.nodes).toEqual([original]);
  });
});

describe('deleteGraphNode', () => {
  it('removes the node and all incident edges, clears matching selection, and marks stale', () => {
    const removed = node('compressor-1');
    const other = node('condenser-1', 'condenser');
    const third = node('txv-1', 'txv');
    const outbound = edge('outbound', removed.id, other.id);
    const inbound = edge('inbound', third.id, removed.id);
    const unrelated = edge('unrelated', other.id, third.id);
    const base = state({
      nodes: [removed, other, third],
      edges: [outbound, inbound, unrelated],
      selectedNodeId: removed.id,
    });

    const next = applyPatch(base, deleteGraphNode(base, removed.id));

    expect(next.nodes.map((item) => item.id)).toEqual([other.id, third.id]);
    expect(next.edges).toEqual([unrelated]);
    expect(next.selectedNodeId).toBeNull();
    expect(next.cycleStale).toBe(true);
  });

  it('keeps an unrelated selection and preserves the current/native missing-id stale behavior', () => {
    const first = node('compressor-1');
    const selected = node('condenser-1', 'condenser');
    const base = state({ nodes: [first, selected], selectedNodeId: selected.id });

    const afterDelete = applyPatch(base, deleteGraphNode(base, first.id));
    expect(afterDelete.selectedNodeId).toBe(selected.id);

    const missingPatch = deleteGraphNode(base, 'missing');
    expect(missingPatch.cycleStale).toBe(true);
    expect(missingPatch.nodes).toEqual(base.nodes);
    expect(missingPatch.edges).toEqual(base.edges);
  });
});

describe('graph reset patches', () => {
  it('clearGraphState resets graph-owned cycle output without changing selection policy', () => {
    const result = { ok: true } as NonNullable<GraphActionState['cycleResult']>;
    const base = state({
      nodes: [node('compressor-1')],
      edges: [edge('e1', 'compressor-1', 'condenser-1')],
      selectedNodeId: 'compressor-1',
      cycleResult: result,
      cycleStale: true,
      compileErrors: ['bad graph'],
    });
    const patch = clearGraphState();

    expect(patch).toEqual({
      nodes: [],
      edges: [],
      cycleResult: null,
      cycleStale: false,
      compileErrors: [],
    });
    expect(applyPatch(base, patch).selectedNodeId).toBe('compressor-1');
  });

  it('replaceGraphState adopts the supplied array identities and resets cycle output', () => {
    const nodes = [node('compressor-7')];
    const edges = [edge('e7', 'compressor-7', 'condenser-7')];
    const patch = replaceGraphState(nodes, edges);

    expect(patch.nodes).toBe(nodes);
    expect(patch.edges).toBe(edges);
    expect(patch).toEqual({
      nodes,
      edges,
      cycleResult: null,
      cycleStale: false,
      compileErrors: [],
    });
  });
});
