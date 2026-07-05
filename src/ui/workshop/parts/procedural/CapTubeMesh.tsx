/**
 * Stylized capillary tube: a coiled thin tube, approximated as a stack of
 * stylized torus loops (TorusGeometry) of decreasing/constant radius forming
 * a small helical-looking coil — cheap and robust vs. a true tube-along-a-
 * helix sweep.
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint, cssColor } from '../../materials';

const COIL_RADIUS = 0.025;
const TUBE_RADIUS = 0.0025;
const LOOP_COUNT = 6;
const LOOP_PITCH = 0.006;

export function CapTubeMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const base = useMemo(() => cssColor('--muted', '#7e93a9'), []);
  const tubeMat = useMemo(
    () => makePartMaterial({ color: base, metalness: 0.7, roughness: 0.3 }),
    [base],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      tubeMat.dispose();
    },
    [tubeMat],
  );

  applyTint(tubeMat, base, { tint, tintMin, tintMax, stale });
  applySelection(tubeMat, selected);

  const loopYs = useMemo(() => {
    const arr: number[] = [];
    const span = LOOP_PITCH * (LOOP_COUNT - 1);
    for (let i = 0; i < LOOP_COUNT; i++) arr.push(i * LOOP_PITCH - span / 2);
    return arr;
  }, []);

  return (
    <group>
      {loopYs.map((y, i) => (
        <mesh key={i} position={[0, y, 0]} rotation={[Math.PI / 2, 0, 0]} material={tubeMat} castShadow>
          <torusGeometry args={[COIL_RADIUS, TUBE_RADIUS, 8, 24]} />
        </mesh>
      ))}
    </group>
  );
}
