/**
 * Default camera + orbit controls for the workshop scene. Framing is chosen
 * to comfortably show a ~2m x 1m bench from a three-quarter angle; damping
 * on for a smooth feel matching PlateLab's viewport.
 *
 * When the user opts into camera persistence (uiPrefsStore.persistCamera, the
 * "Remember camera view" toggle), the pose is restored on mount and saved on
 * unmount so it survives a tab switch instead of re-framing to the default.
 */
import { useEffect, useRef, type ComponentRef } from 'react';
import { PerspectiveCamera } from '@react-three/drei/core/PerspectiveCamera';
import { OrbitControls } from '@react-three/drei/core/OrbitControls';
import { useUiPrefs } from '../../../store/uiPrefsStore';

/** Bench half-diagonal-ish distance used to place the default camera, m. */
const DEFAULT_TARGET: [number, number, number] = [0, 0.15, 0];
const DEFAULT_POSITION: [number, number, number] = [2.4, 1.9, 2.6];

export default function CameraRig() {
  const camRef = useRef<ComponentRef<typeof PerspectiveCamera>>(null);
  const ctrlRef = useRef<ComponentRef<typeof OrbitControls>>(null);

  useEffect(() => {
    const cam = camRef.current;
    const ctrl = ctrlRef.current;
    if (!cam || !ctrl) return;
    // Restore the saved pose on mount when persistence is on.
    const { persistCamera, workshopCamera } = useUiPrefs.getState();
    if (persistCamera && workshopCamera) {
      cam.position.set(...workshopCamera.position);
      ctrl.target.set(...workshopCamera.target);
      ctrl.update();
    }
    // Save on unmount (tab switch) when persistence is on.
    return () => {
      if (useUiPrefs.getState().persistCamera) {
        useUiPrefs.getState().setWorkshopCamera({
          position: [cam.position.x, cam.position.y, cam.position.z],
          target: [ctrl.target.x, ctrl.target.y, ctrl.target.z],
        });
      }
    };
  }, []);

  return (
    <>
      <PerspectiveCamera
        ref={camRef}
        makeDefault
        fov={45}
        near={0.05}
        far={100}
        position={DEFAULT_POSITION}
      />
      <OrbitControls
        ref={ctrlRef}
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
