/**
 * Tube-deletion tests (PLAN-v2 §3.3 "Deleting a tube = deleting the edge") —
 * regression for the confirmed gap where a selected tube could not be deleted
 * from the 3D workshop at all (the part-delete handler saw selectedNodeId
 * null, the waypoint handler ignored kind 'tube', and no edge-removal path
 * existed workshop-side).
 *
 * Runs against the REAL appStore + workshopStore in plain node.
 */
import { beforeEach, describe, expect, it, vi } from 'vitest';
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore } from '../../../store/workshopStore';
import type { PartNode, PartEdge } from '../../../store/graphTypes';
import { defaultPartData } from '../../../store/graphTypes';
import type { RouteWriteback } from './writeback';
import { deleteTubeEdge } from './deleteTube';

function node(id: string, kind: PartNode['data']['kind']): PartNode {
  return { id, type: kind, position: { x: 0, y: 0 }, data: defaultPartData(kind) };
}

const EDGE: PartEdge = {
  id: 'e1',
  source: 'compressor-1',
  sourceHandle: 'out',
  target: 'condenser-1',
  targetHandle: 'in',
};

function seed(): void {
  const nodes = [node('compressor-1', 'compressor'), node('condenser-1', 'condenser')];
  useAppStore.getState().setGraph(nodes, [{ ...EDGE }]);
  useWorkshopStore.getState().syncToGraph(nodes, [{ ...EDGE }]);
}

beforeEach(() => {
  seed();
});

describe('deleteTubeEdge', () => {
  it('removes the edge, marks the cycle stale, and clears the tube selection', () => {
    useWorkshopStore.getState().select({ kind: 'tube', id: 'e1' });
    expect(useAppStore.getState().cycleStale).toBe(false);

    expect(deleteTubeEdge('e1')).toBe(true);

    expect(useAppStore.getState().edges).toHaveLength(0);
    expect(useAppStore.getState().cycleStale).toBe(true); // LineSpec left the compile
    expect(useWorkshopStore.getState().selected).toBeNull();
    // Nodes are untouched — only the tube (edge) goes.
    expect(useAppStore.getState().nodes).toHaveLength(2);
  });

  it('prunes the orphan route on the next syncToGraph', () => {
    expect(useWorkshopStore.getState().routes['e1']).toBeDefined();
    deleteTubeEdge('e1');
    // WorkshopView's subscription does this on the edges identity change.
    const { nodes, edges } = useAppStore.getState();
    useWorkshopStore.getState().syncToGraph(nodes, edges);
    expect(useWorkshopStore.getState().routes['e1']).toBeUndefined();
  });

  it('cancels any pending debounced writeback for the deleted edge', () => {
    const cancel = vi.fn(() => {
      expect(useAppStore.getState().edges.some((edge) => edge.id === 'e1')).toBe(true);
    });
    const wb: RouteWriteback = { schedule: vi.fn(), flush: vi.fn(), cancel, dispose: vi.fn() };
    deleteTubeEdge('e1', wb);
    expect(cancel).toHaveBeenCalledWith('e1');
  });

  it('is a safe no-op for an unknown edge id', () => {
    const edgesBefore = useAppStore.getState().edges;
    expect(deleteTubeEdge('nope')).toBe(false);
    expect(useAppStore.getState().edges).toBe(edgesBefore); // identity untouched
  });

  it('keeps a selection that points at a different tube', () => {
    useWorkshopStore.getState().select({ kind: 'tube', id: 'other' });
    deleteTubeEdge('e1');
    expect(useWorkshopStore.getState().selected).toEqual({ kind: 'tube', id: 'other' });
  });
});
