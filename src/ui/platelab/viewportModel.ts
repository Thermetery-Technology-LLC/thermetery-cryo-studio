/**
 * Pure Plate Lab viewport policy.
 *
 * This module deliberately has no React, DOM, or three.js dependency. It turns
 * store/engine values into immutable scene plans that an imperative renderer can
 * apply without re-owning selection, validation, or numeric policy.
 */
import type {
  HeatSourceRect,
  IhsBlockSpec,
  PlateChannelsResult,
  PlateSimResult,
  PortRegion,
  TriangleMesh,
  WettedMode,
} from '../../engine/types';
import type { PlateOverlayMode } from '../../store/uiPrefsStore';
import {
  channelColor,
  channelProfileValue,
  extractSurfaceVoxels,
  finiteTempRange,
  qualityColor,
  tempColor,
} from './geometry';

export type ViewportOverlayMode = PlateOverlayMode;
export type Vec3 = [number, number, number];
export type Bounds3 = [Vec3, Vec3];

export interface CadSurfacePlan {
  /** Triangle-soup positions; retained by reference, never copied or mutated. */
  positions: Float32Array;
  /** Hidden imported bodies use the viewport's translucent ghost material. */
  ghost: boolean;
  /** Imported body index, or null for the legacy/sample merged mesh. */
  bodyIndex: number | null;
}

export interface CadPlan {
  source: 'none' | 'merged' | 'bodies';
  surfaces: CadSurfacePlan[];
  /** Underlying geometry identity used to construct the persistent view identity. */
  preferenceIdentity: TriangleMesh | TriangleMesh[] | null;
}

/**
 * Split imported bodies take precedence when the array is non-empty. Empty
 * bodies are skipped, and a non-empty bodies array never falls back to the
 * merged mesh even when every body is empty (the current viewport contract).
 */
export function buildCadPlan(
  mesh: TriangleMesh | null,
  bodies: TriangleMesh[] | null,
  hiddenBodies: readonly number[],
): CadPlan {
  const preferenceIdentity = bodies ?? mesh;
  if (bodies && bodies.length > 0) {
    const hidden = new Set(hiddenBodies);
    const surfaces: CadSurfacePlan[] = [];
    bodies.forEach((body, bodyIndex) => {
      if (body.positions.length === 0) return;
      surfaces.push({ positions: body.positions, ghost: hidden.has(bodyIndex), bodyIndex });
    });
    return { source: 'bodies', surfaces, preferenceIdentity };
  }
  if (mesh && mesh.positions.length > 0) {
    return {
      source: 'merged',
      surfaces: [{ positions: mesh.positions, ghost: false, bodyIndex: null }],
      preferenceIdentity,
    };
  }
  return { source: 'none', surfaces: [], preferenceIdentity };
}

/** Heat sources have no modeled thickness, so the viewport gives them a stable 1 mm visual layer. */
export const SOURCE_LAYER_THICKNESS_M = 1e-3;

export interface LoadStackBoxPlan {
  role: 'ihs' | 'source';
  /** Null for the shared IHS slab; otherwise the source's load-map index. */
  sourceIndex: number | null;
  worldCenter: Vec3;
  size: Vec3;
  colorHex: number;
  opacity: number;
}

function validFootprint(rect: Pick<HeatSourceRect, 'x' | 'y' | 'w' | 'd'>): boolean {
  return (
    Number.isFinite(rect.x) &&
    Number.isFinite(rect.y) &&
    Number.isFinite(rect.w) &&
    Number.isFinite(rect.d) &&
    rect.w > 0 &&
    rect.d > 0
  );
}

function sourceIsOnIhs(source: HeatSourceRect, ihs: IhsBlockSpec): boolean {
  const eps = 1e-12;
  return (
    source.x >= ihs.x - eps &&
    source.y >= ihs.y - eps &&
    source.x + source.w <= ihs.x + ihs.w + eps &&
    source.y + source.d <= ihs.y + ihs.d + eps
  );
}

/**
 * Build the visual package stack below the original mesh minimum-z face. The IHS touches the
 * plate; fully covered sources sit below the IHS, while off-slab sources still touch the plate.
 * These boxes are viewport annotations, not CAD, and are therefore never governed by showCad.
 */
