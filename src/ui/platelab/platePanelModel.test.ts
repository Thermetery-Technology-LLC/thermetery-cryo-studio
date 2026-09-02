import { readFileSync } from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { describe, expect, it } from 'vitest';
import { FLOODED_JET_COUNT_MAX, type PortRegion, type TriangleMesh } from '../../engine/types';
import {
  parseDesignFile,
  serializeDesignFile,
  type DesignSaveSnapshot,
} from '../../store/designFile';
import {
  defaultPlateChannelsUI,
  defaultPlateJetUI,
  JET_CIRCULATION_RATIO_MAX,
  JET_CIRCULATION_RATIO_MIN,
  type PlateJetUI,
} from '../../store/plateInput';
import { defaultMeshImportSettings, type MeshImportSettings } from '../../store/plateMeshState';
import {
  BATH_SELECTIONS,
  LOAD_FACE_OPTIONS,
  MESH_UNIT_OPTIONS,
  WETTED_HELP,
  WETTED_SELECT_OPTIONS,
  bathPressureFloorNote,
  channelsCardPresentation,
  defaultJetUi,
  jetCountFromField,
  jetFootprintNote,
  jetFromCycleAvailability,
  jetFromCycleDriveNote,
  JET_CR_MAX,
  JET_CR_MIN,
  plateFootprintTarget,
  WEB_MAX_SOLID_CELLS_CLAMP,
  WEB_MAX_TOTAL_CELLS_CLAMP,
  defaultPouredValue,
  estimateGridCells,
  formatCellMemory,
  formatGridCells,
  gridCellCapNote,
  isDefaultMeshImport,
  meshImportControlsDisabled,
  meshUnitFactor,
  portReadout,
  presentPlateBodyRows,
  reduceMeshImportIntent,
  reducePlateChannelsPatch,
  reducePlateControlIntent,
  savedMeshImportHint,
  wettedSelectionIntent,
  wettedSelectionValue,
  type PlateControlState,
} from './platePanelModel';

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..');

function meshImport(
  patch: Partial<MeshImportSettings> = {},
): MeshImportSettings {
  return { loadFace: '-z', center: false, hiddenBodies: [], ...patch };
}

function controlState(
  patch: Partial<Omit<PlateControlState, 'channels'>> & {
    channels?: Partial<PlateControlState['channels']>;
  } = {},
): PlateControlState {
  return {
    material: patch.material ?? { name: 'Copper', k: 390 },
    TcoolantMode: patch.TcoolantMode ?? 'fromCycle',
    wettedMode: patch.wettedMode ?? 'internalChannels',
    channels: { ...defaultPlateChannelsUI(), ...patch.channels },
  };
}

describe('Plate Geometry presentation and reducers', () => {
  it('pins unit/load-face order, labels, and unit factors', () => {
    expect(MESH_UNIT_OPTIONS.map(({ value, label }) => [value, label])).toEqual([
      ['mm', 'mm (typical CAD export)'],
      ['inch', 'inch'],
      ['m', 'm'],
    ]);
    expect(meshUnitFactor('mm')).toBe(0.001);
    expect(meshUnitFactor('inch')).toBe(0.0254);
    expect(meshUnitFactor('m')).toBe(1);
    expect(LOAD_FACE_OPTIONS).toEqual([
      ['-z', '-z — bottom, as authored'],
      ['+z', '+z — top'],
      ['-x', '-x'],
      ['+x', '+x'],
      ['-y', '-y'],
      ['+y', '+y'],
    ]);
  });

  it('derives disabled and saved-settings states byte-exactly', () => {
    const defaults = meshImport();
    expect(isDefaultMeshImport(defaults)).toBe(true);
    expect(meshImportControlsDisabled(defaults, false)).toBe(true);
    expect(savedMeshImportHint(defaults, false)).toBeNull();

    const saved = meshImport({ loadFace: '+y', center: true, hiddenBodies: [1, 4] });
    expect(isDefaultMeshImport(saved)).toBe(false);
    expect(meshImportControlsDisabled(saved, false)).toBe(false);
    expect(savedMeshImportHint(saved, false)).toBe(
      'Saved import settings (face +y, centered, 2 hidden bodies) will apply when you re-import the STL.',
    );
    expect(savedMeshImportHint(saved, true)).toBeNull();
  });

  it('preformats imported-body rows for identity-memoized renderers', () => {
    const body = (x: number): TriangleMesh => ({
      positions: new Float32Array([x, 0, 0, x + 0.001, 0, 0, x, 0.002, 0.003]),
    });
    expect(presentPlateBodyRows(null, [])).toEqual([]);
    expect(presentPlateBodyRows([body(0), body(0.01)], [1, 1])).toEqual([
      { index: 0, label: 'Body 1', visible: true, detail: '1 tris · 1 mm × 2 mm × 3 mm' },
      { index: 1, label: 'Body 2', visible: false, detail: '1 tris · 1 mm × 2 mm × 3 mm' },
    ]);
  });

  it('returns null for same choices and minimal patches for real changes', () => {
    const settings = meshImport({ hiddenBodies: [1, 4] });
    expect(reduceMeshImportIntent(settings, { kind: 'loadFace', value: '-z' })).toBeNull();
    expect(reduceMeshImportIntent(settings, { kind: 'center', value: false })).toBeNull();
    expect(
      reduceMeshImportIntent(settings, { kind: 'bodyVisible', index: 1, visible: false }),
    ).toBeNull();
    expect(
      reduceMeshImportIntent(settings, { kind: 'bodyVisible', index: 2, visible: true }),
    ).toBeNull();

    expect(reduceMeshImportIntent(settings, { kind: 'loadFace', value: '+z' })).toEqual({
      loadFace: '+z',
    });
    expect(reduceMeshImportIntent(settings, { kind: 'center', value: true })).toEqual({
      center: true,
    });
    expect(
      reduceMeshImportIntent(settings, { kind: 'bodyVisible', index: 2, visible: false }),
    ).toEqual({ hiddenBodies: [1, 4, 2] });
    expect(
      reduceMeshImportIntent(settings, { kind: 'bodyVisible', index: 1, visible: true }),
    ).toEqual({ hiddenBodies: [4] });
    expect(
      reduceMeshImportIntent(meshImport({ hiddenBodies: [1, 1, 4] }), {
        kind: 'bodyVisible',
        index: 1,
        visible: true,
      }),
    ).toEqual({ hiddenBodies: [4] });
    expect(
      reduceMeshImportIntent(settings, { kind: 'bodyVisible', index: -1, visible: false }),
    ).toBeNull();
    expect(settings.hiddenBodies).toEqual([1, 4]);
  });
});

