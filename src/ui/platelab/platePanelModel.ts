/**
 * Pure presentation and intent reduction for the editable Plate Lab cards.
 *
 * React components are adapters: they read the current Zustand snapshot when an
 * event fires, reduce the intent here, and publish only a semantic change. This
 * keeps conditional-control policy independent of React event timing and mirrors
 * the native immediate-mode transaction boundary.
 */
import {
  FLOODED_JET_COUNT_MAX,
  type BathFamily,
  type BoilingCorrelation,
  type ChannelPhase,
  type FloodedJetTarget,
  type PortRegion,
  type TriangleMesh,
  type WettedMode,
} from '../../engine/types';
import { meshBounds } from '../../engine/plate/stl';
import {
  BATH_NEAR_FLOOR_RATIO,
  bathFluidFloorPa,
  bathPressureFloorVerdict,
} from '../../engine/plate/bath/fluids';
import {
  MAX_SOLID_CELLS,
  MAX_TOTAL_CELLS,
  voxelGridEstimate,
} from '../../engine/plate/voxelize';
import {
  plateMaterialForKind,
  plateMaterialKind,
  type PlateMaterialKind,
} from '../../domain/plate/materialPresets';
import {
  defaultPlateJetUI,
  JET_CIRCULATION_RATIO_MAX,
  JET_CIRCULATION_RATIO_MIN,
  type PlateChannelsUI,
  type PlateInputState,
  type PlateJetDrive,
  type PlateJetUI,
} from '../../store/plateInput';
import type { LoadFace, MeshImportSettings } from '../../store/plateMeshState';
import { fmt, fmtMm } from '../units';

export type MeshUnit = 'mm' | 'inch' | 'm';

export const MESH_UNIT_OPTIONS = [
  { value: 'mm', label: 'mm (typical CAD export)', factor: 0.001 },
  { value: 'inch', label: 'inch', factor: 0.0254 },
  { value: 'm', label: 'm', factor: 1 },
] as const satisfies readonly { value: MeshUnit; label: string; factor: number }[];

/** Load-face options; labels are pinned as part of the mirrored UI contract. */
export const LOAD_FACE_OPTIONS = [
  ['-z', '-z — bottom, as authored'],
  ['+z', '+z — top'],
  ['-x', '-x'],
  ['+x', '+x'],
  ['-y', '-y'],
  ['+y', '+y'],
] as const satisfies readonly (readonly [LoadFace, string])[];

export function meshUnitFactor(unit: MeshUnit): number {
  return MESH_UNIT_OPTIONS.find((option) => option.value === unit)?.factor ?? 1;
}

export function isDefaultMeshImport(settings: MeshImportSettings): boolean {
  return (
    settings.loadFace === '-z' && !settings.center && settings.hiddenBodies.length === 0
  );
}

/** Nothing is transformable until an import exists or saved non-default settings were adopted. */
export function meshImportControlsDisabled(
  settings: MeshImportSettings,
  hasRawImport: boolean,
): boolean {
  return !hasRawImport && isDefaultMeshImport(settings);
}

export function savedMeshImportHint(
  settings: MeshImportSettings,
  hasRawImport: boolean,
): string | null {
  if (hasRawImport || isDefaultMeshImport(settings)) return null;
  return (
    `Saved import settings (face ${settings.loadFace}` +
    `${settings.center ? ', centered' : ''}` +
    `${settings.hiddenBodies.length > 0 ? `, ${settings.hiddenBodies.length} hidden bodies` : ''}` +
    `) will apply when you re-import the STL.`
  );
}

export interface PlateBodyPresentationRow {
  index: number;
  label: string;
  visible: boolean;
  detail: string;
}

/** Preformat imported-body metadata; callers memoize by body/hidden-list identity. */
export function presentPlateBodyRows(
  bodies: readonly TriangleMesh[] | null,
  hiddenBodies: readonly number[],
): PlateBodyPresentationRow[] {
  if (!bodies) return [];
  const hidden = new Set(hiddenBodies);
  return bodies.map((body, index) => {
    const bounds = meshBounds(body);
    return {
      index,
      label: `Body ${index + 1}`,
      visible: !hidden.has(index),
      detail:
        `${fmt(body.positions.length / 9, 0)} tris · ` +
        `${fmtMm(bounds.max[0] - bounds.min[0])} × ` +
        `${fmtMm(bounds.max[1] - bounds.min[1])} × ${fmtMm(bounds.max[2] - bounds.min[2])}`,
    };
  });
}

