/**
 * three.js viewport. Imperative scene managed via refs + effects:
 *  - CAD mesh (semi-transparent steel blue) rebuilt on plate.mesh change
 *  - after a sim: InstancedMesh of SURFACE solid voxels colored by temperature,
 *    z-slice slider (instances are sorted by layer so slicing is a count change),
 *    CAD surface auto-hidden but toggleable, color legend with fmtT labels.
 * Everything is disposed on unmount / rebuild.
 */
import { useEffect, useRef, useState } from 'react';
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import { useAppStore } from '../../store/appStore';
import { fmtMm, fmtT } from '../units';
import { extractSurfaceVoxels, finiteTempRange, tempColor } from './geometry';

interface ThreeCtx {
  renderer: THREE.WebGLRenderer;
  scene: THREE.Scene;
  camera: THREE.PerspectiveCamera;
  controls: OrbitControls;
  raf: number;
  ro: ResizeObserver;
  cadMesh: THREE.Mesh | null;
  voxelMesh: THREE.InstancedMesh | null;
  marker: THREE.Mesh | null;
  cumByLayer: number[] | null;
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
  ctx.controls.update();
}

export default function Viewport3D() {
  const mesh = useAppStore((s) => s.plate.mesh);
  const bounds = useAppStore((s) => s.plate.meshBounds);
  const result = useAppStore((s) => s.plate.result);

  const containerRef = useRef<HTMLDivElement>(null);
  const ctxRef = useRef<ThreeCtx | null>(null);
  const [showCad, setShowCad] = useState(true);
  const [slicePct, setSlicePct] = useState(100);
  const [tempRange, setTempRange] = useState<[number, number] | null>(null);
  const [sliceZ, setSliceZ] = useState<number | null>(null); // world z cutoff for readout, m
  const [webglError, setWebglError] = useState<string | null>(null);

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
      voxelMesh: null,
      marker: null,
      cumByLayer: null,
    };
    ctxRef.current = ctx;

    const loop = () => {
      controls.update();
      renderer.render(scene, camera);
      ctx.raf = requestAnimationFrame(loop);
    };
    ctx.raf = requestAnimationFrame(loop);

    return () => {
      cancelAnimationFrame(ctx.raf);
      ro.disconnect();
      controls.dispose();
      disposeObject(scene, ctx.cadMesh);
      disposeObject(scene, ctx.voxelMesh);
      disposeObject(scene, ctx.marker);
      grid.geometry.dispose();
      (grid.material as THREE.Material).dispose();
      renderer.dispose();
      if (renderer.domElement.parentNode === el) el.removeChild(renderer.domElement);
      ctxRef.current = null;
    };
  }, []);

  // --- CAD surface mesh ------------------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    disposeObject(ctx.scene, ctx.cadMesh);
    ctx.cadMesh = null;
    if (!mesh || mesh.positions.length === 0) return;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute('position', new THREE.BufferAttribute(mesh.positions, 3));
    geo.computeVertexNormals();
    const mat = new THREE.MeshStandardMaterial({
      color: 0x64809c, // steel blue
      metalness: 0.55,
      roughness: 0.38,
      transparent: true,
      opacity: 0.55,
      side: THREE.DoubleSide,
      depthWrite: false,
    });
    const obj = new THREE.Mesh(geo, mat);
    ctx.scene.add(obj);
    ctx.cadMesh = obj;
    if (bounds) fitCamera(ctx, bounds[0], bounds[1]);
    setShowCad(true);
  }, [mesh, bounds]);

  // --- voxel temperature field -----------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx) return;
    disposeObject(ctx.scene, ctx.voxelMesh);
    disposeObject(ctx.scene, ctx.marker);
    ctx.voxelMesh = null;
    ctx.marker = null;
    ctx.cumByLayer = null;
    setTempRange(null);
    setSliceZ(null);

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
    setSlicePct(100);
    setShowCad(false); // peek at the field; toggleable in the overlay
  }, [result]);

  // --- CAD visibility toggle ---------------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (ctx?.cadMesh) ctx.cadMesh.visible = showCad;
  }, [showCad, mesh, result]);

  // --- z-slice ----------------------------------------------------------------
  useEffect(() => {
    const ctx = ctxRef.current;
    if (!ctx?.voxelMesh || !ctx.cumByLayer || !result?.ok) return;
    const nz = ctx.cumByLayer.length - 1;
    const layers = Math.min(nz, Math.max(1, Math.round((slicePct / 100) * nz)));
    ctx.voxelMesh.count = ctx.cumByLayer[layers];
    setSliceZ(result.grid.origin[2] + layers * result.grid.dx);
  }, [slicePct, result]);

  const hasField = tempRange !== null;

  return (
    <div className="pl-viewport" ref={containerRef}>
      {webglError ? (
        <div className="vp-empty">
          <p>3D view unavailable</p>
          <p className="hint">{webglError}</p>
        </div>
      ) : null}
      {!webglError && !mesh ? (
        <div className="vp-empty">
          <p>No geometry</p>
          <p className="hint">Import an STL or use the sample plate to get started.</p>
        </div>
      ) : null}
      {!webglError && mesh ? (
        <div className="vp-overlay">
          <label className="vp-check">
            <input type="checkbox" checked={showCad} onChange={(e) => setShowCad(e.currentTarget.checked)} />
            <span>CAD surface</span>
          </label>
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
      {hasField && tempRange ? (
        <div className="vp-legend">
          <span className="mono">{fmtT(tempRange[0])}</span>
          <div className="vp-grad" />
          <span className="mono">{fmtT(tempRange[1])}</span>
        </div>
      ) : null}
    </div>
  );
}