describe('Plate Controls and Channels reducers', () => {
  it('coalesces an empty/all-same structural intent to null', () => {
    const current = controlState();
    expect(reducePlateControlIntent(current, {})).toBeNull();
    expect(
      reducePlateControlIntent(current, {
        materialKind: 'copper',
        tcoolantMode: 'fromCycle',
        wettedMode: 'internalChannels',
        channelsEnabled: false,
        channelsSource: 'fromCycle',
        channelsCorrelation: 'gungorWinterton',
      }),
    ).toBeNull();
  });

  it('reduces combined choices over current post-blur channel values without mutation', () => {
    const current = controlState({
      material: { name: 'Custom', k: 222.5 },
      channels: {
        enabled: true,
        source: 'manual',
        mdotManual: 0.123,
        inletPressureManual: 456_000,
        inletQualityManual: 0.77,
        refrigerantManual: 'R290',
      },
    });
    const next = reducePlateControlIntent(current, {
      materialKind: 'aluminum',
      tcoolantMode: 'manual',
      wettedMode: 'floodedPool',
      channelsEnabled: false,
      channelsSource: 'fromCycle',
      channelsCorrelation: 'kandlikar',
    });

    expect(next).toMatchObject({
      material: { name: 'Aluminum 6061', k: 167 },
      TcoolantMode: 'manual',
      wettedMode: 'floodedPool',
      channels: {
        enabled: false,
        source: 'fromCycle',
        correlation: 'kandlikar',
        mdotManual: 0.123,
        inletPressureManual: 456_000,
        inletQualityManual: 0.77,
        refrigerantManual: 'R290',
      },
    });
    expect(current.material).toEqual({ name: 'Custom', k: 222.5 });
    expect(current.channels).toMatchObject({ enabled: true, source: 'manual', mdotManual: 0.123 });
  });

  it('preserves conductivity when entering Custom and treats an existing custom choice as a no-op', () => {
    expect(
      reducePlateControlIntent(controlState(), { materialKind: 'custom' }),
    ).toEqual({ material: { name: 'Custom', k: 390 } });
    expect(
      reducePlateControlIntent(
        controlState({ material: { name: 'User alloy', k: 91.2 } }),
        { materialKind: 'custom' },
      ),
    ).toBeNull();
  });

  it('suppresses primitive and structurally-equal port patches', () => {
    const inlet: PortRegion = {
      shape: 'box',
      min: [0, 0, 0],
      max: [0.01, 0.02, 0.003],
    };
    const channels = { ...defaultPlateChannelsUI(), inlet, refrigerantManual: 'R134a' };
    expect(reducePlateChannelsPatch(channels, { mdotManual: channels.mdotManual })).toBeNull();
    expect(
      reducePlateChannelsPatch(channels, {
        refrigerantManual: 'R134a',
        inletPressureManual: channels.inletPressureManual,
        inletQualityManual: channels.inletQualityManual,
      }),
    ).toBeNull();
    expect(
      reducePlateChannelsPatch(channels, {
        inlet: { shape: 'box', min: [0, 0, 0], max: [0.01, 0.02, 0.003] },
      }),
    ).toBeNull();

    const changed = reducePlateChannelsPatch(channels, { mdotManual: 0.25 });
    expect(changed).toMatchObject({ mdotManual: 0.25, inlet });
    expect(changed).not.toBe(channels);
    expect(channels.mdotManual).toBe(0.005);
  });
});

