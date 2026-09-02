/**
 * Plate Lab 3D adapter.
 *
 * Pure scene policy lives in viewportModel; all Three/browser resource
 * ownership lives in PlateViewportRuntime. This component only selects store
 * state, derives immutable plans, coordinates preference identity, and renders
 * the HUD.
 */
import { useEffect, useMemo, useRef, useState } from 'react';
import { useAppStore } from '../../store/appStore';
import { useUiPrefs } from '../../store/uiPrefsStore';
import ViewportHud from './ViewportHud';
import {
  buildCadPlan,
  buildLoadStackPlan,
  buildOverlayColorPlan,
  buildPortGizmoPlan,
  buildSlicePlan,
  buildVoxelPlan,
  cameraFrameForBounds,
  deriveViewportPresentation,
  type Bounds3,
} from './viewportModel';
import { PlateViewportRuntime, type ViewportSceneSnapshot } from './viewportRuntime';
import { voxelHoverReadout } from './viewportHover';

interface CameraPolicyState {
  source: unknown;
  loadFace: string | null;
  centered: boolean | null;
  bounds: Bounds3;
}

function sameBounds(a: Bounds3, b: Bounds3): boolean {
  return a[0].every((value, axis) => value === b[0][axis]) &&
    a[1].every((value, axis) => value === b[1][axis]);
}

