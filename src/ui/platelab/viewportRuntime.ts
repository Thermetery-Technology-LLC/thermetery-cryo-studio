/**
 * Imperative Three.js owner for the Plate Lab viewport.
 *
 * React supplies immutable plans from viewportModel. This class owns every
 * browser/Three resource, applies plan deltas, and can replay the latest full
 * snapshot after WebGL context restoration without losing overlay, slice, or
 * the live camera pose.
 */
import * as THREE from 'three';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import type { CameraPose } from '../../store/uiPrefsStore';
import type {
  CadPlan,
  CameraFrame,
  LoadStackBoxPlan,
  OverlayColorPlan,
  PortGizmoPlan,
  SlicePlan,
  VoxelPlan,
} from './viewportModel';

interface RendererLike {
  domElement: HTMLCanvasElement;
  setPixelRatio(value: number): void;
  setSize(width: number, height: number): void;
  render(scene: THREE.Scene, camera: THREE.Camera): void;
  dispose(): void;
}

interface ControlsLike {
  target: THREE.Vector3;
  enableDamping: boolean;
  dampingFactor: number;
  minDistance: number;
  maxDistance: number;
  update(): void;
  dispose(): void;
}

interface ResizeObserverLike {
  observe(target: Element): void;
  disconnect(): void;
}

export interface ViewportRuntimeDeps {
  createRenderer(): RendererLike;
  createControls(camera: THREE.PerspectiveCamera, canvas: HTMLCanvasElement): ControlsLike;
  createResizeObserver(callback: ResizeObserverCallback): ResizeObserverLike;
  requestFrame(callback: FrameRequestCallback): number;
  cancelFrame(id: number): void;
  devicePixelRatio(): number;
  backgroundColor(): THREE.Color;
}

export interface ViewportSceneSnapshot {
  cad: CadPlan;
  showCad: boolean;
  /** Visual IHS/source package layers; deliberately independent of the CAD visibility toggle. */
  loadStack: readonly LoadStackBoxPlan[];
  voxels: VoxelPlan | null;
  overlay: OverlayColorPlan | null;
  slice: SlicePlan | null;
  ports: readonly PortGizmoPlan[];
}

function cssColor(name: string, fallback: string): THREE.Color {
  const value = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
  try {
    return new THREE.Color(value !== '' ? value : fallback);
  } catch {
    return new THREE.Color(fallback);
  }
}

function defaultDeps(): ViewportRuntimeDeps {
  return {
    createRenderer: () => new THREE.WebGLRenderer({ antialias: true }),
    createControls: (camera, canvas) => new OrbitControls(camera, canvas),
    createResizeObserver: (callback) => new ResizeObserver(callback),
    requestFrame: (callback) => requestAnimationFrame(callback),
    cancelFrame: (id) => cancelAnimationFrame(id),
    devicePixelRatio: () => window.devicePixelRatio,
    backgroundColor: () => cssColor('--bg', '#0b0e14'),
  };
}

function disposeMesh(scene: THREE.Scene, object: THREE.Mesh | THREE.InstancedMesh | null): void {
  if (!object) return;
  scene.remove(object);
  object.geometry.dispose();
  const material = object.material;
  if (Array.isArray(material)) material.forEach((item) => item.dispose());
  else material.dispose();
  if (object instanceof THREE.InstancedMesh) object.dispose();
}

function samePose(a: CameraPose, b: CameraPose): boolean {
  return (
    a.position.every((value, index) => value === b.position[index]) &&
    a.target.every((value, index) => value === b.target[index])
  );
}