describe('Plate Controls and Channels presentation', () => {
  it('pins wetted help text and grid-estimate thresholds', () => {
    expect(WETTED_HELP).toEqual({
      internalChannels:
        'Sealed internal voids (not connected to the outside) act as coolant channels.',
      allExceptBase:
        'Every exterior face except the bottom is wetted — plate flooded in a sealed housing.',
      floodedPool:
        'Flooded pool-boiling evaporator: pool-boiling below the liquid level, vapor space above.',
      bath:
        'Bath: coolant poured into a sealed interior pot cavity (LN2 pool boiling / dry-ice natural convection).',
    });
    expect(estimateGridCells(null, 0.001)).toBeNull();
    expect(estimateGridCells([[0, 0, 0], [1, 1, 1]], 0)).toBeNull();
    expect(estimateGridCells([[0, 0, 0], [0.06, 0.04, 0.01]], 0.001)).toBe(24_000);
    expect(formatGridCells(999)).toBe('999');
    expect(formatGridCells(1_000)).toBe('1 k');
    expect(formatGridCells(1_234_567)).toBe('1.23 M');
    expect(gridCellCapNote(600_000)).toBeNull();
    expect(gridCellCapNote(600_001)).toBe(' — may exceed the solid-cell solver cap');
    expect(gridCellCapNote(2_500_001)).toBe(' — exceeds the total-grid solver cap');
    // D-V4-2: a RAISED cap moves the total-grid threshold; the solid-cell note still fires below it.
    expect(gridCellCapNote(2_500_001, 8_000_000)).toBe(' — may exceed the solid-cell solver cap');
    expect(gridCellCapNote(8_000_001, 8_000_000)).toBe(' — exceeds the total-grid solver cap');
    // D-V4-7 (review MINOR-1): the solid branch tracks the ACTIVE solid cap.
    // RAISED solid cap: no over-warn for an estimate the raised cap allows.
    expect(gridCellCapNote(700_000, 2_500_000, 2_000_000)).toBeNull();
    // LOWERED solid cap: the advisory fires below the 600k default (no silent under-warn).
    expect(gridCellCapNote(500_000, 2_500_000, 100_000)).toBe(' — may exceed the solid-cell solver cap');
    // Total-cap breach still wins over the solid note regardless of the solid cap.
    expect(gridCellCapNote(2_500_001, 2_500_000, 8_000_000)).toBe(' — exceeds the total-grid solver cap');
    // D-V4-2: ~64 B/cell memory estimate (decimal MB/GB).
    expect(formatCellMemory(2_500_000)).toBe('160 MB');
    expect(formatCellMemory(8_000_000)).toBe('512 MB');
    expect(formatCellMemory(40_000_000)).toBe('2.6 GB');
    expect(WEB_MAX_TOTAL_CELLS_CLAMP).toBe(8_000_000);
    // D-V4-7: the web solid-cell field clamp preserves the shipped 600k/2.5M solid:total proportion.
    expect(WEB_MAX_SOLID_CELLS_CLAMP).toBe(2_000_000);
  });

  it('formats box/sphere ports byte-exactly', () => {
    expect(portReadout(null)).toBe('not set');
    expect(
      portReadout({ shape: 'box', min: [0, 0.001, 0.002], max: [0.003, 0.004, 0.005] }),
    ).toBe('box (0 mm, 1 mm, 2 mm) → (3 mm, 4 mm, 5 mm)');
    expect(portReadout({ shape: 'sphere', center: [0.001, 0.002, 0.003], radius: 0.004 })).toBe(
      'sphere r 4 mm @ (1 mm, 2 mm, 3 mm)',
    );
  });

  it('derives disabled, enabled, and flooded card branches without solver policy', () => {
    const disabled = defaultPlateChannelsUI();
    expect(channelsCardPresentation('internalChannels', disabled, false, false)).toEqual({
      isFlooded: false,
      isBath: false,
      isSinglePhase: false,
      isSupercritical: false,
      showMissingMeshHint: true,
      showSourceMissingHint: false,
      showChannelMarchFields: false,
      showTwoPhaseSourceFields: false,
      canAutoPropose: false,
      canClearPorts: false,
      showPortsIncompleteWarning: false,
    });

    const enabled = { ...disabled, enabled: true };
    expect(channelsCardPresentation('internalChannels', enabled, true, false)).toMatchObject({
      isFlooded: false,
      showMissingMeshHint: false,
      showSourceMissingHint: true,
      showChannelMarchFields: true,
      canAutoPropose: true,
      canClearPorts: false,
      showPortsIncompleteWarning: true,
    });

    expect(channelsCardPresentation('floodedPool', disabled, false, false)).toMatchObject({
      isFlooded: true,
      isBath: false,
      showMissingMeshHint: false,
      showSourceMissingHint: true,
      showChannelMarchFields: false,
      showPortsIncompleteWarning: false,
    });

    // Bath, like flooded, bypasses the per-channel march UI (its controls live in the Plate sim
    // panel) even with channels.enabled — no march fields, no missing-mesh/ports prompts.
    const enabledBath = { ...disabled, enabled: true };
    expect(channelsCardPresentation('bath', enabledBath, false, false)).toMatchObject({
      isFlooded: false,
      isBath: true,
      showMissingMeshHint: false,
      showChannelMarchFields: false,
      showPortsIncompleteWarning: false,
    });
  });
});

