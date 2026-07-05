/**
 * Stylized hermetic-compressor lookalike: a vertical cylinder shell topped
 * with a dome (half-sphere) cap, sitting on a small foot ring. Generic/CC0-
 * spirit procedural geometry (PLAN-v2 §2.3, no branded replica).
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint, cssColor } from '../../materials';

const BODY_RADIUS = 0.09;
const BODY_HEIGHT = 0.22;
const FOOT_HEIGHT = 0.015;
const FOOT_RADIUS = 0.1;

export function CompressorMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const base = useMemo(() => cssColor('--panel-2', '#182230'), []);
  const shellMat = useMemo(
    () => makePartMaterial({ color: base, metalness: 0.6, roughness: 0.35 }),
    [base],
  );
  const footMat = useMemo(
    () => makePartMaterial({ color: cssColor('--border', '#24344a'), metalness: 0.4, roughness: 0.6 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      shellMat.dispose();
      footMat.dispose();
    },
    [shellMat, footMat],
  );

  applyTint(shellMat, base, { tint, tintMin, tintMax, stale });
  applySelection(shellMat, selected);

  return (
    <group>
      {/* foot ring */}
      <mesh position={[0, FOOT_HEIGHT / 2, 0]} material={footMat} castShadow receiveShadow>
        <cylinderGeometry args={[FOOT_RADIUS, FOOT_RADIUS, FOOT_HEIGHT, 24]} />
      </mesh>
      {/* body shell */}
      <mesh
        position={[0, FOOT_HEIGHT + BODY_HEIGHT / 2, 0]}
        material={shellMat}
        castShadow
        receiveShadow
      >
        <cylinderGeometry args={[BODY_RADIUS, BODY_RADIUS, BODY_HEIGHT, 32]} />
      </mesh>
      {/* dome cap */}
      <mesh
        position={[0, FOOT_HEIGHT + BODY_HEIGHT, 0]}
        material={shellMat}
        castShadow
        receiveShadow
      >
        <sphereGeometry args={[BODY_RADIUS, 32, 16, 0, Math.PI * 2, 0, Math.PI / 2]} />
      </mesh>
    </group>
  );
}