export function buildLoadStackPlan(
  bounds: Bounds3 | null,
  sources: readonly HeatSourceRect[],
  ihsBlock: IhsBlockSpec | undefined,
): LoadStackBoxPlan[] {
  if (
    !bounds ||
    !bounds[0].every(Number.isFinite) ||
    !bounds[1].every(Number.isFinite) ||
    bounds[1].some((value, axis) => value < bounds[0][axis])
  ) {
    return [];
  }

  const plans: LoadStackBoxPlan[] = [];
  let ihsThickness = ihsBlock?.thicknessMm !== undefined
    ? ihsBlock.thicknessMm * 1e-3
    : 0;
  let activeIhs: IhsBlockSpec | undefined;
  const ihsCandidateIsValid =
    ihsBlock !== undefined &&
    validFootprint(ihsBlock) &&
    Number.isFinite(ihsThickness) &&
    ihsThickness > 0;

  if (ihsCandidateIsValid) {
    const worldCenter: Vec3 = [
      bounds[0][0] + ihsBlock.x + ihsBlock.w / 2,
      bounds[0][1] + ihsBlock.y + ihsBlock.d / 2,
      bounds[0][2] - ihsThickness / 2,
    ];
    if (worldCenter.every(Number.isFinite)) {
      activeIhs = ihsBlock;
      plans.push({
        role: 'ihs',
        sourceIndex: null,
        worldCenter,
        size: [ihsBlock.w, ihsBlock.d, ihsThickness],
        colorHex: 0x53d7f0,
        opacity: 0.28,
      });
    } else {
      ihsThickness = 0;
    }
  }

  sources.forEach((source, sourceIndex) => {
    if (!validFootprint(source)) return;
    const stackDepth = activeIhs && sourceIsOnIhs(source, activeIhs) ? ihsThickness : 0;
    const worldCenter: Vec3 = [
      bounds[0][0] + source.x + source.w / 2,
      bounds[0][1] + source.y + source.d / 2,
      bounds[0][2] - stackDepth - SOURCE_LAYER_THICKNESS_M / 2,
    ];
    if (!worldCenter.every(Number.isFinite)) return;
    plans.push({
      role: 'source',
      sourceIndex,
      worldCenter,
      size: [source.w, source.d, SOURCE_LAYER_THICKNESS_M],
      colorHex: 0xff8a2a,
      opacity: 0.72,
    });
  });

  return plans;
}

export interface CameraFrame {
  target: Vec3;
  position: Vec3;
  near: number;
  far: number;
  minDistance: number;
  maxDistance: number;
  /** Largest bounds extent, floored to 1 mm exactly as the current viewport. */
  size: number;
}

/** Default z-up camera framing and OrbitControls dolly bounds for a mesh bbox. */
export function cameraFrameForBounds(min: Vec3, max: Vec3): CameraFrame {
  const cx = (min[0] + max[0]) / 2;
  const cy = (min[1] + max[1]) / 2;
  const cz = (min[2] + max[2]) / 2;
  const size = Math.max(max[0] - min[0], max[1] - min[1], max[2] - min[2], 1e-3);
  return {
    target: [cx, cy, cz],
    position: [cx + size * 1.1, cy - size * 1.5, cz + size * 1.2],
    near: size / 100,
    far: size * 100,
    minDistance: size * 0.4,
    maxDistance: size * 12,
    size,
  };
}

export interface VoxelMarkerPlan {
  center: Vec3;
  radius: number;
}

export interface VoxelPlan {
  /** Surface voxel indices, ordered by z layer then y then x. */
  surfaceIndices: number[];
  /** cumByLayer[k] = instances in layers strictly below k. */
  cumByLayer: number[];
  /** Flat xyz triples in surfaceIndices order, in world meters. */
  worldCenters: Float64Array;
  /** Flat linear-RGB triples in surfaceIndices order. */
  temperatureColors: Float32Array;
  tempRange: [number, number];
  marker: VoxelMarkerPlan | null;
  grid: PlateSimResult['grid'];
}

function writeColor(target: Float32Array, instance: number, rgb: readonly number[]): void {
  const offset = instance * 3;
  target[offset] = rgb[0];
  target[offset + 1] = rgb[1];
  target[offset + 2] = rgb[2];
}

/**
 * Validate a solved field and build the immutable instance geometry that the
 * Three adapter consumes. Returns null for every state in which Viewport3D
 * currently draws no solved field.
 */