export type MeshImportIntent =
  | { kind: 'loadFace'; value: LoadFace }
  | { kind: 'center'; value: boolean }
  | { kind: 'bodyVisible'; index: number; visible: boolean };

/** Return the smallest store patch, or null when the requested choice is already effective. */
export function reduceMeshImportIntent(
  settings: MeshImportSettings,
  intent: MeshImportIntent,
): Partial<MeshImportSettings> | null {
  switch (intent.kind) {
    case 'loadFace':
      return intent.value === settings.loadFace ? null : { loadFace: intent.value };
    case 'center':
      return intent.value === settings.center ? null : { center: intent.value };
    case 'bodyVisible': {
      if (!Number.isInteger(intent.index) || intent.index < 0) return null;
      const hidden = settings.hiddenBodies.includes(intent.index);
      if (intent.visible === !hidden) return null;
      return {
        hiddenBodies: intent.visible
          ? settings.hiddenBodies.filter((index) => index !== intent.index)
          : [...settings.hiddenBodies, intent.index],
      };
    }
  }
}

export const WETTED_HELP: Record<WettedMode, string> = {
  internalChannels:
    'Sealed internal voids (not connected to the outside) act as coolant channels.',
  allExceptBase:
    'Every exterior face except the bottom is wetted — plate flooded in a sealed housing.',
  floodedPool:
    'Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor space above.',
  bath:
    'Bath: coolant poured into a sealed interior pot cavity (LN2 pool boiling / dry-ice natural convection).',
};

/**
 * The wetted-surfaces selector value. The two bath families (E7δ) surface as distinct dropdown
 * entries even though both map to wettedMode 'bath' — 'bathLn2' ⇒ nucleatePool (Nitrogen) and
 * 'bathDryice' ⇒ naturalConvection (IPA). Non-bath entries pass through the WettedMode value.
 */
export type WettedSelection =
  | 'internalChannels'
  | 'allExceptBase'
  | 'floodedPool'
  | 'bathLn2'
  | 'bathDryice'
  | 'bathWater'
  | 'bathNovec';

/** One dropdown row per shipped (family, fluid) bath configuration. */
interface BathSelectionEntry {
  readonly selection: WettedSelection;
  readonly label: string;
  readonly family: BathFamily;
  readonly fluid: string;
}

/**
 * The bath-selection registry — the SINGLE, engine-mirrored seam the E7ε lane extends when it adds
 * immersion fluids (Novec / FC-72 / water). Adding a bath configuration is ONE new row here (both
 * engines mirror this table); every selector below derives from it instead of a hardcoded binary
 * (regress#5). v1 ships one fluid per family, so `wettedSelectionValue` can resolve a bare family
 * to its row — but the lookup ALSO keys on `fluid` (pass `bathFluid`), so the moment ε lands a
 * SECOND fluid in a family it resolves to its OWN row rather than falling through to the family's
 * first entry (the exact bug this refactor forecloses). The `native controls_panel.cpp` kBathSelections
 * table is the byte-twin.
 */
export const BATH_SELECTIONS: readonly BathSelectionEntry[] = [
  { selection: 'bathLn2', label: 'LN2 pot', family: 'nucleatePool', fluid: 'Nitrogen' },
  { selection: 'bathDryice', label: 'Dry-ice bath', family: 'naturalConvection', fluid: 'IPA' },
  // E7ε (D-E7-22/23): two-phase immersion dielectric + water pools (nucleatePool). One row per
  // (family, fluid) — `fluid` keys the engine BATH_FLUIDS registry (label / floor / film-boiling).
  { selection: 'bathWater', label: 'Water bath', family: 'nucleatePool', fluid: 'Water' },
  { selection: 'bathNovec', label: 'Novec 649 bath', family: 'nucleatePool', fluid: 'Novec649' },
];

/** Non-bath wetted modes as dropdown rows; the bath rows are appended from BATH_SELECTIONS. */
const NON_BATH_OPTIONS: readonly (readonly [WettedSelection, string])[] = [
  ['internalChannels', 'Internal channels'],
  ['allExceptBase', 'All except base'],
  ['floodedPool', 'Flooded pool'],
];

