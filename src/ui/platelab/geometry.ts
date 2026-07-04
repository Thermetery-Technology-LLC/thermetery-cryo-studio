/**
 * Pure geometry/color helpers for the plate lab UI. No React, no three.js —
 * everything here is unit-testable in node. SI units (meters, W, K) unless noted.
 */
import type { HeatSourceRect, VoxelGridInfo } from '../../engine/types';

/** Editor snap step: 0.5 mm in meters. */
export const SNAP_M = 0.0005;

/** Snap a length/coordinate (m) to the editor grid. */
export function snapM(v: number, step: number = SNAP_M): number {
  return Math.round(v / step) * step;
}

export function clamp(v: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, v));
}

/** Heat flux of a source in W/cm² (power over footprint area). */
export function fluxWcm2(s: HeatSourceRect): number {
  const areaM2 = s.w * s.d;
  if (!(areaM2 > 0)) return NaN;
  return s.power / (areaM2 * 1e4);
}

export function totalPower(sources: HeatSourceRect[]): number {
  return sources.reduce((acc, s) => acc + s.power, 0);
}

/**
 * Offset preset-built sources so the preset footprint is centered on the plate
 * footprint. `fits` is false when the preset is larger than the plate in either axis.
 */
export function centerPresetSources(
  sources: HeatSourceRect[],
  presetW: number,
  presetD: number,
  plateW: number,
  plateD: number,
): { sources: HeatSourceRect[]; fits: boolean } {
  const ox = (plateW - presetW) / 2;
  const oy = (plateD - presetD) / 2;
  const eps = 1e-9;
  return {
    sources: sources.map((s) => ({ ...s, x: s.x + ox, y: s.y + oy })),
    fits: presetW <= plateW + eps && presetD <= plateD + eps,
  };
}

/**
 * Indices of SURFACE solid voxels: solid cells with at least one void or
 * out-of-domain 6-neighbor. Returned indices are linear (i + nx*(j + ny*k)) and
 * sorted ascending by k (z layer). cumByLayer[k] = number of surface voxels in
 * layers < k (length nz+1), so a z-cutoff of L layers draws cumByLayer[L] instances.
 */
export function extractSurfaceVoxels(
  nx: number,
  ny: number,
  nz: number,
  solid: Uint8Array,
): { indices: number[]; cumByLayer: number[] } {
  const indices: number[] = [];
  const cumByLayer: number[] = [0];
  if (nx <= 0 || ny <= 0 || nz <= 0 || solid.length !== nx * ny * nz) {
    for (let k = 0; k < Math.max(0, nz); k++) cumByLayer.push(0);
    return { indices, cumByLayer };
  }
  const at = (i: number, j: number, k: number): number => solid[i + nx * (j + ny * k)];
  for (let k = 0; k < nz; k++) {
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        const idx = i + nx * (j + ny * k);
        if (!solid[idx]) continue;
        const surf =
          i === 0 ||
          i === nx - 1 ||
          j === 0 ||
          j === ny - 1 ||
          k === 0 ||
          k === nz - 1 ||
          !at(i - 1, j, k) ||
          !at(i + 1, j, k) ||
          !at(i, j - 1, k) ||
          !at(i, j + 1, k) ||
          !at(i, j, k - 1) ||
          !at(i, j, k + 1);
        if (surf) indices.push(idx);
      }
    }
    cumByLayer.push(indices.length);
  }
  return { indices, cumByLayer };
}

/** [Tmin, Tmax] over finite temperatures of solid voxels, or null if none. */
export function finiteTempRange(solid: Uint8Array, T: Float32Array): [number, number] | null {
  let lo = Infinity;
  let hi = -Infinity;
  const n = Math.min(solid.length, T.length);
  for (let i = 0; i < n; i++) {
    if (!solid[i]) continue;
    const t = T[i];
    if (!Number.isFinite(t)) continue;
    if (t < lo) lo = t;
    if (t > hi) hi = t;
  }
  return hi >= lo ? [lo, hi] : null;
}

/**
 * Blue → cyan → yellow → red colormap. t in [0,1] (clamped); non-finite input
 * returns a neutral gray. Returns [r,g,b] each in [0,1].
 */
export function tempColor(t: number): [number, number, number] {
  if (!Number.isFinite(t)) return [0.35, 0.35, 0.4];
  const x = clamp(t, 0, 1);
  if (x < 1 / 3) {
    const f = x * 3;
    return [0, f, 1]; // blue -> cyan
  }
  if (x < 2 / 3) {
    const f = (x - 1 / 3) * 3;
    return [f, 1, 1 - f]; // cyan -> yellow
  }
  const f = (x - 2 / 3) * 3;
  return [1, 1 - f, 0]; // yellow -> red
}

export interface JunctionEstimate {
  label: string;
  /** Mean temperature of the lowest solid voxel in each column under the source, K. NaN if no columns hit. */
  meanT: number;
  /** Number of voxel columns that contributed. */
  columns: number;
}

/**
 * Cheap per-source "junction" estimate: for every voxel column whose center lies
 * inside the source rectangle, take the lowest (smallest k) solid voxel's
 * temperature and average. Source rects are plate-local (relative to mesh bbox min).
 */
export function junctionEstimates(
  grid: VoxelGridInfo,
  solid: Uint8Array,
  T: Float32Array,
  boundsMin: [number, number, number],
  sources: HeatSourceRect[],
): JunctionEstimate[] {
  const { nx, ny, nz, dx, origin } = grid;
  const valid = nx > 0 && ny > 0 && nz > 0 && dx > 0 && solid.length === nx * ny * nz;
  return sources.map((s, si) => {
    const label = s.label && s.label.length > 0 ? s.label : `source ${si + 1}`;
    if (!valid) return { label, meanT: NaN, columns: 0 };
    const x0 = boundsMin[0] + s.x;
    const x1 = x0 + s.w;
    const y0 = boundsMin[1] + s.y;
    const y1 = y0 + s.d;
    const i0 = Math.max(0, Math.floor((x0 - origin[0]) / dx) - 1);
    const i1 = Math.min(nx - 1, Math.ceil((x1 - origin[0]) / dx) + 1);
    const j0 = Math.max(0, Math.floor((y0 - origin[1]) / dx) - 1);
    const j1 = Math.min(ny - 1, Math.ceil((y1 - origin[1]) / dx) + 1);
    let sum = 0;
    let count = 0;
    for (let j = j0; j <= j1; j++) {
      const cy = origin[1] + (j + 0.5) * dx;
      if (cy < y0 || cy > y1) continue;
      for (let i = i0; i <= i1; i++) {
        const cx = origin[0] + (i + 0.5) * dx;
        if (cx < x0 || cx > x1) continue;
        for (let k = 0; k < nz; k++) {
          const idx = i + nx * (j + ny * k);
          if (solid[idx]) {
            const t = T[idx];
            if (Number.isFinite(t)) {
              sum += t;
              count++;
            }
            break; // lowest solid voxel only
          }
        }
      }
    }
    return { label, meanT: count > 0 ? sum / count : NaN, columns: count };
  });
}
