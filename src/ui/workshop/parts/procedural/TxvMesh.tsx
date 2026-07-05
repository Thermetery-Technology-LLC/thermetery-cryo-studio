/**
 * Stylized thermostatic expansion valve: a small inline valve body (box) with
 * a hex-ish bonnet nub and a thin capillary/sensing-bulb line stub on top.
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint, cssColor } from '../../materials';

const BODY_SIZE = 0.05;
const BONNET_RADIUS = 0.014;
const BONNET_HEIGHT = 0.02;
const BULB_LINE_RADIUS = 0.003;
const BULB_LINE_HEIGHT = 0.03;

export function TxvMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const base = useMemo(() => cssColor('--muted', '#7e93a9'), []);
  const bodyMat = useMemo(
    () => makePartMaterial({ color: base, metalness: 0.65, roughness: 0.35 }),
    [base],
  );
  const lineMat = useMemo(
    () => makePartMaterial({ color: cssColor('--border', '#24344a'), metalness: 0.5, roughness: 0.5 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      bodyMat.dispose();
      lineMat.dispose();
    },
    [bodyMat, lineMat],
  );

  applyTint(bodyMat, base, { tint, tintMin, tintMax, stale });
  applySelection(bodyMat, selected);

  return (
    <group>
      {/* valve body */}
      <mesh material={bodyMat} castShadow receiveShadow>
        <boxGeometry args={[BODY_SIZE, BODY_SIZE, BODY_SIZE]} />
      </mesh>
      {/* bonnet nub, top center */}
      <mesh position={[0, BODY_SIZE / 2 + BONNET_HEIGHT / 2, 0]} material={bodyMat} castShadow>
        <cylinderGeometry args={[BONNET_RADIUS, BONNET_RADIUS, BONNET_HEIGHT, 6]} />
      </mesh>
      {/* sensing-bulb capillary stub, angled off the bonnet */}
      <mesh
        position={[0.018, BODY_SIZE / 2 + BONNET_HEIGHT + BULB_LINE_HEIGHT / 2, 0]}
        rotation={[0, 0, Math.PI / 10]}
        material={lineMat}
        castShadow
      >
        <cylinderGeometry args={[BULB_LINE_RADIUS, BULB_LINE_RADIUS, BULB_LINE_HEIGHT, 8]} />
      </mesh>
    </group>
  );
}
