/**
 * Static workshop set dressing: bench plane, grid, lighting, fog. The parts and
 * tube layers mount alongside this as siblings inside the same <Canvas>
 * (wired by WorkshopView).
 */
import * as THREE from 'three';
import { Grid } from '@react-three/drei/core/Grid';

/** Bench footprint, m (PLAN-v2 §2: ~2m x 1m). */
const BENCH_WIDTH = 2;
const BENCH_DEPTH = 1;

function cssColor(name: string, fallback: string): THREE.Color {
  const v = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  try {
    return new THREE.Color(v !== '' ? v : fallback);
  } catch {
    return new THREE.Color(fallback);
  }
}

export default function WorkshopScene() {
  const benchColor = cssColor('--panel', '#111823');
  const fogColor = cssColor('--bg', '#0b0f14');

  return (
    <>
      <fog attach="fog" args={[fogColor, 4, 16]} />

      <ambientLight intensity={0.55} />
      <directionalLight position={[2.5, 4, 1.5]} intensity={1.6} castShadow={false} />
      <directionalLight position={[-3, 2, -2]} intensity={0.4} color={0x88bbff} />

      {/* Bench surface */}
      <mesh position={[0, 0, 0]} rotation={[-Math.PI / 2, 0, 0]} receiveShadow={false}>
        <planeGeometry args={[BENCH_WIDTH, BENCH_DEPTH]} />
        <meshStandardMaterial color={benchColor} roughness={0.85} metalness={0.05} />
      </mesh>

      <Grid
        position={[0, 0.001, 0]}
        args={[BENCH_WIDTH, BENCH_DEPTH]}
        cellSize={0.05}
        cellThickness={0.5}
        cellColor="#1a222c"
        sectionSize={0.5}
        sectionThickness={1}
        sectionColor="#2a3644"
        fadeDistance={8}
        fadeStrength={1}
        infiniteGrid={false}
      />
    </>
  );
}
