import { describe, expect, it, vi } from 'vitest';
import { Vector3 } from 'three';
import type { TubeRoute } from '../../../store/workshopState';
import {
  applyRouteEdit,
  commitWaypointsEdit,
  insertionIndexForHit,
  insertWaypointEdit,
  portClickTransition,
  removeWaypointEdit,
  selectedTubeEdgeId,
  type PendingPort,
} from './tubeInteraction';

function route(overrides: Partial<TubeRoute> = {}): TubeRoute {
  return {
    waypoints: [
      [1, 2, 3],
      [4, 5, 6],
    ],
    gaugeId: '3/8',
    autoRouted: true,
    ...overrides,
  };
}

const output: PendingPort = { nodeId: 'a', handle: 'out', isOutput: true };
const input: PendingPort = { nodeId: 'b', handle: 'in', isOutput: false };

describe('tube port connection state', () => {
  it('ignores input-first, latches output-first, and cancels a same-node second click', () => {
    expect(portClickTransition(null, input)).toEqual({ pending: null, connection: null });
    expect(portClickTransition(null, output)).toEqual({ pending: output, connection: null });
    expect(
      portClickTransition(output, { nodeId: 'a', handle: 'in', isOutput: false }),
    ).toEqual({ pending: null, connection: null });
  });

  it('normalizes either pending orientation to an exact output-to-input connection', () => {
    const wanted = {
      source: 'a',
      sourceHandle: 'out',
      target: 'b',
      targetHandle: 'in',
    };
    expect(portClickTransition(output, input)).toEqual({ pending: null, connection: wanted });
    expect(portClickTransition(input, output)).toEqual({ pending: null, connection: wanted });
  });

  it('clears two-of-a-kind port latches without connecting', () => {
    expect(
      portClickTransition(output, { nodeId: 'b', handle: 'out', isOutput: true }),
    ).toEqual({ pending: null, connection: null });
    expect(
      portClickTransition(input, { nodeId: 'c', handle: 'in', isOutput: false }),
    ).toEqual({ pending: null, connection: null });
  });
});

describe('tube inspector selection', () => {
  it('keeps both tube and waypoint selections attached to their edge', () => {
    expect(selectedTubeEdgeId({ kind: 'tube', id: 'edge-1' })).toBe('edge-1');
    expect(
      selectedTubeEdgeId({ kind: 'waypoint', id: 'edge-1', waypointIndex: 2 }),
    ).toBe('edge-1');
    expect(selectedTubeEdgeId({ kind: 'part', id: 'compressor-1' })).toBeNull();
    expect(selectedTubeEdgeId(null)).toBeNull();
  });
});

describe('nearest-segment waypoint insertion', () => {
  it('matches the native clamped-start-tip case', () => {
    const start = new Vector3(-1.043325, 0.15, 0);
    const end = new Vector3(-0.7, 0.15, 0);
    const hit = new Vector3(-1.08, 0.15, 0);
    const insertion = insertionIndexForHit(hit, start, end, []);
    expect(insertion.index).toBe(0);
    expect(insertion.point.toArray()).toEqual(start.toArray());
  });

  it('projects onto the nearest interior segment without mutating inputs', () => {
    const start = new Vector3(0, 0, 0);
    const waypoint = new Vector3(1, 0, 0);
    const end = new Vector3(1, 1, 0);
    const hit = new Vector3(1.2, 0.6, 0);
    const insertion = insertionIndexForHit(hit, start, end, [waypoint]);
    expect(insertion.index).toBe(1);
    expect(insertion.point.toArray()).toEqual([1, 0.6, 0]);
    expect(start.toArray()).toEqual([0, 0, 0]);
    expect(waypoint.toArray()).toEqual([1, 0, 0]);
    expect(end.toArray()).toEqual([1, 1, 0]);
  });

  it('handles a degenerate segment and resolves equal-distance ties to the first segment', () => {
    const degenerate = insertionIndexForHit(
      new Vector3(2, 0, 0),
      new Vector3(1, 0, 0),
      new Vector3(1, 0, 0),
      [],
    );
    expect(degenerate.point.toArray()).toEqual([1, 0, 0]);

    const tied = insertionIndexForHit(
      new Vector3(1, 0, 0),
      new Vector3(0, 0, 0),
      new Vector3(2, 0, 0),
      [new Vector3(1, 1, 0)],
    );
    expect(tied.index).toBe(0);
    expect(tied.point.toArray()).toEqual([0.5, 0.5, 0]);
  });
});

describe('manual route edits', () => {
  it('commits fresh waypoint tuples, freezes auto-routing, and preserves gauge/selection', () => {
    const original = route();
    const edit = commitWaypointsEdit(original, [new Vector3(7, 8, 9)]);
    expect(edit).toEqual({
      route: { waypoints: [[7, 8, 9]], gaugeId: '3/8', autoRouted: false },
      select: { kind: 'unchanged' },
    });
    expect(original).toEqual(route());
  });

  it('inserts a copied tuple and selects the inserted waypoint', () => {
    const original = route();
    const edit = insertWaypointEdit(original, 1, new Vector3(7, 8, 9));
    expect(edit.route).toEqual({
      ...original,
      waypoints: [
        [1, 2, 3],
        [7, 8, 9],
        [4, 5, 6],
      ],
      autoRouted: false,
    });
    expect(edit.select).toEqual({ kind: 'waypoint', waypointIndex: 1 });
    expect(original).toEqual(route());
  });

  it('removes a waypoint and preserves the current invalid-index manualization behavior', () => {
    const original = route();
    expect(removeWaypointEdit(original, 0)).toEqual({
      route: { ...original, waypoints: [[4, 5, 6]], autoRouted: false },
      select: { kind: 'tube' },
    });
    expect(removeWaypointEdit(original, 99)).toEqual({
      route: { ...original, waypoints: [[1, 2, 3], [4, 5, 6]], autoRouted: false },
      select: { kind: 'tube' },
    });
    expect(original).toEqual(route());
  });

  it('applies edits in set-route, selection, one-schedule order', () => {
    const calls: string[] = [];
    const adapter = {
      setRoute: vi.fn(() => calls.push('route')),
      select: vi.fn(() => calls.push('selection')),
      scheduleWriteback: vi.fn(() => calls.push('schedule')),
    };
    applyRouteEdit('edge-1', insertWaypointEdit(route(), 0, new Vector3()), adapter);
    expect(calls).toEqual(['route', 'selection', 'schedule']);
    expect(adapter.scheduleWriteback).toHaveBeenCalledOnce();

    calls.length = 0;
    applyRouteEdit('edge-1', commitWaypointsEdit(route(), []), adapter);
    expect(calls).toEqual(['route', 'schedule']);
    expect(adapter.scheduleWriteback).toHaveBeenCalledTimes(2);
  });
});
