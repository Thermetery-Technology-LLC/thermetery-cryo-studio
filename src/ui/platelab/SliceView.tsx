/**
 * Section-slice viewer: 2D temperature cut through the solved voxel field.
 *
 * Complements the 3D viewport's z-clip slider with a true section view — pick
 * an axis (X/Y/Z), scrub the plane position, hover for per-voxel readouts.
 * Colors share the 3D view's mapping (geometry.ts tempColor) and are
 * normalized to the WHOLE result's finite range, so a slice never re-scales
 * against itself and sections stay comparable while scrubbing.
 *
 * Rendering: one ImageData pixel per voxel on a canvas sized cols×rows, CSS
 * `image-rendering: pixelated` upscaling — crisp voxels, no smoothing, honest
 * data. Rows are painted flipped so +z (or +y in plan view) points up.
 * Slice extraction is pure and lives in slice.ts (tested).
 *
 * The legend swatch is derived from tempColor at render time (SLICE_GRAD_STOPS
 * samples) rather than a hardcoded CSS gradient, so the legend can never drift
 * from the actual colormap.
 */
import { useEffect, useMemo, useRef, useState } from 'react';
import { useAppStore } from '../../store/appStore';
import { fmtMm, fmtT } from '../units';
import { finiteTempRange, tempColor } from './geometry';
import { clampSliceIndex, extractSlice, sliceCount, type SliceAxis } from './slice';
import {
  computeStreamlines,
  streamlineArrowheads,
  STREAM_ARROW_SIZE,
  STREAM_ARROW_SPACING,
} from './streamlines';

const AXES: SliceAxis[] = ['x', 'y', 'z'];
const AXIS_LABEL: Record<SliceAxis, string> = {
  x: 'X · side',
  y: 'Y · front',
  z: 'Z · plan',
};

/**
 * Number of tempColor samples that build the legend gradient. A MULTIPLE OF 3 so the sample
 * lattice s/N lands EXACTLY on the ramp's piecewise-linear knots at t = 1/3 (pure cyan) and
 * t = 2/3 (pure yellow) — with a non-multiple the CSS gradient interpolates straight across
 * those corners and muddies the apex colors by ≈0.04 (review math NOTE-2). Between knots
 * tempColor is linear, so with the knots on stops the legend reproduces the ramp exactly.
 */
const SLICE_GRAD_STOPS = 24;

/** Internal overlay resolution: device px per voxel for the (anti-aliased) streamline strokes. */
const STREAM_OVERLAY_SCALE = 8;

/** CSS linear-gradient sampled from tempColor so the legend cannot drift from the painter. */
function buildLegendGradient(): string {
  const stops: string[] = [];
  for (let s = 0; s <= SLICE_GRAD_STOPS; s++) {
    const t = s / SLICE_GRAD_STOPS;
    const [r, g, b] = tempColor(t);
    const pct = ((t * 100 * 100) | 0) / 100; // 2 decimals, no trailing-zero noise
    stops.push(`rgb(${Math.round(r * 255)}, ${Math.round(g * 255)}, ${Math.round(b * 255)}) ${pct}%`);
  }
  return `linear-gradient(90deg, ${stops.join(', ')})`;
}

