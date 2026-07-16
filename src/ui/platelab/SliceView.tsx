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

const AXES: SliceAxis[] = ['x', 'y', 'z'];
const AXIS_LABEL: Record<SliceAxis, string> = {
  x: 'X · side',
  y: 'Y · front',
  z: 'Z · plan',
};

/** Number of tempColor samples that build the legend gradient (kept dense so it tracks the ramp). */
const SLICE_GRAD_STOPS = 16;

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
  const [axis, setAxis] = useState<SliceAxis>('y');
  /** null = follow the grid middle until the user scrubs. */
  const [index, setIndex] = useState<number | null>(null);
  const [hover, setHover] = useState<{ c: number; r: number; t: number } | null>(null);
  const canvasRef = useRef<HTMLCanvasElement>(null);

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
      <canvas
        ref={canvasRef}
        className="slice-canvas"
        style={{ aspectRatio: `${slice.cols} / ${slice.rows}` }}
        onMouseMove={onMove}
        onMouseLeave={() => setHover(null)}
      />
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
