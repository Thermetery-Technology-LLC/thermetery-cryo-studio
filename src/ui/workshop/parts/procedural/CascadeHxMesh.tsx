/**
 * Stylized cascade heat exchanger: two stacked cores — a lower core (low-
 * stage condensing side, "hot") and an upper core (high-stage evaporating
 * side, "cold"), joined by a small coupling band. Port anchors in ports.ts
 * place hot-in/out on the lower core and cold-in/out on the upper core.
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, cssColor } from '../../materials';

const CORE_WIDTH = 0.18;
const CORE_HEIGHT = 0.05;
const CORE_DEPTH = 0.12;
const CORE_GAP = 0.02; // vertical clearance between the two cores
const BAND_HEIGHT = 0.012;

export function CascadeHxMesh({ selected }: PartVisualProps) {
  const hotMat = useMemo(
    () => makePartMaterial({ color: cssColor('--hot', '#ff8a3d'), metalness: 0.5, roughness: 0.45 }),
    [],
  );
  const coldMat = useMemo(
    () => makePartMaterial({ color: cssColor('--accent', '#53d7f0'), metalness: 0.5, roughness: 0.45 }),
    [],
  );
  const bandMat = useMemo(
    () => makePartMaterial({ color: cssColor('--border', '#24344a'), metalness: 0.6, roughness: 0.4 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      hotMat.dispose();
      coldMat.dispose();
      bandMat.dispose();
    },
    [hotMat, coldMat, bandMat],
  );

  applySelection(hotMat, selected);
  applySelection(coldMat, selected);

  const lowerY = -(CORE_GAP / 2 + CORE_HEIGHT / 2);
  const upperY = CORE_GAP / 2 + CORE_HEIGHT / 2;

  return (
    <group>
      {/* lower core: hot (low-stage condensing) side */}
      <mesh position={[0, lowerY, 0]} material={hotMat} castShadow receiveShadow>
        <boxGeometry args={[CORE_WIDTH, CORE_HEIGHT, CORE_DEPTH]} />
      </mesh>
      {/* coupling band */}
      <mesh position={[0, 0, 0]} material={bandMat} castShadow>
        <boxGeometry args={[CORE_WIDTH * 0.5, BAND_HEIGHT, CORE_DEPTH * 0.5]} />
      </mesh>
      {/* upper core: cold (high-stage evaporating) side */}
      <mesh position={[0, upperY, 0]} material={coldMat} castShadow receiveShadow>
        <boxGeometry args={[CORE_WIDTH, CORE_HEIGHT, CORE_DEPTH]} />
      </mesh>
    </group>
  );
}