export default function SliceView() {
  const result = useAppStore((s) => s.plate.result);
  const materialK = useAppStore((s) => s.plate.material.k);
  const [axis, setAxis] = useState<SliceAxis>('y');
  /** null = follow the grid middle until the user scrubs. */
  const [index, setIndex] = useState<number | null>(null);
  const [hover, setHover] = useState<{ c: number; r: number; t: number } | null>(null);
  const [showStreamlines, setShowStreamlines] = useState(false);
  /**
   * Bilinear smoothing on the voxel→display upscale (D-V4-4), DEFAULT OFF so the historical
   * nearest-voxel look is byte-preserved. This is PRESENTATION ONLY: it interpolates between
   * already-colored texels via the canvas image-rendering filter (the web analog of switching the
   * native slice sampler nearest→linear). The temperature↔color mapping (tempColor) is UNCHANGED —
   * only the interpolation between texels differs — and the hover readout below still reports the
   * exact per-voxel (nearest cell) temperature, never an interpolated value.
   */
  const [smoothShading, setSmoothShading] = useState(false);
  const canvasRef = useRef<HTMLCanvasElement>(null);
  const streamRef = useRef<HTMLCanvasElement>(null);

  // tempColor is pure, so the legend gradient is a one-time derivation.
  const legendGradient = useMemo(buildLegendGradient, []);

  const valid =
    result !== null &&
    result.solid.length > 0 &&
    result.T.length === result.solid.length;

  const grid = valid ? result.grid : null;
  const count = grid ? sliceCount(grid, axis) : 0;
  const idx = grid ? clampSliceIndex(grid, axis, index ?? Math.floor(count / 2)) : 0;

  const slice = useMemo(() => {
    if (!valid || !grid) return null;
    return extractSlice(grid, result.solid, result.T, axis, idx);
  }, [valid, grid, result, axis, idx]);

  const globalRange = useMemo(() => {
    if (!valid) return null;
    return finiteTempRange(result.solid, result.T);
  }, [valid, result]);

  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas || !slice) return;
    const { cols, rows, values } = slice;
    canvas.width = cols;
    canvas.height = rows;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;
    const [lo, hi] = globalRange ?? [0, 1];
    const span = hi > lo ? hi - lo : 1;
    const img = ctx.createImageData(cols, rows);
    for (let r = 0; r < rows; r++) {
      const canvasRow = rows - 1 - r; // physical up
      for (let c = 0; c < cols; c++) {
        const t = values[r * cols + c];
        const [cr, cg, cb] = tempColor(Number.isFinite(t) ? (t - lo) / span : NaN);
        const o = (canvasRow * cols + c) * 4;
        img.data[o] = Math.round(cr * 255);
        img.data[o + 1] = Math.round(cg * 255);
        img.data[o + 2] = Math.round(cb * 255);
        img.data[o + 3] = Number.isFinite(t) ? 255 : 90; // voids recede
      }
    }
    ctx.putImageData(img, 0, 0);
  }, [slice, globalRange]);

  // Heat-flux streamline overlay on a stacked, higher-resolution canvas (kept separate so the base
  // field stays pixel-crisp and hover still targets it). Deterministic; recomputed only when on.
  useEffect(() => {
    const canvas = streamRef.current;
    if (!canvas || !slice || !grid) return;
    const ctx = canvas.getContext('2d');
    if (!ctx) return;
    const scale = STREAM_OVERLAY_SCALE;
    canvas.width = slice.cols * scale;
    canvas.height = slice.rows * scale;
    ctx.clearRect(0, 0, canvas.width, canvas.height);
    if (!showStreamlines) return;
    const field = computeStreamlines(slice, grid.dx, materialK);
    const [mlo, mhi] = field.magRange ?? [0, 1];
    const mspan = mhi > mlo ? mhi - mlo : 1;
    ctx.lineWidth = Math.max(1, scale * 0.16);
    ctx.lineJoin = 'round';
    ctx.lineCap = 'round';
    const arrowHalf = STREAM_ARROW_SIZE * 0.5;
    for (const line of field.lines) {
      const norm = Math.min(1, Math.max(0, (line.seedMag - mlo) / mspan));
      ctx.strokeStyle = `rgba(245, 245, 250, ${(0.35 + 0.5 * norm).toFixed(3)})`;
      ctx.beginPath();
      line.points.forEach(([c, r], i) => {
        const x = (c + 0.5) * scale;
        const y = (slice.rows - 1 - r + 0.5) * scale; // flip to match the base canvas
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      });
      ctx.stroke();
      // Direction cues (D-V4-3): filled arrowhead glyphs at fixed arc-length spacing, built in
      // cell space (tip + two barbs, centered on the anchor) and mapped through the SAME flipped
      // cell→canvas transform as the polyline, so the flow direction reads correctly. Same color
      // as the line. Pure/deterministic; mirrored in the native draw list.
      ctx.fillStyle = ctx.strokeStyle;
      for (const { pos, dir } of streamlineArrowheads(line.points, STREAM_ARROW_SPACING)) {
        const perpC = -dir[1];
        const perpR = dir[0];
        const tipC = pos[0] + dir[0] * arrowHalf;
        const tipR = pos[1] + dir[1] * arrowHalf;
        const baseC = pos[0] - dir[0] * arrowHalf;
        const baseR = pos[1] - dir[1] * arrowHalf;
        ctx.beginPath();
        ctx.moveTo((tipC + 0.5) * scale, (slice.rows - 1 - tipR + 0.5) * scale);
        ctx.lineTo(
          (baseC + perpC * arrowHalf + 0.5) * scale,
          (slice.rows - 1 - (baseR + perpR * arrowHalf) + 0.5) * scale,
        );
        ctx.lineTo(
          (baseC - perpC * arrowHalf + 0.5) * scale,
          (slice.rows - 1 - (baseR - perpR * arrowHalf) + 0.5) * scale,
        );
        ctx.closePath();
        ctx.fill();
      }
    }
  }, [slice, grid, showStreamlines, materialK]);

  if (!valid || !slice || !grid) {
    return (
      <section className="pl-panel slice-panel">
        <h3>Section slice</h3>
        <p className="hint">Run the plate sim to cut temperature sections through the result.</p>
      </section>
    );
  }

  const onMove = (e: React.MouseEvent<HTMLCanvasElement>) => {
    const rect = e.currentTarget.getBoundingClientRect();
    const c = Math.floor(((e.clientX - rect.left) / rect.width) * slice.cols);
    const rDisp = Math.floor(((e.clientY - rect.top) / rect.height) * slice.rows);
    const r = slice.rows - 1 - rDisp;
    if (c < 0 || c >= slice.cols || r < 0 || r >= slice.rows) {
      setHover(null);
      return;
    }
    // Exact per-voxel (nearest cell) temperature — independent of the smooth-shading display
    // filter (D-V4-4), which only interpolates colors for the picture, never the readout.
    const t = slice.values[r * slice.cols + c];
    setHover(Number.isFinite(t) ? { c, r, t } : null);
  };

  return (
    <section className="pl-panel slice-panel">
      <h3>Section slice</h3>
      <div className="slice-controls">
        <div className="vp-seg" role="radiogroup" aria-label="Slice axis">
          {AXES.map((a) => (
            <button
              key={a}
              type="button"
              role="radio"
              aria-checked={axis === a}
              className={`vp-seg-btn${axis === a ? ' active' : ''}`}
              onClick={() => {
                setAxis(a);
                setIndex(null);
                setHover(null);
              }}
            >
              {AXIS_LABEL[a]}
            </button>
          ))}
        </div>
        <label className="slice-pos">
          <input
            type="range"
            min={0}
            max={Math.max(0, count - 1)}
            step={1}
            value={idx}
            onChange={(e) => setIndex(Number(e.target.value))}
            aria-label="Slice position"
          />
          <span className="mono">
            {axis.toUpperCase()} = {fmtMm(slice.worldPos, 1)} · {idx + 1}/{count}
          </span>
        </label>
      </div>
      <label className="slice-stream-toggle">
        <input
          type="checkbox"
          checked={showStreamlines}
          onChange={(e) => setShowStreamlines(e.target.checked)}
        />
        Heat flux streamlines
      </label>
      <label className="slice-stream-toggle">
        <input
          type="checkbox"
          checked={smoothShading}
          onChange={(e) => setSmoothShading(e.target.checked)}
        />
        Smooth shading
      </label>
      <div className="slice-canvas-wrap" style={{ aspectRatio: `${slice.cols} / ${slice.rows}` }}>
        <canvas
          ref={canvasRef}
          className={`slice-canvas${smoothShading ? ' smooth' : ''}`}
          onMouseMove={onMove}
          onMouseLeave={() => setHover(null)}
        />
        <canvas ref={streamRef} className="slice-streamlines" aria-hidden="true" />
      </div>
      <div className="slice-foot">
        <span className="slice-grad" aria-hidden="true" style={{ background: legendGradient }} />
        <span className="mono slice-range">
          {globalRange ? `${fmtT(globalRange[0], 1)} … ${fmtT(globalRange[1], 1)}` : '—'}
        </span>
        <span className="mono slice-readout">
          {hover
            ? `${slice.colAxis} ${fmtMm(slice.colOrigin + hover.c * grid.dx, 1)}, ` +
              `${slice.rowAxis} ${fmtMm(slice.rowOrigin + hover.r * grid.dx, 1)} → ` +
              fmtT(hover.t, 2)
            : slice.range
              ? `slice max ${fmtT(slice.range[1], 1)}`
              : 'slice is all void'}
        </span>
      </div>
    </section>
  );
}
