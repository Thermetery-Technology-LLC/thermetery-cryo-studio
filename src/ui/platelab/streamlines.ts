/**
 * Heat-flux streamlines over a temperature section (pure, tested, deterministic).
 *
 * Given an extracted SliceData (slice.ts) plus the voxel spacing dx (m) and the
 * material conductivity k (W/(m·K)), this builds the in-plane conductive flux
 * field q = -k·∇T (central differences; one-sided at solid boundaries; void
 * cells masked) and integrates streamlines with fixed-step RK2 from a FIXED,
 * deterministic uniform seed lattice. Lines are returned in slice CELL
 * coordinates (col, row) — the same space SliceView paints — together with the
 * flux-magnitude range so the renderer can map line intensity.
 *
 * Role of k (review math MINOR-2 — decision: keep + document honestly): k is
 * GEOMETRICALLY INERT. Streamline direction is q/|q| = -∇T/|∇T| (k > 0 cancels)
 * and every seed/termination threshold is relative to the field's own peak, so
 * the line picture is identical for any k. k linearly scales only the reported
 * magnitudes (seedMag, magRange), which are kept in true W/m² so a future
 * magnitude readout/legend can surface them; the current renderers consume only
 * the normalized intensity (seedMag − lo)/(hi − lo), in which k cancels again.
 * Do not expect changing k to change the picture.
 *
 * Determinism: no Date/Math.random; the seed lattice and step schedule are
 * pure functions of the slice size. The arithmetic here is written to be
 * expression-identical to the native twin (native model streamlines) and is
 * byte-gated cross-engine via sliceStreamlines.parity.json; k and dx are passed
 * in at the call boundary (no solver constants live here).
 */
import type { SliceData } from './slice';

export interface Streamline {
  /** Polyline vertices in slice cell coordinates (col, row); cell centers at integer coords. */
  points: Array<[number, number]>;
  /** |q| at the seed cell, W/m² — for optional line-intensity mapping against magRange. */
  seedMag: number;
}

export interface StreamlineField {
  lines: Streamline[];
  /** [min, max] of |q| over the finite field, W/m². null when the section carries no flux. */
  magRange: [number, number] | null;
  /** Seed lattice spacing actually used (cells) — surfaced for coverage tests. */
  seedSpacing: number;
}

/**
 * A direction cue placed on a streamline (D-V4-3). PRESENTATION ONLY — derived purely from an
 * already-generated polyline's vertices; nothing here feeds the flux field, the parity fixture,
 * or any goldened result. Positions are in the same slice CELL coordinates the polyline uses.
 */
export interface StreamArrow {
  /** Anchor point on the polyline, slice cell coordinates (col, row). */
  pos: [number, number];
  /**
   * Unit tangent along INCREASING arc length, cell space. The generator orders each polyline
   * upstream→downstream, so this points along the heat flux q = -k·∇T (the cue the bug asked for).
   */
  dir: [number, number];
}

/** RK2 step length, in cell units. */
export const STREAM_STEP = 0.5;
/**
 * A streamline seeds/continues only where |q| exceeds this fraction of the field's peak |q|.
 * NOTE this is RELATIVE to the field's own peak, so on its own it only excludes exactly-zero
 * gradients — the absolute noise floor below is what keeps quantization noise off the screen.
 */
export const STREAM_MIN_MAG_FRAC = 1e-6;
/**
 * Absolute noise floor (review math MINOR-1): a section whose finite temperature
 * spread (max − min over finite cells, K) is below this renders NO streamlines.
 *
 * Rationale: T is stored f32, and central differencing amplifies storage
 * quantization; on a near-isothermal section the peak |q| is itself
 * quantization noise, so the relative STREAM_MIN_MAG_FRAC floor lets all of it
 * through and the overlay paints a confident lattice of noise-derived lines
 * (measured: a 64×64 section isothermal to ~61 µK produced 60 streamlines).
 * 1 mK is ≈ 33× the f32 ULP at 300 K (≈ 3.05e-5 K; proportionally smaller at
 * cryogenic temperatures), so a few-ULP noise pattern can never clear it —
 * yet it is below the resolution of any real thermal measurement this tool
 * compares against, so a section flatter than 1 mK is thermally uniform for
 * every practical purpose and honestly renders nothing. The flux magnitudes
 * are still measured (magRange stays populated); only line generation is
 * suppressed. Mirrored in the native twin (kStreamMinSpreadK).
 */
export const STREAM_MIN_SPREAD_K = 1e-3;

/**
 * Arrowhead placement/geometry constants (D-V4-3). PRESENTATION ONLY — mirrored BYTE-FOR-BYTE in
 * the native twin (kStreamArrowSpacing / kStreamArrowSize) per the slice presentation-constant
 * convention (cf. STREAM_STEP). Both are in slice CELL units, so each renderer multiplies by its
 * own view scale (px per cell): the cue then scales WITH the picture and stays legible at any zoom.
 */
