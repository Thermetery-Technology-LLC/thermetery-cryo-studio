import { describe, expect, it, vi } from 'vitest';
import { DEFAULT_GAUGE_ID } from '../../../domain/workshop/gauges';
import type { PartEdge, PartKind, PartNode } from '../../../store/graphTypes';
import type {
  PartTransform,
  TubeRoute,
  WorkshopSelection,
} from '../../../store/workshopState';
import type { SegmentLive } from '../bindings/liveValues';
import {
  applyTubeGaugeChangePlan,
  planTubeGaugeChange,
  presentTubeInspector,
  type TubeInspectorPresentationInput,
  type TubeInspectorReadyView,
} from './tubeInspectorModel';

function node(id: string, kind: PartKind): PartNode {
  return {
    id,
    type: kind,
    position: { x: 0, y: 0 },
    data: { kind } as PartNode['data'],
  };
}

const SOURCE = node('compressor-1', 'compressor');
const TARGET = node('condenser-2', 'condenser');
const NODES = new Map([
  [SOURCE.id, SOURCE],
  [TARGET.id, TARGET],
]);
const EDGE: PartEdge = {
  id: 'edge-1',
  source: SOURCE.id,
  sourceHandle: 'out',
  target: TARGET.id,
  targetHandle: 'in',
};
const ROUTE: TubeRoute = { waypoints: [], gaugeId: '3/8', autoRouted: true };
// Source out and target in are collinear: 0.09 m → 0.66 m, both at y = 0.15 m.
const TRANSFORMS: Record<string, PartTransform> = {
  [SOURCE.id]: { position: [0, 0, 0], rotationY: 0 },
  [TARGET.id]: { position: [0.8, 0.08, 0], rotationY: 0 },
};

function presentationInput(
  overrides: Partial<TubeInspectorPresentationInput> = {},
): TubeInspectorPresentationInput {
  return {
    selected: { kind: 'tube', id: EDGE.id },
    edges: [EDGE],
    routes: { [EDGE.id]: ROUTE },
    nodeById: NODES,
    transforms: TRANSFORMS,
    collisions: [],
    liveBinding: { segments: {}, stale: false },
    ...overrides,
  };
}

function ready(
  overrides: Partial<TubeInspectorPresentationInput> = {},
): TubeInspectorReadyView {
  const view = presentTubeInspector(presentationInput(overrides));
  if (view.kind !== 'ready') throw new Error(`expected ready view, got ${view.kind}`);
  return view;
}

function segment(overrides: Partial<SegmentLive> = {}): SegmentLive {
  return {
    loopId: 'compressor-1',
    segment: 'suction',
    tStart: 280,
    tEnd: 280,
    tPoint: 281,
    pressure: 800_000,
    massFlow: 0.01234,
    ...overrides,
  };
}

describe('presentTubeInspector selection and ownership', () => {
  it('presents the exact empty copy for no selection and a part selection', () => {
    const expected = {
      kind: 'empty',
      heading: 'Tube',
      hint: 'Select a tube to inspect it.',
    };
    expect(presentTubeInspector(presentationInput({ selected: null }))).toEqual(expected);
    expect(
      presentTubeInspector(
        presentationInput({ selected: { kind: 'part', id: SOURCE.id } }),
      ),
    ).toEqual(expected);
  });

  it('distinguishes a missing edge from a missing route while preserving empty-state copy', () => {
    expect(
      presentTubeInspector(
        presentationInput({ selected: { kind: 'tube', id: 'gone-edge' } }),
      ),
    ).toEqual({
      kind: 'missing',
      reason: 'edge',
      edgeId: 'gone-edge',
      heading: 'Tube',
      hint: 'Select a tube to inspect it.',
    });
    expect(presentTubeInspector(presentationInput({ routes: {} }))).toEqual({
      kind: 'missing',
      reason: 'route',
      edgeId: EDGE.id,
      heading: 'Tube',
      hint: 'Select a tube to inspect it.',
    });
  });

  it('gives tube and interior-waypoint selection the same inspector owner', () => {
    const tube = presentTubeInspector(presentationInput());
    const waypointSelection: WorkshopSelection = {
      kind: 'waypoint',
      id: EDGE.id,
      waypointIndex: 7,
    };
    const waypoint = presentTubeInspector(presentationInput({ selected: waypointSelection }));
    expect(waypoint).toEqual(tube);
    expect(waypoint.kind).toBe('ready');
  });
});

