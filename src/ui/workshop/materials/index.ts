/**
 * Workshop material factory — THE TSL / WebGPU seam (PLAN-v2 §2.7,
 * docs/research/gpu-strategy.md Lane A). See ./README.md for the full rationale.
 *
 * Every material used by a workshop 3D object (procedural parts, routed tubes,
 * temperature paint) is minted here and NOWHERE else. Today each factory
 * returns a plain WebGL `MeshStandardMaterial`, which works identically under
 * both renderers: `three/webgpu`'s WebGPURenderer transparently maps the
 * classic material set onto its node system, so the `workshorRenderer: 'webgpu'`
 * flag needs no changes here to *run*. The seam exists so the eventual TSL
 * migration — hand-authored `NodeMaterial`s with a colormap TSL node driving the
 * temperature paint on the GPU — is a change to these three functions and
 * nothing else. No mesh imports a three material constructor directly.
 *
 * Keeping this the sole material source also keeps solver/paint knowledge out of
 * the leaf meshes: a mesh asks for "a part surface" or "a tube in gauge X at
 * temperature T"; how that becomes shading is the factory's business.
 *
 * SI note: nothing here is unit-bearing except temperatures (K), which flow
 * straight through to tempScale.ts. Colors are three.js linear-space Colors.
 */
import {
  ClampToEdgeWrapping,
  Color,
  DataTexture,
  LinearFilter,
  MeshStandardMaterial,
  RepeatWrapping,
  RGBAFormat,
  SRGBColorSpace,
  type Texture,
} from 'three';
import { tempToRGB, rgbToHex, colormap, normalizeTemp, type RGB } from './tempScale';

/**
 * Read a CSS custom property off :root and parse it as a three.js Color.
 * Mirrors the pattern in platelab/Viewport3D.tsx and the old procedural
 * materials helper; lives here now so the factory is the one place that touches
 * theme colors. SSR/test-safe (no `document` → fallback).
 */
export function cssColor(name: string, fallback: string): Color {
  const v =
    typeof document !== 'undefined'
      ? getComputedStyle(document.documentElement).getPropertyValue(name).trim()
      : '';
  try {
    return new Color(v !== '' ? v : fallback);
  } catch {
    return new Color(fallback);
  }
}

/** Accent color for the selected-state emissive highlight applied to any part. */
export function selectionEmissive(): Color {
  return cssColor('--accent', '#53d7f0');
}

/**
 * Cached accent-emissive color for {@link applySelection}. `applySelection` runs
 * once per part mesh per React render, so resolving the `--accent` custom
 * property through `getComputedStyle` there would force a style recalc on the
 * render hot path. The theme is fixed after load (no runtime theme switch), so
 * the accent is resolved lazily once and reused — matching the existing
 * `useMemo(() => cssColor(...), [])` convention the meshes use for their base
 * colors. Read-only: callers `.copy()` its value into their own material, never
 * mutate this instance.
 */
let cachedAccentEmissive: Color | null = null;

/** Emissive intensity used for the selected-state highlight. */
export const SELECTED_EMISSIVE_INTENSITY = 0.6;

/**
 * Apply (or clear) the shared selected-state emissive highlight on a material
 * minted by this factory. Meshes call this each render with their current
 * selection flag — it is the one place the highlight look is defined, so a
 * future TSL emissive node lands here too. Mutates and returns `mat`.
 *
 * Recolors the material's own emissive Color in place (no per-render allocation
 * and no `getComputedStyle` on the hot path — see {@link cachedAccentEmissive}).
 */
export function applySelection<T extends MeshStandardMaterial>(mat: T, selected: boolean | undefined): T {
  if (selected) {
    if (cachedAccentEmissive === null) cachedAccentEmissive = selectionEmissive();
    mat.emissive.copy(cachedAccentEmissive);
  } else {
    mat.emissive.setHex(0x000000);
  }
  mat.emissiveIntensity = SELECTED_EMISSIVE_INTENSITY;
  return mat;
}