export class PlateViewportRuntime {
  private readonly container: HTMLDivElement;
  private readonly deps: ViewportRuntimeDeps;
  private readonly renderer: RendererLike;
  private readonly scene = new THREE.Scene();
  private readonly camera = new THREE.PerspectiveCamera(45, 1, 1e-4, 10);
  private readonly controls: ControlsLike;
  private readonly resizeObserver: ResizeObserverLike;
  private readonly grid: THREE.GridHelper;
  private readonly canvas: HTMLCanvasElement;
  private readonly raycaster = new THREE.Raycaster();
  private readonly pickNdc = new THREE.Vector2();
  private raf = 0;
  private contextLost = false;
  private disposed = false;
  private snapshot: ViewportSceneSnapshot | null = null;
  private cadMeshes: THREE.Mesh[] = [];
  private loadStackMeshes: THREE.Mesh[] = [];
  private voxelMesh: THREE.InstancedMesh | null = null;
  private marker: THREE.Mesh | null = null;
  private portGizmos: THREE.Mesh[] = [];

  private readonly onContextLost = (event: Event) => {
    event.preventDefault();
    this.contextLost = true;
  };

  private readonly onContextRestored = () => {
    if (this.disposed) return;
    const pose = this.captureCamera();
    this.contextLost = false;
    this.rebuildSnapshot();
    // Rebuilding scene resources must never be a camera transition.
    if (!samePose(this.captureCamera(), pose)) this.restoreCamera(pose);
  };

  constructor(container: HTMLDivElement, deps: ViewportRuntimeDeps = defaultDeps()) {
    this.container = container;
    this.deps = deps;
    const renderer = deps.createRenderer();
    const canvas = renderer.domElement;
    let controls: ControlsLike | null = null;
    let resizeObserver: ResizeObserverLike | null = null;
    let grid: THREE.GridHelper | null = null;
    let raf: number | null = null;
    let appended = false;
    let lostListenerAdded = false;
    let restoredListenerAdded = false;
    try {
      renderer.setPixelRatio(Math.min(deps.devicePixelRatio(), 2));
      this.container.appendChild(canvas);
      appended = true;

      this.scene.background = deps.backgroundColor();
      this.camera.up.set(0, 0, 1);
      this.camera.position.set(0.09, -0.09, 0.07);
      controls = deps.createControls(this.camera, canvas);
      controls.enableDamping = true;
      controls.dampingFactor = 0.12;

      this.scene.add(new THREE.AmbientLight(0xffffff, 0.5));
      const key = new THREE.DirectionalLight(0xffffff, 1.6);
      key.position.set(0.5, -0.8, 1.0);
      this.scene.add(key);
      const fill = new THREE.DirectionalLight(0x88bbff, 0.4);
      fill.position.set(-0.6, 0.7, 0.4);
      this.scene.add(fill);

      grid = new THREE.GridHelper(0.3, 30, 0x2a3644, 0x1a222c);
      grid.rotation.x = Math.PI / 2;
      grid.position.z = -0.0005;
      this.scene.add(grid);

      const resize = () => {
        if (this.disposed) return;
        const width = Math.max(1, container.clientWidth);
        const height = Math.max(1, container.clientHeight);
        renderer.setSize(width, height);
        this.camera.aspect = width / height;
        this.camera.updateProjectionMatrix();
      };
      resizeObserver = deps.createResizeObserver(resize);
      resizeObserver.observe(container);
      resize();

      canvas.addEventListener('webglcontextlost', this.onContextLost, false);
      lostListenerAdded = true;
      canvas.addEventListener('webglcontextrestored', this.onContextRestored, false);
      restoredListenerAdded = true;
      const activeControls = controls;
      const loop = () => {
        if (this.disposed) return;
        this.raf = deps.requestFrame(loop);
        if (this.contextLost) return;
        activeControls.update();
        renderer.render(this.scene, this.camera);
      };
      raf = deps.requestFrame(loop);
    } catch (error) {
      if (raf !== null) deps.cancelFrame(raf);
      if (lostListenerAdded)
        canvas.removeEventListener('webglcontextlost', this.onContextLost);
      if (restoredListenerAdded)
        canvas.removeEventListener('webglcontextrestored', this.onContextRestored);
      resizeObserver?.disconnect();
      controls?.dispose();
      if (grid) {
        grid.geometry.dispose();
        const material = grid.material;
        if (Array.isArray(material)) material.forEach((item) => item.dispose());
        else material.dispose();
      }
      renderer.dispose();
      if (appended && canvas.parentNode === container) container.removeChild(canvas);
      throw error;
    }
    this.renderer = renderer;
    this.canvas = canvas;
    this.controls = controls;
    this.resizeObserver = resizeObserver;
    this.grid = grid;
    this.raf = raf;
  }

