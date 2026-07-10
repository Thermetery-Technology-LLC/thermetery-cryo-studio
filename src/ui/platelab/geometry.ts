/**
 * Pure geometry/color helpers for the plate lab UI. No React, no three.js —
 * everything here is unit-testable in node. SI units (meters, W, K) unless noted.
 */
import type { ChannelResult, HeatSourceRect, PortRegion, VoxelGridInfo } from '../../engine/types';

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

// ---------------------------------------------------------------------------
// Load-map multi-select geometry (marquee intersection + rigid group move)
// ---------------------------------------------------------------------------

/** Axis-aligned rectangle by min-corner + extents (any consistent unit). */
export interface RectXYWD {
  x: number;
  y: number;
  w: number;
  d: number;
}

/**
 * True when two axis-aligned rectangles overlap. Edge/corner contact COUNTS as
 * intersecting (the comparisons are inclusive), so a marquee whose border just
 * grazes a source still selects it. Both rects must live in the same coordinate
 * space/units; the plate↔svg y-flip is irrelevant here because AABB overlap is
 * invariant under a per-axis monotonic remap.
 */
export function rectsIntersect(a: RectXYWD, b: RectXYWD): boolean {
  return a.x <= b.x + b.w && a.x + a.w >= b.x && a.y <= b.y + b.d && a.y + a.d >= b.y;
}

/**
 * Translation of a RIGID group of source rects: snap is anchored to the GRABBED
 * rect, then the delta is clamped so every member stays in bounds.
 *
 * Snap rule: dxSnap = snapM(anchor.x + dx) − anchor.x (and y alike) — the
 * anchor's resulting position is the same on-grid target the single-rect move
 * path produces (clamp(snapM(o.x + dxM), …)), for on- AND off-grid anchors
 * (preset-centered sources are generically off-grid: centerPresetSources
 * offsets by (plateW − presetW)/2). Snapping the raw delta instead would lose
 * the 0.5 mm grid permanently for such sources.
 *
 * Clamp rule: the whole group shifts by one delta and never deforms; per axis
 * the delta is clamped to the tightest member constraint — each member keeps
 * x ∈ [0, max(0, plateW − w)] and y ∈ [0, max(0, plateD − d)], the exact
 * single-rect bounds (so a one-member group reproduces a plain move exactly,
 * including the pre-existing off-grid-at-the-boundary clamp behavior). Empty
 * selection ⇒ the anchor-snapped delta is returned unclamped. Inputs in meters.
 */
export function groupMoveDelta(
  anchor: HeatSourceRect,
  members: HeatSourceRect[],
  dx: number,
  dy: number,
  plateW: number,
  plateD: number,
): { dx: number; dy: number } {
  const dxSnap = snapM(anchor.x + dx) - anchor.x;
  const dySnap = snapM(anchor.y + dy) - anchor.y;
  if (members.length === 0) return { dx: dxSnap, dy: dySnap };
  let loX = -Infinity;
  let hiX = Infinity;
  let loY = -Infinity;
  let hiY = Infinity;
  for (const m of members) {
    loX = Math.max(loX, -m.x);
    hiX = Math.min(hiX, Math.max(0, plateW - m.w) - m.x);
    loY = Math.max(loY, -m.y);
    hiY = Math.min(hiY, Math.max(0, plateD - m.d) - m.y);
  }
  return { dx: clamp(dxSnap, loX, hiX), dy: clamp(dySnap, loY, hiY) };
}

/**
 * Marquee hit test: indices of sources whose RENDERED svg-mm AABB intersects
 * the band (inclusive edges, rectsIntersect). Builds each source's AABB exactly
 * as the editor renders it — y-flipped (sy = Dmm − toMmLocal(y + d)) and with
 * the 0.1 mm minimum visual extent — so a hairline source is selectable by the
 * band that visually touches it. `band` is in svg-mm (min-corner + extents).
 */
