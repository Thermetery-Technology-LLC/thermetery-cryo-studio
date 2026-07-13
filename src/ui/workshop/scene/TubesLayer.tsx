/**
 * Tube layer (PLAN-v2 §3.3) — renders every graph edge as a routed TubeMesh and
 * owns tube interaction: selection, waypoint editing (drag / insert / delete),
 * the port-to-port connect gesture, and the debounced engine writeback.
 *
 * Data sources (§2.7): edges come from appStore (single source of connection
 * truth); routes + transforms + selection from workshopStore; per-frame drag
 * updates rebuild geometry imperatively (no store writes until drag end).
 *
 * Connect gesture: click an OUTPUT port, then an INPUT port → appStore.onConnect
 * (same path as the 2D builder). Deleting a tube = deleting its edge.
 *
 * Strict SI: meters.
 */
import {
  useCallback,
  useEffect,
  useMemo,
} from 'react';
import type { Vector3 } from 'three';
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore } from '../../../store/workshopStore';
import { resolveRoute } from '../tubes/resolveRoute';
import type { RouteWriteback } from '../tubes/writeback';
import { syncRoutesToEngine } from '../tubes/routeSync';
import { deleteTubeEdge } from '../tubes/deleteTube';
import { useLiveBinding } from '../bindings/useLiveBinding';
import {
  applyRouteEdit,
  commitWaypointsEdit,
  insertWaypointEdit,
  portClickTransition,
  removeWaypointEdit,
  type PendingPort,
  type RouteEdit,
} from '../tubes/tubeInteraction';
import PortNubs from './PortNubs';
import TubeEdge from './TubeEdge';

/**
 * True when the event target is a form control (mirrors WorkshopView's guard):
 * Delete/Backspace inside an Inspector field must edit text, not the scene.
 */
function isEditingTarget(target: EventTarget | null): boolean {
  const el = target as HTMLElement | null;
  if (el === null) return false;
  const tag = el.tagName;
  return tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA' || el.isContentEditable;
}

// ---------------------------------------------------------------------------
// TubesLayer
// ---------------------------------------------------------------------------

export interface TubesLayerProps {
  /** Shared debounced route→engine writeback (owned by WorkshopView). */
  writeback: RouteWriteback;
}

