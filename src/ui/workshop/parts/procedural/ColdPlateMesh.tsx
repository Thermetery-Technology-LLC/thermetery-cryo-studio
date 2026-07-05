/**
 * Stylized cold plate: a low copper-toned block with shallow parallel channel
 * grooves cut into the top face (represented as thin inset strips, cheap and
 * robust rather than boolean-cut geometry).
 */
import { useEffect, useMemo } from 'react';
import type { PartVisualProps } from '../registry';
import { makePartMaterial, applySelection, applyTint } from '../../materials';

const WIDTH = 0.16;
const HEIGHT = 0.02;
const DEPTH = 0.1;
const GROOVE_COUNT: number = 5;
const GROOVE_WIDTH = 0.008;
const GROOVE_DEPTH = 0.004;

// Copper tone — not a theme variable (this part is intentionally metal-toned
// regardless of theme, matching real cold-plate hardware).
const COPPER = 0xb87333;
const COPPER_DARK = 0x8a5726;

export function ColdPlateMesh({ selected, tint, tintMin, tintMax, stale }: PartVisualProps) {
  const bodyMat = useMemo(
    () => makePartMaterial({ color: COPPER, metalness: 0.9, roughness: 0.3 }),
    [],
  );
  const grooveMat = useMemo(
    () => makePartMaterial({ color: COPPER_DARK, metalness: 0.7, roughness: 0.5 }),
    [],
  );

  // Dispose the factory materials on unmount: R3F auto-disposes only objects
  // it instantiated from JSX, never externally created `material=` props —
  // the same rule TubeMesh handles with its explicit cleanup effect.
  useEffect(
    () => () => {
      bodyMat.dispose();
      grooveMat.dispose();
    },
    [bodyMat, grooveMat],
  );

  applyTint(bodyMat, COPPER, { tint, tintMin, tintMax, stale });
  applySelection(bodyMat, selected);

  const grooveZs = useMemo(() => {
    const arr: number[] = [];
    const span = DEPTH * 0.7;
    for (let i = 0; i < GROOVE_COUNT; i++) {
      const t = GROOVE_COUNT === 1 ? 0.5 : i / (GROOVE_COUNT - 1);
      arr.push((t - 0.5) * span);
    }
    return arr;
  }, []);

  return (
    <group>
      <mesh material={bodyMat} castShadow receiveShadow>
        <boxGeometry args={[WIDTH, HEIGHT, DEPTH]} />
      </mesh>
      {grooveZs.map((z, i) => (
        <mesh
          key={i}
          position={[0, HEIGHT / 2 - GROOVE_DEPTH / 2 + 0.0005, z]}
          material={grooveMat}
        >
          <boxGeometry args={[WIDTH * 0.9, GROOVE_DEPTH, GROOVE_WIDTH]} />
        </mesh>
      ))}
    </group>
  );
}
