/** R3F rendering and transient drag binding for one routed tube edge. */
import { useCallback, useMemo, useRef } from 'react';
import type { ThreeEvent } from '@react-three/fiber';
import { PivotControls } from '@react-three/drei/web/pivotControls';
import { Matrix4, Vector3 } from 'three';
import { gaugeById } from '../../../domain/workshop/gauges';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import { useWorkshopStore } from '../../../store/workshopStore';
import type { LoopTempRange, SegmentLive } from '../bindings/liveValues';
import { TubeMesh, type TubeMeshHandle } from '../tubes/TubeMesh';
import { edgePorts } from '../tubes/portPose';
import { buildRoute } from '../tubes/routeMath';
import { resolveRoute } from '../tubes/resolveRoute';
import { leadOutFor } from '../tubes/tubeParams';
import { insertionIndexForHit } from '../tubes/tubeInteraction';

export interface TubeEdgeProps {
  edge: PartEdge;
  nodeById: ReadonlyMap<string, PartNode>;
  selected: boolean;
  selectedWaypoint: number | undefined;
  live?: SegmentLive;
  range?: LoopTempRange;
  stale: boolean;
  collided: boolean;
  onSelectTube(edgeId: string): void;
  onInsertWaypoint(edgeId: string, index: number, point: Vector3): void;
  onSelectWaypoint(edgeId: string, index: number): void;
  onCommitWaypoints(edgeId: string, waypoints: Vector3[]): void;
}

export default function TubeEdge({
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
  const route = useWorkshopStore((state) => state.routes[edge.id]);
  const transforms = useWorkshopStore((state) => state.transforms);
  const meshRef = useRef<TubeMeshHandle>(null);
  const dragWaypoints = useRef<Vector3[] | null>(null);

  const resolved = useMemo(() => {
    if (!route) return null;
    return resolveRoute(edge, route, nodeById, transforms);
  }, [edge, route, nodeById, transforms]);
  const ports = useMemo(() => edgePorts(edge, nodeById, transforms), [edge, nodeById, transforms]);
  const gauge = route ? (gaugeById(route.gaugeId) ?? gaugeById('3/8')!) : gaugeById('3/8')!;

  // Drag frames rebuild only visible geometry; the route store commits once at drag end.
  const rebuildFrom = useCallback(
    (waypoints: Vector3[]) => {
      if (!ports) return;
      const geometry = buildRoute({
        start: ports.start,
        end: ports.end,
        waypoints,
        minBendRadius: gauge.minBendRadius,
        leadOut: leadOutFor(gauge.minBendRadius),
      });
      meshRef.current?.rebuild(geometry, { dragging: true });
    },
    [ports, gauge.minBendRadius],
  );

  if (!resolved || !route) return null;

  const handleClick = (event: ThreeEvent<MouseEvent>) => {
    event.stopPropagation();
    onSelectTube(edge.id);
  };
  const handleDoubleClick = (event: ThreeEvent<MouseEvent>) => {
    event.stopPropagation();
    if (!ports) return;
    const leadOut = leadOutFor(gauge.minBendRadius);
    const startTip = ports.start.position
      .clone()
      .addScaledVector(ports.start.direction.clone().normalize(), leadOut);
    const endTip = ports.end.position
      .clone()
      .addScaledVector(ports.end.direction.clone().normalize(), leadOut);
    const waypoints = route.waypoints.map((point) => new Vector3(...point));
    const insertion = insertionIndexForHit(event.point.clone(), startTip, endTip, waypoints);
    onInsertWaypoint(edge.id, insertion.index, insertion.point);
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
        route.waypoints.map((waypoint, index) => {
          const position = new Vector3(...waypoint);
          const active = selectedWaypoint === index;
          // autoTransform=false requires mutating this controlled matrix during the drag.
          const matrix = new Matrix4().setPosition(position);
          const handle = (
            <mesh
              position={active ? undefined : position}
              onClick={(event) => {
                event.stopPropagation();
                onSelectWaypoint(edge.id, index);
              }}
            >
              <sphereGeometry args={[resolved.gauge.od * 1.6, 16, 12]} />
              <meshStandardMaterial
                color={active ? '#53d7f0' : '#f2b134'}
                emissive={active ? '#53d7f0' : '#000000'}
                emissiveIntensity={active ? 0.5 : 0}
              />
            </mesh>
          );
          return (
            <group key={index}>
              {active ? (
                <PivotControls
                  matrix={matrix}
                  autoTransform={false}
                  disableRotations
                  disableScaling
                  depthTest={false}
                  scale={resolved.gauge.od * 22}
                  onDragStart={() => {
                    dragWaypoints.current = route.waypoints.map((point) => new Vector3(...point));
                  }}
                  onDrag={(_local, _delta, world) => {
                    if (!dragWaypoints.current) return;
                    const next = new Vector3().setFromMatrixPosition(world);
                    dragWaypoints.current[index] = next;
                    matrix.setPosition(next);
                    rebuildFrom(dragWaypoints.current);
                  }}
                  onDragEnd={() => {
                    if (!dragWaypoints.current) return;
                    onCommitWaypoints(edge.id, dragWaypoints.current);
                    dragWaypoints.current = null;
                  }}
                >
                  {handle}
                </PivotControls>
              ) : (
                handle
              )}
            </group>
          );
        })}
    </group>
  );
}
