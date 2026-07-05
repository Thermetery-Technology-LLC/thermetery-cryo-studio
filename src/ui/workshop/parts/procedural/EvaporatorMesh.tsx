/**
 * Stylized evaporator: a finned coil block — a core box with a bundle of
 * horizontal cylindrical "coil pass" tubes running through the fin stack.
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint, cssColor } from '../../materials';

const WIDTH = 0.24;
const HEIGHT = 0.12;
const DEPTH = 0.14;
const COIL_ROWS: number = 3;
const COIL_RADIUS = 0.012;

export function EvaporatorMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const base = useMemo(() => cssColor('--panel-2', '#182230'), []);
  const coreMat = useMemo(
    () => makePartMaterial({ color: base, metalness: 0.4, roughness: 0.55 }),
    [base],
  );
  const coilMat = useMemo(
    () => makePartMaterial({ color: cssColor('--accent', '#53d7f0'), metalness: 0.75, roughness: 0.25 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      coreMat.dispose();
      coilMat.dispose();
    },
    [coreMat, coilMat],
  );

  applyTint(coreMat, base, { tint, tintMin, tintMax, stale });
  applySelection(coreMat, selected);

  const rowYs = useMemo(() => {
    const arr: number[] = [];
    const span = HEIGHT * 0.6;
    for (let i = 0; i < COIL_ROWS; i++) {
      const t = COIL_ROWS === 1 ? 0.5 : i / (COIL_ROWS - 1);
      arr.push((t - 0.5) * span);
    }
    return arr;
  }, []);

  return (
    <group>
      {/* fin-stack core */}
      <mesh material={coreMat} castShadow receiveShadow>
        <boxGeometry args={[WIDTH, HEIGHT, DEPTH]} />
      </mesh>
      {/* coil-pass tube rows, running along X (in/out axis) */}
      {rowYs.map((y, i) => (
        <mesh
          key={i}
          position={[0, y, 0]}
          rotation={[0, 0, Math.PI / 2]}
          material={coilMat}
          castShadow
        >
          <cylinderGeometry args={[COIL_RADIUS, COIL_RADIUS, WIDTH * 1.05, 16]} />
        </mesh>
      ))}
    </group>
  );
}