/** Dropdown options in display order; labels are the byte-verbatim mirrored UI contract. */
export const WETTED_SELECT_OPTIONS: readonly (readonly [WettedSelection, string])[] = [
  ...NON_BATH_OPTIONS,
  ...BATH_SELECTIONS.map((entry) => [entry.selection, entry.label] as const),
];

/**
 * Current wetted mode (+ bath family/fluid) → the dropdown selection value. Keys on the (family,
 * fluid) pair against BATH_SELECTIONS; `bathFluid` is optional for the ε seam — omitted, it falls
 * back to the family's first row, exact under v1's one-fluid-per-family invariant.
 */
export function wettedSelectionValue(
  wettedMode: WettedMode,
  bathFamily: BathFamily,
  bathFluid?: string,
): WettedSelection {
  if (wettedMode !== 'bath') return wettedMode;
  const exact =
    bathFluid !== undefined
      ? BATH_SELECTIONS.find((entry) => entry.family === bathFamily && entry.fluid === bathFluid)
      : undefined;
  const entry =
    exact ?? BATH_SELECTIONS.find((entry) => entry.family === bathFamily) ?? BATH_SELECTIONS[0];
  return entry.selection;
}

/**
 * A dropdown selection → the control intent. The bath entries carry the family AND its shipped
 * fluid from the registry (v1 pins one fluid per family — Nitrogen for the LN2 pot, IPA for the
 * dry-ice bath); ε adds a row to BATH_SELECTIONS and this resolves it with no code change.
 */
export function wettedSelectionIntent(selection: WettedSelection): PlateControlIntent {
  const bath = BATH_SELECTIONS.find((entry) => entry.selection === selection);
  if (bath) return { wettedMode: 'bath', bathFamily: bath.family, bathFluid: bath.fluid };
  // Not a bath selection ⇒ the remaining WettedSelection values ('internalChannels' /
  // 'allExceptBase' / 'floodedPool') are exactly the non-bath WettedMode values.
  return { wettedMode: selection as WettedMode };
}

export interface PlateControlIntent {
  materialKind?: PlateMaterialKind;
  tcoolantMode?: PlateInputState['TcoolantMode'];
  wettedMode?: WettedMode;
  channelsEnabled?: boolean;
  channelsSource?: PlateChannelsUI['source'];
  channelsCorrelation?: BoilingCorrelation;
  /** E7β: two-phase ↔ single-phase waterblock discriminant. */
  channelsPhase?: ChannelPhase;
  bathFamily?: BathFamily;
  bathFluid?: string;
  /** E7ε: bath vapor-loop open ↔ closed. */
  bathLoop?: 'open' | 'closed';
}

export type PlateControlState = Pick<
  PlateInputState,
  'material' | 'TcoolantMode' | 'wettedMode' | 'channels'
>;

export type PlateControlPatch = Partial<PlateControlState>;

function samePortRegion(a: PortRegion | null, b: PortRegion | null): boolean {
  if (a === b) return true;
  if (!a || !b || a.shape !== b.shape) return false;
  if (a.shape === 'box' && b.shape === 'box') {
    return a.min.every((value, axis) => Object.is(value, b.min[axis])) &&
      a.max.every((value, axis) => Object.is(value, b.max[axis]));
  }
  if (a.shape === 'sphere' && b.shape === 'sphere') {
    return Object.is(a.radius, b.radius) &&
      a.center.every((value, axis) => Object.is(value, b.center[axis]));
  }
  return false;
}

function sameChannels(a: PlateChannelsUI, b: PlateChannelsUI): boolean {
  return (
    a.enabled === b.enabled &&
    a.source === b.source &&
    a.refrigerantManual === b.refrigerantManual &&
    Object.is(a.mdotManual, b.mdotManual) &&
    Object.is(a.inletPressureManual, b.inletPressureManual) &&
    Object.is(a.inletQualityManual, b.inletQualityManual) &&
    samePortRegion(a.inlet, b.inlet) &&
    samePortRegion(a.outlet, b.outlet) &&
    a.correlation === b.correlation &&
    a.phase === b.phase &&
    Object.is(a.inletTemperature, b.inletTemperature) &&
    a.bathLoop === b.bathLoop &&
    a.bathFamily === b.bathFamily &&
    a.bathFluid === b.bathFluid &&
    Object.is(a.bathPressure, b.bathPressure) &&
    Object.is(a.bathTemp, b.bathTemp) &&
    a.bathPouredBasis === b.bathPouredBasis &&
    Object.is(a.bathPouredValue, b.bathPouredValue) &&
    samePortRegion(a.bathSeal, b.bathSeal)
  );
}

