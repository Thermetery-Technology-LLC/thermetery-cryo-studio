/**
 * Default camera + orbit controls for the workshop scene. Framing is chosen
 * to comfortably show a ~2m x 1m bench from a three-quarter angle; damping
 * on for a smooth feel matching PlateLab's viewport.
 */
import { PerspectiveCamera } from '@react-three/drei/core/PerspectiveCamera';
import { OrbitControls } from '@react-three/drei/core/OrbitControls';

/** Bench half-diagonal-ish distance used to place the default camera, m. */
const DEFAULT_TARGET: [number, number, number] = [0, 0.15, 0];
const DEFAULT_POSITION: [number, number, number] = [2.4, 1.9, 2.6];

export default function CameraRig() {
  return (
    <>
      <PerspectiveCamera makeDefault fov={45} near={0.05} far={100} position={DEFAULT_POSITION} />
      <OrbitControls
        makeDefault
        target={DEFAULT_TARGET}
        enableDamping
        dampingFactor={0.12}
        minDistance={0.6}
        maxDistance={12}
        maxPolarAngle={Math.PI / 2 - 0.02}
      />
    </>
  );
}