export function marqueeHits(
  band: RectXYWD,
  sources: HeatSourceRect[],
  Dmm: number,
): Set<number> {
  const toMmLocal = (m: number): number => m * 1e3;
  const hits = new Set<number>();
  sources.forEach((s, i) => {
    const rect: RectXYWD = {
      x: toMmLocal(s.x),
      y: Dmm - toMmLocal(s.y + s.d),
      w: Math.max(0.1, toMmLocal(s.w)),
      d: Math.max(0.1, toMmLocal(s.d)),
    };
    if (rectsIntersect(band, rect)) hits.add(i);
  });
  return hits;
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

// ---------------------------------------------------------------------------
// E1: refrigerant-channel port proposal + overlay color mapping
// ---------------------------------------------------------------------------

/** Fraction of the longest-axis extent used as the auto-proposed port band thickness. */
export const PORT_BAND_FRAC = 0.06;

/**
 * Auto-propose inlet/outlet port regions: two axis-aligned box bands at the two
 * ends of the mesh bounding box's LONGEST HORIZONTAL axis (x or y — z is the
 * thickness axis and never chosen). Each band is `PORT_BAND_FRAC` of that axis'
 * extent thick and spans the full cross-section in the other two axes.
 * Coordinates are PLATE-LOCAL (mesh-bbox min subtracted). Returns null when the
 * bounds are degenerate (no positive horizontal extent).
 */
export function proposePorts(
  boundsMin: [number, number, number],
  boundsMax: [number, number, number],
): { inlet: PortRegion; outlet: PortRegion } | null {
  const ext: [number, number, number] = [
    boundsMax[0] - boundsMin[0],
    boundsMax[1] - boundsMin[1],
    boundsMax[2] - boundsMin[2],
  ];
  if (!(ext[0] > 0) && !(ext[1] > 0)) return null;
  // longest of the two horizontal axes (x=0, y=1); ties resolve to x
  const axis = ext[1] > ext[0] ? 1 : 0;
  if (!(ext[axis] > 0)) return null;
  // plate-local spans the full box from origin to extent on every axis
  const localMin: [number, number, number] = [0, 0, 0];
  const localMax: [number, number, number] = [ext[0], ext[1], ext[2]];
  const band = ext[axis] * PORT_BAND_FRAC;
  const inletMax: [number, number, number] = [...localMax];
  inletMax[axis] = localMin[axis] + band; // low end of the long axis
  const outletMin: [number, number, number] = [...localMin];
  outletMin[axis] = localMax[axis] - band; // high end of the long axis
  return {
    inlet: { shape: 'box', min: [...localMin], max: inletMax },
    outlet: { shape: 'box', min: outletMin, max: [...localMax] },
  };
}

/**
 * Distinct RGB hue for a channel id (evenly spaced around the hue wheel via the
 * golden-angle sequence for good separation at small counts). id < 0 ⇒ neutral
 * gray (not a fed channel). Deterministic; returns [r,g,b] each in [0,1].
 */
export function channelColor(id: number): [number, number, number] {
  if (id < 0 || !Number.isFinite(id)) return [0.35, 0.35, 0.4];
  const hue = (id * 0.61803398875) % 1; // golden-ratio conjugate spacing
  return hslToRgb(hue, 0.62, 0.55);
}

/** HSL → RGB, all inputs/outputs in [0,1]. */
function hslToRgb(h: number, s: number, l: number): [number, number, number] {
  if (s <= 0) return [l, l, l];
  const q = l < 0.5 ? l * (1 + s) : l + s - l * s;
  const p = 2 * l - q;
  const hk = ((h % 1) + 1) % 1;
  const t = [hk + 1 / 3, hk, hk - 1 / 3];
  const conv = (tc: number): number => {
    let x = tc;
    if (x < 0) x += 1;
    if (x > 1) x -= 1;
    if (x < 1 / 6) return p + (q - p) * 6 * x;
    if (x < 1 / 2) return q;
    if (x < 2 / 3) return p + (q - p) * (2 / 3 - x) * 6;
    return p;
  };
  return [conv(t[0]), conv(t[1]), conv(t[2])];
}

/**
 * Blue → white → red diverging ramp for vapor quality x ∈ [0,1] (clamped);
 * non-finite input returns a neutral gray. x=0 (all liquid) blue, x=0.5 white,
 * x=1 (all vapor) red. Returns [r,g,b] each in [0,1].
 */
export function qualityColor(x: number): [number, number, number] {
  if (!Number.isFinite(x)) return [0.35, 0.35, 0.4];
  const t = clamp(x, 0, 1);
  if (t < 0.5) {
    const f = t * 2; // 0 → blue, 1 → white
    return [f, f, 1];
  }
  const f = (t - 0.5) * 2; // 0 → white, 1 → red
  return [1, 1 - f, 1 - f];
}

/**
 * Look up a per-voxel profile scalar for the Quality/h overlays. Given the
 * per-voxel channelId + sBin overlays and the channels' self-sized profiles,
 * returns `channels[id].<field>[sBin]` when the voxel belongs to a fed channel
 * with an in-range bin; NaN otherwise (id < 0, no such channel, or bin out of
 * range) — callers map NaN to the neutral gray via qualityColor/tempColor.
 */
export function channelProfileValue(
  channels: ChannelResult[],
  channelId: number,
  sBin: number,
  field: 'x' | 'h',
): number {
  if (channelId < 0 || sBin < 0) return NaN;
  const ch = channels.find((c) => c.id === channelId);
  if (!ch) return NaN;
  const arr = field === 'x' ? ch.x : ch.h;
  if (sBin >= arr.length) return NaN;
  const v = arr[sBin];
  return Number.isFinite(v) ? v : NaN;
}