/** Surface finish knobs shared by the part/tube factories. */
export interface SurfaceParams {
  /** Base color: a three Color, a 0xRRGGBB int, or a CSS color string. */
  color: Color | number | string;
  /** PBR metalness [0,1]. Default 0.5. */
  metalness?: number;
  /** PBR roughness [0,1]. Default 0.4. */
  roughness?: number;
}

function toColor(c: Color | number | string): Color {
  return c instanceof Color ? c.clone() : new Color(c);
}

/**
 * Part surface material (compressor shells, condenser cores, valve bodies, …).
 * The generic PBR-lit surface every procedural part is built from. Selection
 * highlight is applied separately via {@link applySelection} so a mesh can flip
 * it per-render without re-minting the material.
 */
export function makePartMaterial(params: SurfaceParams): MeshStandardMaterial {
  return new MeshStandardMaterial({
    color: toColor(params.color),
    metalness: params.metalness ?? 0.5,
    roughness: params.roughness ?? 0.4,
  });
}

/**
 * Tube surface material for a routed copper line. Metallic by default (drawn
 * copper / ACR tube); callers pass a gauge- or segment-derived color. This is
 * the material a TubeMesh (M3, tubes/TubeMesh.tsx) requests for its swept
 * TubeGeometry — see README.md "Consumers".
 */
export function makeTubeMaterial(params: SurfaceParams): MeshStandardMaterial {
  return new MeshStandardMaterial({
    color: toColor(params.color),
    metalness: params.metalness ?? 0.85,
    roughness: params.roughness ?? 0.28,
  });
}

/**
 * Min-bend-violation overlay material (PLAN-v2 §3.4): the red band a TubeMesh
 * draws over any fillet whose radius had to be clamped below the gauge minimum.
 * Emissive by default so the warning reads over the base copper tube under both
 * renderers. Sourced here (not `new`'d in the mesh) so the seam rule holds — see
 * README.md "The rule". Colors default to the theme `--danger` accent, resolved
 * via {@link cssColor}; callers may override.
 */
export function makeViolationMaterial(params?: Partial<SurfaceParams>): MeshStandardMaterial {
  const danger = cssColor('--danger', '#e5484d');
  const mat = new MeshStandardMaterial({
    color: params?.color !== undefined ? toColor(params.color) : danger,
    metalness: params?.metalness ?? 0.2,
    roughness: params?.roughness ?? 0.6,
  });
  mat.emissive = danger;
  mat.emissiveIntensity = 0.35;
  return mat;
}

export interface TubeAlertMaterials {
  /** Whole-tube collision paint; selection may mutate this instance. */
  collision: MeshStandardMaterial;
  /** Min-bend overlay paint; must retain its authored danger emissive. */
  violationOverlay: MeshStandardMaterial;
}

/**
 * Allocate distinct danger-material roles for a tube. They intentionally look
 * alike initially, but the collision role participates in selection styling
 * while the overlay must stay red across collision/selection transitions.
 */
export function makeTubeAlertMaterials(): TubeAlertMaterials {
  return {
    collision: makeViolationMaterial(),
    violationOverlay: makeViolationMaterial(),
  };
}

/** Inputs to a temperature-paint material. */
export interface TempPaintParams {
  /** Absolute temperature to paint, K. Non-finite → neutral gray. */
  temperature: number;
  /** Inclusive normalization range [tMin, tMax], K (typ. the live cycle span). */
  tMin: number;
  tMax: number;
  /** PBR metalness [0,1]. Default 0.6 (wet metal look). */
  metalness?: number;
  /** PBR roughness [0,1]. Default 0.35. */
  roughness?: number;
  /**
   * When true (default), a stale cycle desaturates the paint toward gray so the
   * user sees the field is not live (PLAN-v2 §2.6 `cycleStale`). `stale=true`
   * blends the mapped color 50 % toward NEUTRAL gray.
   */
  stale?: boolean;
}

const STALE_MIX = 0.5;
const STALE_GRAY = new Color(0.35, 0.35, 0.4);

/**
 * Compute the linear-space paint color for a temperature — pure, shared by the
 * material factory and any imperative per-frame recolor path (a mesh can call
 * this and `material.color.setHex(...)` in a transient subscribe without
 * re-minting the material; PLAN-v2 §2.7 transient-update discipline).
 */
