/**
 * Tube inspector (PLAN-v2 §3.4, §2.5) — the right-dock panel for a selected
 * tube. Gauge picker (from gauges.ts), computed developed-length / bend-count
 * readouts, and the min-bend violation list. Changing the gauge updates the
 * route in the workshop store and schedules a debounced writeback so the engine
 * sees the new inner diameter.
 *
 * Readouts are strict-SI values formatted for display via src/ui/units.ts (mm).
 * This is a plain DOM component (not R3F) rendered in the workshop dock.
 */
import { useMemo } from 'react';
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore } from '../../../store/workshopStore';
import { fmt, fmtMdot, fmtMm, fmtP, fmtT } from '../../units';
import { partName } from '../../builder/compile';
import { TUBE_GAUGES, gaugeById, innerDiameter } from './gauges';
import { resolveRoute } from './resolveRoute';
import { deleteTubeEdge } from './deleteTube';
import type { RouteWriteback } from './writeback';
import { useLiveBinding } from '../bindings/useLiveBinding';

/** Human label for a segment role, for the live-physics readout header. */
const SEGMENT_LABEL: Record<string, string> = {
  suction: 'Suction line',
  discharge: 'Discharge line',
  liquid: 'Liquid line',
  twoPhase: 'Two-phase line',
};

export interface TubeInspectorProps {
  /** Debounced writeback used to push a gauge change to the engine. */
  writeback: RouteWriteback;
}

