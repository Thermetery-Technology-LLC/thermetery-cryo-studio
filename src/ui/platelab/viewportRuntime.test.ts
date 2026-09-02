import { describe, expect, it, vi } from 'vitest';
import * as THREE from 'three';
import type { ChannelResult, PlateChannelsResult, PlateSimResult } from '../../engine/types';
import {
  buildCadPlan,
  buildLoadStackPlan,
  buildOverlayColorPlan,
  buildPortGizmoPlan,
  buildSlicePlan,
  buildVoxelPlan,
  type OverlayColorPlan,
} from './viewportModel';
import {
  PlateViewportRuntime,
  type ViewportRuntimeDeps,
  type ViewportSceneSnapshot,
} from './viewportRuntime';

class FakeCanvas {
  parentNode: unknown = null;
  private readonly listeners = new Map<string, Set<EventListener>>();

  addEventListener(type: string, listener: EventListener): void {
    const listeners = this.listeners.get(type) ?? new Set<EventListener>();
    listeners.add(listener);
    this.listeners.set(type, listeners);
  }

  removeEventListener(type: string, listener: EventListener): void {
    this.listeners.get(type)?.delete(listener);
  }

  emit(type: string): { prevented: boolean } {
    let prevented = false;
    const event = { preventDefault: () => (prevented = true) } as unknown as Event;
    for (const listener of this.listeners.get(type) ?? []) listener(event);
    return { prevented };
  }

  listenerCount(): number {
    return [...this.listeners.values()].reduce((total, listeners) => total + listeners.size, 0);
  }
}

class FakeContainer {
  clientWidth = 640;
  clientHeight = 320;
  child: FakeCanvas | null = null;

  appendChild(canvas: HTMLCanvasElement): HTMLCanvasElement {
    this.child = canvas as unknown as FakeCanvas;
    this.child.parentNode = this;
    return canvas;
  }

  removeChild(canvas: HTMLCanvasElement): HTMLCanvasElement {
    if (this.child === (canvas as unknown as FakeCanvas)) {
      this.child.parentNode = null;
      this.child = null;
    }
    return canvas;
  }
}

class FakeRenderer {
  readonly canvas = new FakeCanvas();
  readonly domElement = this.canvas as unknown as HTMLCanvasElement;
  pixelRatio = 0;
  size: [number, number] = [0, 0];
  renders = 0;
  disposals = 0;

  setPixelRatio(value: number): void {
    this.pixelRatio = value;
  }

  setSize(width: number, height: number): void {
    this.size = [width, height];
  }

  render(): void {
    this.renders++;
  }

  dispose(): void {
    this.disposals++;
  }
}

class FakeControls {
  readonly target = new THREE.Vector3();
  enableDamping = false;
  dampingFactor = 0;
  minDistance = 0;
  maxDistance = Infinity;
  updates = 0;
  disposals = 0;

  update(): void {
    this.updates++;
  }

  dispose(): void {
    this.disposals++;
  }
}

class FakeResizeObserver {
  observed: Element | null = null;
  disconnects = 0;

  observe(target: Element): void {
    this.observed = target;
  }

  disconnect(): void {
    this.disconnects++;
  }
}

interface RuntimeHarness {
  runtime: PlateViewportRuntime;
  container: FakeContainer;
  renderer: FakeRenderer;
  controls: FakeControls;
  observer: FakeResizeObserver;
  runFrame(): void;
  cancelled: number[];
}

function createRuntime(): RuntimeHarness {
  const container = new FakeContainer();
  const renderer = new FakeRenderer();
  const controls = new FakeControls();
  const observer = new FakeResizeObserver();
  const frames = new Map<number, FrameRequestCallback>();
  const cancelled: number[] = [];
  let frameId = 0;
  const deps: ViewportRuntimeDeps = {
    createRenderer: () => renderer,
    createControls: () => controls,
    createResizeObserver: () => observer,
    requestFrame: (callback) => {
      frameId++;
      frames.set(frameId, callback);
      return frameId;
    },
    cancelFrame: (id) => {
      cancelled.push(id);
      frames.delete(id);
    },
    devicePixelRatio: () => 3,
    backgroundColor: () => new THREE.Color('#010203'),
  };
  const runtime = new PlateViewportRuntime(
    container as unknown as HTMLDivElement,
    deps,
  );
  return {
    runtime,
    container,
    renderer,
    controls,
    observer,
    cancelled,
    runFrame: () => {
      const entry = [...frames.entries()][0];
      if (!entry) throw new Error('no scheduled frame');
      frames.delete(entry[0]);
      entry[1](0);
    },
  };
}

