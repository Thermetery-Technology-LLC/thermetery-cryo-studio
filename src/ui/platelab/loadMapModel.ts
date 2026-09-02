/**
 * Pure load-map editor model. This is the TypeScript source counterpart of
 * native/libs/app/loadmap: selection, pointer gestures, CRUD and preset policy
 * live here; LoadMapEditor.tsx only binds DOM events and renders the result.
 *
 * Coordinates passed to pointer transitions are SVG millimetres. Source
 * geometry and plate dimensions remain SI metres.
 */
import type { HeatSourceRect, IhsBlockSpec, TecStageSpec } from '../../engine/types';
import { loadPresets } from '../../engine/plate';
import { canonicalHeatSource, canonicalHeatSources } from '../../domain/plate/loadMap';
import { defaultTecStageSpec } from '../../domain/plate/tecDefaults';
import { fmtMm, fromMm, toMm } from '../units';
import {
  centerPresetSources,
  clamp,
  groupMoveDelta,
  marqueeHits,
  type RectXYWD,
  SNAP_M,
  snapM,
} from './geometry';

/** Movement threshold (SVG mm) below which a pointer gesture is a click. */
export const CLICK_EPS_MM = 0.5;

export type LoadMapDragMode = 'move' | 'resize';

export interface LoadMapDragMember {
  idx: number;
  orig: HeatSourceRect;
}

export interface LoadMapDrag {
  idx: number;
  mode: LoadMapDragMode;
  startX: number;
  startY: number;
  orig: HeatSourceRect;
  members: LoadMapDragMember[];
  moved: boolean;
  collapseTo: number | null;
}

/** Marquee state also carries the current endpoint needed for rendering. */
export interface LoadMapMarquee {
  startX: number;
  startY: number;
  curX: number;
  curY: number;
  additive: boolean;
  moved: boolean;
}

export interface LoadMapUiState {
  drag: LoadMapDrag | null;
  marquee: LoadMapMarquee | null;
  selected: Set<number>;
  presetId: string;
  presetPower: number;
  presetWarn: string | null;
}

export interface PlateFootprint {
  W: number;
  D: number;
}

export interface PresetApplication {
  sources: HeatSourceRect[];
  /**
   * E8/β (D-E8-6): the preset's meshed-IHS slab, centered onto the plate with the SAME offset
   * applied to the sources (so every on-slab source stays inside it). undefined ⇒ a lumped preset;
   * the apply path clears any prior slab regardless (the α-remediated unconditional-seed rule).
   */
  ihsBlock: IhsBlockSpec | undefined;
  warn: string | null;
}

export interface DragSourcesTransition {
  state: LoadMapUiState;
  sources: HeatSourceRect[] | null;
}

export function initialLoadMapUiState(): LoadMapUiState {
  return {
    drag: null,
    marquee: null,
    selected: new Set(),
    presetId: '',
    presetPower: 400,
    presetWarn: null,
  };
}

/** Mesh x/y extents, or the editor's 60 × 60 mm fallback footprint. */
export function plateFootprint(
  bounds: [[number, number, number], [number, number, number]] | null,
): PlateFootprint {
  if (!bounds) return { W: 0.06, D: 0.06 };
  return { W: bounds[1][0] - bounds[0][0], D: bounds[1][1] - bounds[0][1] };
}

export function toggleSelected(selected: ReadonlySet<number>, idx: number): Set<number> {
  const next = new Set(selected);
  if (next.has(idx)) next.delete(idx);
  else next.add(idx);
  return next;
}

export function selectSource(
  selected: ReadonlySet<number>,
  idx: number,
  additive: boolean,
): Set<number> {
  return additive ? toggleSelected(selected, idx) : new Set([idx]);
}

/** Drop the removed index and shift every surviving higher index down one. */
export function reindexAfterRemove(selected: ReadonlySet<number>, idx: number): Set<number> {
  return new Set(
    [...selected].filter((i) => i !== idx).map((i) => (i > idx ? i - 1 : i)),
  );
}