export default function Viewport3D() {
  const mesh = useAppStore((state) => state.plate.mesh);
  const bounds = useAppStore((state) => state.plate.meshBounds);
  const rawImport = useAppStore((state) => state.plate.rawImport);
  const bodies = useAppStore((state) => state.plate.bodies);
  const hiddenBodies = useAppStore((state) => state.plate.meshImport.hiddenBodies);
  const loadFace = useAppStore((state) => state.plate.meshImport.loadFace);
  const centered = useAppStore((state) => state.plate.meshImport.center);
  const result = useAppStore((state) => state.plate.result);
  const loadSources = useAppStore((state) => state.plate.load.sources);
  const ihsBlock = useAppStore((state) => state.plate.ihsBlock);
  const inletPort = useAppStore((state) => state.plate.channels.inlet);
  const outletPort = useAppStore((state) => state.plate.channels.outlet);
  const wettedMode = useAppStore((state) => state.plate.wettedMode);

  const showCad = useUiPrefs((state) => state.plateShowCad);
  const setShowCad = useUiPrefs((state) => state.setPlateShowCad);
  const slicePct = useUiPrefs((state) => state.plateSlicePct);
  const setSlicePct = useUiPrefs((state) => state.setPlateSlicePct);
  const overlayMode = useUiPrefs((state) => state.plateOverlayMode);
  const setOverlayMode = useUiPrefs((state) => state.setPlateOverlayMode);
  const notePlateMesh = useUiPrefs((state) => state.notePlateMesh);
  const notePlateResult = useUiPrefs((state) => state.notePlateResult);

  const containerRef = useRef<HTMLDivElement>(null);
  const runtimeRef = useRef<PlateViewportRuntime | null>(null);
  const cameraPolicyRef = useRef<CameraPolicyState | null>(null);
  const [webglError, setWebglError] = useState<string | null>(null);

  // Hover temperature readout (D-V4-5). The pointer sample is coalesced to one
  // animation frame so a raycast never runs per pointermove and orbit stays
  // smooth; the pick itself lives in the runtime (WebGL), the map+format in the
  // pure viewportHover module.
  const [hoverTip, setHoverTip] = useState<{ label: string; x: number; y: number } | null>(null);
  const pendingHoverRef = useRef<{ x: number; y: number; dragging: boolean } | null>(null);
  const hoverRafRef = useRef<number | null>(null);

  const cadPlan = useMemo(
    () => buildCadPlan(mesh, bodies, hiddenBodies),
    [mesh, bodies, hiddenBodies],
  );
  const voxelPlan = useMemo(() => buildVoxelPlan(result), [result]);
  const loadStackPlan = useMemo(
    () => buildLoadStackPlan(bounds, loadSources, ihsBlock),
    [bounds, loadSources, ihsBlock],
  );
  const overlayPlan = useMemo(
    () =>
      voxelPlan
        ? buildOverlayColorPlan(overlayMode, result, voxelPlan.surfaceIndices)
        : null,
    [overlayMode, result, voxelPlan],
  );
  const slicePlan = useMemo(() => buildSlicePlan(voxelPlan, slicePct), [voxelPlan, slicePct]);
  const portPlan = useMemo(
    () => buildPortGizmoPlan(bounds, wettedMode, inletPort, outletPort),
    [bounds, wettedMode, inletPort, outletPort],
  );
  const presentation = useMemo(
    () => deriveViewportPresentation({ mesh, bodies, result, requestedMode: overlayMode, voxelPlan }),
    [mesh, bodies, result, overlayMode, voxelPlan],
  );
  const snapshot = useMemo<ViewportSceneSnapshot>(
    () => ({
      cad: cadPlan,
      showCad,
      loadStack: loadStackPlan,
      voxels: voxelPlan,
      overlay: overlayPlan,
      slice: slicePlan,
      ports: portPlan,
    }),
    [cadPlan, showCad, loadStackPlan, voxelPlan, overlayPlan, slicePlan, portPlan],
  );
  const meshPreferenceIdentity = useMemo(
    () => ({
      geometry: rawImport ?? cadPlan.preferenceIdentity,
      loadFace: rawImport ? loadFace : null,
      centered: rawImport ? centered : null,
    }),
    [rawImport, cadPlan.preferenceIdentity, loadFace, centered],
  );

  // Browser/Three lifetime. Runtime construction is the only fallible WebGL step.
  useEffect(() => {
    const container = containerRef.current;
    if (!container) return;
    let runtime: PlateViewportRuntime;
    try {
      runtime = new PlateViewportRuntime(container);
      setWebglError(null);
    } catch (error) {
      setWebglError(error instanceof Error ? error.message : String(error));
      return;
    }
    runtimeRef.current = runtime;
    return () => {
      const prefs = useUiPrefs.getState();
      if (prefs.persistCamera) prefs.setPlateCamera(runtime.captureCamera());
      runtime.dispose();
      runtimeRef.current = null;
      // React StrictMode replays mount effects without recreating component
      // refs; the second runtime must still receive its initial camera frame.
      cameraPolicyRef.current = null;
    };
  }, []);

  useEffect(() => {
    runtimeRef.current?.apply(snapshot);
  }, [snapshot]);

  // Persistent comparison includes orientation/centering but not hidden bodies:
  // a transform reveals the regenerated CAD, while visibility edits and remounts
  // retain the user's current toggle.
  useEffect(() => {
    if (cadPlan.surfaces.length === 0) return;
    notePlateMesh(meshPreferenceIdentity);
  }, [cadPlan, meshPreferenceIdentity, notePlateMesh]);

  useEffect(() => {
    if (voxelPlan && result) notePlateResult(result);
  }, [voxelPlan, result, notePlateResult]);

  // Frame on a genuine geometry/orientation transition. A hidden-body bounds
  // change refreshes clipping/dolly limits but keeps the user's live orbit pose.
  useEffect(() => {
    const runtime = runtimeRef.current;
    if (!runtime || !bounds) return;
    const imported = rawImport !== null;
    const current: CameraPolicyState = {
      source: rawImport ?? mesh,
      loadFace: imported ? loadFace : null,
      centered: imported ? centered : null,
      bounds,
    };
    const previous = cameraPolicyRef.current;
    const geometryChanged =
      !previous ||
      previous.source !== current.source ||
      previous.loadFace !== current.loadFace ||
      previous.centered !== current.centered;
    const frame = cameraFrameForBounds(bounds[0], bounds[1]);
    if (geometryChanged) {
      const prefs = useUiPrefs.getState();
      runtime.frameCamera(frame, prefs.persistCamera ? prefs.plateCamera : null);
    } else if (!sameBounds(previous.bounds, current.bounds)) {
      runtime.updateCameraBounds(frame);
    }
    cameraPolicyRef.current = current;
  });

  // A field that goes away (view switch, cleared result) must drop a lingering
  // readout even if the pointer never moves again.
  useEffect(() => {
    if (!voxelPlan) setHoverTip(null);
  }, [voxelPlan]);

  // Cancel any pending hover frame on unmount.
  useEffect(
    () => () => {
      if (hoverRafRef.current !== null) cancelAnimationFrame(hoverRafRef.current);
    },
    [],
  );

  const onPointerMove = (event: React.PointerEvent<HTMLDivElement>) => {
    const container = containerRef.current;
    if (!container) return;
    const rect = container.getBoundingClientRect();
    pendingHoverRef.current = {
      x: event.clientX - rect.left,
      y: event.clientY - rect.top,
      dragging: event.buttons !== 0,
    };
    if (hoverRafRef.current !== null) return;
    hoverRafRef.current = requestAnimationFrame(() => {
      hoverRafRef.current = null;
      const pending = pendingHoverRef.current;
      const runtime = runtimeRef.current;
      // No sample, no field, or an in-progress orbit ⇒ no tooltip.
      if (!pending || !runtime || pending.dragging || !voxelPlan || !result) {
        setHoverTip(null);
        return;
      }
      const instanceId = runtime.pickVoxelInstance(pending.x, pending.y);
      if (instanceId === null) {
        setHoverTip(null);
        return;
      }
      const readout = voxelHoverReadout(instanceId, voxelPlan, result.T);
      setHoverTip(readout ? { label: readout.label, x: pending.x, y: pending.y } : null);
    });
  };

  const onPointerLeave = () => {
    pendingHoverRef.current = null;
    if (hoverRafRef.current !== null) {
      cancelAnimationFrame(hoverRafRef.current);
      hoverRafRef.current = null;
    }
    setHoverTip(null);
  };

  return (
    <div
      className="pl-viewport"
      ref={containerRef}
      onPointerMove={onPointerMove}
      onPointerLeave={onPointerLeave}
    >
      {webglError ? (
        <div className="vp-empty">
          <p>3D view unavailable</p>
          <p className="hint">{webglError}</p>
        </div>
      ) : null}
      {!webglError && !presentation.hasGeometry ? (
        <div className="vp-empty">
          <p>No geometry</p>
          <p className="hint">Import an STL or use the sample plate to get started.</p>
        </div>
      ) : null}
      {!webglError && presentation.hasGeometry ? (
        <ViewportHud
          showCad={showCad}
          onShowCad={setShowCad}
          hasChannels={presentation.hasChannels}
          effectiveMode={presentation.effectiveMode}
          onOverlayMode={setOverlayMode}
          hasField={presentation.hasField}
          slicePct={slicePct}
          sliceZ={slicePlan?.worldZ ?? null}
          onSlicePct={setSlicePct}
          tempRange={presentation.tempRange}
        />
      ) : null}
      {!webglError && presentation.hasField && hoverTip ? (
        <div className="vp-tooltip mono" style={{ left: hoverTip.x, top: hoverTip.y }}>
          {hoverTip.label}
        </div>
      ) : null}
    </div>
  );
}
