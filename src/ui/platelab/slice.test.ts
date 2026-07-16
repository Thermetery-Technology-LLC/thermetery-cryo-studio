/**
 * Section-slice extraction tests: axis orientation, void→NaN mapping,
 * range computation, and index clamping — against a tiny synthetic grid
 * whose flat index encodes (i, j, k) so orientation bugs are unmissable.
 */
import { describe, expect, it } from 'vitest';
import type { VoxelGridInfo } from '../../engine/types';
import { clampSliceIndex, extractSlice, sliceCount } from './slice';

// 3 × 2 × 2 grid; T(i,j,k) = 100·k + 10·j + i so every cell is unique.
const grid: VoxelGridInfo = {
  nx: 3,
  ny: 2,
  nz: 2,
  dx: 0.001,
  origin: [0.01, 0.02, 0.03],
};
const N = grid.nx * grid.ny * grid.nz;
const T = new Float32Array(N);
const solid = new Uint8Array(N).fill(1);
for (let k = 0; k < grid.nz; k++) {
  for (let j = 0; j < grid.ny; j++) {
    for (let i = 0; i < grid.nx; i++) {
      T[i + grid.nx * (j + grid.ny * k)] = 100 * k + 10 * j + i;
    }
  }
}
// one void voxel: (i=1, j=0, k=1)
solid[1 + grid.nx * (0 + grid.ny * 1)] = 0;

describe('sliceCount / clampSliceIndex', () => {
  it('counts follow the axis dims', () => {
    expect(sliceCount(grid, 'x')).toBe(3);
    expect(sliceCount(grid, 'y')).toBe(2);
    expect(sliceCount(grid, 'z')).toBe(2);
  });
  it('clamps out-of-range and rounds fractional indices', () => {
    expect(clampSliceIndex(grid, 'x', -5)).toBe(0);
    expect(clampSliceIndex(grid, 'x', 99)).toBe(2);
    expect(clampSliceIndex(grid, 'x', 1.4)).toBe(1);
  });
});

describe('extractSlice orientation', () => {
  // Row-major cell index (row · cols + col) — a named helper so the row-0 cases don't read as
  // erasing `0 * cols` literals (oxlint erasing-op; findings arrived with the section-slice merge).
  const at = (cols: number, row: number, col: number): number => row * cols + col;
  it('z-slice is a plan view: cols=x, rows=y', () => {
    const s = extractSlice(grid, solid, T, 'z', 0);
    expect([s.cols, s.rows]).toEqual([3, 2]);
    expect([s.colAxis, s.rowAxis]).toEqual(['x', 'y']);
    // T(i, j, 0) = 10j + i
    expect(s.values[at(3, 0, 2)]).toBe(2); // (i=2, j=0)
    expect(s.values[at(3, 1, 0)]).toBe(10); // (i=0, j=1)
    expect(s.range).toEqual([0, 12]);
  });
  it('y-slice is a front section: cols=x, rows=z, row 0 = z min', () => {
    const s = extractSlice(grid, solid, T, 'y', 1);
    expect([s.cols, s.rows]).toEqual([3, 2]);
    expect([s.colAxis, s.rowAxis]).toEqual(['x', 'z']);
    // T(i, 1, k) = 100k + 10 + i
    expect(s.values[at(3, 0, 0)]).toBe(10); // k=0
    expect(s.values[at(3, 1, 2)]).toBe(112); // k=1
  });
  it('x-slice is a side section: cols=y, rows=z', () => {
    const s = extractSlice(grid, solid, T, 'x', 2);
    expect([s.cols, s.rows]).toEqual([2, 2]);
    expect([s.colAxis, s.rowAxis]).toEqual(['y', 'z']);
    // T(2, j, k) = 100k + 10j + 2
    expect(s.values[at(2, 0, 1)]).toBe(12); // (j=1, k=0)
    expect(s.values[at(2, 1, 0)]).toBe(102); // (j=0, k=1)
  });
});

describe('void handling and world coordinates', () => {
  it('void voxels come back NaN and are excluded from range', () => {
    const s = extractSlice(grid, solid, T, 'y', 0); // contains the void at (1, 0, 1)
    expect(Number.isNaN(s.values[1 * 3 + 1])).toBe(true);
    // range over finite cells only: T(i,0,k) minus the void 101
    expect(s.range).toEqual([0, 102]);
  });
  it('worldPos / col / row origins are voxel centers off the grid origin', () => {
    const s = extractSlice(grid, solid, T, 'y', 1);
    expect(s.worldPos).toBeCloseTo(0.02 + 1.5 * 0.001, 9);
    expect(s.colOrigin).toBeCloseTo(0.01 + 0.5 * 0.001, 9);
    expect(s.rowOrigin).toBeCloseTo(0.03 + 0.5 * 0.001, 9);
  });
  it('all-void slice reports range null', () => {
    const emptySolid = new Uint8Array(N); // all void
    const s = extractSlice(grid, emptySolid, T, 'z', 0);
    expect(s.range).toBeNull();
    expect(Number.isNaN(s.values[0])).toBe(true);
  });
});
