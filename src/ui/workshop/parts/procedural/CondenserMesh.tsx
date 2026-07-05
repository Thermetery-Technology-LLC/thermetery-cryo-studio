/**
 * Stylized air-cooled condenser: a finned slab — a shallow core box with a
 * stack of thin plate fins running through it.
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint, cssColor } from '../../materials';

const WIDTH = 0.28;
const HEIGHT = 0.18;
const DEPTH = 0.09;
const FIN_COUNT: number = 9;
const FIN_THICKNESS = 0.004;

export function CondenserMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const base = useMemo(() => cssColor('--panel-2', '#182230'), []);
  const coreMat = useMemo(
    () => makePartMaterial({ color: base, metalness: 0.5, roughness: 0.45 }),
    [base],
  );
  const finMat = useMemo(
    () => makePartMaterial({ color: cssColor('--muted', '#7e93a9'), metalness: 0.7, roughness: 0.3 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      coreMat.dispose();
      finMat.dispose();
    },
    [coreMat, finMat],
  );

  applyTint(coreMat, base, { tint, tintMin, tintMax, stale });
  applySelection(coreMat, selected);

  const finPositions = useMemo(() => {
    const arr: number[] = [];
    const span = WIDTH * 0.82;
    for (let i = 0; i < FIN_COUNT; i++) {
      const t = FIN_COUNT === 1 ? 0.5 : i / (FIN_COUNT - 1);
      arr.push((t - 0.5) * span);
    }
    return arr;
  }, []);

  return (
    <group>
      {/* core box */}
      <mesh material={coreMat} castShadow receiveShadow>
        <boxGeometry args={[WIDTH, HEIGHT, DEPTH]} />
      </mesh>
      {/* fin stack */}
      {finPositions.map((x, i) => (
        <mesh key={i} position={[x, 0, 0]} material={finMat} castShadow>
          <boxGeometry args={[FIN_THICKNESS, HEIGHT * 1.05, DEPTH * 1.15]} />
        </mesh>
      ))}
    </group>
  );
}