describe('E7δ bath wetted-mode selection and controls', () => {
  it('pins the wetted-mode dropdown options and labels (byte-verbatim mirror contract)', () => {
    expect(WETTED_SELECT_OPTIONS.map(([value, label]) => [value, label])).toEqual([
      ['internalChannels', 'Internal channels'],
      ['allExceptBase', 'All except base'],
      ['floodedPool', 'Flooded pool'],
      ['bathLn2', 'LN2 pot'],
      ['bathDryice', 'Dry-ice bath'],
      ['bathWater', 'Water bath'],
      ['bathNovec', 'Novec 649 bath'],
    ]);
  });

  it('maps wetted mode + bath family to the dropdown selection value', () => {
    expect(wettedSelectionValue('internalChannels', 'nucleatePool')).toBe('internalChannels');
    expect(wettedSelectionValue('floodedPool', 'naturalConvection')).toBe('floodedPool');
    expect(wettedSelectionValue('bath', 'nucleatePool')).toBe('bathLn2');
    expect(wettedSelectionValue('bath', 'naturalConvection')).toBe('bathDryice');
  });

  it('maps a dropdown selection to an intent carrying the family and its shipped fluid', () => {
    expect(wettedSelectionIntent('internalChannels')).toEqual({ wettedMode: 'internalChannels' });
    expect(wettedSelectionIntent('floodedPool')).toEqual({ wettedMode: 'floodedPool' });
    expect(wettedSelectionIntent('bathLn2')).toEqual({
      wettedMode: 'bath',
      bathFamily: 'nucleatePool',
      bathFluid: 'Nitrogen',
    });
    expect(wettedSelectionIntent('bathDryice')).toEqual({
      wettedMode: 'bath',
      bathFamily: 'naturalConvection',
      bathFluid: 'IPA',
    });
  });

  it('reduces a bath-family intent onto the channels UI and coalesces a no-op', () => {
    const current = controlState({ wettedMode: 'floodedPool' });
    const next = reducePlateControlIntent(current, wettedSelectionIntent('bathDryice'));
    expect(next).toMatchObject({
      wettedMode: 'bath',
      channels: { bathFamily: 'naturalConvection', bathFluid: 'IPA' },
    });

    const already = controlState({
      wettedMode: 'bath',
      channels: { bathFamily: 'naturalConvection', bathFluid: 'IPA' },
    });
    expect(reducePlateControlIntent(already, wettedSelectionIntent('bathDryice'))).toBeNull();
  });

  it('reseeds a sensible poured default per basis (density conversion is solver-only)', () => {
    expect(defaultPouredValue('volume')).toBe(1e-5);
    expect(defaultPouredValue('mass')).toBe(0.006);
  });
});