/** Arc-length gap between successive arrowheads on one streamline (cells). */
export const STREAM_ARROW_SPACING = 6;
/** Arrowhead glyph length along the tangent, centered on its anchor (cells); base half-width = size/2. */
export const STREAM_ARROW_SIZE = 1.6;

/** Deterministic seed spacing: about eight seeds across the smaller slice dimension, min 2 cells. */
export function streamlineSeedSpacing(cols: number, rows: number): number {
  return Math.max(2, Math.round(Math.min(cols, rows) / 8));
}

interface FluxField {
  qx: Float64Array;
  qy: Float64Array;
  mag: Float64Array;
  mask: Uint8Array;
  magRange: [number, number] | null;
}

/** Build q = -k·∇T per cell (central diff; one-sided when a neighbor is void/border; void masked). */
function buildFluxField(values: Float32Array, cols: number, rows: number, dx: number, k: number): FluxField {
  const n = cols * rows;
  const qx = new Float64Array(n);
  const qy = new Float64Array(n);
  const mag = new Float64Array(n);
  const mask = new Uint8Array(n);
  let lo = Infinity;
  let hi = -Infinity;
  for (let r = 0; r < rows; r++) {
    for (let c = 0; c < cols; c++) {
      const idx = r * cols + c;
      const t = values[idx];
      if (!Number.isFinite(t)) continue; // void center → masked
      const left = c > 0 ? values[idx - 1] : NaN;
      const right = c < cols - 1 ? values[idx + 1] : NaN;
      const lf = Number.isFinite(left);
      const rf = Number.isFinite(right);
      let gc: number;
      if (lf && rf) gc = (right - left) / (2 * dx);
      else if (rf) gc = (right - t) / dx;
      else if (lf) gc = (t - left) / dx;
      else gc = 0;
      const down = r > 0 ? values[idx - cols] : NaN;
      const up = r < rows - 1 ? values[idx + cols] : NaN;
      const df = Number.isFinite(down);
      const uf = Number.isFinite(up);
      let gr: number;
      if (df && uf) gr = (up - down) / (2 * dx);
      else if (uf) gr = (up - t) / dx;
      else if (df) gr = (t - down) / dx;
      else gr = 0;
      const qxv = -k * gc;
      const qyv = -k * gr;
      const m = Math.sqrt(qxv * qxv + qyv * qyv);
      qx[idx] = qxv;
      qy[idx] = qyv;
      mag[idx] = m;
      mask[idx] = 1;
      if (m < lo) lo = m;
      if (m > hi) hi = m;
    }
  }
  return { qx, qy, mag, mask, magRange: hi >= lo ? [lo, hi] : null };
}

interface Sample {
  qx: number;
  qy: number;
  mag: number;
}

/** Nearest-cell sample of the flux field at continuous cell-coord (x, y); null off-field or on void. */
function sampleField(field: FluxField, cols: number, rows: number, x: number, y: number): Sample | null {
  const ci = Math.floor(x + 0.5);
  const ri = Math.floor(y + 0.5);
  if (ci < 0 || ci >= cols || ri < 0 || ri >= rows) return null;
  const idx = ri * cols + ci;
  if (!field.mask[idx]) return null;
  return { qx: field.qx[idx], qy: field.qy[idx], mag: field.mag[idx] };
}

/** Integrate one direction (sign +1 forward / -1 backward) from a seed; returns points after the seed. */
function integrate(
  field: FluxField,
  cols: number,
  rows: number,
  seedX: number,
  seedY: number,
  sign: number,
  maxSteps: number,
  low: number,
): Array<[number, number]> {
  const pts: Array<[number, number]> = [];
  let x = seedX;
  let y = seedY;
  for (let s = 0; s < maxSteps; s++) {
    const s1 = sampleField(field, cols, rows, x, y);
    if (!s1 || s1.mag <= low) break;
    const inv1 = sign / s1.mag;
    const k1x = s1.qx * inv1;
    const k1y = s1.qy * inv1;
    const mx = x + 0.5 * STREAM_STEP * k1x;
    const my = y + 0.5 * STREAM_STEP * k1y;
    const s2 = sampleField(field, cols, rows, mx, my);
    if (!s2 || s2.mag <= low) break;
    const inv2 = sign / s2.mag;
    const k2x = s2.qx * inv2;
    const k2y = s2.qy * inv2;
    const nx = x + STREAM_STEP * k2x;
    const ny = y + STREAM_STEP * k2y;
    const s3 = sampleField(field, cols, rows, nx, ny);
    if (!s3 || s3.mag <= low) break;
    x = nx;
    y = ny;
    pts.push([x, y]);
  }
  return pts;
}