export function beginDrag(
  state: LoadMapUiState,
  sources: readonly HeatSourceRect[],
  idx: number,
  mode: LoadMapDragMode,
  additive: boolean,
  pointerXmm: number,
  pointerYmm: number,
): LoadMapUiState {
  const grabbed = sources[idx];
  if (!grabbed) return state;

  if (mode === 'resize') {
    const orig = canonicalHeatSource(grabbed);
    return {
      ...state,
      drag: {
        idx,
        mode,
        startX: pointerXmm,
        startY: pointerYmm,
        orig,
        members: [{ idx, orig: canonicalHeatSource(orig) }],
        moved: false,
        collapseTo: null,
      },
    };
  }

  // Ctrl/meta-click changes selection; it deliberately does not begin a drag.
  if (additive) return { ...state, selected: toggleSelected(state.selected, idx) };

  const inGroup = state.selected.has(idx) && state.selected.size > 1;
  if (inGroup) {
    const members = [...state.selected]
      .filter((i) => i >= 0 && i < sources.length)
      .map((i) => ({ idx: i, orig: canonicalHeatSource(sources[i]) }));
    return {
      ...state,
      drag: {
        idx,
        mode,
        startX: pointerXmm,
        startY: pointerYmm,
        orig: canonicalHeatSource(grabbed),
        members,
        moved: false,
        collapseTo: idx,
      },
    };
  }

  const orig = canonicalHeatSource(grabbed);
  return {
    ...state,
    selected: new Set([idx]),
    drag: {
      idx,
      mode,
      startX: pointerXmm,
      startY: pointerYmm,
      orig,
      members: [{ idx, orig: canonicalHeatSource(orig) }],
      moved: false,
      collapseTo: null,
    },
  };
}

export function dragSources(
  state: LoadMapUiState,
  sources: readonly HeatSourceRect[],
  pointerXmm: number,
  pointerYmm: number,
  plateW: number,
  plateD: number,
): DragSourcesTransition {
  const d = state.drag;
  if (!d || d.idx < 0 || d.idx >= sources.length) return { state, sources: null };

  const dxMm = pointerXmm - d.startX;
  const dyMm = pointerYmm - d.startY;
  const moved = d.moved || Math.hypot(dxMm, dyMm) >= CLICK_EPS_MM;
  const nextState = moved === d.moved ? state : { ...state, drag: { ...d, moved } };
  const dxM = fromMm(dxMm);
  const dyM = -fromMm(dyMm); // SVG y is down; plate y is up.
  const next = canonicalHeatSources(sources);

  if (d.mode === 'resize') {
    const o = d.orig;
    next[d.idx] = canonicalHeatSource({
      ...next[d.idx],
      x: o.x,
      y: o.y,
      w: clamp(snapM(o.w + dxM), SNAP_M, Math.max(SNAP_M, plateW - o.x)),
      d: clamp(snapM(o.d + dyM), SNAP_M, Math.max(SNAP_M, plateD - o.y)),
    });
  } else {
    const { dx, dy } = groupMoveDelta(
      d.orig,
      d.members.map((member) => member.orig),
      dxM,
      dyM,
      plateW,
      plateD,
    );
    for (const member of d.members) {
      if (member.idx < 0 || member.idx >= next.length) continue;
      next[member.idx] = canonicalHeatSource({
        ...next[member.idx],
        x: member.orig.x + dx,
        y: member.orig.y + dy,
        w: member.orig.w,
        d: member.orig.d,
      });
    }
  }
  return { state: nextState, sources: next };
}

export function endDrag(state: LoadMapUiState): LoadMapUiState {
  const d = state.drag;
  if (!d) return state;
  const selected =
    d.mode === 'move' && !d.moved && d.collapseTo !== null
      ? new Set([d.collapseTo])
      : state.selected;
  return { ...state, drag: null, selected };
}