describe('E7β/ε Plate-Lab control additions', () => {
  const base = (): PlateControlState => ({
    material: { name: 'Copper', k: 390 },
    TcoolantMode: 'manual',
    wettedMode: 'internalChannels',
    channels: { ...defaultPlateChannelsUI(), enabled: true },
  });

  it('BATH_SELECTIONS carries the ε dielectric + water rows (one per fluid)', () => {
    expect(BATH_SELECTIONS.map((e) => [e.fluid, e.label])).toEqual([
      ['Nitrogen', 'LN2 pot'],
      ['IPA', 'Dry-ice bath'],
      ['Water', 'Water bath'],
      ['Novec649', 'Novec 649 bath'],
    ]);
    // The (family, fluid) lookup resolves each fluid to its OWN row (the regress#5 seam).
    expect(wettedSelectionValue('bath', 'nucleatePool', 'Novec649')).toBe('bathNovec');
    expect(wettedSelectionValue('bath', 'nucleatePool', 'Water')).toBe('bathWater');
    expect(wettedSelectionIntent('bathNovec')).toEqual({
      wettedMode: 'bath',
      bathFamily: 'nucleatePool',
      bathFluid: 'Novec649',
    });
  });

  it('single-phase presentation shows the sp fields and hides two-phase source fields', () => {
    const sp = channelsCardPresentation(
      'internalChannels',
      { ...defaultPlateChannelsUI(), enabled: true, phase: 'singlePhase', source: 'manual' },
      true,
      false,
    );
    expect(sp.isSinglePhase).toBe(true);
    expect(sp.showChannelMarchFields).toBe(true);
    expect(sp.showTwoPhaseSourceFields).toBe(false);
    // A single-phase march never surfaces the from-cycle "no result" hint.
    const spFromCycle = channelsCardPresentation(
      'internalChannels',
      { ...defaultPlateChannelsUI(), enabled: true, phase: 'singlePhase', source: 'fromCycle' },
      true,
      false,
    );
    expect(spFromCycle.showSourceMissingHint).toBe(false);
  });

  // Integration Part 3 (E7ζ): the third phase — sc fields shown, two-phase source fields hidden.
  it('supercritical presentation shows the sc fields and hides two-phase source fields', () => {
    const sc = channelsCardPresentation(
      'internalChannels',
      { ...defaultPlateChannelsUI(), enabled: true, phase: 'supercritical', source: 'manual' },
      true,
      false,
    );
    expect(sc.isSupercritical).toBe(true);
    expect(sc.isSinglePhase).toBe(false);
    expect(sc.showChannelMarchFields).toBe(true);
    expect(sc.showTwoPhaseSourceFields).toBe(false);
    // A supercritical march never surfaces the from-cycle "no result" hint.
    const scFromCycle = channelsCardPresentation(
      'internalChannels',
      { ...defaultPlateChannelsUI(), enabled: true, phase: 'supercritical', source: 'fromCycle' },
      true,
      false,
    );
    expect(scFromCycle.showSourceMissingHint).toBe(false);
    // The supercritical intent reduces onto the channels patch like the others.
    const intent = reducePlateControlIntent(base(), { channelsPhase: 'supercritical' });
    expect(intent?.channels?.phase).toBe('supercritical');
  });

  it('reduces the phase and bath-loop control intents onto the channels patch', () => {
    const phase = reducePlateControlIntent(base(), { channelsPhase: 'singlePhase' });
    expect(phase?.channels?.phase).toBe('singlePhase');
    const loop = reducePlateControlIntent(base(), { bathLoop: 'closed' });
    expect(loop?.channels?.bathLoop).toBe('closed');
    // A no-op intent (already the current value) returns null.
    expect(reducePlateControlIntent(base(), { channelsPhase: 'twoPhase' })).toBeNull();
  });

  it('bathPressureFloorNote flags below/near-floor pressures from the engine registry', () => {
    // Water triple point ≈ 611.657 Pa. Below ⇒ refuse copy; within 1.5× ⇒ near copy; well above ⇒ null.
    expect(bathPressureFloorNote('Water', 500)).toMatch(/cannot exist|refused/);
    expect(bathPressureFloorNote('Water', 800)).toMatch(/Near/);
    expect(bathPressureFloorNote('Water', 5000)).toBeNull();
    // An unregistered fluid has no floor recorded ⇒ no advisory.
    expect(bathPressureFloorNote('Nonesuch', 1)).toBeNull();
  });
});
// -----------------------------------------------------------------------------------------------
// E12beta jet footprint policy. Mirror of the native plate_panel_model helpers (U1, b5edda3): the
// enable seed COVERS the plate, and the only advisories are geometry the UI can see for itself.
// -----------------------------------------------------------------------------------------------
describe('E12beta jet footprint policy', () => {
  const BOUNDS: [[number, number, number], [number, number, number]] = [
    [0, 0, 0],
    [0.06, 0.06, 0.008],
  ];

  it('accepts only finite integral jet counts inside the shared authoring range', () => {
    expect(jetCountFromField(1)).toBe(1);
    expect(jetCountFromField(FLOODED_JET_COUNT_MAX)).toBe(FLOODED_JET_COUNT_MAX);
    for (const value of [
      0,
      1.5,
      FLOODED_JET_COUNT_MAX + 1,
      Number.NaN,
      Number.POSITIVE_INFINITY,
    ]) {
      expect(jetCountFromField(value)).toBeNull();
    }
  });

  it('the covering target is {0, 0, W, D}; with no bounds nothing is invented', () => {
    expect(plateFootprintTarget(BOUNDS)).toEqual({ x: 0, y: 0, w: 0.06, d: 0.06 });
    expect(plateFootprintTarget(null)).toEqual({ x: 0, y: 0, w: 0, d: 0 });
  });

  it('the enable seed is the reference array over the WHOLE plate footprint', () => {
    const seeded = defaultJetUi(BOUNDS);
    // The array itself is defaultPlateJetUI()'s (single source of truth) ...
    expect({ ...seeded, target: undefined }).toEqual({ ...defaultPlateJetUI(), target: undefined });
    // ... and only the footprint is filled in — a seed that silently buys nothing would be the
    // worst possible first impression (E3 finding F-1: five of six sub-rects were no-ops).
    expect(seeded.target).toEqual({ x: 0, y: 0, w: 0.06, d: 0.06 });
    expect(defaultJetUi(null).target).toEqual({ x: 0, y: 0, w: 0, d: 0 });
  });

  it('advises on a zero-extent footprint and on overhang, and stays SILENT on an interior sub-rect', () => {
    expect(jetFootprintNote({ x: 0, y: 0, w: 0, d: 0.06 }, BOUNDS)).toContain('no extent');
    expect(jetFootprintNote({ x: 0, y: 0, w: 0.06, d: 0 }, BOUNDS)).toContain('no extent');
    expect(jetFootprintNote({ x: 0.03, y: 0, w: 0.04, d: 0.06 }, BOUNDS)).toContain('past the plate');
    expect(jetFootprintNote({ x: -0.001, y: 0, w: 0.05, d: 0.06 }, BOUNDS)).toContain('past the plate');
    // An interior sub-rect is a LEGAL choice — the engine, not this layer, judges the array.
    expect(jetFootprintNote({ x: 0.01, y: 0.01, w: 0.02, d: 0.02 }, BOUNDS)).toBeNull();
    expect(jetFootprintNote({ x: 0, y: 0, w: 0.06, d: 0.06 }, BOUNDS)).toBeNull();
    // With no geometry there is nothing to compare against (but zero extent still advises).
    expect(jetFootprintNote({ x: 0, y: 0, w: 0.06, d: 0.06 }, null)).toBeNull();
    expect(jetFootprintNote({ x: 0, y: 0, w: 0, d: 0 }, null)).toContain('no extent');
  });

  /** A minimal design snapshot carrying one authored jet array (mirror of designFile.test.ts's). */
  const plateSnapshot = (jet: PlateJetUI): DesignSaveSnapshot => ({
    nodes: [],
    edges: [],
    ambient: { T: 298.15, relHumidity: 0.45 },
    workshop: { transforms: {}, routes: {} },
    plate: {
      material: { name: 'Copper', k: 390 },
      hCoolant: 6000,
      TcoolantMode: 'fromCycle',
      TcoolantManual: 253.15,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 0,
      voxelSize: 0.001,
      load: { sources: [{ x: 0.015, y: 0.015, w: 0.03, d: 0.03, power: 400, label: 'die' }] },
      meshName: null,
      meshImport: defaultMeshImportSettings(),
      channels: defaultPlateChannelsUI(),
      jet,
    },
  });

  it('E12eps F7: a WARNING-ONLY footprint survives save → reload as the SAME warning-only state', () => {
    // The note is an ADVISORY, not a gate: the panel keeps the array enabled and lets the user
    // save. So the loader has to give the same state back, or the advisory is a trap — the user
    // is told "the solve grants no jet credit", saves, reloads, and the whole array is GONE.
    // Before E12ε the readers rejected a zero-extent target and took the array with it.
    const authored: PlateJetUI = { ...defaultPlateJetUI(), target: { x: 0, y: 0, w: 0, d: 0.06 } };
    expect(jetFootprintNote(authored.target, BOUNDS)).toContain('no extent');

    const snap = plateSnapshot(authored);
    const json = serializeDesignFile(snap);
    const back = parseDesignFile(json);
    expect(back.ok).toBe(true);
    if (!back.ok) throw new Error(back.error);
    const reloaded = back.design.plate.values.jet;
    expect(reloaded).toEqual(authored); // the array itself is intact, not dropped
    // ... and the panel therefore renders the IDENTICAL advisory, not a vanished jet section.
    expect(jetFootprintNote(reloaded!.target, BOUNDS)).toBe(jetFootprintNote(authored.target, BOUNDS));
    // The overhang advisory round-trips the same way (it was never a rejection, and still is not).
    const over: PlateJetUI = { ...defaultPlateJetUI(), target: { x: 0.03, y: 0, w: 0.04, d: 0.06 } };
    const overBack = parseDesignFile(serializeDesignFile(plateSnapshot(over)));
    expect(overBack.ok).toBe(true);
    if (!overBack.ok) throw new Error(overBack.error);
    expect(overBack.design.plate.values.jet).toEqual(over);
    expect(jetFootprintNote(overBack.design.plate.values.jet!.target, BOUNDS)).toContain(
      'past the plate',
    );
  });
});