  /** Apply the newest immutable scene snapshot, rebuilding only changed plan owners. */
  apply(next: ViewportSceneSnapshot): void {
    if (this.disposed) return;
    const previous = this.snapshot;
    this.snapshot = next;

    if (!previous || previous.cad !== next.cad) this.replaceCad(next.cad);
    if (!previous || previous.showCad !== next.showCad || previous.cad !== next.cad)
      this.setCadVisible(next.showCad);
    if (!previous || previous.loadStack !== next.loadStack) this.replaceLoadStack(next.loadStack);

    const voxelsChanged = !previous || previous.voxels !== next.voxels;
    if (voxelsChanged) this.replaceVoxels(next.voxels, next.overlay);
    else if (previous.overlay !== next.overlay)
      // Clearing the overlay to null with unchanged voxels must fall back to the
      // base temperature colors; without the fallback applyOverlay finds no
      // colors and strands the previous overlay's colors on the mesh.
      this.applyOverlay(next.overlay, next.voxels?.temperatureColors);

    if (voxelsChanged || !previous || previous.slice !== next.slice) this.applySlice(next.slice);
    if (!previous || previous.ports !== next.ports) this.replacePorts(next.ports);
  }

  /** Apply framing once for a geometry transition, then optionally restore a saved pose. */
  frameCamera(frame: CameraFrame, savedPose: CameraPose | null = null): void {
    if (this.disposed) return;
    this.controls.target.set(...frame.target);
    this.camera.position.set(...frame.position);
    this.camera.near = frame.near;
    this.camera.far = frame.far;
    this.controls.minDistance = frame.minDistance;
    this.controls.maxDistance = frame.maxDistance;
    this.camera.updateProjectionMatrix();
    if (savedPose) this.restoreCamera(savedPose);
    else this.controls.update();
  }

  /**
   * Expand clip/dolly bounds after a visibility-only geometry change. Bounds
   * never tighten here: tightening minDistance could move the live camera on
   * the next damped controls update, while the previous frame remains safe for
   * a smaller visible subset.
   */
  updateCameraBounds(frame: CameraFrame): void {
    if (this.disposed) return;
    this.camera.near = Math.min(this.camera.near, frame.near);
    this.camera.far = Math.max(this.camera.far, frame.far);
    this.controls.minDistance = Math.min(this.controls.minDistance, frame.minDistance);
    this.controls.maxDistance = Math.max(this.controls.maxDistance, frame.maxDistance);
    this.camera.updateProjectionMatrix();
    this.controls.update();
  }

  captureCamera(): CameraPose {
    return {
      position: [this.camera.position.x, this.camera.position.y, this.camera.position.z],
      target: [this.controls.target.x, this.controls.target.y, this.controls.target.z],
    };
  }

  restoreCamera(pose: CameraPose): void {
    if (this.disposed) return;
    this.camera.position.set(...pose.position);
    this.controls.target.set(...pose.target);
    this.controls.update();
  }

  /**
   * Raycast the cursor against the SURFACE-VOXEL mesh only and return the hit
   * instance id (null on a miss). Deliberately targets `this.voxelMesh` alone,
   * so the translucent CAD/load-stack overlays, the Tmax marker, and the port gizmos never
   * produce a temperature hit (D-V4-5: CAD carries no field). The InstancedMesh
   * raycast honours `.count`, so a sliced-away z-region is not pickable either.
   * `offsetX/offsetY` are pixels within the viewport container (canvas origin).
   */
  pickVoxelInstance(offsetX: number, offsetY: number): number | null {
    if (this.disposed || !this.voxelMesh) return null;
    const width = Math.max(1, this.container.clientWidth);
    const height = Math.max(1, this.container.clientHeight);
    this.pickNdc.set((offsetX / width) * 2 - 1, -(offsetY / height) * 2 + 1);
    this.raycaster.setFromCamera(this.pickNdc, this.camera);
    const hits = this.raycaster.intersectObject(this.voxelMesh, false);
    for (const hit of hits) {
      if (hit.instanceId !== undefined && hit.instanceId !== null) return hit.instanceId;
    }
    return null;
  }

