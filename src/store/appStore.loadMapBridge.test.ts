import { beforeEach, describe, expect, it } from 'vitest';
import type { HeatSourceRect } from '../engine/types';
import { useAppStore } from './appStore';
import { createEngineCoordinator } from './engineCoordinator';
import { defaultPartData, type PartNode } from './graphTypes';

const initial = useAppStore.getState();

function coldPlate(
  id: string,
  patch: Partial<{ Q: number; linkedToPlateLab: boolean; evapDP: number }> = {},
): PartNode {
  return {
    id,
    type: 'coldplate',
    position: { x: 0, y: 0 },
    data: { ...defaultPartData('coldplate'), ...patch },
  };
}

beforeEach(() => {
  useAppStore.setState({
    nodes: [],
    edges: [],
    selectedNodeId: null,
    cycleStale: false,
    cycleInputRevision: 0,
    plateInputRevision: 0,
    engineCoordinator: createEngineCoordinator('ready'),
    plate: {
      ...initial.plate,
      load: { sources: initial.plate.load.sources.map((source) => ({ ...source })) },
    },
    updateNodeData: initial.updateNodeData,
  });
});

describe('composed app-store load-map bridge', () => {
  it('commits sources first, patches only the first linked Q, and preserves graph fields', () => {
    const first = coldPlate('plate-1', { Q: 400, evapDP: 12_345 });
    const second = coldPlate('plate-2', { Q: 777, evapDP: 54_321 });
    const sources: HeatSourceRect[] = [
      {
        x: 0,
        y: 0,
        w: 0.02,
        d: 0.02,
        power: 400,
        label: undefined,
        contactResistance: undefined,
      },
    ];
    useAppStore.setState({
      nodes: [first, second],
      cycleStale: false,
      cycleInputRevision: 10,
      plateInputRevision: 20,
    });

    const realUpdate = initial.updateNodeData;
    let sourcesWereCommittedFirst = false;
    useAppStore.setState({
      updateNodeData: (id, patch) => {
        sourcesWereCommittedFirst = useAppStore.getState().plate.load.sources[0].power === 400;
        realUpdate(id, patch);
      },
    });

    useAppStore.getState().applyLoadSources(sources);

    const state = useAppStore.getState();
    expect(sourcesWereCommittedFirst).toBe(true);
    expect(state.plate.load.sources).toHaveLength(1);
    expect('label' in state.plate.load.sources[0]).toBe(false);
    expect('contactResistance' in state.plate.load.sources[0]).toBe(false);
    expect(state.cycleStale).toBe(true); // same-total Q still routes through graph invalidation
    expect(state.cycleInputRevision).toBe(11);
    expect(state.plateInputRevision).toBe(22);
    expect(state.nodes[0].data).toMatchObject({
      kind: 'coldplate',
      Q: 400,
      linkedToPlateLab: true,
      evapDP: 12_345,
    });
    expect(state.nodes[1].data).toMatchObject({
      kind: 'coldplate',
      Q: 777,
      linkedToPlateLab: true,
      evapDP: 54_321,
    });
  });

  it('leaves cycle ownership untouched when no cold plate is linked', () => {
    useAppStore.setState({
      nodes: [coldPlate('plate-1', { Q: 400, linkedToPlateLab: false, evapDP: 99 })],
      cycleStale: false,
      cycleInputRevision: 3,
      plateInputRevision: 7,
    });

    useAppStore.getState().applyLoadSources([
      { x: 0, y: 0, w: 0.01, d: 0.01, power: 999 },
    ]);

    const state = useAppStore.getState();
    expect(state.plate.load.sources[0].power).toBe(999);
    expect(state.nodes[0].data).toMatchObject({ Q: 400, linkedToPlateLab: false, evapDP: 99 });
    expect(state.cycleStale).toBe(false);
    expect(state.cycleInputRevision).toBe(3);
    expect(state.plateInputRevision).toBe(8);
  });
});