describe('voxel-size panel policy', () => {
  it('leaves voxel resolution unbounded in both panels and delegates safety to engine cell caps', () => {
    const web = readFileSync(
      path.join(REPO_ROOT, 'src/ui/platelab/ControlsPanel.tsx'),
      'utf8',
    );
    const webField = web.match(/<NumberField\s+value=\{voxelMm\}[\s\S]*?\/>/)?.[0];
    expect(webField).toBeDefined();
    expect(webField).not.toMatch(/\bmin=/);
    expect(webField).not.toMatch(/\bmax=/);
    expect(webField).toContain('step="any"');
    expect(web).toContain('Voxel size must be greater than 0 mm.');

    const native = readFileSync(
      path.join(REPO_ROOT, 'native/apps/cryostudio/ui/platelab/controls_panel.cpp'),
      'utf8',
    );
    const nativeField = native.match(
      /plateNumberField\(ui, "Voxel size", voxelMm,[\s\S]*?"mm"\)/,
    )?.[0];
    expect(nativeField).toBeDefined();
    expect(nativeField).toMatch(/std::nullopt,\s*std::nullopt/);
    expect(native).toContain('Voxel size must be greater than 0 mm.');
  });
});

// E12γ (R7, corrected by the E12γ review — lens 4 finding 1) the from-cycle drive's AUTHORING
// GATE. The selector may offer "From cycle" only while the run would actually route through
// runCoupledPlateSim, the only place the drive is ever resolved. The gate carries the two conjuncts
// of that routing predicate a panel can answer at authoring time (cycle-linked source AND a
// resolved pool spec); the third (compileGraph still yields a spec) keys the ADVISORY instead. This
// is the pure policy behind the <option disabled>, so the rules are testable without React.
// Mirror of the native cryostudio::ui::jetFromCycleAvailability / jetFromCycleDriveNote pins.
describe('E12gamma from-cycle drive gate', () => {
  it('enables the drive only when BOTH knowable routing conjuncts hold', () => {
    expect(jetFromCycleAvailability(true, true).enabled).toBe(true);
    // A manual pool never routes.
    expect(jetFromCycleAvailability(false, true).enabled).toBe(false);
    expect(jetFromCycleAvailability(false, false).enabled).toBe(false);
    // …and neither does a cycle-linked pool whose loop has never been solved: `input.flooded`
    // does not resolve, so runPlate's coupled branch is not taken. The pre-review gate read the
    // source alone and offered the option here — the state lens 4 recorded as the default one.
    expect(jetFromCycleAvailability(true, false).enabled).toBe(false);
  });

  it('states the modeling choices in ALL states (the honesty grammar)', () => {
    const states = [
      jetFromCycleAvailability(true, true),
      jetFromCycleAvailability(true, false),
      jetFromCycleAvailability(false, true),
    ];
    for (const a of states) {
      expect(a.tooltip.length).toBeGreaterThan(0);
      // A reader who cannot pick the option still deserves to know what it would have done.
      expect(a.tooltip).toContain('LIQUID fraction only');
      expect(a.tooltip).toContain('floor of 1');
      expect(a.tooltip).toContain('x_in');
      expect(a.tooltip).toContain('ρf(P_pool)');
    }
    // Each disabled copy says WHY, and says a DIFFERENT why — three distinct sentences.
    expect(new Set(states.map((a) => a.tooltip)).size).toBe(3);
    expect(jetFromCycleAvailability(false, true).tooltip).toContain('no solved loop');
    expect(jetFromCycleAvailability(true, false).tooltip).toContain('has not been solved yet');
  });

  it('advises on every combination the selector cannot prevent', () => {
    // (1) A hand-authored design, or a source switched after authoring.
    expect(jetFromCycleDriveNote('fromCycle', false, true, false)).toContain('fromCycleUnresolved');
    // (2) Cycle-linked but never solved — the selector now refuses this, but a loaded design can
    // still carry the drive into it.
    expect(jetFromCycleDriveNote('fromCycle', true, false, false)).toContain('fromCycleUnresolved');
    // (3) The RESIDUAL conjunct the gate cannot carry: the loop was solved, the graph changed
    // since, and the run recompiles it. `cycleResult` survives incremental graph edits, so the
    // pool spec still resolves while compileGraph may not — the mismatch state lens 4 constructed,
    // which drew no advisory at all before this fix.
    expect(jetFromCycleDriveNote('fromCycle', true, true, true)).toContain('fromCycleUnresolved');
    // All three name the ENGINE's reason, not a UI paraphrase, and all three are distinct.
    expect(
      new Set([
        jetFromCycleDriveNote('fromCycle', false, true, false),
        jetFromCycleDriveNote('fromCycle', true, false, false),
        jetFromCycleDriveNote('fromCycle', true, true, true),
      ]).size,
    ).toBe(3);
    // Silent once the run will genuinely resolve.
    expect(jetFromCycleDriveNote('fromCycle', true, true, false)).toBeNull();
    // The other two drives never draw it — a manual pool is entirely normal for them.
    expect(jetFromCycleDriveNote('nozzleVelocity', false, false, true)).toBeNull();
    expect(jetFromCycleDriveNote('volumetricFlow', false, false, true)).toBeNull();
  });

  // NOTE (E12γ review, lens 4 §5): the shared constants are NOT the mechanism — design_lower.cpp
  // hardcodes `!(cr >= 1.0) || !(cr <= 10.0)` because R1 forbids a plate->app include. THIS value
  // pin plus the readers' endpoint rows are what actually stop a one-sided widening.
  it('the CR field clamp IS the readers closed range [1, 10]', () => {
    expect([JET_CR_MIN, JET_CR_MAX]).toEqual([
      JET_CIRCULATION_RATIO_MIN,
      JET_CIRCULATION_RATIO_MAX,
    ]);
    expect([JET_CR_MIN, JET_CR_MAX]).toEqual([1, 10]);
  });

  // Neither product renders a panel in tests (no React renderer here, no ImGui harness natively),
  // so a pure-policy pin alone cannot say the PANELS use it — a hardcoded `disabled={false}` or a
  // Selectable that forgot the flag would pass everything above. These two read the panel sources
  // the way the E7δ bath string-parity gate reads its twins, and pin the wiring and the copy.
  //
  // E12γ review, lens 4 finding 2 / lens 3 finding F1: two of the original needles here were
  // VACUOUS — `ImGuiHoveredFlags_AllowWhenDisabled` (2 occurrences at the pre-arc base b89c7b5,
  // both unrelated to the jet) and `plate.channels.source == cryo::app::ChannelsSource::FromCycle`
  // (1 occurrence at b89c7b5, the E4/P3 level-from-charge read). Both were satisfied BEFORE the
  // feature existed, so the exact defects this pin names — a tooltip that never fires on a
  // disabled item, a gate reading a proxy for the pool source — were unpinned. Every needle below
  // is now a VERBATIM BLOCK anchored to an E12γ site, and every one of them is absent at b89c7b5.
  it('BOTH panels drive the option from the policy, not from a hardcoded flag', () => {
    // Whitespace-insensitive containment, the same normalization the copy-parity pin below uses:
    // these sources check out CRLF under core.autocrlf and wrap the expressions across lines.
    const norm = (text: string): string => text.replace(/[ \t\r\n]+/g, ' ');
    const web = norm(
      readFileSync(path.join(REPO_ROOT, 'src/ui/platelab/ControlsPanel.tsx'), 'utf8'),
    );
    // The panel computes BOTH knowable conjuncts of the routing predicate and hands them to the
    // policy — not the pool source alone.
    expect(web).toContain(
      norm("const jetPoolFromCycleSource = plate.channels.source === 'fromCycle';"),
    );
    expect(web).toContain(norm('const jetPoolSpecResolved = effectiveFloodedSpec() !== null;'));
    expect(web).toContain(
      norm(
        'const jetFromCycleAvail = jetFromCycleAvailability(jetPoolFromCycleSource, jetPoolSpecResolved);',
      ),
    );
    // The advisory additionally gets the residual conjunct's conservative stand-in.
    expect(web).toContain(
      norm(
        `jetFromCycleDriveNote(
        plate.jet.drive,
        jetPoolFromCycleSource,
        jetPoolSpecResolved,
        cycleStale,
      )`,
      ),
    );
    // The <option value="fromCycle"> is disabled by the policy's own `enabled`, and its title is
    // the policy's own tooltip — asserted as the whole element, so neither can be reworded away.
    expect(web).toContain(
      norm(`<option
                    value="fromCycle"
                    disabled={!jetFromCycleAvail.enabled}
                    title={jetFromCycleAvail.tooltip}
                  >`),
    );
    // …and the same copy also rides an IN-PANEL hint whenever the entry is disabled, because
    // Windows draws `<option title>` with the OS popup and does not reliably render it
    // (review lens 4 §5). Without this line the disabled honesty surface is best-effort only.
    expect(web).toContain(
      norm(`{plate.jet.drive === 'fromCycle' || !jetFromCycleAvail.enabled ? (
                  <p className="hint">{jetFromCycleAvail.tooltip}</p>
                ) : null}`),
    );

    const native = norm(
      readFileSync(
        path.join(REPO_ROOT, 'native/apps/cryostudio/ui/platelab/controls_panel.cpp'),
        'utf8',
      ),
    );
    // The native gate reads the SAME two conjuncts — asserted as the whole three-declaration
    // block, so a proxy substituted for either one fails here (the bare `plate.channels.source ==
    // …::FromCycle` substring alone did NOT, it is also the level-from-charge read at line 571).
    expect(native).toContain(
      norm(`const bool poolFromCycleSource =
            plate.channels.source == cryo::app::ChannelsSource::FromCycle;
        const bool poolSpecResolved = st.effectiveFloodedSpec().has_value();
        const cryostudio::ui::JetFromCycleAvailability fromCycleAvail =
            cryostudio::ui::jetFromCycleAvailability(poolFromCycleSource, poolSpecResolved);`),
    );
    // The ImGui entry is disabled by that same `enabled`…
    expect(native).toContain(
      norm(`fromCycleAvail.enabled ? ImGuiSelectableFlags_None
                                                       : ImGuiSelectableFlags_Disabled)`),
    );
    // …and the tooltip is attached to THAT item with the AllowWhenDisabled flag — asserted as the
    // hover-plus-SetTooltip pair, so rewriting it to the plain IsItemHovered() idiom (which never
    // fires on a disabled item) fails here. The bare flag substring did not: it is also the
    // hover idiom at lines 324 and 1034, both older than this feature.
    expect(native).toContain(
      norm(`if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("%s", fromCycleAvail.tooltip.c_str());`),
    );
    // …and the native panel draws the same in-panel hint on the same condition as the web.
    expect(native).toContain(
      norm('if (byCycle || !fromCycleAvail.enabled) hintText(fromCycleAvail.tooltip.c_str());'),
    );
    // …and hands the advisory the residual conjunct's stand-in, as the web does.
    expect(native).toContain(
      norm(`if (auto note = cryostudio::ui::jetFromCycleDriveNote(jet.drive, poolFromCycleSource,
                                                             poolSpecResolved, st.cycleStale))`),
    );
  });

  // SCOPE OF THIS GATE, recorded so its silence is not read as coverage (E12γ review, lens 4 §5):
  // it covers the six from-cycle POLICY strings and nothing else. The circulation-ratio COPY is
  // deliberately product-shaped and sits outside it — the native panel puts "Recirculating flooded
  // systems pump more liquid past the plate than the cycle evaporates" in the checkbox tooltip and
  // the floor sentence in the hint, while the web concatenates both into the unchecked hint and
  // gives the checkbox no tooltip. Content-equivalent, idiomatic to each toolkit, and NOT
  // byte-parallel; that is a choice, not drift, and this gate is not the thing that would catch it
  // if it ever became drift.
  it('the honesty copy is BYTE-IDENTICAL to the native panel model (no one-sided edit)', () => {
    // Same normalization the bath string-parity gate uses: collapse whitespace runs and remove
    // adjacent-literal concatenation joins, so a JS `+` split and a C++ juxtaposition split of the
    // same sentence compare equal.
    const norm = (text: string): string =>
      text
        .replace(/[ \t\r\n]+/g, ' ')
        .split("' + '")
        .join('')
        .split('" "')
        .join('');
    const nativeModel = norm(
      readFileSync(
        path.join(REPO_ROOT, 'native/apps/cryostudio/ui/platelab/plate_panel_model.cpp'),
        'utf8',
      ),
    );
    // All SIX honesty strings the two policies can return — three availability tooltips and three
    // advisories. A one-sided edit to any of them removes the match on the native side.
    for (const needle of [
      jetFromCycleAvailability(true, true).tooltip,
      jetFromCycleAvailability(true, false).tooltip,
      jetFromCycleAvailability(false, true).tooltip,
      jetFromCycleDriveNote('fromCycle', false, true, false)!,
      jetFromCycleDriveNote('fromCycle', true, false, false)!,
      jetFromCycleDriveNote('fromCycle', true, true, true)!,
    ]) {
      expect(
        nativeModel.includes(needle.replace(/[ \t\r\n]+/g, ' ')),
        `E12γ from-cycle copy missing from the native panel model (one-sided edit?): ${needle}`,
      ).toBe(true);
    }
  });
});