  private replaceCad(plan: CadPlan): void {
    for (const mesh of this.cadMeshes) disposeMesh(this.scene, mesh);
    this.cadMeshes = [];
    for (const surface of plan.surfaces) {
      const geometry = new THREE.BufferGeometry();
      geometry.setAttribute('position', new THREE.BufferAttribute(surface.positions, 3));
      geometry.computeVertexNormals();
      const material = new THREE.MeshStandardMaterial({
        color: 0x64809c,
        metalness: 0.55,
        roughness: 0.38,
        transparent: true,
        opacity: surface.ghost ? 0.12 : 0.55,
        side: THREE.DoubleSide,
        depthWrite: false,
      });
      const mesh = new THREE.Mesh(geometry, material);
      this.scene.add(mesh);
      this.cadMeshes.push(mesh);
    }
  }

  private setCadVisible(visible: boolean): void {
    for (const mesh of this.cadMeshes) mesh.visible = visible;
  }

  private replaceLoadStack(plans: readonly LoadStackBoxPlan[]): void {
    for (const mesh of this.loadStackMeshes) disposeMesh(this.scene, mesh);
    this.loadStackMeshes = [];
    for (const plan of plans) {
      const geometry = new THREE.BoxGeometry(...plan.size);
      const material = new THREE.MeshStandardMaterial({
        color: plan.colorHex,
        metalness: plan.role === 'ihs' ? 0.45 : 0.08,
        roughness: plan.role === 'ihs' ? 0.42 : 0.62,
        transparent: true,
        opacity: plan.opacity,
        depthWrite: false,
      });
      const mesh = new THREE.Mesh(geometry, material);
      mesh.position.set(...plan.worldCenter);
      // Draw translucent package layers before equal-depth CAD surfaces (renderOrder 0), while
      // keeping orange sources above the cyan IHS when their projected faces coincide.
      mesh.renderOrder = plan.role === 'ihs' ? -2 : -1;
      mesh.userData.loadStackRole = plan.role;
      mesh.userData.sourceIndex = plan.sourceIndex;
      this.scene.add(mesh);
      this.loadStackMeshes.push(mesh);
    }
  }

  private replaceVoxels(plan: VoxelPlan | null, overlay: OverlayColorPlan | null): void {
    disposeMesh(this.scene, this.voxelMesh);
    disposeMesh(this.scene, this.marker);
    this.voxelMesh = null;
    this.marker = null;
    if (!plan) return;

    const geometry = new THREE.BoxGeometry(plan.grid.dx, plan.grid.dx, plan.grid.dx);
    const material = new THREE.MeshLambertMaterial();
    const instances = new THREE.InstancedMesh(geometry, material, plan.surfaceIndices.length);
    instances.frustumCulled = false;
    const matrix = new THREE.Matrix4();
    for (let instance = 0; instance < plan.surfaceIndices.length; instance++) {
      const offset = instance * 3;
      matrix.setPosition(
        plan.worldCenters[offset],
        plan.worldCenters[offset + 1],
        plan.worldCenters[offset + 2],
      );
      instances.setMatrixAt(instance, matrix);
    }
    instances.instanceMatrix.needsUpdate = true;
    this.scene.add(instances);
    this.voxelMesh = instances;
    this.applyOverlay(overlay, plan.temperatureColors);

    if (plan.marker) {
      const marker = new THREE.Mesh(
        new THREE.SphereGeometry(plan.marker.radius, 12, 12),
        new THREE.MeshBasicMaterial({ color: 0xff4436 }),
      );
      marker.position.set(...plan.marker.center);
      this.scene.add(marker);
      this.marker = marker;
    }
  }