describe('presentTubeInspector ready presentation', () => {
  it('pins names, gauge options, readout order, units, precision, and geometry', () => {
    const view = ready();
    expect(view.heading).toBe('Tube');
    expect(view.edgeId).toBe(EDGE.id);
    expect(view.run).toBe('Compressor 1 → Condenser 2');
    expect(view.gauge).toEqual({
      label: 'Gauge',
      currentValue: '3/8',
      options: [
        { value: '1/4', label: '1/4″ ACR' },
        { value: '3/8', label: '3/8″ ACR' },
        { value: '1/2', label: '1/2″ ACR' },
        { value: '5/8', label: '5/8″ ACR' },
        { value: '3/4', label: '3/4″ ACR' },
        { value: '7/8', label: '7/8″ ACR' },
      ],
    });
    expect(view.readouts).toEqual([
      { label: 'Inner ⌀', value: '7.9 mm' },
      { label: 'Min bend R', value: '33.3 mm' },
      { label: 'Developed length', value: '570 mm' },
      { label: 'Bends', value: '0 (0°)' },
      { label: 'Waypoints', value: '0' },
      { label: 'Routing', value: 'auto' },
    ]);
    expect(view.bends).toEqual({ kind: 'ok', message: 'No min-bend violations.' });
    expect(view.live).toBeNull();
    expect(view.collisions).toBeNull();
    expect(view.deleteAction).toEqual({
      label: 'Delete tube',
      title: 'Remove this tube (deletes the graph edge)',
    });
  });

  it('uses the canonical 3/8 gauge consistently for an invalid stored id', () => {
    const invalidRoute = { ...ROUTE, gaugeId: 'bogus' };
    const view = ready({ routes: { [EDGE.id]: invalidRoute } });
    expect(view.gauge.currentValue).toBe(DEFAULT_GAUGE_ID);
    expect(view.readouts.slice(0, 2)).toEqual([
      { label: 'Inner ⌀', value: '7.9 mm' },
      { label: 'Min bend R', value: '33.3 mm' },
    ]);
  });

  it('falls back to edge endpoint ids and the unplaced state when endpoint nodes are missing', () => {
    const edge: PartEdge = { ...EDGE, source: 'missing-compressor' };
    const view = ready({
      edges: [edge],
      nodeById: new Map([[TARGET.id, TARGET]]),
    });
    expect(view.run).toBe('missing-compressor → Condenser 2');
    expect(view.readouts).toContainEqual({ label: 'Developed length', value: '—' });
    expect(view.readouts).toContainEqual({ label: 'Bends', value: '—' });
    expect(view.bends).toEqual({
      kind: 'unplaced',
      message: 'Tube endpoints are not placed yet.',
    });
  });

  it('uses the named point for equal endpoint temperatures and omits optional line ΔP', () => {
    const view = ready({
      liveBinding: { segments: { [EDGE.id]: segment() }, stale: false },
    });
    expect(view.live).toEqual({
      heading: 'Suction line',
      staleBadge: null,
      readouts: [
        { label: 'Temperature', value: '7.9 °C' },
        { label: 'Pressure', value: '8 bar' },
        { label: 'Mass flow', value: '12.34 g/s' },
      ],
      staleHint: null,
    });
  });

  it('shows a temperature range, optional line ΔP, and the exact stale copy', () => {
    const view = ready({
      liveBinding: {
        segments: {
          [EDGE.id]: segment({
            segment: 'twoPhase',
            tStart: 280,
            tEnd: 290,
            pressure: 1_234_567,
            pressureDrop: 12_345,
            massFlow: 0.001234,
          }),
        },
        stale: true,
      },
    });
    expect(view.live).toEqual({
      heading: 'Two-phase line',
      staleBadge: 'stale',
      readouts: [
        { label: 'Temperature', value: '6.9 °C → 16.9 °C' },
        { label: 'Pressure', value: '12.35 bar' },
        { label: 'Line ΔP', value: '12.35 kPa' },
        { label: 'Mass flow', value: '1.23 g/s' },
      ],
      staleHint: 'Design changed since the last solve — values are stale; re-run.',
    });
  });

  it('formats min-bend violations and the manual-route state', () => {
    const hairpinSource = node('compressor-hairpin', 'compressor');
    const hairpinTarget = node('condenser-hairpin', 'condenser');
    const nodeById = new Map([
      [hairpinSource.id, hairpinSource],
      [hairpinTarget.id, hairpinTarget],
    ]);
    const edge: PartEdge = {
      ...EDGE,
      source: hairpinSource.id,
      target: hairpinTarget.id,
    };
    const transforms: Record<string, PartTransform> = {
      [hairpinSource.id]: { position: [-0.09, -0.15, 0], rotationY: 0 },
      [hairpinTarget.id]: { position: [-0.14, 0.03, 0], rotationY: Math.PI },
    };
    const route: TubeRoute = {
      waypoints: [[1, 0, 0]],
      gaugeId: '3/8',
      autoRouted: false,
    };
    const view = ready({
      edges: [edge],
      routes: { [EDGE.id]: route },
      nodeById,
      transforms,
    });
    expect(view.readouts).toContainEqual({ label: 'Waypoints', value: '1' });
    expect(view.readouts).toContainEqual({ label: 'Routing', value: 'manual' });
    expect(view.bends).toEqual({
      kind: 'violations',
      heading: 'Min-bend violations',
      items: ['Waypoint 1: radius 24.9 mm < required 33.3 mm'],
      hint:
        "Bends tighter than the gauge minimum are painted red. They don't block simulation but aren't physically bendable at this radius.",
    });
  });

  it('labels the start and end lead-out boundary violations', () => {
    const view = ready({
      transforms: {
        [SOURCE.id]: TRANSFORMS[SOURCE.id],
        [TARGET.id]: { position: [-0.2, 0.08, 0], rotationY: 0 },
      },
    });
    expect(view.bends).toEqual({
      kind: 'violations',
      heading: 'Min-bend violations',
      items: [
        'Start lead-out: radius 0 mm < required 33.3 mm',
        'End lead-out: radius 0 mm < required 33.3 mm',
      ],
      hint:
        "Bends tighter than the gauge minimum are painted red. They don't block simulation but aren't physically bendable at this radius.",
    });
  });

  it('filters collisions in store order and applies node-name fallbacks', () => {
    const view = ready({
      collisions: [
        { edgeId: 'other-edge', kind: 'tube', otherId: EDGE.id },
        { edgeId: EDGE.id, kind: 'part', otherId: TARGET.id },
        { edgeId: EDGE.id, kind: 'part', otherId: 'missing-part' },
        { edgeId: EDGE.id, kind: 'tube', otherId: 'edge-2' },
      ],
    });
    expect(view.collisions).toEqual({
      heading: 'Collisions',
      items: [
        'Passes through Condenser 2 — move the part or reroute',
        'Passes through missing-part — move the part or reroute',
        'Crosses another tube — offset a waypoint or change decks',
      ],
    });
  });
});

