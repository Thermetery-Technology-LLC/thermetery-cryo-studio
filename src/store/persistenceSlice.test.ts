import { createStore } from 'zustand/vanilla';
import { beforeEach, describe, expect, it, vi } from 'vitest';

const mocks = vi.hoisted(() => ({
  planDesignAdoption: vi.fn(),
}));

vi.mock('./designAdoption', () => ({
  planDesignAdoption: mocks.planDesignAdoption,
}));

import type { AppStore } from './appStoreTypes';
import { defaultPartData, type PartNode } from './graphTypes';
import type { NodeIdAllocator } from './graphActions';
import { createPersistenceSlice } from './persistenceSlice';
import { defaultPlateLabState } from './plateSlice';
import { useWorkshopStore } from './workshopStore';

const validDesign = JSON.stringify({
  version: 5,
  app: 'cryo-studio',
  nodes: [],
  edges: [],
});

function compressor(id: string): PartNode {
  return {
    id,
    type: 'compressor',
    position: { x: 0, y: 0 },
    data: defaultPartData('compressor'),
  };
}

function createHarness() {
  const store = createStore<AppStore>()(
    () =>
      ({
        nodes: [],
        edges: [],
        ambient: { T: 298.15, relHumidity: 0.45 },
        plate: defaultPlateLabState(),
        cycleInputRevision: 0,
        plateInputRevision: 0,
      }) as unknown as AppStore,
  );
  const nodeIds: NodeIdAllocator = {
    next: vi.fn(),
    observe: vi.fn(),
  };
  const slice = createPersistenceSlice(store.setState, store.getState, nodeIds);
  return { store, nodeIds, slice };
}

beforeEach(() => {
  mocks.planDesignAdoption.mockReset();
  useWorkshopStore.setState({
    transforms: {},
    routes: {},
    selected: null,
    pendingPort: null,
    collisions: [],
  });
});

describe('persistenceSlice load exception boundary', () => {
  it('returns a planning failure without mutating either store or observing ids', () => {
    const { store, nodeIds, slice } = createHarness();
    const appBefore = store.getState();
    const workshopBefore = useWorkshopStore.getState();
    mocks.planDesignAdoption.mockImplementationOnce(() => {
      throw new Error('mesh adoption failed');
    });

    expect(slice.loadDesign(validDesign)).toEqual({
      ok: false,
      error: 'mesh adoption failed',
    });
    expect(store.getState()).toBe(appBefore);
    expect(useWorkshopStore.getState()).toBe(workshopBefore);
    expect(nodeIds.observe).not.toHaveBeenCalled();
  });

  it('propagates a commit listener exception after Zustand has installed the app patch', () => {
    const { store, nodeIds, slice } = createHarness();
    const loadedNode = compressor('compressor-42');
    const workshopBefore = useWorkshopStore.getState();
    mocks.planDesignAdoption.mockReturnValueOnce({
      appPatch: {
        nodes: [loadedNode],
        edges: [],
        ambient: { T: 280, relHumidity: 0.6 },
        plate: defaultPlateLabState(),
        cycleResult: null,
        cycleStale: false,
        compileErrors: [],
        selectedNodeId: null,
      },
      workshopPatch: { transforms: {}, routes: {}, selected: null, pendingPort: null },
      observedNodes: [loadedNode],
    });
    const unsubscribe = store.subscribe(() => {
      throw new Error('app listener failed after commit');
    });

    expect(() => slice.loadDesign(validDesign)).toThrow('app listener failed after commit');
    unsubscribe();

    expect(store.getState().nodes).toEqual([loadedNode]);
    expect(store.getState()).toMatchObject({ cycleInputRevision: 1, plateInputRevision: 1 });
    expect(nodeIds.observe).toHaveBeenCalledWith([loadedNode]);
    expect(useWorkshopStore.getState()).toBe(workshopBefore);
  });
});

describe('serializeDesign — E5γ solveFor is runtime-only (never persisted)', () => {
  it('a saved design is byte-identical with the solve-for toggle on', () => {
    const { store, slice } = createHarness();
    const off = slice.serializeDesign();

    store.setState({
      plate: {
        ...store.getState().plate,
        solveFor: { enabled: true, label: 'die', maxJunctionTemp: 349.15 },
      },
    });
    const on = slice.serializeDesign();

    expect(on).toBe(off);
    expect(on).not.toContain('solveFor');
    expect(on).not.toContain('maxJunctionTemp');
  });
});