/**
 * Merge a channel edit over the current post-blur value. Structural equality for
 * ports prevents repeated Auto-propose from invalidating an otherwise unchanged run.
 */
export function reducePlateChannelsPatch(
  channels: PlateChannelsUI,
  patch: Partial<PlateChannelsUI>,
): PlateChannelsUI | null {
  const next = { ...channels, ...patch };
  return sameChannels(channels, next) ? null : next;
}

/**
 * Apply conditional control choices to the current post-blur state. The returned
 * patch is null for an empty/same-choice intent and preserves every unmentioned
 * channel field from the current snapshot.
 */
export function reducePlateControlIntent(
  state: PlateControlState,
  intent: PlateControlIntent,
): PlateControlPatch | null {
  const patch: PlateControlPatch = {};
  let changed = false;

  if (
    intent.materialKind !== undefined &&
    intent.materialKind !== plateMaterialKind(state.material)
  ) {
    patch.material = plateMaterialForKind(intent.materialKind, state.material.k);
    changed = true;
  }
  if (intent.tcoolantMode !== undefined && intent.tcoolantMode !== state.TcoolantMode) {
    patch.TcoolantMode = intent.tcoolantMode;
    changed = true;
  }
  if (intent.wettedMode !== undefined && intent.wettedMode !== state.wettedMode) {
    patch.wettedMode = intent.wettedMode;
    changed = true;
  }

  const channelPatch: Partial<PlateChannelsUI> = {};
  if (intent.channelsEnabled !== undefined) channelPatch.enabled = intent.channelsEnabled;
  if (intent.channelsSource !== undefined) channelPatch.source = intent.channelsSource;
  if (intent.channelsCorrelation !== undefined) {
    channelPatch.correlation = intent.channelsCorrelation;
  }
  if (intent.channelsPhase !== undefined) channelPatch.phase = intent.channelsPhase;
  if (intent.bathFamily !== undefined) channelPatch.bathFamily = intent.bathFamily;
  if (intent.bathFluid !== undefined) channelPatch.bathFluid = intent.bathFluid;
  if (intent.bathLoop !== undefined) channelPatch.bathLoop = intent.bathLoop;
  const channels = reducePlateChannelsPatch(state.channels, channelPatch);
  if (channels) {
    patch.channels = channels;
    changed = true;
  }

  return changed ? patch : null;
}

type PlateBounds = readonly [
  readonly [number, number, number],
  readonly [number, number, number],
];

export function estimateGridCells(bounds: PlateBounds | null, voxelSize: number): number | null {
  if (!bounds || !(voxelSize > 0)) return null;
  return voxelGridEstimate(
    [
      bounds[1][0] - bounds[0][0],
      bounds[1][1] - bounds[0][1],
      bounds[1][2] - bounds[0][2],
    ],
    voxelSize,
  ).total;
}

export function formatGridCells(count: number): string {
  if (count >= 1e6) return `${fmt(count / 1e6, 2)} M`;
  if (count >= 1e3) return `${fmt(count / 1e3, 0)} k`;
  return fmt(count, 0);
}

/**
 * D-V4-2: the web Grid-cell-cap UI FIELD clamp (8,000,000). DELIBERATELY below the native clamp
 * (which is the structural ceiling) — the single-threaded WASM32 browser worker's memory + latency
 * budget is tighter than the native app's. This is the repo's first same-field-different-clamp
 * divergence (recorded in docs/PLAN-v0.4-batch.md). The ENGINE honors any value identically; only
 * this UI field limit diverges. A loaded design above it still runs (the panel shows a caution).
 */
export const WEB_MAX_TOTAL_CELLS_CLAMP = 8_000_000;