function channel(id: number): ChannelResult {
  return {
    id,
    cellCount: 2,
    length: 1,
    volume: 1,
    avgHydraulicDiameter: 1,
    mdot: 1,
    dP: 0,
    exitQuality: 0.9,
    exitSuperheat: 0,
    dryout: false,
    dryoutS: null,
    dryoutMarginK: 1,
    hMean: 1500,
    charge: 0,
    s: new Float64Array([0, 1]),
    h: new Float64Array([1000, 2000]),
    x: new Float64Array([0.1, 0.9]),
    P: new Float64Array([1, 1]),
    Tf: new Float64Array([280, 285]),
    qpp: new Float64Array([1, 1]),
  };
}

function channels(): PlateChannelsResult {
  return {
    channels: [channel(0)],
    nBins: 2,
    totalDP: 0,
    mixedExitEnthalpy: 0,
    mixedExitSuperheat: 0,
    duty: 100,
    outerIterations: 1,
    converged: true,
    channelId: new Int32Array([0, 0]),
    sBin: new Int16Array([0, 1]),
  };
}

function result(): PlateSimResult {
  return {
    ok: true,
    grid: { nx: 1, ny: 1, nz: 2, dx: 0.01, origin: [0, 0, 0] },
    solid: new Uint8Array([1, 1]),
    T: new Float32Array([280, 300]),
    Tmax: 300,
    TmaxLocation: [0.005, 0.005, 0.015],
    TbaseAvg: 290,
    Rjc: 0.1,
    totalPower: 100,
    wettedArea: 0.01,
    energyBalance: { Qin: 100, Qout: 100, relError: 0 },
    iterations: 1,
    residual: 0,
    warnings: [],
    channels: channels(),
  };
}

function plans(): {
  temperature: ViewportSceneSnapshot;
  quality: ViewportSceneSnapshot;
  qualityColors: OverlayColorPlan;
} {
  const solved = result();
  const voxels = buildVoxelPlan(solved)!;
  const temperature = buildOverlayColorPlan('temperature', solved, voxels.surfaceIndices)!;
  const qualityColors = buildOverlayColorPlan('quality', solved, voxels.surfaceIndices)!;
  const cad = buildCadPlan(
    { positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]) },
    null,
    [],
  );
  const slice = buildSlicePlan(voxels, 50);
  const loadStack = buildLoadStackPlan(
    [
      [0, 0, 0],
      [0.01, 0.01, 0.02],
    ],
    [{ x: 0.002, y: 0.002, w: 0.004, d: 0.004, power: 100 }],
    { x: 0.001, y: 0.001, w: 0.008, d: 0.008, thicknessMm: 2 },
  );
  const ports = buildPortGizmoPlan(
    [
      [0, 0, 0],
      [0.01, 0.01, 0.02],
    ],
    'internalChannels',
    { shape: 'box', min: [0, 0, 0], max: [0.001, 0.01, 0.02] },
    { shape: 'sphere', center: [0.01, 0.005, 0.01], radius: 0.001 },
  );
  return {
    temperature: { cad, showCad: true, loadStack, voxels, overlay: temperature, slice, ports },
    quality: { cad, showCad: false, loadStack, voxels, overlay: qualityColors, slice, ports },
    qualityColors,
  };
}

interface RuntimeInternals {
  cadMeshes: THREE.Mesh[];
  loadStackMeshes: THREE.Mesh[];
  voxelMesh: THREE.InstancedMesh | null;
  marker: THREE.Mesh | null;
  portGizmos: THREE.Mesh[];
}

function internals(runtime: PlateViewportRuntime): RuntimeInternals {
  return runtime as unknown as RuntimeInternals;
}

function instanceRgb(mesh: THREE.InstancedMesh, index: number): number[] {
  const color = new THREE.Color();
  mesh.getColorAt(index, color);
  return [color.r, color.g, color.b];
}