export function computeStreamlines(slice: SliceData, dx: number, k: number): StreamlineField {
  const { cols, rows, values } = slice;
  const seedSpacing = streamlineSeedSpacing(cols, rows);
  if (cols <= 0 || rows <= 0 || !(dx > 0)) return { lines: [], magRange: null, seedSpacing };

  const field = buildFluxField(values, cols, rows, dx, k);
  if (!field.magRange) return { lines: [], magRange: null, seedSpacing };

  // Absolute noise floor: below STREAM_MIN_SPREAD_K of finite temperature spread
  // the section is isothermal at the f32-quantization scale — draw nothing.
  let tLo = Infinity;
  let tHi = -Infinity;
  for (let i = 0; i < values.length; i++) {
    const t = values[i];
    if (Number.isFinite(t)) {
      if (t < tLo) tLo = t;
      if (t > tHi) tHi = t;
    }
  }
  if (!(tHi - tLo >= STREAM_MIN_SPREAD_K)) {
    return { lines: [], magRange: field.magRange, seedSpacing };
  }

  const low = STREAM_MIN_MAG_FRAC * field.magRange[1];
  const maxSteps = 4 * (cols + rows);
  const offset = Math.floor(seedSpacing / 2);

  const lines: Streamline[] = [];
  for (let r0 = offset; r0 < rows; r0 += seedSpacing) {
    for (let c0 = offset; c0 < cols; c0 += seedSpacing) {
      const idx = r0 * cols + c0;
      if (!field.mask[idx] || field.mag[idx] <= low) continue;
      const fwd = integrate(field, cols, rows, c0, r0, 1, maxSteps, low);
      const bwd = integrate(field, cols, rows, c0, r0, -1, maxSteps, low);
      const points: Array<[number, number]> = [];
      for (let i = bwd.length - 1; i >= 0; i--) points.push(bwd[i]);
      points.push([c0, r0]);
      for (const p of fwd) points.push(p);
      if (points.length >= 2) lines.push({ points, seedMag: field.mag[idx] });
    }
  }
  return { lines, magRange: field.magRange, seedSpacing };
}

/** Interpolate one arrowhead (position + unit tangent) at arc length `s` along the polyline. */
function arrowAt(
  points: Array<[number, number]>,
  cumLen: Float64Array,
  s: number,
): StreamArrow {
  const n = points.length;
  // First positive-length segment whose far end reaches `s`. Zero-length segments (coincident
  // vertices) are skipped so the tangent is always taken from a real segment — never 0/0.
  let i = 0;
  while (i < n - 1) {
    if (cumLen[i + 1] - cumLen[i] > 0 && cumLen[i + 1] >= s) break;
    i++;
  }
  if (i > n - 2) i = n - 2;
  const segLen = cumLen[i + 1] - cumLen[i];
  const t = segLen > 0 ? (s - cumLen[i]) / segLen : 0;
  const ax = points[i][0];
  const ay = points[i][1];
  const bx = points[i + 1][0];
  const by = points[i + 1][1];
  const dxs = bx - ax;
  const dys = by - ay;
  const len = Math.sqrt(dxs * dxs + dys * dys);
  return {
    pos: [ax + dxs * t, ay + dys * t],
    dir: len > 0 ? [dxs / len, dys / len] : [0, 0],
  };
}

/**
 * Deterministic arrowheads along one streamline polyline (D-V4-3), spaced by ARC LENGTH so dense
 * fan-out regions (many vertices per unit length) do not over-populate and sparse ones do not
 * starve. Placement: `count = floor(L / spacing)` arrowheads exactly `spacing` apart, centered on
 * the line (symmetric end margins); a line shorter than one interval gets EXACTLY ONE arrowhead at
 * its arc-length midpoint. Degenerate inputs (fewer than 2 vertices, or a zero-length polyline of
 * coincident points) yield NO arrowheads and never produce NaN geometry. Pure; the native twin
 * (streamlineArrowheads in streamlines.cpp) mirrors this expression-for-expression.
 */
export function streamlineArrowheads(
  points: Array<[number, number]>,
  spacing: number,
): StreamArrow[] {
  const arrows: StreamArrow[] = [];
  const n = points.length;
  if (n < 2 || !(spacing > 0)) return arrows;

  const cumLen = new Float64Array(n);
  for (let i = 1; i < n; i++) {
    const dx = points[i][0] - points[i - 1][0];
    const dy = points[i][1] - points[i - 1][1];
    cumLen[i] = cumLen[i - 1] + Math.sqrt(dx * dx + dy * dy);
  }
  const total = cumLen[n - 1];
  if (!(total > 0)) return arrows; // all-coincident polyline: no direction to show, skip cleanly

  const count = Math.floor(total / spacing);
  if (count <= 0) {
    arrows.push(arrowAt(points, cumLen, total / 2));
  } else {
    const start = (total - (count - 1) * spacing) / 2;
    for (let i = 0; i < count; i++) arrows.push(arrowAt(points, cumLen, start + i * spacing));
  }
  return arrows;
}
