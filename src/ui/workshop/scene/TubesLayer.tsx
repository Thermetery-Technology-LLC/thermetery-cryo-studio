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
  useRef,
  useState,
} from 'react';
import { Matrix4, Vector3 } from 'three';
import type { ThreeEvent } from '@react-three/fiber';
import { PivotControls } from '@react-three/drei/web/pivotControls';
import { useAppStore } from '../../../store/appStore';
import { useWorkshopStore, type PartTransform } from '../../../store/workshopStore';
import { PART_PORTS, type PartEdge, type PartNode } from '../../../store/graphTypes';
import { PORT_ANCHORS } from '../parts/ports';
import { anchorWorldPose, edgePorts } from '../tubes/portPose';
import { resolveRoute } from '../tubes/resolveRoute';
import { leadOutFor } from '../tubes/tubeParams';
import { buildRoute } from '../tubes/routeMath';
import { gaugeById } from '../tubes/gauges';
import { TubeMesh, type TubeMeshHandle } from '../tubes/TubeMesh';
import type { RouteWriteback } from '../tubes/writeback';
import { syncRoutesToEngine } from '../tubes/routeSync';
import { deleteTubeEdge } from '../tubes/deleteTube';
import { useLiveBinding } from '../bindings/useLiveBinding';
import type { LoopTempRange, SegmentLive } from '../bindings/liveValues';

// ---------------------------------------------------------------------------
// Nearest-segment helper for double-click waypoint insertion
// ---------------------------------------------------------------------------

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

/** Closest point on segment [a,b] to p, and the squared distance to it. */
function closestOnSegment(p: Vector3, a: Vector3, b: Vector3): { point: Vector3; d2: number } {
  const ab = b.clone().sub(a);
  const len2 = ab.lengthSq();
  const t = len2 > 0 ? Math.max(0, Math.min(1, p.clone().sub(a).dot(ab) / len2)) : 0;
  const point = a.clone().addScaledVector(ab, t);
  return { point, d2: point.distanceToSquared(p) };
}

/**
 * Index at which to insert a new waypoint so it lands on the polyline segment
 * nearest `hit`. The polyline is [startLeadTip, ...waypoints, endLeadTip]; a hit
 * on segment k means the new interior waypoint goes at interior index k.
 */
function insertionIndexForHit(
  hit: Vector3,
  startTip: Vector3,
  endTip: Vector3,
  waypoints: Vector3[],
): { index: number; point: Vector3 } {
  const poly = [startTip, ...waypoints, endTip];
  let best = { index: 0, point: hit.clone(), d2: Infinity };
  for (let k = 0; k < poly.length - 1; k++) {
    const { point, d2 } = closestOnSegment(hit, poly[k], poly[k + 1]);
    if (d2 < best.d2) best = { index: k, point, d2 };
  }
  return { index: best.index, point: best.point };
}

// ---------------------------------------------------------------------------
// One tube edge
// ---------------------------------------------------------------------------

interface TubeEdgeProps {
  edge: PartEdge;
  nodeById: ReadonlyMap<string, PartNode>;
  selected: boolean;
  selectedWaypoint: number | undefined;
  /** Live segment values for this edge (temperature gradient + flow), §2.6. */
  live?: SegmentLive;
  /** Colormap range for this segment's loop, §2.6. */
  range?: LoopTempRange;
  /** Stale solve → desaturate paint, §2.6. */
  stale: boolean;
  /** v2.1: this tube collides with a part or another tube — danger paint. */
  collided: boolean;
  onSelectTube: (edgeId: string) => void;
  onInsertWaypoint: (edgeId: string, index: number, point: Vector3) => void;
  onSelectWaypoint: (edgeId: string, index: number) => void;
  onCommitWaypoints: (edgeId: string, waypoints: Vector3[]) => void;
}

