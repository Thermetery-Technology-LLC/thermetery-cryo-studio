/**
 * Pure, display-ready Tube Inspector presentation and gauge-change policy.
 *
 * The React adapter owns store subscriptions and dispatch only. This module owns the selected
 * tube/waypoint lookup, route resolution, formatting, status branches, and the exact writeback
 * payload produced by a gauge change.
 */
import { partName } from '../../../domain/graph/compile';
import {
  DEFAULT_GAUGE_ID,
  TUBE_GAUGES,
  gaugeById,
  innerDiameter,
  type TubeGauge,
} from '../../../domain/workshop/gauges';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import type {
  PartTransform,
  TubeRoute,
  WorkshopSelection,
} from '../../../store/workshopState';
import type { TubeCollision } from '../../../store/workshopStore';
import { fmt, fmtMdot, fmtMm, fmtP, fmtT } from '../../units';
import type { SegmentLive } from '../bindings/liveValues';
import { resolveRoute } from './resolveRoute';
import type { RouteGeometry } from './routeMath';
import { selectedTubeEdgeId } from './tubeInteraction';

const HEADING = 'Tube';
const EMPTY_HINT = 'Select a tube to inspect it.';

/** Human label for a segment role, for the live-physics readout header. */
const SEGMENT_LABEL: Readonly<Record<string, string>> = {
  suction: 'Suction line',
  discharge: 'Discharge line',
  liquid: 'Liquid line',
  twoPhase: 'Two-phase line',
};

export interface TubeInspectorReadout {
  label: string;
  value: string;
}

export interface TubeInspectorGaugeOption {
  value: string;
  label: string;
}

export interface TubeInspectorGaugeView {
  label: string;
  currentValue: string;
  options: readonly TubeInspectorGaugeOption[];
}

export interface TubeInspectorLiveView {
  heading: string;
  staleBadge: string | null;
  readouts: TubeInspectorReadout[];
  staleHint: string | null;
}

export type TubeInspectorBendView =
  | {
      kind: 'violations';
      heading: string;
      items: string[];
      hint: string;
    }
  | { kind: 'ok'; message: string }
  | { kind: 'unplaced'; message: string };

export interface TubeInspectorCollisionView {
  heading: string;
  items: string[];
}

export interface TubeInspectorEmptyView {
  kind: 'empty';
  heading: string;
  hint: string;
}

/**
 * A selected tube/waypoint whose graph edge or workshop route disappeared between store reads.
 * It renders exactly like the current empty state; `reason` is adapter/test evidence only.
 */
export interface TubeInspectorMissingView {
  kind: 'missing';
  reason: 'edge' | 'route';
  edgeId: string;
  heading: string;
  hint: string;
}

export interface TubeInspectorReadyView {
  kind: 'ready';
  heading: string;
  edgeId: string;
  run: string;
  gauge: TubeInspectorGaugeView;
  readouts: TubeInspectorReadout[];
  live: TubeInspectorLiveView | null;
  bends: TubeInspectorBendView;
  collisions: TubeInspectorCollisionView | null;
  deleteAction: {
    label: string;
    title: string;
  };
}

export type TubeInspectorView =
  | TubeInspectorEmptyView
  | TubeInspectorMissingView
  | TubeInspectorReadyView;

export interface TubeInspectorLiveInput {
  segments: Readonly<Record<string, SegmentLive | undefined>>;
  stale: boolean;
}

export interface TubeInspectorPresentationInput {
  selected: WorkshopSelection | null;
  edges: readonly PartEdge[];
  routes: Readonly<Record<string, TubeRoute | undefined>>;
  nodeById: ReadonlyMap<string, PartNode>;
  transforms: Readonly<Record<string, PartTransform>>;
  collisions: readonly TubeCollision[];
  liveBinding: TubeInspectorLiveInput;
}