export default function TubesLayer({ writeback }: TubesLayerProps) {
  const edges = useAppStore((s) => s.edges);
  const nodes = useAppStore((s) => s.nodes);
  const onConnect = useAppStore((s) => s.onConnect);

  const setSelectedNode = useAppStore((s) => s.setSelectedNode);
  const routes = useWorkshopStore((s) => s.routes);
  const transforms = useWorkshopStore((s) => s.transforms);
  const setRoute = useWorkshopStore((s) => s.setRoute);
  const selected = useWorkshopStore((s) => s.selected);
  const select = useWorkshopStore((s) => s.select);
  const pending = useWorkshopStore((s) => s.pendingPort);
  const setPendingPort = useWorkshopStore((s) => s.setPendingPort);
  const setCollisions = useWorkshopStore((s) => s.setCollisions);
  const collisions = useWorkshopStore((s) => s.collisions);
  const collidedEdges = useMemo(() => new Set(collisions.map((c) => c.edgeId)), [collisions]);

  const nodeById = useMemo(() => new Map(nodes.map((n) => [n.id, n] as const)), [nodes]);

  // Live physics binding (§2.6): edge → segment display values + per-loop
  // colormap range + stale flag. Recomputes only when the graph or the solve
  // changes (not per frame); the per-frame flow scroll lives inside TubeMesh.
  const liveBinding = useLiveBinding();

  // Schedule the debounced engine writeback for an edge's CURRENT stored route,
  // recomputing the geometry from live store state (so every commit path —
  // drag end, insert, delete, gauge change — pushes consistent derived numbers).
  const scheduleWriteback = useCallback(
    (edgeId: string) => {
      const s = useWorkshopStore.getState();
      const edge = useAppStore.getState().edges.find((e) => e.id === edgeId);
      const route = s.routes[edgeId];
      if (!edge || !route) return;
      const nb = new Map(useAppStore.getState().nodes.map((n) => [n.id, n] as const));
      const resolved = resolveRoute(edge, route, nb, s.transforms);
      if (resolved) writeback.schedule(edgeId, resolved.geometry, resolved.gauge);
    },
    [writeback],
  );

  // Re-route tubes + refresh the engine numbers when an endpoint part moves
  // (§3.3/§3.5, see routeSync.ts): auto routes regenerate their dogleg; manual
  // routes keep their waypoints but re-terminate at the moved ports and write
  // back too. Writes are skipped when the derived LineSpec already matches
  // edge.data.line — the guard that breaks the schedule → setEdgeLine → new
  // `edges` identity → re-run debounce loop.
  useEffect(() => {
    // setCollisions no-ops on structural equality (workshopStore), so feeding
    // the detection result back into store state cannot re-trigger this effect
    // in a loop (its deps don't include `collisions` anyway).
    syncRoutesToEngine({ edges, routes, nodeById, transforms, setRoute, writeback, setCollisions });
  }, [transforms, edges, routes, nodeById, setRoute, writeback, setCollisions]);

  // --- connect gesture ---------------------------------------------------------
  const onPortClick = useCallback(
    (clicked: PendingPort) => {
      const transition = portClickTransition(pending, clicked);
      if (transition.connection) onConnect(transition.connection);
      setPendingPort(transition.pending);
    },
    [pending, onConnect, setPendingPort],
  );

  // --- selection + waypoint commit --------------------------------------------
  // Selecting a tube/waypoint clears the part selection so the dock switches to
  // the TubeInspector and the part-delete keyboard handler stays inert (§2.5).
  const selectTube = useCallback(
    (edgeId: string) => {
      setSelectedNode(null);
      select({ kind: 'tube', id: edgeId });
    },
    [select, setSelectedNode],
  );
  const selectWaypoint = useCallback(
    (edgeId: string, index: number) => {
      setSelectedNode(null);
      select({ kind: 'waypoint', id: edgeId, waypointIndex: index });
    },
    [select, setSelectedNode],
  );

  const applyEdit = useCallback(
    (edgeId: string, edit: RouteEdit) => {
      applyRouteEdit(edgeId, edit, { setRoute, select, scheduleWriteback });
    },
    [setRoute, select, scheduleWriteback],
  );

  const commitWaypoints = useCallback(
    (edgeId: string, waypoints: Vector3[]) => {
      const route = useWorkshopStore.getState().routes[edgeId];
      if (!route) return;
      // A manual edit freezes the route (autoRouted false) so a part move no
      // longer regenerates it, then pushes the new geometry to the engine.
      applyEdit(edgeId, commitWaypointsEdit(route, waypoints));
    },
    [applyEdit],
  );

  const insertWaypoint = useCallback(
    (edgeId: string, index: number, point: Vector3) => {
      const route = useWorkshopStore.getState().routes[edgeId];
      if (!route) return;
      applyEdit(edgeId, insertWaypointEdit(route, index, point));
    },
    [applyEdit],
  );

  // Delete removes the selected interior waypoint, or — with a whole tube
  // selected — deletes the tube by deleting its edge (§3.3 "Deleting a tube =
  // deleting the edge"). Never while a form field (Inspector input) has focus.
  useEffect(() => {
    const onKey = (ev: KeyboardEvent) => {
      if (ev.key !== 'Delete' && ev.key !== 'Backspace') return;
      if (isEditingTarget(ev.target)) return;
      const sel = useWorkshopStore.getState().selected;
      if (!sel) return;
      if (sel.kind === 'tube') {
        ev.preventDefault();
        deleteTubeEdge(sel.id, writeback);
        return;
      }
      if (sel.kind !== 'waypoint' || sel.waypointIndex === undefined) return;
      const route = useWorkshopStore.getState().routes[sel.id];
      if (!route) return;
      applyEdit(sel.id, removeWaypointEdit(route, sel.waypointIndex));
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [applyEdit, writeback]);

  return (
    <group>
      {edges.map((edge) => {
        const isSel = selected?.id === edge.id && selected.kind !== 'part';
        const selWp =
          selected?.kind === 'waypoint' && selected.id === edge.id
            ? selected.waypointIndex
            : undefined;
        const live = liveBinding.segments[edge.id];
        const range = live ? liveBinding.ranges[live.loopId] : undefined;
        return (
          <TubeEdge
            key={edge.id}
            edge={edge}
            nodeById={nodeById}
            selected={isSel}
            selectedWaypoint={selWp}
            live={live}
            range={range}
            stale={liveBinding.stale}
            collided={collidedEdges.has(edge.id)}
            onSelectTube={selectTube}
            onInsertWaypoint={insertWaypoint}
            onSelectWaypoint={selectWaypoint}
            onCommitWaypoints={commitWaypoints}
          />
        );
      })}

      <PortNubs
        nodes={nodes}
        transforms={transforms}
        pending={pending}
        onPortClick={onPortClick}
      />
    </group>
  );
}