describe('PlateViewportRuntime', () => {
  it('rolls back renderer/canvas ownership when controls construction fails', () => {
    const container = new FakeContainer();
    const renderer = new FakeRenderer();
    const deps: ViewportRuntimeDeps = {
      createRenderer: () => renderer,
      createControls: () => {
        throw new Error('controls failed');
      },
      createResizeObserver: () => new FakeResizeObserver(),
      requestFrame: () => 1,
      cancelFrame: () => {},
      devicePixelRatio: () => 1,
      backgroundColor: () => new THREE.Color('#010203'),
    };

    expect(
      () => new PlateViewportRuntime(container as unknown as HTMLDivElement, deps),
    ).toThrow('controls failed');
    expect(renderer.disposals).toBe(1);
    expect(container.child).toBeNull();
    expect(renderer.canvas.listenerCount()).toBe(0);
  });

  it('rolls back controls and grid resources when observer construction fails', () => {
    const container = new FakeContainer();
    const renderer = new FakeRenderer();
    const controls = new FakeControls();
    const geometryDispose = vi.spyOn(THREE.BufferGeometry.prototype, 'dispose');
    const materialDispose = vi.spyOn(THREE.Material.prototype, 'dispose');
    const deps: ViewportRuntimeDeps = {
      createRenderer: () => renderer,
      createControls: () => controls,
      createResizeObserver: () => {
        throw new Error('observer failed');
      },
      requestFrame: () => 1,
      cancelFrame: () => {},
      devicePixelRatio: () => 1,
      backgroundColor: () => new THREE.Color('#010203'),
    };

    expect(
      () => new PlateViewportRuntime(container as unknown as HTMLDivElement, deps),
    ).toThrow('observer failed');
    expect(controls.disposals).toBe(1);
    expect(geometryDispose).toHaveBeenCalled();
    expect(materialDispose).toHaveBeenCalled();
    expect(renderer.disposals).toBe(1);
    expect(container.child).toBeNull();
    geometryDispose.mockRestore();
    materialDispose.mockRestore();
  });

  it('owns creation, delta replacement, visibility, slicing, and disposal', () => {
    const harness = createRuntime();
    const scene = plans();
    harness.runtime.apply(scene.temperature);
    const first = internals(harness.runtime);
    expect(first.cadMeshes).toHaveLength(1);
    expect(first.cadMeshes[0].visible).toBe(true);
    expect(first.loadStackMeshes).toHaveLength(2);
    expect(first.voxelMesh?.count).toBe(1);
    expect(first.marker).not.toBeNull();
    expect(first.portGizmos).toHaveLength(2);
    expect(harness.renderer.pixelRatio).toBe(2);
    expect(harness.renderer.size).toEqual([640, 320]);

    const oldCad = first.cadMeshes[0];
    const geometryDisposed = vi.fn();
    const materialDisposed = vi.fn();
    oldCad.geometry.addEventListener('dispose', geometryDisposed);
    (oldCad.material as THREE.Material).addEventListener('dispose', materialDisposed);
    const replacement = {
      ...scene.temperature,
      cad: buildCadPlan(
        { positions: new Float32Array([0, 0, 0, 0.02, 0, 0, 0, 0.02, 0]) },
        null,
        [],
      ),
      showCad: false,
    };
    harness.runtime.apply(replacement);
    expect(geometryDisposed).toHaveBeenCalledOnce();
    expect(materialDisposed).toHaveBeenCalledOnce();
    expect(internals(harness.runtime).cadMeshes[0].visible).toBe(false);
    expect(internals(harness.runtime).loadStackMeshes.every((mesh) => mesh.visible)).toBe(true);

    harness.runtime.dispose();
    harness.runtime.dispose();
    expect(harness.controls.disposals).toBe(1);
    expect(harness.observer.disconnects).toBe(1);
    expect(harness.renderer.disposals).toBe(1);
    expect(harness.container.child).toBeNull();
    expect(harness.renderer.canvas.listenerCount()).toBe(0);
    expect(harness.cancelled).toHaveLength(1);
  });

  it('pauses rendering while context is lost and atomically restores the latest snapshot', () => {
    const harness = createRuntime();
    const scene = plans();
    harness.runtime.apply(scene.quality);
    const before = internals(harness.runtime).voxelMesh!;
    const pose = { position: [4, 5, 6], target: [1, 2, 3] } as const;
    harness.runtime.restoreCamera({ position: [...pose.position], target: [...pose.target] });

    harness.runFrame();
    expect(harness.renderer.renders).toBe(1);
    expect(harness.renderer.canvas.emit('webglcontextlost').prevented).toBe(true);
    harness.runFrame();
    expect(harness.renderer.renders).toBe(1);

    harness.renderer.canvas.emit('webglcontextrestored');
    const restored = internals(harness.runtime).voxelMesh!;
    expect(restored).not.toBe(before);
    expect(restored.count).toBe(1); // the active 50% slice was replayed
    expect(harness.runtime.captureCamera()).toEqual(pose);
    expect(internals(harness.runtime).cadMeshes[0].visible).toBe(false);
    expect(internals(harness.runtime).loadStackMeshes).toHaveLength(2);
    expect(internals(harness.runtime).loadStackMeshes.every((mesh) => mesh.visible)).toBe(true);
    expect(internals(harness.runtime).portGizmos).toHaveLength(2);
    const wanted = Array.from(scene.qualityColors.colors.slice(3, 6));
    const actual = instanceRgb(restored, 1); // hidden layer still carries the active overlay
    actual.forEach((value, index) => expect(value).toBeCloseTo(wanted[index], 6));

    harness.runFrame();
    expect(harness.renderer.renders).toBe(2);
    harness.runtime.dispose();
  });

  it('recolors every instance while sliced so later reveal cannot expose stale colors', () => {
    const harness = createRuntime();
    const scene = plans();
    harness.runtime.apply(scene.temperature);
    const mesh = internals(harness.runtime).voxelMesh!;
    expect(mesh.count).toBe(1);

    harness.runtime.apply(scene.quality);
    const hiddenLayer = instanceRgb(mesh, 1);
    const wanted = Array.from(scene.qualityColors.colors.slice(3, 6));
    hiddenLayer.forEach((value, index) => expect(value).toBeCloseTo(wanted[index], 6));
    harness.runtime.dispose();
  });

  it('keeps IHS/source boxes visible with a solved voxel field across CAD-only toggle changes', () => {
    const harness = createRuntime();
    const scene = plans();
    harness.runtime.apply(scene.temperature);
    const boxes = [...internals(harness.runtime).loadStackMeshes];
    expect(boxes.map((mesh) => mesh.userData.loadStackRole)).toEqual(['ihs', 'source']);
    expect(boxes.map((mesh) => mesh.renderOrder)).toEqual([-2, -1]);
    expect(boxes[1].position.z).toBeCloseTo(-0.0025, 12);

    harness.runtime.apply({ ...scene.temperature, showCad: false });
    const solvedWithoutCad = internals(harness.runtime);
    expect(solvedWithoutCad.cadMeshes[0].visible).toBe(false);
    expect(solvedWithoutCad.voxelMesh).not.toBeNull();
    expect(solvedWithoutCad.voxelMesh?.visible).toBe(true);
    expect(solvedWithoutCad.loadStackMeshes).toEqual(boxes);
    expect(solvedWithoutCad.loadStackMeshes[0].userData.loadStackRole).toBe('ihs');
    expect(boxes.every((mesh) => mesh.visible)).toBe(true);

    harness.runtime.apply({ ...scene.temperature, showCad: true });
    expect(internals(harness.runtime).loadStackMeshes).toEqual(boxes);
    expect(boxes.every((mesh) => mesh.visible)).toBe(true);

    const geometryDisposed = vi.fn();
    const materialDisposed = vi.fn();
    boxes[0].geometry.addEventListener('dispose', geometryDisposed);
    (boxes[0].material as THREE.Material).addEventListener('dispose', materialDisposed);
    harness.runtime.apply({ ...scene.temperature, loadStack: [] });
    expect(geometryDisposed).toHaveBeenCalledOnce();
    expect(materialDisposed).toHaveBeenCalledOnce();
    expect(internals(harness.runtime).loadStackMeshes).toEqual([]);
    harness.runtime.dispose();
  });

  it('invalidates the cached bounding sphere when a slice widens so hover picks survive', () => {
    const harness = createRuntime();
    const scene = plans();
    const voxels = scene.temperature.voxels!;
    const narrow = buildSlicePlan(voxels, 50)!;
    const full = buildSlicePlan(voxels, 100)!;
    expect(full.instanceCount).toBeGreaterThan(narrow.instanceCount);

    harness.runtime.apply({ ...scene.temperature, slice: narrow });
    const mesh = internals(harness.runtime).voxelMesh!;

    // three.js computes InstancedMesh.boundingSphere lazily over instances [0, count) on the
    // first raycast and then caches it — and because the runtime sets frustumCulled = false,
    // the render path never computes it, so a single hover while sliced is what bakes it.
    mesh.computeBoundingSphere();
    const narrowRadius = mesh.boundingSphere!.radius;

    // Widening the slice must not leave that undersized sphere in place: raycast() early-returns
    // on a sphere miss, so rays aimed at the re-revealed layers would be rejected before any
    // instance is tested and the hover readout would silently go dead.
    harness.runtime.apply({ ...scene.temperature, slice: full });
    expect(mesh.boundingSphere).toBeNull();

    mesh.computeBoundingSphere();
    expect(mesh.boundingSphere!.radius).toBeGreaterThan(narrowRadius);
    harness.runtime.dispose();
  });

  it('reverts to base temperature colors when an overlay is cleared without a voxel change', () => {
    const harness = createRuntime();
    const scene = plans();
    harness.runtime.apply(scene.temperature);
    const mesh = internals(harness.runtime).voxelMesh!;

    // Paint a quality overlay (same voxels), then clear it back to null. Voxels
    // are unchanged, so the mesh is not rebuilt; the runtime must repaint the
    // base temperature colors rather than strand the previous overlay's colors.
    harness.runtime.apply(scene.quality);
    harness.runtime.apply({ ...scene.quality, overlay: null });

    const wanted = Array.from(scene.temperature.voxels!.temperatureColors.slice(3, 6));
    instanceRgb(mesh, 1).forEach((value, index) =>
      expect(value).toBeCloseTo(wanted[index], 6),
    );
    harness.runtime.dispose();
  });
});
