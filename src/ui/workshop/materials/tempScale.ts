/**
 * Pure temperature → color mapping for the 3D workshop (part tints, tube
 * temperature paint). No React, no three.js — unit-testable in node, and the
 * canonical scalar-field colormap that the WebGPU/TSL migration will port to a
 * shader node (see materials/README.md, the seam doc).
 *
 * The stops reuse the plate-lab colormap (src/ui/platelab/geometry.ts
 * `tempColor`) verbatim so cold-plate voxel paint and workshop tube/part paint
 * read identically: blue → cyan → yellow → red. Kept as a self-contained copy
 * rather than a cross-import because platelab is a separate view module and the
 * factory seam wants zero coupling to it; the two are asserted equal by test.
 *
 * SI units: temperatures in kelvin. Colors are linear [r,g,b] each in [0,1]
 * (the same space three.js MeshStandardMaterial.color expects), never sRGB
 * bytes — conversion to a display hex, if ever needed, is the caller's job.
 */

/** RGB triple, each channel in [0,1]. */
export type RGB = [number, number, number];

/** Neutral gray returned for non-finite / undefined scalars (matches platelab). */
export const NEUTRAL_GRAY: RGB = [0.35, 0.35, 0.4];

function clamp01(v: number): number {
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

/**
 * Blue → cyan → yellow → red colormap for a normalized scalar `t` in [0,1]
 * (clamped). Non-finite input returns NEUTRAL_GRAY. Byte-for-byte the same
 * ramp as platelab `tempColor` (tempScale.test.ts pins this equivalence).
 */
export function colormap(t: number): RGB {
  if (!Number.isFinite(t)) return [...NEUTRAL_GRAY] as RGB;
  const x = clamp01(t);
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

/**
 * Normalize an absolute temperature `T` (K) to [0,1] over an inclusive
 * [tMin, tMax] range. A degenerate or inverted range (tMax <= tMin, or a
 * non-finite bound) maps every finite T to the midpoint 0.5 so the paint is
 * defined and stable rather than NaN; a non-finite T stays non-finite so the
 * caller/colormap can fall back to gray.
 */
export function normalizeTemp(T: number, tMin: number, tMax: number): number {
  if (!Number.isFinite(T)) return NaN;
  if (!Number.isFinite(tMin) || !Number.isFinite(tMax) || tMax <= tMin) return 0.5;
  return clamp01((T - tMin) / (tMax - tMin));
}

/**
 * Absolute temperature `T` (K) → color over an inclusive [tMin, tMax] range.
 * The convenience composition of normalizeTemp + colormap used by the part /
 * tube paint bindings. Non-finite T → NEUTRAL_GRAY.
 */
export function tempToRGB(T: number, tMin: number, tMax: number): RGB {
  return colormap(normalizeTemp(T, tMin, tMax));
}

/**
 * Pack an RGB triple ([0,1] channels) into a 0xRRGGBB integer — the form
 * three.js Color / material.color.setHex accepts. Channels are clamped and
 * rounded; non-finite channels are treated as 0.
 */
export function rgbToHex([r, g, b]: RGB): number {
  const ch = (v: number): number => {
    const n = Number.isFinite(v) ? Math.round(clamp01(v) * 255) : 0;
    return n & 0xff;
  };
  return (ch(r) << 16) | (ch(g) << 8) | ch(b);
}