export function tempPaintColor(temperature: number, tMin: number, tMax: number, stale = false): Color {
  const c = new Color(rgbToHex(tempToRGB(temperature, tMin, tMax)));
  if (stale) c.lerp(STALE_GRAY, STALE_MIX);
  return c;
}

/**
 * Temperature-paint material: a part/tube surface colored by the shared T→color
 * colormap (tempScale.ts). THE canonical seam target — under WebGPU this
 * becomes a NodeMaterial whose color is a TSL colormap node evaluating on the
 * GPU from a temperature attribute/uniform, so the field can recolor without a
 * CPU round-trip. Today it bakes one solved temperature into a standard
 * material's color; recolor by re-minting or by {@link tempPaintColor} +
 * `material.color`.
 */
export function makeTempPaintMaterial(params: TempPaintParams): MeshStandardMaterial {
  const stale = params.stale ?? false;
  return new MeshStandardMaterial({
    color: tempPaintColor(params.temperature, params.tMin, params.tMax, stale),
    metalness: params.metalness ?? 0.6,
    roughness: params.roughness ?? 0.35,
  });
}

/** The live-paint knobs a part mesh forwards from PartVisualProps to {@link applyTint}. */
export interface TintParams {
  /** Tint temperature, K. Non-finite ⇒ restore the base color. */
  tint?: number;
  /** Colormap normalization range, K. */
  tintMin?: number;
  tintMax?: number;
  /** Desaturate toward gray for a stale solve. */
  stale?: boolean;
}

/**
 * Tint a part-surface material by a single temperature (PLAN-v2 §2.6 per-part
 * tints). Mutates and returns `mat`. Idempotent across renders: it ALWAYS sets
 * `mat.color`, either to the live tint (finite `tint`) or back to `base` — so
 * clearing a solve (tint → NaN) restores the authored color rather than
 * stranding the last tint. A part whose loop didn't solve therefore reads as
 * "no live data" (its own color), not gray. `stale` desaturates the live tint
 * toward gray like the tube paint. The selection emissive (applied separately
 * via {@link applySelection}) stacks on top.
 *
 * `base` is the material's authored base color — the mesh passes the same value
 * it minted the material with, so this stays the single source of the tint↔base
 * decision without the mesh tracking extra state. This is the part-body
 * counterpart to {@link tempPaintColor}; keeping it here routes part tints
 * through the same colormap the tube paint uses (the TSL seam).
 */
export function applyTint<T extends MeshStandardMaterial>(
  mat: T,
  base: Color | number | string,
  params: TintParams,
): T {
  const t = params.tint;
  if (t !== undefined && Number.isFinite(t)) {
    mat.color = tempPaintColor(t, params.tintMin ?? NaN, params.tintMax ?? NaN, params.stale ?? false);
  } else {
    mat.color = toColor(base);
  }
  return mat;
}

// ---------------------------------------------------------------------------
// Flow paint — gradient texture along a tube + scrollable offset (§2.6 flow)
// ---------------------------------------------------------------------------

/** Gradient-texture resolution along the tube (U axis). */
const FLOW_GRADIENT_TEXELS: number = 64;
const FLOW_STALE_MIX = STALE_MIX;

/**
 * Build a 1×N RGBA gradient DataTexture running tStart→tEnd through the shared
 * colormap. Mapped along a TubeGeometry's U (length) axis it paints the segment
 * temperature gradient; `wrapS = RepeatWrapping` lets a scrolling `offset.x`
 * animate refrigerant flow without re-uploading (see {@link FlowPaint}). Colors
 * are written in sRGB byte space with the texture flagged SRGBColorSpace so the
 * sampled color matches `tempPaintColor` (which returns a linear Color the PBR
 * pipeline also treats as-authored). Endpoints non-finite → a flat neutral bar.
 */