export function buildVoxelPlan(result: PlateSimResult | null | undefined): VoxelPlan | null {
  if (!result || !result.ok) return null;
  const { nx, ny, nz, dx, origin } = result.grid;
  const voxelCount = nx * ny * nz;
  if (voxelCount === 0 || result.solid.length !== voxelCount) return null;
  if (result.T.length !== result.solid.length) return null;

  const range = finiteTempRange(result.solid, result.T);
  if (!range) return null;
  const [tmin, tmax] = range;
  const span = tmax - tmin > 0 ? tmax - tmin : 1;
  const { indices, cumByLayer } = extractSurfaceVoxels(nx, ny, nz, result.solid);
  if (indices.length === 0) return null;

  const worldCenters = new Float64Array(indices.length * 3);
  const temperatureColors = new Float32Array(indices.length * 3);
  const nxny = nx * ny;
  for (let n = 0; n < indices.length; n++) {
    const idx = indices[n];
    const i = idx % nx;
    const j = Math.floor(idx / nx) % ny;
    const k = Math.floor(idx / nxny);
    const offset = n * 3;
    worldCenters[offset] = origin[0] + (i + 0.5) * dx;
    worldCenters[offset + 1] = origin[1] + (j + 0.5) * dx;
    worldCenters[offset + 2] = origin[2] + (k + 0.5) * dx;
    const t = result.T[idx];
    writeColor(
      temperatureColors,
      n,
      tempColor(Number.isFinite(t) ? (t - tmin) / span : NaN),
    );
  }

  const location = result.TmaxLocation;
  const marker = location.every((value) => Number.isFinite(value))
    ? { center: [location[0], location[1], location[2]] as Vec3, radius: dx * 1.1 }
    : null;
  return {
    surfaceIndices: indices,
    cumByLayer,
    worldCenters,
    temperatureColors,
    tempRange: range,
    marker,
    grid: result.grid,
  };
}

/** Channel-derived modes fall back to temperature when no channel result exists. */
export function effectiveOverlayMode(
  requested: ViewportOverlayMode,
  channels: PlateChannelsResult | undefined,
): ViewportOverlayMode {
  return channels !== undefined ? requested : 'temperature';
}

export interface OverlayColorPlan {
  mode: ViewportOverlayMode;
  /** Flat linear-RGB triples in the supplied surface-index order. */
  colors: Float32Array;
}

/**
 * Compute the complete instance-color buffer for an active overlay. Traversal,
 * bounds checks, h extrema, and normalisation match Viewport3D's recolor effect.
 */
export function buildOverlayColorPlan(
  requestedMode: ViewportOverlayMode,
  result: PlateSimResult | null | undefined,
  surfaceIndices: readonly number[],
): OverlayColorPlan | null {
  if (!result?.ok) return null;
  const channels = result.channels;
  const mode = effectiveOverlayMode(requestedMode, channels);
  const colors = new Float32Array(surfaceIndices.length * 3);

  if (mode === 'temperature') {
    const range = finiteTempRange(result.solid, result.T);
    if (!range) return null;
    const [tmin, tmax] = range;
    const span = tmax - tmin > 0 ? tmax - tmin : 1;
    for (let n = 0; n < surfaceIndices.length; n++) {
      const t = result.T[surfaceIndices[n]];
      writeColor(colors, n, tempColor(Number.isFinite(t) ? (t - tmin) / span : NaN));
    }
    return { mode, colors };
  }

  // `mode` can only remain channel-derived when channels is present.
  if (!channels) return null;
  const { channelId, sBin } = channels;
  let hLo = Infinity;
  let hHi = -Infinity;
  if (mode === 'h') {
    for (const channel of channels.channels)
      for (const h of channel.h) {
        if (!Number.isFinite(h)) continue;
        if (h < hLo) hLo = h;
        if (h > hHi) hHi = h;
      }
  }
  const hSpan = hHi - hLo > 0 ? hHi - hLo : 1;
  for (let n = 0; n < surfaceIndices.length; n++) {
    const idx = surfaceIndices[n];
    const channel = idx < channelId.length ? channelId[idx] : -1;
    let rgb: [number, number, number];
    if (mode === 'channels') {
      rgb = channelColor(channel);
    } else {
      const bin = idx < sBin.length ? sBin[idx] : -1;
      const field = mode === 'quality' ? 'x' : 'h';
      const value = channelProfileValue(channels.channels, channel, bin, field);
      rgb =
        mode === 'quality'
          ? qualityColor(value)
          : tempColor(Number.isFinite(value) ? (value - hLo) / hSpan : NaN);
    }
    writeColor(colors, n, rgb);
  }
  return { mode, colors };
}