export function beginMarquee(
  state: LoadMapUiState,
  additive: boolean,
  pointerXmm: number,
  pointerYmm: number,
): LoadMapUiState {
  return {
    ...state,
    marquee: {
      startX: pointerXmm,
      startY: pointerYmm,
      curX: pointerXmm,
      curY: pointerYmm,
      additive,
      moved: false,
    },
  };
}

export function moveMarquee(
  state: LoadMapUiState,
  pointerXmm: number,
  pointerYmm: number,
): LoadMapUiState {
  const m = state.marquee;
  if (!m) return state;
  return {
    ...state,
    marquee: {
      ...m,
      curX: pointerXmm,
      curY: pointerYmm,
      moved:
        m.moved || Math.hypot(pointerXmm - m.startX, pointerYmm - m.startY) >= CLICK_EPS_MM,
    },
  };
}

export function marqueeBand(marquee: LoadMapMarquee): RectXYWD {
  return {
    x: Math.min(marquee.startX, marquee.curX),
    y: Math.min(marquee.startY, marquee.curY),
    w: Math.abs(marquee.curX - marquee.startX),
    d: Math.abs(marquee.curY - marquee.startY),
  };
}

export function endMarquee(
  state: LoadMapUiState,
  sources: readonly HeatSourceRect[],
  Dmm: number,
  pointerXmm: number,
  pointerYmm: number,
): LoadMapUiState {
  const m = state.marquee;
  if (!m) return state;
  if (!m.moved) {
    return {
      ...state,
      marquee: null,
      selected: m.additive ? state.selected : new Set(),
    };
  }

  const band = marqueeBand({ ...m, curX: pointerXmm, curY: pointerYmm });
  const hits = marqueeHits(band, sources as HeatSourceRect[], Dmm);
  return {
    ...state,
    marquee: null,
    selected: m.additive ? new Set([...state.selected, ...hits]) : hits,
  };
}

export type LoadMapGeomField = 'x' | 'y' | 'w' | 'd';

export function withTypedGeom(
  sources: readonly HeatSourceRect[],
  idx: number,
  field: LoadMapGeomField,
  valueMm: number,
  plateW: number,
  plateD: number,
): HeatSourceRect[] | null {
  if (idx < 0 || idx >= sources.length) return null;
  const next = canonicalHeatSources(sources);
  const source = canonicalHeatSource(next[idx]);
  const value = snapM(fromMm(valueMm));
  if (field === 'x') source.x = clamp(value, 0, Math.max(0, plateW - source.w));
  else if (field === 'y') source.y = clamp(value, 0, Math.max(0, plateD - source.d));
  else if (field === 'w') source.w = clamp(value, SNAP_M, Math.max(SNAP_M, plateW - source.x));
  else source.d = clamp(value, SNAP_M, Math.max(SNAP_M, plateD - source.y));
  next[idx] = source;
  return next;
}

export function withPatchedSource(
  sources: readonly HeatSourceRect[],
  idx: number,
  patch: Partial<HeatSourceRect>,
): HeatSourceRect[] | null {
  if (idx < 0 || idx >= sources.length) return null;
  return sources.map((source, i) =>
    canonicalHeatSource(i === idx ? { ...source, ...patch } : source),
  );
}

export function withAddedSource(
  sources: readonly HeatSourceRect[],
  plateW: number,
  plateD: number,
): HeatSourceRect[] {
  const w = Math.min(0.01, plateW);
  const d = Math.min(0.01, plateD);
  return [
    ...canonicalHeatSources(sources),
    {
      x: Math.max(0, snapM((plateW - w) / 2)),
      y: Math.max(0, snapM((plateD - d) / 2)),
      w,
      d,
      power: 100,
      label: `src ${sources.length + 1}`,
    },
  ];
}