/**
 * D-V4-7: the web Solid-cell-cap UI FIELD clamp (2,000,000). DELIBERATELY below the native clamp
 * (the structural ceiling), preserving the shipped 600k/2.5M solid:total proportion: the
 * single-threaded WASM32 worker's per-solve latency (solid cells are the CG unknowns; the E1/E4
 * outer loops and solve-for bisection multiply the cost) is tighter than the native app's. Same
 * same-field-different-clamp divergence D-V4-2 recorded. The ENGINE honors any value identically;
 * only this UI field limit diverges. A loaded design above it still runs (the panel shows a caution).
 */
export const WEB_MAX_SOLID_CELLS_CLAMP = 2_000_000;

/** D-V4-2: approximate solver working-set memory for `cells` at ~64 B/cell (decimal MB/GB). */
export function formatCellMemory(cells: number): string {
  const bytes = cells * 64;
  return bytes >= 1e9 ? `${fmt(bytes / 1e9, 1)} GB` : `${fmt(bytes / 1e6, 0)} MB`;
}

/**
 * D-V4-2/D-V4-7: `cap` (default 2.5M) is the ACTIVE total-cell cap and `solidCap` (default 600k)
 * the ACTIVE solid-cell cap (override or the engine default). Both branches track the user's caps
 * (D-V4-7 review MINOR-1: a raised solid cap must not over-warn, a lowered one must not stay
 * silent). `count` is the TOTAL bounding-box estimate — an upper bound on the solid count — so the
 * solid branch stays a soft "may".
 */
export function gridCellCapNote(
  count: number,
  cap: number = MAX_TOTAL_CELLS,
  solidCap: number = MAX_SOLID_CELLS,
): string | null {
  if (count > cap) return ' — exceeds the total-grid solver cap';
  if (count > solidCap) return ' — may exceed the solid-cell solver cap';
  return null;
}

/** g/s → kg/s (units.ts intentionally exposes only the SI→display direction). */
export const fromGs = (gramsPerSecond: number): number => gramsPerSecond / 1e3;

/** One-line millimetre readout of a port region in plate-local coordinates. */
export function portReadout(region: PortRegion | null): string {
  if (!region) return 'not set';
  if (region.shape === 'box') {
    const [x0, y0, z0] = region.min;
    const [x1, y1, z1] = region.max;
    return `box (${fmtMm(x0, 1)}, ${fmtMm(y0, 1)}, ${fmtMm(z0, 1)}) → (${fmtMm(x1, 1)}, ${fmtMm(y1, 1)}, ${fmtMm(z1, 1)})`;
  }
  const [cx, cy, cz] = region.center;
  return `sphere r ${fmtMm(region.radius, 1)} @ (${fmtMm(cx, 1)}, ${fmtMm(cy, 1)}, ${fmtMm(cz, 1)})`;
}

export interface ChannelsCardPresentation {
  isFlooded: boolean;
  /** E7δ: bath mode also bypasses the E1 per-channel march (its controls live in the Plate sim panel). */
  isBath: boolean;
  /** E7β: the enabled channels ran the single-phase (fixed-Water) waterblock march, not two-phase. */
  isSinglePhase: boolean;
  /** E7ζ: the enabled channels ran the supercritical (fixed-CO₂, EXPERIMENTAL) Jackson march. */
  isSupercritical: boolean;
  showMissingMeshHint: boolean;
  showSourceMissingHint: boolean;
  showChannelMarchFields: boolean;
  /** Two-phase manual source fields (refrigerant/ṁ/pressure/quality) — hidden in single-phase and supercritical. */
  showTwoPhaseSourceFields: boolean;
  canAutoPropose: boolean;
  canClearPorts: boolean;
  showPortsIncompleteWarning: boolean;
}

