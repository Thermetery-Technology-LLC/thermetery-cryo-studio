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
import { deleteTubeEdge } from './deleteTube';
import type { RouteWriteback } from './writeback';
import { useLiveBinding } from '../bindings/useLiveBinding';
import {
  applyTubeGaugeChangePlan,
  planTubeGaugeChange,
  presentTubeInspector,
} from './tubeInspectorModel';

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
  const nodeById = useMemo(() => new Map(nodes.map((n) => [n.id, n] as const)), [nodes]);
  const transforms = useWorkshopStore((s) => s.transforms);
  const liveBinding = useLiveBinding();
  const presentation = useMemo(
    () =>
      presentTubeInspector({
        selected,
        edges,
        routes,
        nodeById,
        transforms,
        collisions: allCollisions,
        liveBinding,
      }),
    [selected, edges, routes, nodeById, transforms, allCollisions, liveBinding],
  );

  if (presentation.kind !== 'ready') {
    return (
      <div className="ws-tube-insp">
        <h3>{presentation.heading}</h3>
        <p className="hint">{presentation.hint}</p>
      </div>
    );
  }

  const onGauge = (id: string): void => {
    const edge = edges.find((candidate) => candidate.id === presentation.edgeId);
    const route = routes[presentation.edgeId];
    if (!edge || !route) return;
    const plan = planTubeGaugeChange({
      edgeId: presentation.edgeId,
      edge,
      route,
      gaugeId: id,
      nodeById,
      transforms,
    });
    applyTubeGaugeChangePlan(plan, {
      setRoute,
      schedule: (edgeId, geometry, gauge) => writeback.schedule(edgeId, geometry, gauge),
    });
  };

  return (
    <div className="ws-tube-insp">
      <h3>{presentation.heading}</h3>
      <p className="ws-tube-run">{presentation.run}</p>

      <label className="ws-tube-field">
        <span className="ws-tube-label">{presentation.gauge.label}</span>
        <select
          className="ws-tube-select"
          value={presentation.gauge.currentValue}
          onChange={(e) => onGauge(e.target.value)}
        >
          {presentation.gauge.options.map((option) => (
            <option key={option.value} value={option.value}>
              {option.label}
            </option>
          ))}
        </select>
      </label>

      <dl className="ws-tube-readouts">
        {presentation.readouts.map((readout) => (
          <div className="ws-tube-readout" key={readout.label}>
            <dt>{readout.label}</dt>
            <dd>{readout.value}</dd>
          </div>
        ))}
      </dl>

      {presentation.live && (
        <div className="ws-tube-live">
          <h4>
            {presentation.live.heading}
            {presentation.live.staleBadge && (
              <span className="ws-tube-stale-badge">{presentation.live.staleBadge}</span>
            )}
          </h4>
          <dl className="ws-tube-readouts">
            {presentation.live.readouts.map((readout) => (
              <div className="ws-tube-readout" key={readout.label}>
                <dt>{readout.label}</dt>
                <dd>{readout.value}</dd>
              </div>
            ))}
          </dl>
          {presentation.live.staleHint && (
            <p className="hint">{presentation.live.staleHint}</p>
          )}
        </div>
      )}

      {presentation.bends.kind === 'violations' ? (
        <div className="ws-tube-violations" role="alert">
          <h4>{presentation.bends.heading}</h4>
          <ul>
            {presentation.bends.items.map((item, index) => (
              <li key={index}>{item}</li>
            ))}
          </ul>
          <p className="hint">{presentation.bends.hint}</p>
        </div>
      ) : presentation.bends.kind === 'ok' ? (
        <p className="ws-tube-ok">{presentation.bends.message}</p>
      ) : (
        <p className="hint">{presentation.bends.message}</p>
      )}

      {/* v2.1 collision detection (tubes/collision.ts): the whole tube is
          painted with the danger material while any entry exists here. */}
      {presentation.collisions && (
        <div className="ws-tube-violations" role="alert">
          <h4>{presentation.collisions.heading}</h4>
          <ul>
            {presentation.collisions.items.map((item, index) => (
              <li key={index}>{item}</li>
            ))}
          </ul>
        </div>
      )}

      {/* Deleting a tube = deleting the edge (PLAN-v2 §3.3). Same action as
          pressing Delete with the tube selected. */}
      <button
        type="button"
        className="btn ws-tube-delete"
        onClick={() => deleteTubeEdge(presentation.edgeId, writeback)}
        title={presentation.deleteAction.title}
      >
        {presentation.deleteAction.label}
      </button>
    </div>
  );
}