export function withDuplicatedSource(
  sources: readonly HeatSourceRect[],
  idx: number,
  plateW: number,
  plateD: number,
): HeatSourceRect[] {
  const source = sources[idx];
  if (!source) return canonicalHeatSources(sources);
  const copy: HeatSourceRect = {
    ...canonicalHeatSource(source),
    x: clamp(snapM(source.x + 0.002), 0, Math.max(0, plateW - source.w)),
    y: clamp(snapM(source.y + 0.002), 0, Math.max(0, plateD - source.d)),
  };
  if (source.label) copy.label = `${source.label} copy`;
  else delete copy.label;
  return [...canonicalHeatSources(sources), canonicalHeatSource(copy)];
}

export function withoutSource(sources: readonly HeatSourceRect[], idx: number): HeatSourceRect[] {
  return canonicalHeatSources(sources.filter((_, i) => i !== idx));
}

export function applyLoadPreset(
  presetId: string,
  presetPower: number,
  plateW: number,
  plateD: number,
): PresetApplication | null {
  const preset = loadPresets.find((candidate) => candidate.id === presetId);
  if (!preset) return null;
  const centered = centerPresetSources(
    preset.build(presetPower),
    preset.footprintW,
    preset.footprintD,
    plateW,
    plateD,
  );
  // E8/β (D-E8-6): center the meshed slab with the identical offset centerPresetSources applies to
  // the rects (ox/oy = (plate − footprint)/2), so on-slab sources keep their inside-the-slab margin.
  // β review presets MINOR-1: then CLAMP to plate bounds exactly like defaultIhsBlock — on an
  // undersized plate the mesh fill silently trims an overhanging slab, but ihsSpreadRatio grows
  // the cone against the SPEC footprint, so an unclamped fictional footprint would over-credit
  // copper that is not in the mesh (anti-conservative junction).
  let ihsBlock: IhsBlockSpec | undefined;
  if (preset.ihsBlock) {
    const cx = preset.ihsBlock.x + (plateW - preset.footprintW) / 2;
    const cy = preset.ihsBlock.y + (plateD - preset.footprintD) / 2;
    const bx0 = Math.max(0, cx);
    const by0 = Math.max(0, cy);
    const bx1 = Math.min(plateW, cx + preset.ihsBlock.w);
    const by1 = Math.min(plateD, cy + preset.ihsBlock.d);
    ihsBlock = { x: bx0, y: by0, w: bx1 - bx0, d: by1 - by0, thicknessMm: preset.ihsBlock.thicknessMm };
  }
  return {
    sources: canonicalHeatSources(centered.sources),
    ihsBlock,
    warn: centered.fits
      ? null
      : `Preset footprint ${fmtMm(preset.footprintW, 0)} × ${fmtMm(preset.footprintD, 0)} exceeds the plate (${fmtMm(plateW, 0)} × ${fmtMm(plateD, 0)}) — sources overhang the base.`,
  };
}

// --- E8β meshed-IHS block (D-E8-1/2/3) — pure model consumed by the loadmap editor twins -------

/** Where a heat source lands relative to the active slab footprint. 'none' = no active slab.
 * 'inside' ⇒ the R″ cell relabels to the split TIM pair; 'partial' ⇒ the solve would refuse.
 * 'edgeFlush' (β review ui MINOR-1): continuously inside BUT voxel-uncontained at the CURRENT
 * voxel size — the engine's authoritative `ihsLandingContained` check (eps-INCLUSIVE landing vs
 * strict eps-EXCLUSIVE slab fill) would refuse with IHS_PARTIAL_OVERLAP because a shared edge
 * sits on a column center. The editor mirrors the SAME column expressions (without the engine's
 * [0,nx) domain clamps — editor geometry is already clamped to the plate, and the hint is
 * advisory: "may refuse at this voxel size"). */
export type RectSlabClass = 'none' | 'inside' | 'outside' | 'partial' | 'edgeFlush';