export function TubeInspector({ writeback }: TubeInspectorProps) {
  const selected = useWorkshopStore((s) => s.selected);
  const routes = useWorkshopStore((s) => s.routes);
  const setRoute = useWorkshopStore((s) => s.setRoute);
  const allCollisions = useWorkshopStore((s) => s.collisions);
  const nodes = useAppStore((s) => s.nodes);
  const edges = useAppStore((s) => s.edges);

  const edgeId = selected?.kind === 'tube' ? selected.id : null;
  const edge = useMemo(
    () => (edgeId ? (edges.find((e) => e.id === edgeId) ?? null) : null),
    [edges, edgeId],
  );
  const route = edgeId ? routes[edgeId] : undefined;

  const nodeById = useMemo(() => new Map(nodes.map((n) => [n.id, n] as const)), [nodes]);
  const transforms = useWorkshopStore((s) => s.transforms);

  const resolved = useMemo(() => {
    if (!edge || !route) return null;
    return resolveRoute(edge, route, nodeById, transforms);
  }, [edge, route, nodeById, transforms]);

  // Live physics for the selected tube (§2.6): segment role, temperature,
  // pressure, mass flow, ΔP — the readout companion to the tube paint.
  const liveBinding = useLiveBinding();
  const live = edgeId ? liveBinding.segments[edgeId] : undefined;

  if (!edgeId || !edge || !route) {
    return (
      <div className="ws-tube-insp">
        <h3>Tube</h3>
        <p className="hint">Select a tube to inspect it.</p>
      </div>
    );
  }

  const src = nodeById.get(edge.source);
  const tgt = nodeById.get(edge.target);
  const gauge = gaugeById(route.gaugeId) ?? TUBE_GAUGES[0];

  const onGauge = (id: string): void => {
    if (id === route.gaugeId) return;
    setRoute(edgeId, { ...route, gaugeId: id });
    // Re-derive geometry against the NEW gauge and schedule the writeback.
    const next = resolveRoute(edge, { ...route, gaugeId: id }, nodeById, transforms);
    if (next) writeback.schedule(edgeId, next.geometry, next.gauge);
  };

  const geom = resolved?.geometry;
  const violations = geom?.violations ?? [];
  const collisions = allCollisions.filter((c) => c.edgeId === edgeId);

  return (
    <div className="ws-tube-insp">
      <h3>Tube</h3>
      <p className="ws-tube-run">
        {src ? partName(src) : edge.source} → {tgt ? partName(tgt) : edge.target}
      </p>

      <label className="ws-tube-field">
        <span className="ws-tube-label">Gauge</span>
        <select
          className="ws-tube-select"
          value={route.gaugeId}
          onChange={(e) => onGauge(e.target.value)}
        >
          {TUBE_GAUGES.map((g) => (
            <option key={g.id} value={g.id}>
              {g.label}
            </option>
          ))}
        </select>
      </label>

      <dl className="ws-tube-readouts">
        <div className="ws-tube-readout">
          <dt>Inner ⌀</dt>
          <dd>{fmtMm(innerDiameter(gauge))}</dd>
        </div>
        <div className="ws-tube-readout">
          <dt>Min bend R</dt>
          <dd>{fmtMm(gauge.minBendRadius)}</dd>
        </div>
        <div className="ws-tube-readout">
          <dt>Developed length</dt>
          <dd>{geom ? fmtMm(geom.developedLength) : '—'}</dd>
        </div>
        <div className="ws-tube-readout">
          <dt>Bends</dt>
          <dd>{geom ? `${geom.bendCount} (${fmt((geom.totalBendAngle * 180) / Math.PI, 0)}°)` : '—'}</dd>
        </div>
        <div className="ws-tube-readout">
          <dt>Waypoints</dt>
          <dd>{route.waypoints.length}</dd>
        </div>
        <div className="ws-tube-readout">
          <dt>Routing</dt>
          <dd>{route.autoRouted ? 'auto' : 'manual'}</dd>
        </div>
      </dl>

      {live && (
        <div className="ws-tube-live">
          <h4>
            {SEGMENT_LABEL[live.segment] ?? live.segment}
            {liveBinding.stale && <span className="ws-tube-stale-badge">stale</span>}
          </h4>
          <dl className="ws-tube-readouts">
            <div className="ws-tube-readout">
              <dt>Temperature</dt>
              <dd>
                {live.tStart === live.tEnd
                  ? fmtT(live.tPoint)
                  : `${fmtT(live.tStart)} → ${fmtT(live.tEnd)}`}
              </dd>
            </div>
            <div className="ws-tube-readout">
              <dt>Pressure</dt>
              <dd>{fmtP(live.pressure)}</dd>
            </div>
            {live.pressureDrop !== undefined && (
              <div className="ws-tube-readout">
                <dt>Line ΔP</dt>
                <dd>{fmt(live.pressureDrop / 1000, 2)} kPa</dd>
              </div>
            )}
            <div className="ws-tube-readout">
              <dt>Mass flow</dt>
              <dd>{fmtMdot(live.massFlow)}</dd>
            </div>
          </dl>
          {liveBinding.stale && (
            <p className="hint">Design changed since the last solve — values are stale; re-run.</p>
          )}
        </div>
      )}

      {violations.length > 0 ? (
        <div className="ws-tube-violations" role="alert">
          <h4>Min-bend violations</h4>
          <ul>
            {violations.map((v, i) => (
              <li key={i}>
                {v.waypointIndex < 0
                  ? 'Start lead-out'
                  : v.waypointIndex >= route.waypoints.length
                    ? 'End lead-out'
                    : `Waypoint ${v.waypointIndex + 1}`}
                : radius {fmtMm(v.achievedRadius)} &lt; required {fmtMm(v.requiredRadius)}
              </li>
            ))}
          </ul>
          <p className="hint">
            Bends tighter than the gauge minimum are painted red. They don't block simulation but
            aren't physically bendable at this radius.
          </p>
        </div>
      ) : geom ? (
        <p className="ws-tube-ok">No min-bend violations.</p>
      ) : (
        <p className="hint">Tube endpoints are not placed yet.</p>
      )}

      {/* v2.1 collision detection (tubes/collision.ts): the whole tube is
          painted with the danger material while any entry exists here. */}
      {collisions.length > 0 && (
        <div className="ws-tube-violations" role="alert">
          <h4>Collisions</h4>
          <ul>
            {collisions.map((c, i) => (
              <li key={i}>
                {c.kind === 'part'
                  ? `Passes through ${(() => {
                      const n = nodeById.get(c.otherId);
                      return n ? partName(n) : c.otherId;
                    })()} — move the part or reroute`
                  : 'Crosses another tube — offset a waypoint or change decks'}
              </li>
            ))}
          </ul>
        </div>
      )}

      {/* Deleting a tube = deleting the edge (PLAN-v2 §3.3). Same action as
          pressing Delete with the tube selected. */}
      <button
        type="button"
        className="btn ws-tube-delete"
        onClick={() => deleteTubeEdge(edgeId, writeback)}
        title="Remove this tube (deletes the graph edge)"
      >
        Delete tube
      </button>
    </div>
  );
}