const GAUGE_OPTIONS: readonly TubeInspectorGaugeOption[] = TUBE_GAUGES.map((g) => ({
  value: g.id,
  label: g.label,
}));

function emptyView(): TubeInspectorEmptyView {
  return { kind: 'empty', heading: HEADING, hint: EMPTY_HINT };
}

function missingView(
  edgeId: string,
  reason: TubeInspectorMissingView['reason'],
): TubeInspectorMissingView {
  return { kind: 'missing', reason, edgeId, heading: HEADING, hint: EMPTY_HINT };
}

function presentLive(live: SegmentLive, stale: boolean): TubeInspectorLiveView {
  const readouts: TubeInspectorReadout[] = [
    {
      label: 'Temperature',
      value:
        live.tStart === live.tEnd
          ? fmtT(live.tPoint)
          : `${fmtT(live.tStart)} → ${fmtT(live.tEnd)}`,
    },
    { label: 'Pressure', value: fmtP(live.pressure) },
  ];
  if (live.pressureDrop !== undefined) {
    readouts.push({ label: 'Line ΔP', value: `${fmt(live.pressureDrop / 1000, 2)} kPa` });
  }
  readouts.push({ label: 'Mass flow', value: fmtMdot(live.massFlow) });

  return {
    heading: SEGMENT_LABEL[live.segment] ?? live.segment,
    staleBadge: stale ? 'stale' : null,
    readouts,
    staleHint: stale
      ? 'Design changed since the last solve — values are stale; re-run.'
      : null,
  };
}

function violationLocation(waypointIndex: number, waypointCount: number): string {
  if (waypointIndex < 0) return 'Start lead-out';
  if (waypointIndex >= waypointCount) return 'End lead-out';
  return `Waypoint ${waypointIndex + 1}`;
}

function presentBends(
  geometry: RouteGeometry | undefined,
  waypointCount: number,
): TubeInspectorBendView {
  const violations = geometry?.violations ?? [];
  if (violations.length > 0) {
    return {
      kind: 'violations',
      heading: 'Min-bend violations',
      items: violations.map(
        (violation) =>
          `${violationLocation(violation.waypointIndex, waypointCount)}: radius ${fmtMm(violation.achievedRadius)} < required ${fmtMm(violation.requiredRadius)}`,
      ),
      hint:
        "Bends tighter than the gauge minimum are painted red. They don't block simulation but aren't physically bendable at this radius.",
    };
  }
  return geometry
    ? { kind: 'ok', message: 'No min-bend violations.' }
    : { kind: 'unplaced', message: 'Tube endpoints are not placed yet.' };
}

function presentCollisions(
  edgeId: string,
  allCollisions: readonly TubeCollision[],
  nodeById: ReadonlyMap<string, PartNode>,
): TubeInspectorCollisionView | null {
  const collisions = allCollisions.filter((collision) => collision.edgeId === edgeId);
  if (collisions.length === 0) return null;
  return {
    heading: 'Collisions',
    items: collisions.map((collision) => {
      if (collision.kind !== 'part') {
        return 'Crosses another tube — offset a waypoint or change decks';
      }
      const node = nodeById.get(collision.otherId);
      return `Passes through ${node ? partName(node) : collision.otherId} — move the part or reroute`;
    }),
  };
}