function TubeEdge({
  edge,
  nodeById,
  selected,
  selectedWaypoint,
  live,
  range,
  stale,
  collided,
  onSelectTube,
  onInsertWaypoint,
  onSelectWaypoint,
  onCommitWaypoints,
}: TubeEdgeProps) {
  const route = useWorkshopStore((s) => s.routes[edge.id]);
  const transforms = useWorkshopStore((s) => s.transforms);
  const meshRef = useRef<TubeMeshHandle>(null);

  const resolved = useMemo(() => {
    if (!route) return null;
    return resolveRoute(edge, route, nodeById, transforms);
  }, [edge, route, nodeById, transforms]);

  // Ports + gauge for imperative drag rebuilds (recomputing geometry per frame).
  const ports = useMemo(() => edgePorts(edge, nodeById, transforms), [edge, nodeById, transforms]);
  const gauge = route ? (gaugeById(route.gaugeId) ?? gaugeById('3/8')!) : gaugeById('3/8')!;

  // Working copy of interior waypoints during a drag (world Vector3s).
  const dragWaypoints = useRef<Vector3[] | null>(null);

  // Per-frame drag rebuild: re-route from the working waypoints and swap the
  // sweep imperatively (no React render, no store write until drag end).
  // `dragging: true` throttles the picking boundsTree recompute inside
  // TubeMesh (at most every 150ms) — the visible sweep still updates every
  // frame; drag end gets an unthrottled rebuild for free via the `route`
  // store commit re-rendering `geometry`/`od` props.
  const rebuildFrom = useCallback(
    (waypoints: Vector3[]) => {
      if (!ports) return;
      const geom = buildRoute({
        start: ports.start,
        end: ports.end,
        waypoints,
        minBendRadius: gauge.minBendRadius,
        leadOut: leadOutFor(gauge.minBendRadius),
      });
      meshRef.current?.rebuild(geom, { dragging: true });
    },
    [ports, gauge.minBendRadius],
  );

  if (!resolved || !route) return null;

  const handleClick = (e: ThreeEvent<MouseEvent>) => {
    e.stopPropagation();
    onSelectTube(edge.id);
  };

  const handleDoubleClick = (e: ThreeEvent<MouseEvent>) => {
    e.stopPropagation();
    if (!ports) return;
    const startTip = ports.start.position
      .clone()
      .addScaledVector(ports.start.direction.clone().normalize(), leadOutFor(gauge.minBendRadius));
    const endTip = ports.end.position
      .clone()
      .addScaledVector(ports.end.direction.clone().normalize(), leadOutFor(gauge.minBendRadius));
    const wps = route.waypoints.map((w) => new Vector3(w[0], w[1], w[2]));
    const { index, point } = insertionIndexForHit(e.point.clone(), startTip, endTip, wps);
    onInsertWaypoint(edge.id, index, point);
  };

  return (
    <group>
      <TubeMesh
        ref={meshRef}
        geometry={resolved.geometry}
        od={resolved.gauge.od}
        selected={selected}
        live={live}
        range={range}
        stale={stale}
        collided={collided}
        onClick={handleClick}
        onDoubleClick={handleDoubleClick}
      />

      {selected &&
        route.waypoints.map((w, i) => {
          const pos = new Vector3(w[0], w[1], w[2]);
          const isActive = selectedWaypoint === i;
          // Controlled pivot matrix. With autoTransform=false drei re-assigns
          // `group.matrix = matrix` every frame, so the gizmo only follows a
          // drag if onDrag mutates THIS Matrix4 in place (same rule PartGizmo
          // documents with its matrixRef). A drag triggers no re-render (the
          // sweep rebuild is imperative), so this instance stays live for the
          // whole gesture and is re-derived from the committed route after
          // onDragEnd's store write re-renders.
          const matrix = new Matrix4().setPosition(pos);
          const handleSphere = (
            <mesh
              // Active: child of PivotControls at the gizmo origin, so it rides
              // the controlled matrix during the drag. Idle: world position.
              position={isActive ? undefined : pos}
              onClick={(e) => {
                e.stopPropagation();
                onSelectWaypoint(edge.id, i);
              }}
            >
              <sphereGeometry args={[resolved.gauge.od * 1.6, 16, 12]} />
              <meshStandardMaterial
                color={isActive ? '#53d7f0' : '#f2b134'}
                emissive={isActive ? '#53d7f0' : '#000000'}
                emissiveIntensity={isActive ? 0.5 : 0}
              />
            </mesh>
          );
          return (
            <group key={i}>
              {isActive ? (
                <PivotControls
                  matrix={matrix}
                  autoTransform={false}
                  disableRotations
                  disableScaling
                  depthTest={false}
                  scale={resolved.gauge.od * 22}
                  onDragStart={() => {
                    dragWaypoints.current = route.waypoints.map(
                      (p) => new Vector3(p[0], p[1], p[2]),
                    );
                  }}
                  onDrag={(_l, _dl, w2) => {
                    if (!dragWaypoints.current) return;
                    const t = new Vector3().setFromMatrixPosition(w2);
                    dragWaypoints.current[i] = t;
                    // Keep the gizmo (and the handle sphere inside it) under
                    // the pointer — see the controlled-matrix note above.
                    matrix.setPosition(t);
                    rebuildFrom(dragWaypoints.current);
                  }}
                  onDragEnd={() => {
                    if (dragWaypoints.current) {
                      onCommitWaypoints(edge.id, dragWaypoints.current);
                      dragWaypoints.current = null;
                    }
                  }}
                >
                  {handleSphere}
                </PivotControls>
              ) : (
                handleSphere
              )}
            </group>
          );
        })}
    </group>
  );
}