export function channelsCardPresentation(
  wettedMode: WettedMode,
  channels: PlateChannelsUI,
  hasMesh: boolean,
  hasCycle: boolean,
): ChannelsCardPresentation {
  const isFlooded = wettedMode === 'floodedPool';
  const isBath = wettedMode === 'bath';
  const isSinglePhase = channels.phase === 'singlePhase';
  // E7ζ (integration Part 3): the third phase — fixed CO₂ + inlet T/ṁ/operating P, EXPERIMENTAL.
  const isSupercritical = channels.phase === 'supercritical';
  // Bath, like flooded, replaces the per-channel march — the card mounts none of its march UI.
  const marchBypassed = isFlooded || isBath;
  const sourceFieldsMounted = isFlooded || channels.enabled;
  return {
    isFlooded,
    isBath,
    isSinglePhase,
    isSupercritical,
    showMissingMeshHint: !marchBypassed && !hasMesh,
    // Single-phase/supercritical drive off a fixed fluid + inlet temperature (no cycle source), so
    // the cycle "no result" hint only applies to the two-phase from-cycle path.
    showSourceMissingHint:
      sourceFieldsMounted &&
      !isSinglePhase &&
      !isSupercritical &&
      channels.source === 'fromCycle' &&
      !hasCycle,
    showChannelMarchFields: !marchBypassed && channels.enabled,
    showTwoPhaseSourceFields:
      !marchBypassed &&
      channels.enabled &&
      !isSinglePhase &&
      !isSupercritical &&
      channels.source === 'manual',
    canAutoPropose: hasMesh,
    canClearPorts: channels.inlet !== null || channels.outlet !== null,
    showPortsIncompleteWarning:
      !marchBypassed &&
      channels.enabled &&
      hasMesh &&
      (channels.inlet === null || channels.outlet === null),
  };
}

/**
 * E7ε per-fluid pressure-floor advisory for the bath pressure field (nucleatePool). Uses the engine
 * BATH_FLUIDS registry (imported constants — no solver knowledge here): below the triple/band floor
 * the pool cannot exist and the engine refuses (BATH_BELOW_FLUID_FLOOR); within a margin of it the
 * result is near-floor (BATH_NEAR_FLUID_FLOOR). Returns null when the pressure is comfortably above.
 */
export function bathPressureFloorNote(fluid: string, pressurePa: number): string | null {
  const verdict = bathPressureFloorVerdict(fluid, pressurePa);
  if (verdict === 'ok') return null;
  const floorKpa = fmt(bathFluidFloorPa(fluid) / 1000, 2);
  if (verdict === 'below') {
    return `Below the ${floorKpa} kPa floor for this fluid — the pool cannot exist and the solve is refused.`;
  }
  const nearKpa = fmt((bathFluidFloorPa(fluid) * BATH_NEAR_FLOOR_RATIO) / 1000, 2);
  return `Near the ${floorKpa} kPa floor (within ${nearKpa} kPa) — properties are least reliable here.`;
}

/**
 * The default poured amount (SI: m³ for 'volume', kg for 'mass') seeded when the basis toggles —
 * converting between mass and volume needs the fluid density (solver knowledge, not a UI concern),
 * so a basis switch reseeds a sensible default rather than silently mis-scaling the value.
 */
export function defaultPouredValue(basis: 'volume' | 'mass'): number {
  return basis === 'mass' ? 0.006 : 1e-5;
}
// --- E12beta jet-impingement footprint policy (pure; the twin of the native plate_panel_model) ---

/**
 * Validate a committed jet-count field before it enters UI state. NumberField already clamps the
 * visible field, but this pure boundary keeps fractional or non-finite values from reaching the
 * store and mirrors the checked conversion in the native panel.
 */
export function jetCountFromField(value: number): number | null {
  return Number.isFinite(value) &&
    Number.isSafeInteger(value) &&
    value >= 1 &&
    value <= FLOODED_JET_COUNT_MAX
    ? value
    : null;
}

/**
 * The plate's own footprint as a jet target rect (plate-local meters, the HeatSourceRect
 * convention: the mesh-bbox MIN corner is the origin, so a full cover always starts at 0). No
 * bounds ⇒ a ZERO rect: with no geometry the UI invents nothing.
 */
export function plateFootprintTarget(
  bounds: [[number, number, number], [number, number, number]] | null,
): FloodedJetTarget {
  if (!bounds) return { x: 0, y: 0, w: 0, d: 0 };
  const w = bounds[1][0] - bounds[0][0];
  const d = bounds[1][1] - bounds[0][1];
  return { x: 0, y: 0, w: w > 0 ? w : 0, d: d > 0 ? d : 0 };
}