describe('planTubeGaugeChange', () => {
  const base = {
    edgeId: EDGE.id,
    edge: EDGE,
    route: ROUTE,
    nodeById: NODES,
    transforms: TRANSFORMS,
  };

  it('is an exact no-op for the currently stored gauge id', () => {
    expect(planTubeGaugeChange({ ...base, gaugeId: ROUTE.gaugeId })).toEqual({
      kind: 'noop',
    });
  });

  it('rejects an unknown requested gauge id without introducing invalid route state', () => {
    expect(planTubeGaugeChange({ ...base, gaugeId: 'not-a-gauge' })).toEqual({
      kind: 'noop',
    });
  });

  it('plans one route replacement and resolved writeback for a real gauge change', () => {
    const plan = planTubeGaugeChange({ ...base, gaugeId: '5/8' });
    expect(plan.kind).toBe('change');
    if (plan.kind !== 'change') throw new Error('expected change plan');
    expect(plan.edgeId).toBe(EDGE.id);
    expect(plan.route).toEqual({ ...ROUTE, gaugeId: '5/8' });
    expect(plan.route.waypoints).toBe(ROUTE.waypoints);
    expect(plan.writeback?.gauge.id).toBe('5/8');
    expect(plan.writeback?.geometry.developedLength).toBeCloseTo(0.57, 12);
  });

  it('still plans the store update when endpoints cannot resolve, but omits writeback', () => {
    const plan = planTubeGaugeChange({
      ...base,
      gaugeId: '1/2',
      nodeById: new Map(),
    });
    expect(plan).toEqual({
      kind: 'change',
      edgeId: EDGE.id,
      route: { ...ROUTE, gaugeId: '1/2' },
      writeback: null,
    });
  });

  it('sanitizes an invalid stored id when the canonical displayed fallback is chosen', () => {
    const route = { ...ROUTE, gaugeId: 'bogus' };
    const plan = planTubeGaugeChange({
      ...base,
      route,
      gaugeId: DEFAULT_GAUGE_ID,
    });
    expect(plan.kind).toBe('change');
    if (plan.kind !== 'change') throw new Error('expected fallback-sanitizing change');
    expect(plan.route.gaugeId).toBe(DEFAULT_GAUGE_ID);
    expect(plan.writeback?.gauge.id).toBe(DEFAULT_GAUGE_ID);
  });

  it('applies the store update before resolved writeback and reports no-ops', () => {
    const calls: string[] = [];
    let scheduledEdgeId: string | undefined;
    let scheduledGaugeId: string | undefined;
    const setRoute = vi.fn(() => calls.push('setRoute'));
    const schedule = vi.fn(
      (edgeId: string, _geometry: unknown, gauge: { id: string }) => {
        calls.push('schedule');
        scheduledEdgeId = edgeId;
        scheduledGaugeId = gauge.id;
      },
    );
    const adapter = { setRoute, schedule };

    const change = planTubeGaugeChange({ ...base, gaugeId: '5/8' });
    expect(applyTubeGaugeChangePlan(change, adapter)).toBe(true);
    expect(calls).toEqual(['setRoute', 'schedule']);
    expect(setRoute).toHaveBeenCalledWith(EDGE.id, { ...ROUTE, gaugeId: '5/8' });
    expect(scheduledEdgeId).toBe(EDGE.id);
    expect(scheduledGaugeId).toBe('5/8');

    calls.length = 0;
    expect(applyTubeGaugeChangePlan({ kind: 'noop' }, adapter)).toBe(false);
    expect(calls).toEqual([]);
  });

  it('applies an unresolved route without scheduling and tolerates an absent writer', () => {
    const calls: string[] = [];
    const unresolved = planTubeGaugeChange({
      ...base,
      gaugeId: '1/2',
      nodeById: new Map(),
    });
    expect(
      applyTubeGaugeChangePlan(unresolved, {
        setRoute: () => calls.push('setRoute'),
        schedule: () => calls.push('schedule'),
      }),
    ).toBe(true);
    expect(calls).toEqual(['setRoute']);

    const resolved = planTubeGaugeChange({ ...base, gaugeId: '5/8' });
    expect(
      applyTubeGaugeChangePlan(resolved, { setRoute: () => calls.push('setRoute-no-writer') }),
    ).toBe(true);
    expect(calls).toEqual(['setRoute', 'setRoute-no-writer']);
  });
});