export function classifyRectSlab(
  s: Pick<HeatSourceRect, 'x' | 'y' | 'w' | 'd'>,
  ihsBlock: IhsBlockSpec | undefined,
  voxelSize: number,
): RectSlabClass {
  if (!ihsBlock) return 'none';
  const eps = 1e-9;
  const sx0 = s.x;
  const sx1 = s.x + s.w;
  const sy0 = s.y;
  const sy1 = s.y + s.d;
  const bx0 = ihsBlock.x;
  const bx1 = ihsBlock.x + ihsBlock.w;
  const by0 = ihsBlock.y;
  const by1 = ihsBlock.y + ihsBlock.d;
  const inside = sx0 >= bx0 - eps && sx1 <= bx1 + eps && sy0 >= by0 - eps && sy1 <= by1 + eps;
  if (!inside) {
    const disjoint = sx1 <= bx0 + eps || sx0 >= bx1 - eps || sy1 <= by0 + eps || sy0 >= by1 - eps;
    return disjoint ? 'outside' : 'partial';
  }
  // Voxel-resolution containment at the current dx — the SAME expressions ihsLandingContained
  // (voxelize.ts) compares: source landing columns eps-INCLUSIVE (findLoadedCells) vs slab fill
  // columns strict eps-EXCLUSIVE (augmentGridForIhs).
  const dx = voxelSize;
  if (!(dx > 0)) return 'inside';
  const veps = 1e-9 * dx;
  const i0 = Math.ceil((s.x - veps) / dx - 0.5);
  const i1 = Math.floor((s.x + s.w + veps) / dx - 0.5);
  const j0 = Math.ceil((s.y - veps) / dx - 0.5);
  const j1 = Math.floor((s.y + s.d + veps) / dx - 0.5);
  if (i0 > i1 || j0 > j1) return 'inside'; // no loaded columns — LOAD_OUTSIDE_PLATE owns this case
  const si0 = Math.ceil((ihsBlock.x + veps) / dx - 0.5);
  const si1 = Math.floor((ihsBlock.x + ihsBlock.w - veps) / dx - 0.5);
  const sj0 = Math.ceil((ihsBlock.y + veps) / dx - 0.5);
  const sj1 = Math.floor((ihsBlock.y + ihsBlock.d - veps) / dx - 0.5);
  const contained = i0 >= si0 && i1 <= si1 && j0 >= sj0 && j1 <= sj1;
  return contained ? 'inside' : 'edgeFlush';
}

// D-E8γ-3: the D-E8-2 wetted-mode restriction is RETIRED — the meshed slab is supported in every
// wetted mode (its load-face region is adiabatic, collectBoundaryFaces baseLayers). The former
// IHS_SUPPORTED_MODES / ihsBlockSupported predicate and the UI disable-with-reason it drove are gone.

/** The footprint the IHS-block enable (or the meshed calculator) seeds: the bounding box of the
 * current sources + a 2 mm margin, clamped to the plate (so every source starts on-slab); a
 * centered default when there are no sources. Thickness defaults to 3 mm. */
export function defaultIhsBlock(
  sources: readonly HeatSourceRect[],
  plateW: number,
  plateD: number,
): IhsBlockSpec {
  const margin = 0.002;
  if (sources.length === 0) {
    const w = Math.min(0.04, plateW);
    const d = Math.min(0.04, plateD);
    return { x: (plateW - w) / 2, y: (plateD - d) / 2, w, d, thicknessMm: 3 };
  }
  let x0 = Infinity;
  let y0 = Infinity;
  let x1 = -Infinity;
  let y1 = -Infinity;
  for (const s of sources) {
    x0 = Math.min(x0, s.x);
    y0 = Math.min(y0, s.y);
    x1 = Math.max(x1, s.x + s.w);
    y1 = Math.max(y1, s.y + s.d);
  }
  const bx0 = Math.max(0, x0 - margin);
  const by0 = Math.max(0, y0 - margin);
  const bx1 = Math.min(plateW, x1 + margin);
  const by1 = Math.min(plateD, y1 + margin);
  return { x: bx0, y: by0, w: bx1 - bx0, d: by1 - by0, thicknessMm: 3 };
}

