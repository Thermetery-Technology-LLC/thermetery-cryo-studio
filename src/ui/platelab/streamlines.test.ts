/**
 * Heat-flux streamline tests: a uniform gradient must yield straight lines along
 * the gradient axis, a void wall must block/terminate lines, the computation is
 * byte-deterministic, and the fixed seed lattice covers the slice as specified.
 */
import { describe, expect, it } from 'vitest';
import type { SliceData } from './slice';
import { computeStreamlines, STREAM_MIN_SPREAD_K, streamlineSeedSpacing } from './streamlines';

/** Minimal SliceData for the pure module (only cols/rows/values are read). */
function makeSlice(cols: number, rows: number, fn: (c: number, r: number) => number): SliceData {
  const values = new Float32Array(cols * rows);
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) values[r * cols + c] = fn(c, r);
  }
  return {
    axis: 'z',
    index: 0,
    worldPos: 0,
    cols,
    rows,
    colAxis: 'x',
    rowAxis: 'y',
    colOrigin: 0,
    rowOrigin: 0,
    values,
    range: null,
  };
}

const DX = 0.001;
const K = 390; // copper

describe('streamlineSeedSpacing', () => {
  it('is a deterministic function of the smaller dimension (min 2 cells)', () => {
    expect(streamlineSeedSpacing(66, 66)).toBe(8);
    expect(streamlineSeedSpacing(16, 16)).toBe(2);
    expect(streamlineSeedSpacing(3, 3)).toBe(2);
    expect(streamlineSeedSpacing(80, 24)).toBe(3); // round(24/8)
  });
});

describe('uniform gradient → straight lines along the gradient', () => {
  const slice = makeSlice(16, 12, (c) => c); // +T along +x, so q = -k∇T points along -x
  const field = computeStreamlines(slice, DX, K);

  it('produces lines and a single-valued flux magnitude range', () => {
    expect(field.lines.length).toBeGreaterThan(0);
    expect(field.magRange).not.toBeNull();
    // |q| = k · (1/dx) everywhere for a unit-per-cell ramp.
    expect(field.magRange![0]).toBeCloseTo(K / DX, 6);
    expect(field.magRange![1]).toBeCloseTo(K / DX, 6);
  });

  it('every streamline stays on its seed row (horizontal = along the gradient axis)', () => {
    for (const line of field.lines) {
      const y0 = line.points[0][1];
      expect(line.points.every((p) => p[1] === y0)).toBe(true);
      // and the line spans the x axis monotonically (no reversals in a uniform field)
      const xs = line.points.map((p) => p[0]);
      const monotonic = xs.every((x, i) => i === 0 || x < xs[i - 1]);
      expect(monotonic).toBe(true);
    }
  });
});

describe('a void wall blocks/terminates streamlines', () => {
  const WALL = 6;
  const openField = computeStreamlines(makeSlice(12, 6, (c) => c), DX, K);
  const walled = makeSlice(12, 6, (c) => (c === WALL ? Number.NaN : c));
  const walledField = computeStreamlines(walled, DX, K);

  const seedLine = (f: ReturnType<typeof computeStreamlines>) =>
    f.lines.find((l) => l.points.some((p) => p[0] === 9 && p[1] === 3));

  it('flux flowing into the wall terminates before crossing it', () => {
    const open = seedLine(openField);
    const blocked = seedLine(walledField);
    expect(open).toBeDefined();
    expect(blocked).toBeDefined();
    // Without the wall the line reaches the cold edge (small x); with it, it stops at the wall.
    expect(Math.min(...open!.points.map((p) => p[0]))).toBeLessThan(1);
    expect(Math.min(...blocked!.points.map((p) => p[0]))).toBeGreaterThan(WALL);
  });

  it('no streamline vertex ever lands on a void cell', () => {
    for (const line of walledField.lines) {
      for (const [x, y] of line.points) {
        const ci = Math.floor(x + 0.5);
        const ri = Math.floor(y + 0.5);
        expect(walled.values[ri * 12 + ci]).not.toBeNaN();
      }
    }
  });
});

describe('determinism and seed coverage', () => {
  it('two calls are byte-identical', () => {
    const slice = makeSlice(20, 14, (c, r) => c * 2 + r); // diagonal-ish field
    const a = computeStreamlines(slice, DX, K);
    const b = computeStreamlines(slice, DX, K);
    expect(JSON.stringify(a)).toBe(JSON.stringify(b));
  });

  it('the fixed seed lattice covers the slice at the expected spacing', () => {
    const cols = 16;
    const rows = 16;
    const field = computeStreamlines(makeSlice(cols, rows, (c) => c), DX, K);
    expect(field.seedSpacing).toBe(2);
    // seeds at offset..n step spacing → 8 per axis for a 16-cell axis (offset 1, spacing 2)
    const offset = Math.floor(field.seedSpacing / 2);
    const along = Math.floor((cols - 1 - offset) / field.seedSpacing) + 1;
    expect(field.lines.length).toBe(along * along); // every seed has flux ⇒ a line
  });

  it('a flat (no-flux) section yields no lines', () => {
    const field = computeStreamlines(makeSlice(10, 10, () => 300), DX, K);
    expect(field.lines).toHaveLength(0);
    expect(field.magRange).toEqual([0, 0]);
  });
});

describe('absolute noise floor (STREAM_MIN_SPREAD_K) — review math MINOR-1', () => {
  it('the floor is 1 mK', () => {
    expect(STREAM_MIN_SPREAD_K).toBe(1e-3);
  });

  it('a section isothermal at the f32 quantization scale renders NO streamlines', () => {
    // The reviewer's measured failure: 300 K ± 1 f32 ULP (ULP@300 K ≈ 3.05e-5 K) in a
    // deterministic pattern — spread ≈ 61 µK end-to-end. The relative 1e-6·peak floor
    // let ~60 noise-derived lines through; the absolute spread floor suppresses all.
    const noise = makeSlice(64, 64, (c, r) => 300 + (((c * 7 + r * 13) % 3) - 1) * 3.05e-5);
    const spread = (() => {
      let lo = Infinity;
      let hi = -Infinity;
      for (const t of noise.values) {
        if (t < lo) lo = t;
        if (t > hi) hi = t;
      }
      return hi - lo;
    })();
    expect(spread).toBeGreaterThan(0); // the noise is real at f32 storage…
    expect(spread).toBeLessThan(1e-4); // …but micro-Kelvin scale (~61 µK)
    const field = computeStreamlines(noise, DX, K);
    expect(field.lines).toHaveLength(0);
    // The flux is still measured (nonzero quantization gradients) — only drawing is suppressed.
    expect(field.magRange).not.toBeNull();
    expect(field.magRange![1]).toBeGreaterThan(0);
  });

  it('a legitimately small but real gradient (10 mK end-to-end) still renders', () => {
    const slice = makeSlice(16, 12, (c) => 300 + (c * 0.01) / 15);
    const field = computeStreamlines(slice, DX, K);
    expect(field.lines.length).toBeGreaterThan(0);
  });
});