/**
 * The array the "enable" toggle seeds: `defaultPlateJetUI()`'s own values (single source of truth
 * — E1's reference array at 1 m/s) with the footprint COVERING the plate. The full cover is
 * deliberate, not lazy: E3's reconnaissance finding F-1 showed that on a symmetric rig the peak
 * submerged-face flux is attained on several faces at once, so five of six candidate sub-rect
 * footprints were provable no-ops there. A seed that silently buys nothing is the worst possible
 * first impression of a feature; a covering footprint always contains the peak family.
 */
export function defaultJetUi(
  bounds: [[number, number, number], [number, number, number]] | null,
): PlateJetUI {
  return { ...defaultPlateJetUI(), target: plateFootprintTarget(bounds) };
}

/**
 * The only jet GEOMETRY validation this layer does: geometry the UI can see for itself. A zero-extent
 * footprint stamps no face (so the engine would correctly grant nothing), and a footprint reaching
 * past the plate only counts where it overlaps. It does NOT check the jet envelope — the transfer
 * bands, the hard drops (footprintSpan included), the cap or the floor are the ENGINE's, and they
 * already reach the user as JET_CHF_DROPPED / _TRANSFER / _CAPPED / _FLOORED / _OVERRIDE. An
 * INTERIOR sub-rect draws no advisory: that is a legal choice.
 */
export function jetFootprintNote(
  target: FloodedJetTarget,
  bounds: [[number, number, number], [number, number, number]] | null,
): string | null {
  if (!(target.w > 0) || !(target.d > 0)) {
    return 'The footprint has no extent — no face is inside it, so the solve grants no jet credit.';
  }
  if (!bounds) return null; // nothing to compare against
  const full = plateFootprintTarget(bounds);
  if (target.x < 0 || target.y < 0 || target.x + target.w > full.w || target.y + target.d > full.d) {
    return 'The footprint reaches past the plate — only the part over the plate can carry credit.';
  }
  return null;
}

/** E12γ (R7): whether the "From cycle" drive can be AUTHORED, and what the panel says either way. */
export interface JetFromCycleAvailability {
  enabled: boolean;
  tooltip: string;
}

/**
 * E12γ (R7, corrected by the E12γ review — lens 4 finding 1): the from-cycle drive's authoring
 * gate. The run resolves the drive only inside `runCoupledPlateSim`, and `runPlate` routes there on
 * a THREE-conjunct predicate (plateSlice.ts): the pool source is cycle-linked, `input.flooded`
 * RESOLVED (which on this source branch means a solved `loops[0]`), and `compileGraph` yields a
 * spec at submit time.
 *
 * Two of those three are knowable while the panel is being authored and are what this gate tracks:
 * `poolFromCycleSource` and `poolSpecResolved`. (`wettedMode === 'floodedPool'` is the fourth and
 * is structural — the jet group renders only inside that branch.) The third — does the graph still
 * compile RIGHT NOW — cannot be known at authoring time without compiling on every keystroke, so it
 * is NOT a gate conjunct; it keys the advisory instead (`jetFromCycleDriveNote`, which takes the
 * conservative `cycleGraphStale` signal the store already maintains). The engine's
 * `fromCycleUnresolved` hard drop stays the backstop under all of it.
 *
 * The original R7 gate read `poolFromCycleSource` alone and its doc claimed to be "the SAME
 * predicate that routes the run" — the review refuted that: a cycle-linked pool with no cycle ever
 * solved offered the option, and a graph broken after a solve offered it with no advisory at all.
 *
 * `tooltip` is present in ALL states and states the modeling choice in one sentence (the liquid
 * fraction only; the circulation ratio's direct-fed floor of 1), because a reader who cannot pick
 * the option still deserves to know what it would have done. Mirror of the native
 * `cryostudio::ui::jetFromCycleAvailability` (plate_panel_model.cpp), copy for copy.
 */
