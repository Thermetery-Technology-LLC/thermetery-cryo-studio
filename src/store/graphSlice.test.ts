import { createStore } from 'zustand/vanilla';
import { describe, expect, it } from 'vitest';
import type { AppStore, AppStoreGet, AppStoreSet, GraphSlice } from './appStoreTypes';
import { createNodeIdAllocator, type NodeIdAllocator } from './graphActions';
import { createGraphSlice } from './graphSlice';
import { defaultPartData, type PartKind, type PartNode } from './graphTypes';

type GraphHarness = GraphSlice &
  Pick<
    AppStore,
    'cycleResult' | 'cycleStale' | 'compileErrors' | 'cycleInputRevision' | 'plateInputRevision'
  >;

function node(kind: PartKind, id: string): PartNode {
  return {
    id,
    type: kind,
    position: { x: 0, y: 0 },
    data: defaultPartData(kind),
  };
}

function createHarness(nodeIds: NodeIdAllocator) {
  return createStore<GraphHarness>()((set, get) => ({
    ...createGraphSlice(set as AppStoreSet, get as AppStoreGet, nodeIds),
    cycleResult: null,
    cycleStale: false,
    compileErrors: [],
    cycleInputRevision: 0,
    plateInputRevision: 0,
  }));
}

describe('graphSlice node-id wiring', () => {
  it('observes ids introduced by React Flow add and replace changes before addPart allocates', () => {
    const store = createHarness(createNodeIdAllocator());

    store.getState().onNodesChange([
      { type: 'add', item: node('compressor', 'compressor-41') },
    ]);
    store.getState().addPart('txv', { x: 1, y: 2 });
    expect(store.getState().nodes.map((candidate) => candidate.id)).toEqual([
      'compressor-41',
      'txv-42',
    ]);

    store.getState().onNodesChange([
      {
        type: 'replace',
        id: 'compressor-41',
        item: node('condenser', 'condenser-75'),
      },
    ]);
    store.getState().addPart('evaporator', { x: 3, y: 4 });
    expect(store.getState().nodes.map((candidate) => candidate.id)).toEqual([
      'condenser-75',
      'txv-42',
      'evaporator-76',
    ]);
  });

  it('invalidates solver inputs only for structural React Flow changes', () => {
    const store = createHarness(createNodeIdAllocator());
    store.getState().onNodesChange([
      { type: 'add', item: node('compressor', 'compressor-1') },
    ]);
    expect(store.getState()).toMatchObject({ cycleInputRevision: 1, plateInputRevision: 1 });

    store.getState().onNodesChange([
      { id: 'compressor-1', type: 'position', position: { x: 3, y: 4 } },
    ]);
    expect(store.getState()).toMatchObject({ cycleInputRevision: 1, plateInputRevision: 1 });

    store.getState().onEdgesChange([
      {
        type: 'add',
        item: {
          id: 'e1',
          source: 'compressor-1',
          target: 'compressor-1',
        },
      },
    ]);
    expect(store.getState()).toMatchObject({ cycleInputRevision: 2, plateInputRevision: 2 });
  });
});
