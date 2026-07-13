/** R3F port-nub rendering for the tube connection latch. */
import { PART_PORTS, type PartNode } from '../../../store/graphTypes';
import type { PartTransform } from '../../../store/workshopStore';
import { PORT_ANCHORS } from '../parts/ports';
import { anchorWorldPose } from '../tubes/portPose';
import type { PendingPort } from '../tubes/tubeInteraction';

export interface PortNubsProps {
  nodes: PartNode[];
  transforms: Readonly<Record<string, PartTransform>>;
  pending: PendingPort | null;
  onPortClick(port: PendingPort): void;
}

export default function PortNubs({ nodes, transforms, pending, onPortClick }: PortNubsProps) {
  return (
    <group>
      {nodes.map((node) => {
        const transform = transforms[node.id];
        if (!transform) return null;
        const outputs = new Set(PART_PORTS[node.data.kind].outputs);
        return PORT_ANCHORS[node.data.kind].map((anchor) => {
          const pose = anchorWorldPose(anchor, transform);
          const isOutput = outputs.has(anchor.id);
          const isPending =
            pending !== null && pending.nodeId === node.id && pending.handle === anchor.id;
          return (
            <mesh
              key={`${node.id}:${anchor.id}`}
              position={pose.position}
              onClick={(event) => {
                event.stopPropagation();
                onPortClick({ nodeId: node.id, handle: anchor.id, isOutput });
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