export function jetFromCycleAvailability(
  poolFromCycleSource: boolean,
  poolSpecResolved: boolean,
): JetFromCycleAvailability {
  if (!poolFromCycleSource) {
    return {
      enabled: false,
      tooltip:
        'Needs a cycle-linked pool: the flow would be resolved as Q = ṁ(1 − x_in)·CR / ρf(P_pool) — ' +
        'the LIQUID fraction only, at the direct-fed circulation-ratio floor of 1 — and a manual ' +
        'pool has no solved loop to read ṁ and x_in from.',
    };
  }
  if (!poolSpecResolved) {
    return {
      enabled: false,
      tooltip:
        'Needs a SOLVED cycle: the flow would be resolved as Q = ṁ(1 − x_in)·CR / ρf(P_pool) — ' +
        'the LIQUID fraction only, at the direct-fed circulation-ratio floor of 1 — and this pool ' +
        'is cycle-linked but its loop has not been solved yet, so there is no ṁ or x_in to read.',
    };
  }
  return {
    enabled: true,
    tooltip:
      'Resolves the array-total flow from the solved cycle as Q = ṁ(1 − x_in)·CR / ρf(P_pool) — ' +
      'the LIQUID fraction only, since flash gas does not pass the nozzles, with the circulation ' +
      'ratio at its direct-fed floor of 1 unless you set one.',
  };
}

/**
 * E12γ (R7, corrected by the E12γ review — lens 4 finding 1): the advisory for a design whose jet
 * is already from-cycle driven while the run would NOT resolve it. Three reachable causes, one
 * clause each, and every one of them names the engine's own reason so the pre-solve sentence and
 * the post-solve warning agree:
 *
 *  1. the pool source is manual — a hand-authored design, or a source switched after authoring;
 *  2. the source is cycle-linked but no loop has been solved yet — the state the gate used to
 *     offer the option in;
 *  3. the loop WAS solved and the graph has changed since — `cycleResult` survives incremental
 *     graph edits by design, so `input.flooded` still resolves while `compileGraph` may no longer
 *     produce a spec. This is the residual conjunct the gate cannot carry (see
 *     `jetFromCycleAvailability`); `cycleGraphStale` is a deliberate over-approximation of it (an
 *     edit that still compiles also raises it), which is the right direction for an ADVISORY and
 *     the wrong one for an enable gate.
 *
 * null in every other combination. The engine's `fromCycleUnresolved` hard drop remains the
 * backstop; this note says the same thing BEFORE the solve rather than instead of it. Mirror of the
 * native `jetFromCycleDriveNote`.
 */
export function jetFromCycleDriveNote(
  drive: PlateJetDrive,
  poolFromCycleSource: boolean,
  poolSpecResolved: boolean,
  cycleGraphStale: boolean,
): string | null {
  if (drive !== 'fromCycle') return null;
  if (!poolFromCycleSource) {
    return (
      'This jet is driven from the cycle, but the pool source is manual — there is no solved loop to ' +
      'resolve the flow from, so the solve will refuse the credit (fromCycleUnresolved).'
    );
  }
  if (!poolSpecResolved) {
    return (
      'This jet is driven from the cycle, but the linked loop has not been solved yet — there is no ' +
      'solved loop to resolve the flow from, so the solve will refuse the credit ' +
      '(fromCycleUnresolved). Solve the cycle first.'
    );
  }
  if (cycleGraphStale) {
    return (
      'This jet is driven from the cycle, but the graph has changed since the loop was solved — the ' +
      'run recompiles it, and if it no longer compiles the plate solves on its own and refuses the ' +
      'credit (fromCycleUnresolved). Re-solve the cycle to be sure.'
    );
  }
  return null;
}

/**
 * E12γ (R7): the circulation-ratio field's clamp, re-exported from the store constants so the UI
 * widget and this side's design reader share one range.
 *
 * WHAT ACTUALLY HOLDS THE RANGE TOGETHER (E12γ review, lens 4 §5). It is NOT "shared constants, so
 * a one-sided widening cannot happen": `native/libs/plate/src/design_lower.cpp` — one of the three
 * readers — HARDCODES `!(cr >= 1.0) || !(cr <= 10.0)`, because R1's layering forbids a plate->app
 * include and it therefore cannot see `cryo::app::kJetCirculationRatioMin/Max` at all. The
 * protection is real but it is made of two other things: the VALUE PIN in
 * plate_panel_model_test.cpp / platePanelModel.test.ts (the constants equal 1 and 10 literally),
 * and the readers' malformed-parity tables, whose endpoint rows pin CR = 1 and CR = 10 ACCEPTED
 * and CR just outside REFUSED on every reader. A one-sided widening shows up there.
 */
export const JET_CR_MIN = JET_CIRCULATION_RATIO_MIN;
export const JET_CR_MAX = JET_CIRCULATION_RATIO_MAX;