// ---------------------------------------------------------------------------
// Port nubs for the connect gesture
// ---------------------------------------------------------------------------

interface PendingPort {
  nodeId: string;
  handle: string;
  /** True when this is an output port (a valid connect source). */
  isOutput: boolean;
}

interface PortNubsProps {
  nodes: PartNode[];
  transforms: Readonly<Record<string, PartTransform>>;
  pending: PendingPort | null;
  onPortClick: (p: PendingPort) => void;
}

function PortNubs({ nodes, transforms, pending, onPortClick }: PortNubsProps) {
  return (
    <group>
      {nodes.map((n) => {
        const t = transforms[n.id];
        if (!t) return null;
        const outputs = new Set(PART_PORTS[n.data.kind].outputs);
        return PORT_ANCHORS[n.data.kind].map((a) => {
          const pose = anchorWorldPose(a, t);
          const isOutput = outputs.has(a.id);
          const isPending =
            pending !== null && pending.nodeId === n.id && pending.handle === a.id;
          return (
            <mesh
              key={`${n.id}:${a.id}`}
              position={pose.position}
              onClick={(e) => {
                e.stopPropagation();
                onPortClick({ nodeId: n.id, handle: a.id, isOutput });
              }}
            >
              <sphereGeometry args={[0.012, 14, 10]} />
              <meshStandardMaterial
                color={isPending ? '#53d7f0' : isOutput ? '#7ad17a' : '#d17a7a'}
                emissive={isPending ? '#53d7f0' : '#000000'}
                emissiveIntensity={isPending ? 0.6 : 0}
              />
            </mesh>
          );
        });
      })}
    </group>
  );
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
  const [pending, setPending] = useState<PendingPort | null>(null);
  const onPortClick = useCallback(
    (p: PendingPort) => {
      if (pending === null) {
        // First click must be an output (source); ignore an input-first click.
        if (p.isOutput) setPending(p);
        return;
      }
      // Second click: complete out→in. Ignore two-of-a-kind / same node.
      if (p.nodeId === pending.nodeId) {
        setPending(null);
        return;
      }
      if (pending.isOutput && !p.isOutput) {
        onConnect({
          source: pending.nodeId,
          sourceHandle: pending.handle,
          target: p.nodeId,
          targetHandle: p.handle,
        });
      } else if (!pending.isOutput && p.isOutput) {
        onConnect({
          source: p.nodeId,
          sourceHandle: p.handle,
          target: pending.nodeId,
          targetHandle: pending.handle,
        });
      }
      setPending(null);
    },
    [pending, onConnect],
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

  const commitWaypoints = useCallback(
    (edgeId: string, waypoints: Vector3[]) => {
      const route = useWorkshopStore.getState().routes[edgeId];
      if (!route) return;
      const wps = waypoints.map((w): [number, number, number] => [w.x, w.y, w.z]);
      // A manual edit freezes the route (autoRouted false) so a part move no
      // longer regenerates it, then pushes the new geometry to the engine.
      setRoute(edgeId, { ...route, waypoints: wps, autoRouted: false });
      scheduleWriteback(edgeId);
    },
    [setRoute, scheduleWriteback],
  );

  const insertWaypoint = useCallback(
    (edgeId: string, index: number, point: Vector3) => {
      const route = useWorkshopStore.getState().routes[edgeId];
      if (!route) return;
      const wps = route.waypoints.map((w): [number, number, number] => [w[0], w[1], w[2]]);
      wps.splice(index, 0, [point.x, point.y, point.z]);
      setRoute(edgeId, { ...route, waypoints: wps, autoRouted: false });
      select({ kind: 'waypoint', id: edgeId, waypointIndex: index });
      scheduleWriteback(edgeId);
    },
    [setRoute, select, scheduleWriteback],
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
      const wps = route.waypoints.filter((_, i) => i !== sel.waypointIndex);
      setRoute(sel.id, { ...route, waypoints: wps, autoRouted: false });
      select({ kind: 'tube', id: sel.id });
      scheduleWriteback(sel.id);
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [setRoute, select, scheduleWriteback, writeback]);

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
