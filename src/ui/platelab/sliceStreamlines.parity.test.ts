/**
 * Section-slice + streamlines cross-engine byte-parity gate — WEB half
 * (section-slice review math MINOR-3 / ui MINOR-2; the contactMaterials.parity.json
 * pattern applied to the mirrored platelab presentation math).
 *
 * Rebuilds the shared fixture's synthetic grid (f32 T, voids), runs extractSlice
 * and computeStreamlines, and compares EVERY number against the fixture with
 * exact equality — no tolerance anywhere. The native half
 * (cryostudio::slice_streamlines_parity) verifies the SAME fixture against the
 * C++ twins (extractPlateSlice, native computeStreamlines), so a one-sided
 * arithmetic edit to either engine fails that side's gate.
 */
import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import type { VoxelGridInfo } from '../../engine/types';
import { extractSlice, type SliceAxis } from './slice';
import { computeStreamlines } from './streamlines';

const HERE = path.dirname(fileURLToPath(import.meta.url));

interface Fixture {
  grid: VoxelGridInfo;
  voidIndices: number[];
  T: number[];
  slices: Array<{
    axis: SliceAxis;
    index: number;
    expected: {
      axis: SliceAxis;
      index: number;
      worldPos: number;
      cols: number;
      rows: number;
      colAxis: SliceAxis;
      rowAxis: SliceAxis;
      colOrigin: number;
      rowOrigin: number;
      values: Array<number | null>;
      range: [number, number] | null;
    };
  }>;
  streamlines: Array<{
    axis: SliceAxis;
    index: number;
    dx: number;
    k: number;
    expected: {
      seedSpacing: number;
      magRange: [number, number] | null;
      lines: Array<{ seedMag: number; points: Array<[number, number]> }>;
    };
  }>;
}

const fixture = JSON.parse(
  readFileSync(path.join(HERE, 'sliceStreamlines.parity.json'), 'utf8'),
) as Fixture;

const grid = fixture.grid;
const N = grid.nx * grid.ny * grid.nz;
const T = new Float32Array(fixture.T);
const solid = new Uint8Array(N).fill(1);
for (const idx of fixture.voidIndices) solid[idx] = 0;

describe('slice/streamlines cross-engine parity — shared fixture (exact equality)', () => {
  it('the fixture is self-consistent (f32-exact T, in-range voids, non-trivial cases)', () => {
    expect(fixture.T).toHaveLength(N);
    // Every stored T value must round-trip double→f32 bit-exactly, or the two engines
    // would already disagree at load time.
    for (let i = 0; i < N; i++) expect(Math.fround(fixture.T[i])).toBe(fixture.T[i]);
    expect(fixture.voidIndices.length).toBeGreaterThan(0);
    for (const idx of fixture.voidIndices) expect(idx >= 0 && idx < N).toBe(true);
    expect(fixture.slices.length).toBe(3); // one case per axis
    expect(fixture.streamlines.length).toBeGreaterThan(0);
  });

  for (const c of fixture.slices) {
    it(`extractSlice(${c.axis}@${c.index}) reproduces the fixture byte-exactly`, () => {
      const s = extractSlice(grid, solid, T, c.axis, c.index);
      const e = c.expected;
      expect(s.axis).toBe(e.axis);
      expect(s.index).toBe(e.index);
      expect(s.worldPos).toBe(e.worldPos);
      expect(s.cols).toBe(e.cols);
      expect(s.rows).toBe(e.rows);
      expect(s.colAxis).toBe(e.colAxis);
      expect(s.rowAxis).toBe(e.rowAxis);
      expect(s.colOrigin).toBe(e.colOrigin);
      expect(s.rowOrigin).toBe(e.rowOrigin);
      expect(Array.from(s.values, (v) => (Number.isNaN(v) ? null : v))).toEqual(e.values);
      expect(s.range).toEqual(e.range);
    });
  }

  for (const c of fixture.streamlines) {
    it(`computeStreamlines(${c.axis}@${c.index}, k=${c.k}) reproduces the fixture byte-exactly`, () => {
      const s = extractSlice(grid, solid, T, c.axis, c.index);
      const f = computeStreamlines(s, c.dx, c.k);
      const e = c.expected;
      expect(f.seedSpacing).toBe(e.seedSpacing);
      expect(f.magRange).toEqual(e.magRange);
      expect(f.lines).toHaveLength(e.lines.length);
      for (let i = 0; i < f.lines.length; i++) {
        expect(f.lines[i].seedMag).toBe(e.lines[i].seedMag);
        expect(f.lines[i].points).toEqual(e.lines[i].points);
      }
    });
  }
});