  private applyOverlay(
    overlay: OverlayColorPlan | null,
    fallbackColors?: Float32Array,
  ): void {
    const mesh = this.voxelMesh;
    if (!mesh) return;
    const colors = overlay?.colors ?? fallbackColors;
    const capacity = mesh.instanceMatrix.count;
    if (!colors || colors.length !== capacity * 3) return;
    const color = new THREE.Color();
    for (let instance = 0; instance < capacity; instance++) {
      const offset = instance * 3;
      mesh.setColorAt(
        instance,
        color.setRGB(colors[offset], colors[offset + 1], colors[offset + 2]),
      );
    }
    if (mesh.instanceColor) mesh.instanceColor.needsUpdate = true;
  }

  private applySlice(plan: SlicePlan | null): void {
    if (!this.voxelMesh || !plan) return;
    this.voxelMesh.count = plan.instanceCount;
    // three.js computes InstancedMesh.boundingSphere lazily over instances [0, count) and then
    // caches it; raycast() early-returns on a sphere miss. Because replaceVoxels sets
    // frustumCulled = false, the render path never computes it, so the FIRST hover after a
    // narrow slice would bake a small sphere that survives widening the slice back — silently
    // dropping hover picks over the re-revealed layers. Invalidate so the next raycast
    // recomputes at the current count.
    this.voxelMesh.boundingSphere = null;
  }

  private replacePorts(plans: readonly PortGizmoPlan[]): void {
    for (const gizmo of this.portGizmos) disposeMesh(this.scene, gizmo);
    this.portGizmos = [];
    for (const plan of plans) {
      const material = new THREE.MeshBasicMaterial({
        color: plan.colorHex,
        transparent: true,
        opacity: 0.28,
        depthWrite: false,
        side: THREE.DoubleSide,
      });
      const geometry =
        plan.shape === 'box'
          ? new THREE.BoxGeometry(...plan.size)
          : new THREE.SphereGeometry(plan.radius, 16, 16);
      const gizmo = new THREE.Mesh(geometry, material);
      gizmo.position.set(...plan.worldCenter);
      this.scene.add(gizmo);
      this.portGizmos.push(gizmo);
    }
  }

  private rebuildSnapshot(): void {
    const current = this.snapshot;
    if (!current) return;
    this.replaceCad(current.cad);
    this.setCadVisible(current.showCad);
    this.replaceLoadStack(current.loadStack);
    this.replaceVoxels(current.voxels, current.overlay);
    this.applySlice(current.slice);
    this.replacePorts(current.ports);
  }

  dispose(): void {
    if (this.disposed) return;
    this.disposed = true;
    this.deps.cancelFrame(this.raf);
    this.canvas.removeEventListener('webglcontextlost', this.onContextLost);
    this.canvas.removeEventListener('webglcontextrestored', this.onContextRestored);
    this.resizeObserver.disconnect();
    this.controls.dispose();
    for (const mesh of this.cadMeshes) disposeMesh(this.scene, mesh);
    this.cadMeshes = [];
    for (const mesh of this.loadStackMeshes) disposeMesh(this.scene, mesh);
    this.loadStackMeshes = [];
    disposeMesh(this.scene, this.voxelMesh);
    disposeMesh(this.scene, this.marker);
    this.voxelMesh = null;
    this.marker = null;
    for (const gizmo of this.portGizmos) disposeMesh(this.scene, gizmo);
    this.portGizmos = [];
    this.grid.geometry.dispose();
    const gridMaterial = this.grid.material;
    if (Array.isArray(gridMaterial)) gridMaterial.forEach((material) => material.dispose());
    else gridMaterial.dispose();
    this.renderer.dispose();
    if (this.canvas.parentNode === this.container) this.container.removeChild(this.canvas);
    this.snapshot = null;
  }
}