export function presentTubeInspector({
  selected,
  edges,
  routes,
  nodeById,
  transforms,
  collisions,
  liveBinding,
}: TubeInspectorPresentationInput): TubeInspectorView {
  const edgeId = selectedTubeEdgeId(selected);
  if (!edgeId) return emptyView();

  const edge = edges.find((candidate) => candidate.id === edgeId);
  if (!edge) return missingView(edgeId, 'edge');
  const route = routes[edgeId];
  if (!route) return missingView(edgeId, 'route');

  const resolved = resolveRoute(edge, route, nodeById, transforms);
  const geometry = resolved?.geometry;
  // Invalid persisted ids are defensive-only (design loading sanitizes them), but readouts and
  // route geometry must still agree on the same canonical fallback.
  const gauge = gaugeById(route.gaugeId) ?? gaugeById(DEFAULT_GAUGE_ID)!;
  const source = nodeById.get(edge.source);
  const target = nodeById.get(edge.target);
  const live = liveBinding.segments[edgeId];

  return {
    kind: 'ready',
    heading: HEADING,
    edgeId,
    run: `${source ? partName(source) : edge.source} → ${target ? partName(target) : edge.target}`,
    gauge: {
      label: 'Gauge',
      currentValue: gauge.id,
      options: GAUGE_OPTIONS,
    },
    readouts: [
      { label: 'Inner ⌀', value: fmtMm(innerDiameter(gauge)) },
      { label: 'Min bend R', value: fmtMm(gauge.minBendRadius) },
      { label: 'Developed length', value: geometry ? fmtMm(geometry.developedLength) : '—' },
      {
        label: 'Bends',
        value: geometry
          ? `${geometry.bendCount} (${fmt((geometry.totalBendAngle * 180) / Math.PI, 0)}°)`
          : '—',
      },
      { label: 'Waypoints', value: String(route.waypoints.length) },
      { label: 'Routing', value: route.autoRouted ? 'auto' : 'manual' },
    ],
    live: live ? presentLive(live, liveBinding.stale) : null,
    bends: presentBends(geometry, route.waypoints.length),
    collisions: presentCollisions(edgeId, collisions, nodeById),
    deleteAction: {
      label: 'Delete tube',
      title: 'Remove this tube (deletes the graph edge)',
    },
  };
}

export interface TubeGaugeChangeInput {
  edgeId: string;
  edge: PartEdge;
  route: TubeRoute;
  gaugeId: string;
  nodeById: ReadonlyMap<string, PartNode>;
  transforms: Readonly<Record<string, PartTransform>>;
}

export type TubeGaugeChangePlan =
  | { kind: 'noop' }
  | {
      kind: 'change';
      edgeId: string;
      route: TubeRoute;
      writeback: { geometry: RouteGeometry; gauge: TubeGauge } | null;
    };

/** Side-effect boundary for applying a gauge-change plan in the required order. */
export interface TubeGaugeChangeAdapter {
  setRoute(edgeId: string, route: TubeRoute): void;
  /** Optional so the native null-writer path has the same executable policy. */
  schedule?(edgeId: string, geometry: RouteGeometry, gauge: TubeGauge): void;
}

/**
 * Plan the adapter's `setRoute` followed by optional debounced writeback. Equality is the exact
 * stored gauge id, matching the current onChange guard. Unknown requested ids are rejected
 * because the UI options can only emit table gauges. An unresolved route still updates the store
 * but cannot schedule geometry writeback.
 */
export function planTubeGaugeChange({
  edgeId,
  edge,
  route,
  gaugeId,
  nodeById,
  transforms,
}: TubeGaugeChangeInput): TubeGaugeChangePlan {
  if (gaugeId === route.gaugeId || !gaugeById(gaugeId)) return { kind: 'noop' };
  const nextRoute = { ...route, gaugeId };
  const resolved = resolveRoute(edge, nextRoute, nodeById, transforms);
  return {
    kind: 'change',
    edgeId,
    route: nextRoute,
    writeback: resolved ? { geometry: resolved.geometry, gauge: resolved.gauge } : null,
  };
}

/** Apply a planned route replacement before its optional engine writeback. */
export function applyTubeGaugeChangePlan(
  plan: TubeGaugeChangePlan,
  adapter: TubeGaugeChangeAdapter,
): boolean {
  if (plan.kind === 'noop') return false;
  adapter.setRoute(plan.edgeId, plan.route);
  if (plan.writeback && adapter.schedule) {
    adapter.schedule(plan.edgeId, plan.writeback.geometry, plan.writeback.gauge);
  }
  return true;
}
