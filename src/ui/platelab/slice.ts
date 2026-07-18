/**
 * Section-slice extraction from a solved plate voxel field (pure, tested).
 *
 * A slice is a 2D plane cut through the PlateSimResult voxel grid along one of
 * the three axes. Values are temperatures in K; void voxels come back as NaN so
 * the renderer can map them to the neutral "no data" color, matching the 3D
 * view's convention (geometry.ts tempColor).
 *
 * Indexing contract (types.ts): idx = i + nx*(j + ny*k), x-fastest.
 * Row/col orientation is chosen so the on-screen picture reads like the
 * physical cut with +z up where z participates:
 *   axis 'z' (plan view):    cols = x (nx), rows = y (ny), row 0 = y min.
 *   axis 'y' (front section): cols = x (nx), rows = z (nz), row 0 = z min.
 *   axis 'x' (side section):  cols = y (ny), rows = z (nz), row 0 = z min.
 */
import type { VoxelGridInfo } from '../../engine/types';

export type SliceAxis = 'x' | 'y' | 'z';

export interface SliceData {
  axis: SliceAxis;
  /** Slice index along `axis`, 0-based. */
  index: number;
  /** World coordinate (m) of the slice plane's voxel-center. */
  worldPos: number;
  cols: number;
  rows: number;
  /** Axis labels for the on-screen columns/rows ('x' | 'y' | 'z'). */
  colAxis: SliceAxis;
  rowAxis: SliceAxis;
  /** World coordinate (m) of col/row 0 voxel-center (for hover readouts). */
  colOrigin: number;
  rowOrigin: number;
  /** Temperatures in K, row-major (r * cols + c). NaN = void voxel. */
  values: Float32Array;
  /** Finite min/max over the slice, K. null when the slice is all void. */
  range: [number, number] | null;
}

/** Number of slices available along an axis. */
export function sliceCount(grid: VoxelGridInfo, axis: SliceAxis): number {
  return axis === 'x' ? grid.nx : axis === 'y' ? grid.ny : grid.nz;
}

/** Clamp an index into the valid slice range for the axis. */
export function clampSliceIndex(grid: VoxelGridInfo, axis: SliceAxis, index: number): number {
  const n = sliceCount(grid, axis);
  return Math.min(Math.max(Math.round(index), 0), Math.max(0, n - 1));
}

export function extractSlice(
  grid: VoxelGridInfo,
  solid: Uint8Array,
  T: Float32Array,
  axis: SliceAxis,
  index: number,
): SliceData {
  const { nx, ny, dx, origin } = grid;
  const idx = clampSliceIndex(grid, axis, index);

  const cols = axis === 'z' ? grid.nx : axis === 'y' ? grid.nx : grid.ny;
  const rows = axis === 'z' ? grid.ny : grid.nz;
  const colAxis: SliceAxis = axis === 'x' ? 'y' : 'x';
  const rowAxis: SliceAxis = axis === 'z' ? 'y' : 'z';

  const axisNo = { x: 0, y: 1, z: 2 } as const;
  const worldPos = origin[axisNo[axis]] + (idx + 0.5) * dx;
  const colOrigin = origin[axisNo[colAxis]] + 0.5 * dx;
  const rowOrigin = origin[axisNo[rowAxis]] + 0.5 * dx;

  const values = new Float32Array(cols * rows);
  let lo = Infinity;
  let hi = -Infinity;
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      let i: number;
      let j: number;
      let k: number;
      if (axis === 'z') {
        i = c; j = r; k = idx;
      } else if (axis === 'y') {
        i = c; j = idx; k = r;
      } else {
        i = idx; j = c; k = r;
      }
      const flat = i + nx * (j + ny * k);
      const t = solid[flat] ? T[flat] : NaN;
      values[r * cols + c] = t;
      if (Number.isFinite(t)) {
        if (t < lo) lo = t;
        if (t > hi) hi = t;
      }
    }
  }
  return {
    axis,
    index: idx,
    worldPos,
    cols,
    rows,
    colAxis,
    rowAxis,
    colOrigin,
    rowOrigin,
    values,
    range: hi >= lo ? [lo, hi] : null,
  };
}