export type IhsGeomField = 'x' | 'y' | 'w' | 'd';

/** Commit a typed footprint edit (mm) to the slab, snap+clamp to the plate like withTypedGeom. */
export function withIhsBlockGeom(
  ihsBlock: IhsBlockSpec,
  field: IhsGeomField,
  valueMm: number,
  plateW: number,
  plateD: number,
): IhsBlockSpec {
  const next = { ...ihsBlock };
  const value = snapM(fromMm(valueMm));
  if (field === 'x') next.x = clamp(value, 0, Math.max(0, plateW - next.w));
  else if (field === 'y') next.y = clamp(value, 0, Math.max(0, plateD - next.d));
  else if (field === 'w') next.w = clamp(value, SNAP_M, Math.max(SNAP_M, plateW - next.x));
  else next.d = clamp(value, SNAP_M, Math.max(SNAP_M, plateD - next.y));
  return next;
}

/** Commit a slab-thickness edit (mm, min one voxel-ish floor 0.1 mm). */
export function withIhsBlockThickness(ihsBlock: IhsBlockSpec, thicknessMm: number): IhsBlockSpec {
  return { ...ihsBlock, thicknessMm: Math.max(0.1, thicknessMm) };
}

/** Center the current slab footprint on the plate without changing its size or thickness. */
export function centerIhsBlock(
  ihsBlock: IhsBlockSpec,
  plateW: number,
  plateD: number,
): IhsBlockSpec {
  return {
    ...ihsBlock,
    x: Math.max(0, (plateW - ihsBlock.w) / 2),
    y: Math.max(0, (plateD - ihsBlock.d) / 2),
  };
}

/** Rendered IHS footprint in SVG millimetres, using the same flipped-y convention as sources. */
export function ihsSvgRect(ihsBlock: IhsBlockSpec, Dmm: number): RectXYWD {
  return {
    x: toMm(ihsBlock.x),
    y: Dmm - toMm(ihsBlock.y + ihsBlock.d),
    w: Math.max(0.1, toMm(ihsBlock.w)),
    d: Math.max(0.1, toMm(ihsBlock.d)),
  };
}

/** Rendered source rectangle in SVG millimetres (including the visual floor). */
export function sourceSvgRect(source: HeatSourceRect, Dmm: number): RectXYWD {
  return {
    x: toMm(source.x),
    y: Dmm - toMm(source.y + source.d),
    w: Math.max(0.1, toMm(source.w)),
    d: Math.max(0.1, toMm(source.d)),
  };
}

// --- E7γ TEC stage (per heat source, D-E7-11) ------------------------------------------------
// A TEC rides HeatSourceRect.tec (persists by placement — the load section). Toggling it on seeds a
// default datasheet module; toggling off clears the key (canonical-absent, byte-identical). No
// solver knowledge here: the (α,R,K) derivation and the coupled solve live entirely in the engine.

/** Toggle a TEC stage on (seeded default module) or off (cleared) for one source. */
export function withToggledTec(
  sources: readonly HeatSourceRect[],
  idx: number,
  enabled: boolean,
): HeatSourceRect[] | null {
  if (idx < 0 || idx >= sources.length) return null;
  return withPatchedSource(sources, idx, {
    tec: enabled ? (sources[idx].tec ?? defaultTecStageSpec()) : undefined,
  });
}

/** Merge a partial edit into a source's TEC spec (no-op when the source carries none). */
export function withPatchedTec(
  sources: readonly HeatSourceRect[],
  idx: number,
  patch: Partial<TecStageSpec>,
): HeatSourceRect[] | null {
  if (idx < 0 || idx >= sources.length) return null;
  const current = sources[idx].tec;
  if (!current) return null;
  // `modules` set to 1 (the default) is dropped so the canonical form of the default is absent.
  const merged: TecStageSpec = { ...current, ...patch };
  if (merged.modules !== undefined && !(merged.modules > 1)) delete merged.modules;
  return withPatchedSource(sources, idx, { tec: merged });
}
