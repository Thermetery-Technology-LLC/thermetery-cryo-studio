/**
 * three.js viewport. Imperative scene managed via refs + effects:
 *  - CAD mesh (semi-transparent steel blue) rebuilt on plate.mesh change
 *  - after a sim: InstancedMesh of SURFACE solid voxels colored by the active
 *    overlay (temperature / channel id / quality / h), z-slice slider (instances
 *    are sorted by layer so slicing is a count change), CAD surface auto-hidden
 *    but toggleable, color legend.
 *  - translucent port gizmo boxes/spheres (green inlet / orange outlet) when set.
 * Everything is disposed on unmount / rebuild. The per-voxel → color mapping is
 * pure and lives in geometry.ts (tested); this file stays imperative-three only.
 */
import { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { useAppStore } from '../../store/appStore';
import { useUiPrefs } from '../../store/uiPrefsStore';
import type { PortRegion } from '../../engine/types';
import { fmtMm, fmtT } from '../units';
import {
  channelColor,
  channelProfileValue,
  extractSurfaceVoxels,
  finiteTempRange,
  qualityColor,
  tempColor,
} from './geometry';

/** Overlay coloring modes; Channels/Quality/h require result.channels. */
type OverlayMode = 'temperature' | 'channels' | 'quality' | 'h';

interface ThreeCtx {
  renderer: THREE.WebGLRenderer;
  scene: THREE.Scene;
  camera: THREE.PerspectiveCamera;
  controls: OrbitControls;
  raf: number;
  ro: ResizeObserver;
  cadMesh: THREE.Mesh | null;
  /** Per-body CAD surfaces (E4/P1) when the import is split; visible + ghosted. */
  cadBodies: THREE.Mesh[];
  voxelMesh: THREE.InstancedMesh | null;
  marker: THREE.Mesh | null;
  cumByLayer: number[] | null;
  /** Linear voxel indices backing each instance, instance-order (for recolor). */
  surfIndices: number[] | null;
  /** Port-region gizmos (inlet + outlet), disposed together. */
  portGizmos: THREE.Mesh[];
}

function cssColor(name: string, fallback: string): THREE.Color {
  const v = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  try {
    return new THREE.Color(v !== '' ? v : fallback);
  } catch {
    return new THREE.Color(fallback);
  }
}

function disposeObject(scene: THREE.Scene, obj: THREE.Mesh | THREE.InstancedMesh | null): void {
  if (!obj) return;
  scene.remove(obj);
  obj.geometry.dispose();
  const mat = obj.material;
  if (Array.isArray(mat)) mat.forEach((m) => m.dispose());
  else mat.dispose();
  if (obj instanceof THREE.InstancedMesh) obj.dispose();
}

function fitCamera(
  ctx: ThreeCtx,
  min: [number, number, number],
  max: [number, number, number],
): void {
  const cx = (min[0] + max[0]) / 2;
  const cy = (min[1] + max[1]) / 2;
  const cz = (min[2] + max[2]) / 2;
  const size = Math.max(max[0] - min[0], max[1] - min[1], max[2] - min[2], 1e-3);
  ctx.controls.target.set(cx, cy, cz);
  ctx.camera.position.set(cx + size * 1.1, cy - size * 1.5, cz + size * 1.2);
  ctx.camera.near = size / 100;
  ctx.camera.far = size * 100;
  ctx.camera.updateProjectionMatrix();
  // Clamp dolly so the plate can't be zoomed inside the near plane (vanish) or
  // pushed past the far plane while orbiting.
  ctx.controls.minDistance = size * 0.4;
  ctx.controls.maxDistance = size * 12;
  ctx.controls.update();
}

export default function Viewport3D() {
  const mesh = useAppStore((s) => s.plate.mesh);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const bodies = useAppStore((s) => s.plate.bodies);
  const hiddenBodies = useAppStore((s) => s.plate.meshImport.hiddenBodies);
  const result = useAppStore((s) => s.plate.result);
  const inletPort = useAppStore((s) => s.plate.channels.inlet);
  const outletPort = useAppStore((s) => s.plate.channels.outlet);
  const wettedMode = useAppStore((s) => s.plate.wettedMode);

  const containerRef = useRef<HTMLDivElement>(null);
  const ctxRef = useRef<ThreeCtx | null>(null);
  // showCad / slicePct / overlayMode live in the UI-prefs store so they survive
  // a tab switch (the plate-lab view unmounts on switch). They still snap back
  // to fresh-sim defaults on a NEW mesh/result via notePlateMesh/notePlateResult
  // (identity-guarded there — a bare remount keeps the user's last view).
  const showCad = useUiPrefs((s) => s.plateShowCad);
  const setShowCad = useUiPrefs((s) => s.setPlateShowCad);
  const slicePct = useUiPrefs((s) => s.plateSlicePct);
  const setSlicePct = useUiPrefs((s) => s.setPlateSlicePct);
  const overlayMode = useUiPrefs((s) => s.plateOverlayMode);
  const setOverlayMode = useUiPrefs((s) => s.setPlateOverlayMode);
  const notePlateMesh = useUiPrefs((s) => s.notePlateMesh);
  const notePlateResult = useUiPrefs((s) => s.notePlateResult);
  const [tempRange, setTempRange] = useState<[number, number] | null>(null);
  const [sliceZ, setSliceZ] = useState<number | null>(null); // world z cutoff for readout, m
  const [webglError, setWebglError] = useState<string | null>(null);
  // Bumped when the WebGL context is restored after a loss; forces the scene
  // meshes (whose GPU buffers were invalidated) to rebuild.
  const [restoreKey, setRestoreKey] = useState(0);

  const channels = result?.ok ? result.channels : undefined;
  const hasChannels = channels !== undefined;
  // Channels/Quality/h are only meaningful with a per-channel result; fall back.
  const effectiveMode: OverlayMode = hasChannels ? overlayMode : 'temperature';

  // --- mount / unmount -------------------------------------------------------
  useEffect(() => {
    const el = containerRef.current;
    if (!el) return;
    let renderer: THREE.WebGLRenderer;
    try {
      renderer = new THREE.WebGLRenderer({ antialias: true });
    } catch (err) {
      setWebglError(err instanceof Error ? err.message : String(err));
      return;
    }
    renderer.setPixelRatio(Math.min(window.devicePixelRatio, 2));
    el.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    scene.background = cssColor('--bg', '#0b0e14');

    const camera = new THREE.PerspectiveCamera(45, 1, 1e-4, 10);
    camera.up.set(0, 0, 1); // plate z = thickness axis
    camera.position.set(0.09, -0.09, 0.07);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.enableDamping = true;
    controls.dampingFactor = 0.12;

    scene.add(new THREE.AmbientLight(0xffffff, 0.5));
    const key = new THREE.DirectionalLight(0xffffff, 1.6);
    key.position.set(0.5, -0.8, 1.0);
    scene.add(key);
    const fill = new THREE.DirectionalLight(0x88bbff, 0.4);
    fill.position.set(-0.6, 0.7, 0.4);
    scene.add(fill);

    const grid = new THREE.GridHelper(0.3, 30, 0x2a3644, 0x1a222c);
    grid.rotation.x = Math.PI / 2; // GridHelper is XZ by default; we are z-up
    grid.position.z = -0.0005;
    scene.add(grid);

    const ro = new ResizeObserver(() => {
      const w = Math.max(1, el.clientWidth);
      const h = Math.max(1, el.clientHeight);
      renderer.setSize(w, h);
      camera.aspect = w / h;
      camera.updateProjectionMatrix();
    });
    ro.observe(el);

    const ctx: ThreeCtx = {
      renderer,
      scene,
      camera,
      controls,
      raf: 0,
      ro,
      cadMesh: null,
      cadBodies: [],
      voxelMesh: null,
      marker: null,
      cumByLayer: null,
      surfIndices: null,
      portGizmos: [],
    };
    ctxRef.current = ctx;

    let contextLost = false;
    const loop = () => {
      ctx.raf = requestAnimationFrame(loop);
      if (contextLost) return; // don't touch a dead context
      controls.update();
      renderer.render(scene, camera);
    };
    ctx.raf = requestAnimationFrame(loop);

    // WebGL context loss recovery. Without preventDefault the browser never
    // restores the context, so the canvas stays blank after a single drop —
    // the usual cause of the 3D view "randomly disappearing" mid-interaction,
    // especially on a heavily-clocked/undervolted GPU. On restore we rebuild
    // the meshes (their GPU buffers are gone) via restoreKey.
    const onLost = (e: Event) => {
      e.preventDefault();
      contextLost = true;
    };
    const onRestored = () => {
      contextLost = false;
      setRestoreKey((k) => k + 1);
    };
    const canvasEl = renderer.domElement;
    canvasEl.addEventListener('webglcontextlost', onLost, false);
    canvasEl.addEventListener('webglcontextrestored', onRestored, false);

    return () => {
      // Save the camera pose (before disposal) so a tab switch can restore it
      // when the user has opted into camera persistence.
      if (useUiPrefs.getState().persistCamera) {
        useUiPrefs.getState().setPlateCamera({
          position: [camera.position.x, camera.position.y, camera.position.z],
          target: [controls.target.x, controls.target.y, controls.target.z],
        });
      }
      cancelAnimationFrame(ctx.raf);
      canvasEl.removeEventListener('webglcontextlost', onLost);
      canvasEl.removeEventListener('webglcontextrestored', onRestored);
      ro.disconnect();
      controls.dispose();
      disposeObject(scene, ctx.cadMesh);
      for (const b of ctx.cadBodies) disposeObject(scene, b);
      ctx.cadBodies = [];
      disposeObject(scene, ctx.voxelMesh);
      disposeObject(scene, ctx.marker);
      for (const g of ctx.portGizmos) disposeObject(scene, g);
      ctx.portGizmos = [];
      grid.geometry.dispose();
      (grid.material as THREE.Material).dispose();
      renderer.dispose();
      if (renderer.domElement.parentNode === el) el.removeChild(renderer.domElement);
      ctxRef.current = null;
    };
  }, []);

  // --- CAD surface mesh(es) --------------------------------------------------
  // Single merged mesh (legacy / sample path) OR per-body when the import was split
  // (E4/P1): visible bodies solid, hidden bodies ghosted so excluded geometry stays
  // legible without occluding the solve mesh. Additive branch — same camera/note flow.
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    disposeObject(ctx.scene, ctx.cadMesh);
    ctx.cadMesh = null;
    for (const b of ctx.cadBodies) disposeObject(ctx.scene, b);
    ctx.cadBodies = [];

    // Initial visibility follows the current CAD toggle (the effect below reacts to
    // later changes; showCad is kept out of this effect's deps so a toggle doesn't
    // rebuild geometry — same getState() pattern as persistCamera).
    const showCadNow = useUiPrefs.getState().plateShowCad;
    const buildMesh = (positions: Float32Array, ghost: boolean): THREE.Mesh => {
      const geo = new THREE.BufferGeometry();
      geo.setAttribute('position', new THREE.BufferAttribute(positions, 3));
      geo.computeVertexNormals();
      const mat = new THREE.MeshStandardMaterial({
        color: 0x64809c, // steel blue
        metalness: 0.55,
        roughness: 0.38,
        transparent: true,
        opacity: ghost ? 0.12 : 0.55, // hidden bodies ghosted
        side: THREE.DoubleSide,
        depthWrite: false,
      });
      const obj = new THREE.Mesh(geo, mat);
      obj.visible = showCadNow;
      return obj;
    };

    if (bodies && bodies.length > 0) {
      const hidden = new Set(hiddenBodies);
      bodies.forEach((body, i) => {
        if (body.positions.length === 0) return;
        const obj = buildMesh(body.positions, hidden.has(i));
        ctx.scene.add(obj);
        ctx.cadBodies.push(obj);
      });
    } else if (mesh && mesh.positions.length > 0) {
      const obj = buildMesh(mesh.positions, false);
      ctx.scene.add(obj);
      ctx.cadMesh = obj;
    } else {
      return;
    }

    if (bounds) {
      // fitCamera always runs first so near/far and the dolly clamps are sized
      // to the geometry; when camera persistence is on and a pose was saved,
      // override the framing with it (keeps the user's angle across tabs).
      fitCamera(ctx, bounds[0], bounds[1]);
      const { persistCamera, plateCamera } = useUiPrefs.getState();
      if (persistCamera && plateCamera) {
        ctx.camera.position.set(...plateCamera.position);
        ctx.controls.target.set(...plateCamera.target);
        ctx.controls.update();
      }
    }
    // Reveal the CAD surface for a NEW mesh only (identity-guarded in the store) —
    // a bare remount keeps the user's last CAD toggle. bodies and the merged mesh
    // share a fresh identity per derivation, so either drives the "new import" signal.
    notePlateMesh(bodies ?? mesh);
  }, [mesh, bounds, bodies, hiddenBodies, restoreKey, notePlateMesh]);

  // --- voxel field (built with temperature colors; recolored per overlay) ----
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    disposeObject(ctx.scene, ctx.voxelMesh);
    disposeObject(ctx.scene, ctx.marker);
    ctx.voxelMesh = null;
    ctx.marker = null;
    ctx.cumByLayer = null;
    ctx.surfIndices = null;
    setTempRange(null);
    setSliceZ(null);
    // Fresh-sim view defaults (full slice, temperature overlay, CAD hidden) are
    // applied by notePlateResult below — but only for a NEW result, so a bare
    // remount keeps the user's last overlay/slice.

    if (!result || !result.ok) return;
    const { nx, ny, nz, dx, origin } = result.grid;
    if (nx * ny * nz === 0 || result.solid.length !== nx * ny * nz) return;
    if (result.T.length !== result.solid.length) return;

    const range = finiteTempRange(result.solid, result.T);
    if (!range) return;
    const [tmin, tmax] = range;
    const span = tmax - tmin > 0 ? tmax - tmin : 1;

    const { indices, cumByLayer } = extractSurfaceVoxels(nx, ny, nz, result.solid);
    if (indices.length === 0) return;

    const geo = new THREE.BoxGeometry(dx, dx, dx);
    const mat = new THREE.MeshLambertMaterial();
    const im = new THREE.InstancedMesh(geo, mat, indices.length);
    im.frustumCulled = false; // instance positions are not in the base geometry bounds
    const m4 = new THREE.Matrix4();
    const col = new THREE.Color();
    const nxny = nx * ny;
    for (let n = 0; n < indices.length; n++) {
      const idx = indices[n];
      const i = idx % nx;
      const j = Math.floor(idx / nx) % ny;
      const k = Math.floor(idx / nxny);
      m4.setPosition(
        origin[0] + (i + 0.5) * dx,
        origin[1] + (j + 0.5) * dx,
        origin[2] + (k + 0.5) * dx,
      );
      im.setMatrixAt(n, m4);
      const t = result.T[idx];
      const [r, g, b] = tempColor(Number.isFinite(t) ? (t - tmin) / span : NaN);
      im.setColorAt(n, col.setRGB(r, g, b));
    }
    im.instanceMatrix.needsUpdate = true;
    if (im.instanceColor) im.instanceColor.needsUpdate = true;
    ctx.scene.add(im);
    ctx.voxelMesh = im;
    ctx.cumByLayer = cumByLayer;
    ctx.surfIndices = indices;

    // Tmax marker
    const loc = result.TmaxLocation;
    if (loc.every((v) => Number.isFinite(v))) {
      const marker = new THREE.Mesh(
        new THREE.SphereGeometry(dx * 1.1, 12, 12),
        new THREE.MeshBasicMaterial({ color: 0xff4436 }),
      );
      marker.position.set(loc[0], loc[1], loc[2]);
      ctx.scene.add(marker);
      ctx.marker = marker;
    }

    setTempRange([tmin, tmax]);
    // New result ⇒ reset to full slice / temperature overlay / CAD hidden;
    // remount with the same result keeps the user's last view (guarded in store).
    notePlateResult(result);
  }, [result, restoreKey, notePlateResult]);

  // --- overlay recolor (channels / quality / h) -------------------------------
  // Re-bakes the existing instance colors when the overlay mode changes, reusing
  // the same setColorAt pattern as the build. Temperature is baked at build time
  // so this only overrides for the channel-derived overlays; when the mode is
  // temperature we re-bake it too (so switching back restores the field exactly).
  useEffect(() => {
    const ctx = ctxRef.current;
    const im = ctx?.voxelMesh;
    const indices = ctx?.surfIndices;
    if (!ctx || !im || !indices || !result?.ok) return;

    const col = new THREE.Color();
    if (effectiveMode === 'temperature') {
      const range = finiteTempRange(result.solid, result.T);
      if (!range) return;
      const [tmin, tmax] = range;
      const span = tmax - tmin > 0 ? tmax - tmin : 1;
      for (let n = 0; n < indices.length; n++) {
        const t = result.T[indices[n]];
        const [r, g, b] = tempColor(Number.isFinite(t) ? (t - tmin) / span : NaN);
        im.setColorAt(n, col.setRGB(r, g, b));
      }
    } else if (channels) {
      const { channelId, sBin } = channels;
      // h overlay reuses the temperature ramp over the channel h-range.
      let hLo = Infinity;
      let hHi = -Infinity;
      if (effectiveMode === 'h') {
        for (const ch of channels.channels)
          for (const hv of ch.h) {
            if (!Number.isFinite(hv)) continue;
            if (hv < hLo) hLo = hv;
            if (hv > hHi) hHi = hv;
          }
      }
      const hSpan = hHi - hLo > 0 ? hHi - hLo : 1;
      for (let n = 0; n < indices.length; n++) {
        const idx = indices[n];
        const cid = idx < channelId.length ? channelId[idx] : -1;
        let rgb: [number, number, number];
        if (effectiveMode === 'channels') {
          rgb = channelColor(cid);
        } else {
          const sb = idx < sBin.length ? sBin[idx] : -1;
          const field = effectiveMode === 'quality' ? 'x' : 'h';
          const v = channelProfileValue(channels.channels, cid, sb, field);
          rgb =
            effectiveMode === 'quality'
              ? qualityColor(v)
              : tempColor(Number.isFinite(v) ? (v - hLo) / hSpan : NaN);
        }
        im.setColorAt(n, col.setRGB(rgb[0], rgb[1], rgb[2]));
      }
    }
    if (im.instanceColor) im.instanceColor.needsUpdate = true;
  }, [effectiveMode, result, channels]);

  // --- CAD visibility toggle ---------------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    if (ctx.cadMesh) ctx.cadMesh.visible = showCad;
    for (const b of ctx.cadBodies) b.visible = showCad;
  }, [showCad, mesh, bodies, result]);

  // --- z-slice ----------------------------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx?.voxelMesh || !ctx.cumByLayer || !result?.ok) return;
    const nz = ctx.cumByLayer.length - 1;
    const layers = Math.min(nz, Math.max(1, Math.round((slicePct / 100) * nz)));
    ctx.voxelMesh.count = ctx.cumByLayer[layers];
    setSliceZ(result.grid.origin[2] + layers * result.grid.dx);
  }, [slicePct, result]);

  // --- port-region gizmos (green inlet / orange outlet) -----------------------
  // Ports are plate-local (relative to bounds min); world = bounds[0] + local.
  // floodedPool never runs the E1 per-channel march (effectiveChannelSpec is
  // null there), so the inlet/outlet port regions are meaningless — skip
  // drawing them (existing gizmos are still disposed on a mode switch).
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    for (const g of ctx.portGizmos) disposeObject(ctx.scene, g);
    ctx.portGizmos = [];
    if (!bounds || wettedMode === 'floodedPool') return;
    const add = (region: PortRegion | null, colorHex: number) => {
      if (!region) return;
      const mat = new THREE.MeshBasicMaterial({
        color: colorHex,
        transparent: true,
        opacity: 0.28,
        depthWrite: false,
        side: THREE.DoubleSide,
      });
      let gizmo: THREE.Mesh;
      if (region.shape === 'box') {
        const sx = Math.max(1e-4, region.max[0] - region.min[0]);
        const sy = Math.max(1e-4, region.max[1] - region.min[1]);
        const sz = Math.max(1e-4, region.max[2] - region.min[2]);
        gizmo = new THREE.Mesh(new THREE.BoxGeometry(sx, sy, sz), mat);
        gizmo.position.set(
          bounds[0][0] + (region.min[0] + region.max[0]) / 2,
          bounds[0][1] + (region.min[1] + region.max[1]) / 2,
          bounds[0][2] + (region.min[2] + region.max[2]) / 2,
        );
      } else {
        gizmo = new THREE.Mesh(new THREE.SphereGeometry(region.radius, 16, 16), mat);
        gizmo.position.set(
          bounds[0][0] + region.center[0],
          bounds[0][1] + region.center[1],
          bounds[0][2] + region.center[2],
        );
      }
      ctx.scene.add(gizmo);
      ctx.portGizmos.push(gizmo);
    };
    add(inletPort, 0x35d07f); // green inlet
    add(outletPort, 0xff8a2a); // orange outlet
  }, [inletPort, outletPort, bounds, wettedMode, restoreKey]);

  const hasField = tempRange !== null;
  // Geometry is present as the merged mesh OR as split bodies (the all-hidden case
  // has a null merged mesh but still renders ghosts) — the HUD tracks either.
  const hasGeometry = mesh !== null || (bodies !== null && bodies.length > 0);

  return (
    <div className="pl-viewport" ref={containerRef}>
      {webglError ? (
        <div className="vp-empty">
          <p>3D view unavailable</p>
          <p className="hint">{webglError}</p>
        </div>
      ) : null}
      {!webglError && !hasGeometry ? (
        <div className="vp-empty">
          <p>No geometry</p>
          <p className="hint">Import an STL or use the sample plate to get started.</p>
        </div>
      ) : null}
      {!webglError && hasGeometry ? (
        <div className="vp-overlay">
          <label className="vp-check">
            <input type="checkbox" checked={showCad} onChange={(e) => setShowCad(e.currentTarget.checked)} />
            <span>CAD surface</span>
          </label>
          {hasChannels ? (
            <div className="vp-seg" role="radiogroup" aria-label="Overlay mode">
              {(
                [
                  ['temperature', 'Temp'],
                  ['channels', 'Channels'],
                  ['quality', 'Quality'],
                  ['h', 'h'],
                ] as [OverlayMode, string][]
              ).map(([m, label]) => (
                <button
                  key={m}
                  type="button"
                  role="radio"
                  aria-checked={effectiveMode === m}
                  className={`vp-seg-btn${effectiveMode === m ? ' active' : ''}`}
                  onClick={() => setOverlayMode(m)}
                >
                  {label}
                </button>
              ))}
            </div>
          ) : null}
          {hasField ? (
            <label className="vp-slice">
              <span>
                Z slice{sliceZ !== null ? <span className="mono"> ≤ {fmtMm(sliceZ, 1)}</span> : null}
              </span>
              <input
                type="range"
                min={1}
                max={100}
                value={slicePct}
                onChange={(e) => setSlicePct(Number(e.currentTarget.value))}
              />
            </label>
          ) : null}
        </div>
      ) : null}
      {hasField && tempRange ? <OverlayLegend mode={effectiveMode} tempRange={tempRange} /> : null}
    </div>
  );
}

/** Color legend for the active overlay: gradient + endpoint labels, or per-channel swatches. */
function OverlayLegend({
  mode,
  tempRange,
}: {
  mode: OverlayMode;
  tempRange: [number, number];
}) {
  if (mode === 'channels') {
    return (
      <div className="vp-legend">
        <span>channel id</span>
        <div className="vp-grad vp-grad-channels" />
      </div>
    );
  }
  if (mode === 'quality') {
    return (
      <div className="vp-legend">
        <span className="mono">x 0</span>
        <div className="vp-grad vp-grad-quality" />
        <span className="mono">1</span>
      </div>
    );
  }
  if (mode === 'h') {
    return (
      <div className="vp-legend">
        <span className="mono">h low</span>
        <div className="vp-grad" />
        <span className="mono">high</span>
      </div>
    );
  }
  return (
    <div className="vp-legend">
      <span className="mono">{fmtT(tempRange[0])}</span>
      <div className="vp-grad" />
      <span className="mono">{fmtT(tempRange[1])}</span>
    </div>
  );
}