export interface SlicePlan {
  layers: number;
  instanceCount: number;
  /** World-z upper cutoff displayed by the HUD, m. */
  worldZ: number;
}

/** Map the 1-100 UI preference to the current field's layer/count cutoff. */
export function buildSlicePlan(voxels: VoxelPlan | null, slicePct: number): SlicePlan | null {
  if (!voxels) return null;
  const nz = voxels.cumByLayer.length - 1;
  if (nz <= 0) return null;
  const layers = Math.min(nz, Math.max(1, Math.round((slicePct / 100) * nz)));
  const instanceCount = voxels.cumByLayer[layers];
  if (instanceCount === undefined) return null;
  return {
    layers,
    instanceCount,
    worldZ: voxels.grid.origin[2] + layers * voxels.grid.dx,
  };
}

export type PortRole = 'inlet' | 'outlet';

interface PortGizmoBase {
  role: PortRole;
  colorHex: number;
  worldCenter: Vec3;
}

export interface BoxPortGizmoPlan extends PortGizmoBase {
  shape: 'box';
  size: Vec3;
}

export interface SpherePortGizmoPlan extends PortGizmoBase {
  shape: 'sphere';
  radius: number;
}

export type PortGizmoPlan = BoxPortGizmoPlan | SpherePortGizmoPlan;

function portGizmo(
  bounds: Bounds3,
  region: PortRegion,
  role: PortRole,
  colorHex: number,
): PortGizmoPlan {
  if (region.shape === 'box') {
    return {
      shape: 'box',
      role,
      colorHex,
      size: [
        Math.max(1e-4, region.max[0] - region.min[0]),
        Math.max(1e-4, region.max[1] - region.min[1]),
        Math.max(1e-4, region.max[2] - region.min[2]),
      ],
      worldCenter: [
        bounds[0][0] + (region.min[0] + region.max[0]) / 2,
        bounds[0][1] + (region.min[1] + region.max[1]) / 2,
        bounds[0][2] + (region.min[2] + region.max[2]) / 2,
      ],
    };
  }
  return {
    shape: 'sphere',
    role,
    colorHex,
    radius: region.radius,
    worldCenter: [
      bounds[0][0] + region.center[0],
      bounds[0][1] + region.center[1],
      bounds[0][2] + region.center[2],
    ],
  };
}

/** Plate-local inlet/outlet regions converted to world-space render descriptors. */
export function buildPortGizmoPlan(
  bounds: Bounds3 | null,
  wettedMode: WettedMode,
  inlet: PortRegion | null,
  outlet: PortRegion | null,
): PortGizmoPlan[] {
  if (!bounds || wettedMode === 'floodedPool') return [];
  const gizmos: PortGizmoPlan[] = [];
  if (inlet) gizmos.push(portGizmo(bounds, inlet, 'inlet', 0x35d07f));
  if (outlet) gizmos.push(portGizmo(bounds, outlet, 'outlet', 0xff8a2a));
  return gizmos;
}

export interface ViewportPresentation {
  hasGeometry: boolean;
  hasField: boolean;
  hasChannels: boolean;
  effectiveMode: ViewportOverlayMode;
  tempRange: [number, number] | null;
}

/** Pure flags that decide which HUD controls and legend the React adapter renders. */
export function deriveViewportPresentation(input: {
  mesh: TriangleMesh | null;
  bodies: TriangleMesh[] | null;
  result: PlateSimResult | null;
  requestedMode: ViewportOverlayMode;
  voxelPlan: VoxelPlan | null;
}): ViewportPresentation {
  const channels = input.result?.ok ? input.result.channels : undefined;
  return {
    // Preserve the existing HUD policy: a non-null merged mesh counts even if empty.
    hasGeometry: input.mesh !== null || (input.bodies !== null && input.bodies.length > 0),
    hasField: input.voxelPlan !== null,
    hasChannels: channels !== undefined,
    effectiveMode: effectiveOverlayMode(input.requestedMode, channels),
    tempRange: input.voxelPlan?.tempRange ?? null,
  };
}