function makeFlowGradientTexture(
  tStart: number,
  tEnd: number,
  tMin: number,
  tMax: number,
  stale: boolean,
): DataTexture {
  const data = new Uint8Array(FLOW_GRADIENT_TEXELS * 4);
  const gray: RGB = [0.35, 0.35, 0.4];
  for (let i = 0; i < FLOW_GRADIENT_TEXELS; i++) {
    const f = FLOW_GRADIENT_TEXELS === 1 ? 0 : i / (FLOW_GRADIENT_TEXELS - 1);
    const T = tStart + (tEnd - tStart) * f;
    let rgb: RGB = Number.isFinite(T) ? colormap(normalizeTemp(T, tMin, tMax)) : ([...gray] as RGB);
    if (stale) rgb = [
      rgb[0] + (gray[0] - rgb[0]) * FLOW_STALE_MIX,
      rgb[1] + (gray[1] - rgb[1]) * FLOW_STALE_MIX,
      rgb[2] + (gray[2] - rgb[2]) * FLOW_STALE_MIX,
    ];
    const o = i * 4;
    data[o] = Math.round(clamp01(rgb[0]) * 255);
    data[o + 1] = Math.round(clamp01(rgb[1]) * 255);
    data[o + 2] = Math.round(clamp01(rgb[2]) * 255);
    data[o + 3] = 255;
  }
  const tex = new DataTexture(data, FLOW_GRADIENT_TEXELS, 1, RGBAFormat);
  tex.colorSpace = SRGBColorSpace;
  tex.wrapS = RepeatWrapping; // scroll along the tube length
  tex.wrapT = ClampToEdgeWrapping;
  tex.magFilter = LinearFilter;
  tex.minFilter = LinearFilter;
  tex.needsUpdate = true;
  return tex;
}

function clamp01(v: number): number {
  return v < 0 ? 0 : v > 1 ? 1 : v;
}

/** Inputs for a flow-paint material (a tube segment's live values). */
export interface FlowPaintParams {
  /** Upstream (flow-in) temperature, K. */
  tStart: number;
  /** Downstream (flow-out) temperature, K. */
  tEnd: number;
  /** Colormap normalization range, K. */
  tMin: number;
  tMax: number;
  /** Desaturate toward gray for a stale solve. */
  stale?: boolean;
  metalness?: number;
  roughness?: number;
}

/**
 * A tube material whose color is a length-wise temperature gradient texture,
 * ready to scroll for a flow animation. The returned handle owns the texture so
 * the caller can (a) re-point the gradient when the live values change
 * ({@link FlowPaint.setGradient}) and (b) advance the scroll each frame
 * ({@link FlowPaint.advance}) from a `useFrame`, both without re-minting the
 * material — the §2.7 transient-update path. Dispose releases the GPU texture.
 *
 * THE SEAM (materials/README.md): under WebGPU/TSL this becomes a NodeMaterial
 * whose colorNode samples a colormap TSL node from a length-parameter + scroll
 * uniform; the JS gradient texture is the WebGL stand-in. Callers only touch the
 * handle, so that migration stays inside this file.
 */
export interface FlowPaint {
  material: MeshStandardMaterial;
  /** Re-point the gradient to new endpoints (live values changed). */
  setGradient(tStart: number, tEnd: number, tMin: number, tMax: number, stale: boolean): void;
  /** Advance the scroll by `delta` texture-units (flow animation step). */
  advance(delta: number): void;
  dispose(): void;
}

export function makeFlowPaint(params: FlowPaintParams): FlowPaint {
  const stale = params.stale ?? false;
  let tex = makeFlowGradientTexture(params.tStart, params.tEnd, params.tMin, params.tMax, stale);
  const material = new MeshStandardMaterial({
    map: tex as Texture,
    metalness: params.metalness ?? 0.82,
    roughness: params.roughness ?? 0.3,
  });
  return {
    material,
    setGradient(tStart, tEnd, tMin, tMax, isStale) {
      const next = makeFlowGradientTexture(tStart, tEnd, tMin, tMax, isStale);
      // Preserve the current scroll so a live-value update doesn't jump the flow.
      next.offset.x = tex.offset.x;
      material.map = next;
      material.needsUpdate = true;
      tex.dispose();
      tex = next;
    },
    advance(delta) {
      // Negative so the gradient scrolls in the flow (upstream→downstream) sense.
      tex.offset.x = (tex.offset.x - delta) % 1;
    },
    dispose() {
      tex.dispose();
      material.dispose();
    },
  };
}
