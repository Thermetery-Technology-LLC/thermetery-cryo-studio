import { describe, expect, it } from 'vitest';

import type {
  LoopResult,
  PortRegion,
  StatePoint,
  SystemResult,
  TriangleMesh,
} from '../engine/types';
import { defaultPartData, type PartNode } from './graphTypes';
import {
  defaultPlateJetUI,
  defaultSolveForUiState,
  derivePlateInput,
  lowerJetUi,
  selectEffectiveBathSpec,
  selectEffectiveChannelSpec,
  selectEffectiveFloodedSpec,
  selectEffectiveSolveFor,
  selectTotalLoad,
  solveForSourceLabels,
  type PlateChannelsUI,
  type PlateInputState,
  type PlateJetUI,
  type PlateSelectorState,
} from './plateInput';

const MESH: TriangleMesh = {
  positions: new Float32Array([0, 0, 0, 0.01, 0, 0, 0, 0.01, 0]),
};
const MATERIAL = { name: 'Test copper', k: 321 };
const LOAD = {
  sources: [
    { x: 0, y: 0, w: 0.01, d: 0.01, power: 100, label: 'plain' },
    {
      x: 0.01,
      y: 0,
      w: 0.01,
      d: 0.01,
      power: 50,
      label: 'zero-contact',
      contactResistance: 0,
    },
  ],
};
const PORT_A: PortRegion = {
  shape: 'box',
  min: [0, 0, 0],
  max: [0.01, 0.01, 0.01],
};
const PORT_B: PortRegion = {
  shape: 'box',
  min: [0.02, 0, 0],
  max: [0.03, 0.01, 0.01],
};

const DEFAULT_CHANNELS: PlateChannelsUI = {
  enabled: false,
  source: 'fromCycle',
  refrigerantManual: null,
  mdotManual: 0.005,
  inletPressureManual: 2e5,
  inletQualityManual: 0.2,
  inlet: null,
  outlet: null,
  correlation: 'gungorWinterton',
  phase: 'twoPhase',
  inletTemperature: 300,
  bathLoop: 'open',
  bathFamily: 'nucleatePool',
  bathFluid: 'Nitrogen',
  bathPressure: 101325,
  bathTemp: 194.7,
  bathPouredBasis: 'volume',
  bathPouredValue: 1e-5,
  bathSeal: null,
};

interface StateOptions {
  plate?: Partial<PlateInputState>;
  channels?: Partial<PlateChannelsUI>;
  nodes?: readonly PartNode[];
  cycleResult?: SystemResult | null;
}

function makeState(options: StateOptions = {}): PlateSelectorState {
  const basePlate: PlateInputState = {
    mesh: MESH,
    material: MATERIAL,
    hCoolant: 4321,
    TcoolantMode: 'manual',
    TcoolantManual: 261.5,
    wettedMode: 'internalChannels',
    voxelSize: 0.0015,
    load: LOAD,
    channels: DEFAULT_CHANNELS,
    floodLevel: 0.65,
    floodVaporH: 37,
    solveFor: defaultSolveForUiState(),
  };
  return {
    nodes: options.nodes ?? [],
    cycleResult: options.cycleResult ?? null,
    plate: {
      ...basePlate,
      ...options.plate,
      channels: { ...DEFAULT_CHANNELS, ...options.channels },
    },
  };
}

function point(id: string, overrides: Partial<StatePoint> = {}): StatePoint {
  return {
    id,
    label: `point ${id}`,
    P: 3e5,
    T: 250,
    h: 240_000,
    s: 1000,
    rho: 20,
    quality: null,
    ...overrides,
  };
}

function loop(overrides: Partial<LoopResult> = {}): LoopResult {
  return {
    loopId: 'compressor-low',
    refrigerant: 'R404A',
    Pe: 2.8e5,
    Pc: 12e5,
    Te: 249,
    Tc: 310,
    massFlow: 0.012,
    Qevap: 500,
    Qcond: 600,
    Wcomp: 100,
    COP: 5,
    pressureRatio: 4.3,
    dischargeT: 350,
    suctionSuperheat: 5,
    subcooling: 3,
    statePoints: [point('4')],
    warnings: [],
    ...overrides,
  };
}

function cycle(loops: LoopResult[], ok = true): SystemResult {
  return {
    ok,
    loops,
    netCapacity: 500,
    systemCOP: 5,
    iterations: 3,
    residual: 1e-9,
    warnings: [],
  };
}

function compressor(id: string, refrigerant = 'R507A', refrigerantCharge?: number): PartNode {
  return {
    id,
    type: 'compressor',
    position: { x: 0, y: 0 },
    data: {
      ...defaultPartData('compressor'),
      refrigerant,
      ...(refrigerantCharge === undefined ? {} : { refrigerantCharge }),
    },
  } as PartNode;
}

function manualChannels(overrides: Partial<PlateChannelsUI> = {}): PlateChannelsUI {
  return {
    ...DEFAULT_CHANNELS,
    enabled: true,
    source: 'manual',
    refrigerantManual: 'R290',
    mdotManual: 0.004,
    inletPressureManual: 2.5e5,
    inletQualityManual: 0.3,
    inlet: PORT_A,
    outlet: PORT_B,
    correlation: 'kandlikar',
    ...overrides,
  };
}

function fromCycleChannels(overrides: Partial<PlateChannelsUI> = {}): PlateChannelsUI {
  return {
    ...DEFAULT_CHANNELS,
    enabled: true,
    source: 'fromCycle',
    inlet: PORT_A,
    outlet: PORT_B,
    correlation: 'kandlikar',
    ...overrides,
  };
}

function requireInput(state: PlateSelectorState) {
  const input = derivePlateInput(state);
  expect(input).not.toBeNull();
  return input!;
}

describe('derivePlateInput — readiness and base contract', () => {
  it('returns null when the solve mesh is absent', () => {
    expect(derivePlateInput(makeState({ plate: { mesh: null } }))).toBeNull();
  });

  it('preserves base-field identity and exact optional-key presence', () => {
    const input = requireInput(makeState());

    expect(input.mesh).toBe(MESH);
    expect(input.material).toBe(MATERIAL);
    expect(input.load).toBe(LOAD);
    expect(input).toMatchObject({
      voxelSize: 0.0015,
      hCoolant: 4321,
      Tcoolant: 261.5,
      wettedMode: 'internalChannels',
      floodLevel: 0.65,
      floodVaporH: 37,
    });
    expect('floodLevel' in input).toBe(true);
    expect('floodVaporH' in input).toBe(true);
    expect('channels' in input).toBe(false);
    expect('flooded' in input).toBe(false);

    expect('contactResistance' in input.load.sources[0]).toBe(false);
    expect('contactResistance' in input.load.sources[1]).toBe(true);
    expect(input.load.sources[1].contactResistance).toBe(0);
  });

  it('passes an empty load map through unchanged', () => {
    const load = { sources: [] };
    const state = makeState({ plate: { load } });
    const input = requireInput(state);
    expect(input.load).toBe(load);
    expect(selectTotalLoad(state)).toBe(0);
  });

  it('sums the load-map powers without rewriting its sources', () => {
    const state = makeState();
    expect(selectTotalLoad(state)).toBe(150);
    expect(state.plate.load).toBe(LOAD);
  });
});

describe('derivePlateInput — coolant selection', () => {
  it.each([
    ['manual mode ignores a solved loop', 'manual', cycle([loop({ Te: 245 })]), 261.5],
    ['from-cycle falls back without a result', 'fromCycle', null, 261.5],
    ['from-cycle falls back after a failed solve', 'fromCycle', cycle([], false), 261.5],
    ['from-cycle falls back when loops are empty', 'fromCycle', cycle([]), 261.5],
    ['from-cycle uses loop zero Te', 'fromCycle', cycle([loop({ Te: 247.25 })]), 247.25],
  ] as const)('%s', (_name, mode, cycleResult, expected) => {
    const input = requireInput(
      makeState({ plate: { TcoolantMode: mode }, cycleResult }),
    );
    expect(input.Tcoolant).toBe(expected);
  });
});

describe('derivePlateInput — channel eligibility', () => {
  const absentCases: Array<[string, () => PlateSelectorState]> = [
    [
      'disabled',
      () => makeState({ channels: manualChannels({ enabled: false }) }),
    ],
    [
      'missing inlet',
      () => makeState({ channels: manualChannels({ inlet: null }) }),
    ],
    [
      'missing outlet',
      () => makeState({ channels: manualChannels({ outlet: null }) }),
    ],
    [
      'from-cycle without a result',
      () => makeState({ channels: fromCycleChannels() }),
    ],
    [
      'from-cycle without state point 4',
      () =>
        makeState({
          channels: fromCycleChannels(),
          cycleResult: cycle([loop({ statePoints: [point('3')] })]),
        }),
    ],
    [
      'manual without an explicit or fallback refrigerant',
      () => makeState({ channels: manualChannels({ refrigerantManual: null }) }),
    ],
    [
      'manual with non-positive mass flow',
      () => makeState({ channels: manualChannels({ mdotManual: 0 }) }),
    ],
    [
      'manual with non-positive pressure',
      () => makeState({ channels: manualChannels({ inletPressureManual: 0 }) }),
    ],
  ];

  it.each(absentCases)('keeps channels absent when %s', (_name, buildState) => {
    const input = requireInput(buildState());
    expect('channels' in input).toBe(false);
  });

  it.each([
    [-0.3, 0],
    [0.35, 0.35],
    [1.5, 1],
  ])('builds a manual spec and clamps quality %s to %s', (quality, expected) => {
    const input = requireInput(
      makeState({ channels: manualChannels({ inletQualityManual: quality }) }),
    );
    expect(input.channels).toEqual({
      refrigerant: 'R290',
      mdotTotal: 0.004,
      inletPressure: 2.5e5,
      inletEnthalpy: 0,
      inletQuality: expected,
      inlet: PORT_A,
      outlet: PORT_B,
      correlation: 'kandlikar',
    });
    expect('flooded' in input).toBe(false);
  });

  it('falls back to the first graph compressor refrigerant in manual mode', () => {
    const input = requireInput(
      makeState({
        nodes: [compressor('compressor-1', 'R507A')],
        channels: manualChannels({ refrigerantManual: null }),
      }),
    );
    expect(input.channels?.refrigerant).toBe('R507A');
  });

  it('builds the from-cycle spec from loop zero and state point 4', () => {
    const p4 = point('4', { P: 3.1e5, h: 241_234 });
    const input = requireInput(
      makeState({
        channels: fromCycleChannels(),
        cycleResult: cycle([
          loop({
            refrigerant: 'R744',
            massFlow: 0.009,
            statePoints: [point('3', { P: 12e5 }), p4],
          }),
        ]),
      }),
    );
    expect(input.channels).toEqual({
      refrigerant: 'R744',
      mdotTotal: 0.009,
      inletPressure: 3.1e5,
      inletEnthalpy: 241_234,
      inlet: PORT_A,
      outlet: PORT_B,
      correlation: 'kandlikar',
    });
    expect('inletQuality' in input.channels!).toBe(false);
  });
});

describe('derivePlateInput — flooded eligibility and channel exclusion', () => {
  it('emits a valid manual pool spec and suppresses an otherwise-valid channel spec', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: manualChannels({
          refrigerantManual: 'R290',
          inletPressureManual: 3.2e5,
        }),
      }),
    );
    expect(input.flooded).toEqual({ refrigerant: 'R290', pressure: 3.2e5 });
    expect('channels' in input).toBe(false);
    expect('chargeInverse' in input.flooded!).toBe(false);
  });

  it('manual pool source ignores enabled and port state and can fall back to a compressor', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        nodes: [compressor('compressor-1', 'R507A')],
        channels: {
          ...manualChannels(),
          enabled: false,
          refrigerantManual: null,
          inletPressureManual: 3e5,
          inlet: null,
          outlet: null,
        },
      }),
    );
    expect(input.flooded).toEqual({ refrigerant: 'R507A', pressure: 3e5 });
  });

  it.each([
    ['no refrigerant', null, 3e5, []],
    ['empty refrigerant', '', 3e5, []],
    ['zero pressure', 'R290', 0, []],
    ['negative pressure', 'R290', -1, []],
    ['infinite pressure', 'R290', Number.POSITIVE_INFINITY, []],
    ['NaN pressure', 'R290', Number.NaN, []],
  ] as const)('keeps flooded absent for invalid manual source: %s', (
    _name,
    refrigerantManual,
    inletPressureManual,
    nodes,
  ) => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        nodes,
        channels: manualChannels({ refrigerantManual, inletPressureManual }),
      }),
    );
    expect('flooded' in input).toBe(false);
    expect('channels' in input).toBe(false);
  });

  it('keeps a pool spec absent outside flooded mode', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'allExceptBase' },
        channels: manualChannels(),
      }),
    );
    expect('flooded' in input).toBe(false);
    expect('channels' in input).toBe(true);
  });

  it('keeps flooded absent when a from-cycle pool source is unavailable', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: fromCycleChannels(),
      }),
    );
    expect('flooded' in input).toBe(false);
    expect('channels' in input).toBe(false);
  });

  it('uses loop zero refrigerant and Pe without requiring channel state point 4', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: fromCycleChannels(),
        cycleResult: cycle([
          loop({ refrigerant: 'R23', Pe: 2.4e5, statePoints: [] }),
        ]),
      }),
    );
    expect(input.flooded).toEqual({ refrigerant: 'R23', pressure: 2.4e5 });
    expect('channels' in input).toBe(false);
  });
});

describe('selectEffectiveBathSpec / derivePlateInput — bath eligibility', () => {
  const SEAL = {
    shape: 'box' as const,
    min: [0.006, 0.006, 0.0225] as [number, number, number],
    max: [0.034, 0.034, 0.05] as [number, number, number],
  };

  it('assembles a nucleatePool spec carrying pressure (not bathTemp)', () => {
    const spec = selectEffectiveBathSpec(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: {
          bathFamily: 'nucleatePool',
          bathFluid: 'Nitrogen',
          bathPressure: 101325,
          bathPouredBasis: 'mass',
          bathPouredValue: 0.006,
          bathSeal: SEAL,
        },
      }),
    );
    expect(spec).toEqual({
      family: 'nucleatePool',
      fluid: 'Nitrogen',
      poured: { massKg: 0.006 },
      seal: SEAL,
      pressure: 101325,
    });
    expect(spec && 'bathTemp' in spec).toBe(false);
  });

  it('assembles a naturalConvection spec carrying bathTemp (not pressure) and volume poured', () => {
    const spec = selectEffectiveBathSpec(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: {
          bathFamily: 'naturalConvection',
          bathFluid: 'IPA',
          bathTemp: 194.7,
          bathPouredBasis: 'volume',
          bathPouredValue: 7e-6,
          bathSeal: SEAL,
        },
      }),
    );
    expect(spec).toEqual({
      family: 'naturalConvection',
      fluid: 'IPA',
      poured: { volumeM3: 7e-6 },
      seal: SEAL,
      bathTemp: 194.7,
    });
    expect(spec && 'pressure' in spec).toBe(false);
  });

  it('post-assigns input.bath and excludes channels/flooded in bath mode', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: { ...manualChannels({ refrigerantManual: 'R290' }), bathSeal: SEAL },
      }),
    );
    expect(input.bath).toBeDefined();
    expect('channels' in input).toBe(false);
    expect('flooded' in input).toBe(false);
  });

  it('keeps bath absent when no seal is set (BATH_SOURCE_MISSING at solve)', () => {
    const input = requireInput(
      makeState({ plate: { wettedMode: 'bath' }, channels: { bathSeal: null } }),
    );
    expect('bath' in input).toBe(false);
    expect(selectEffectiveBathSpec(makeState({ plate: { wettedMode: 'bath' } }))).toBeNull();
  });

  it('keeps bath absent outside bath mode even when a seal is set', () => {
    expect(
      selectEffectiveBathSpec(
        makeState({ plate: { wettedMode: 'floodedPool' }, channels: { bathSeal: SEAL } }),
      ),
    ).toBeNull();
  });

  it('post-assigns loop "closed" for a closed-loop bath (absent ⇒ open, byte-identical)', () => {
    const closed = selectEffectiveBathSpec(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: { bathFamily: 'nucleatePool', bathFluid: 'Water', bathLoop: 'closed', bathSeal: SEAL },
      }),
    );
    expect(closed?.loop).toBe('closed');
    const open = selectEffectiveBathSpec(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: { bathFamily: 'nucleatePool', bathFluid: 'Water', bathLoop: 'open', bathSeal: SEAL },
      }),
    );
    expect(open && 'loop' in open).toBe(false);
  });

  it('does not derive a closed loop for a naturalConvection bath — coerces to open (ui#2)', () => {
    // A closed loop is meaningful only for a nucleatePool (boiling) bath; a naturalConvection slurry
    // has no vapor loop to close. Even if a stale bathLoop:"closed" survives, the derivation drops it
    // so the bath solves as an open natural-convection bath (runnable) instead of a spec the engine
    // refuses (BATH_LOOP_INVALID) — the derivation-side twin of design_lower's guard.
    const spec = selectEffectiveBathSpec(
      makeState({
        plate: { wettedMode: 'bath' },
        channels: {
          bathFamily: 'naturalConvection',
          bathFluid: 'IPA',
          bathLoop: 'closed',
          bathSeal: SEAL,
        },
      }),
    );
    expect(spec?.family).toBe('naturalConvection');
    expect(spec && 'loop' in spec).toBe(false);
  });
});

describe('selectEffectiveChannelSpec — E7β single-phase waterblock (D-E7-8)', () => {
  it('assembles a fixed-Water single-phase spec from inletTemperature + mdot, ignoring source', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'internalChannels' },
        channels: fromCycleChannels({ phase: 'singlePhase', inletTemperature: 293.15, mdotManual: 0.02 }),
      }),
    );
    // Fixed Water, T-driven, no correlation/quality; source (fromCycle) is not consulted.
    expect(input.channels).toEqual({
      refrigerant: 'Water',
      mdotTotal: 0.02,
      inletPressure: DEFAULT_CHANNELS.inletPressureManual,
      inletEnthalpy: 0,
      inlet: PORT_A,
      outlet: PORT_B,
      phase: 'singlePhase',
      inletTemperature: 293.15,
    });
    expect('inletQuality' in input.channels!).toBe(false);
    expect('correlation' in input.channels!).toBe(false);
  });

  it('a two-phase spec omits phase/inletTemperature (absent ⇒ twoPhase exactly)', () => {
    const input = requireInput(
      makeState({ plate: { wettedMode: 'internalChannels' }, channels: manualChannels() }),
    );
    expect('phase' in input.channels!).toBe(false);
    expect('inletTemperature' in input.channels!).toBe(false);
  });

  it('returns null when single-phase mdot/pressure are non-positive', () => {
    expect(
      selectEffectiveChannelSpec(
        makeState({
          plate: { wettedMode: 'internalChannels' },
          channels: manualChannels({ phase: 'singlePhase', mdotManual: 0 }),
        }),
      ),
    ).toBeNull();
  });
});

// Integration Part 3 (E7ζ): the third store mirror — a fixed-CO₂ supercritical spec.
describe('selectEffectiveChannelSpec — E7ζ supercritical (D-E7-25)', () => {
  it('assembles a fixed-R744 supercritical spec from inletTemperature + mdot, ignoring source', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'internalChannels' },
        channels: fromCycleChannels({
          phase: 'supercritical',
          inletTemperature: 305,
          mdotManual: 0.015,
          inletPressureManual: 8e6,
        }),
      }),
    );
    // Fixed CO₂, T-driven, no correlation/quality; source (fromCycle) is not consulted.
    expect(input.channels).toEqual({
      refrigerant: 'R744',
      mdotTotal: 0.015,
      inletPressure: 8e6,
      inletEnthalpy: 0,
      inlet: PORT_A,
      outlet: PORT_B,
      phase: 'supercritical',
      inletTemperature: 305,
    });
    expect('inletQuality' in input.channels!).toBe(false);
    expect('correlation' in input.channels!).toBe(false);
  });

  it('returns null when supercritical mdot/pressure are non-positive', () => {
    expect(
      selectEffectiveChannelSpec(
        makeState({
          plate: { wettedMode: 'internalChannels' },
          channels: manualChannels({ phase: 'supercritical', mdotManual: 0 }),
        }),
      ),
    ).toBeNull();
  });
});

describe('derivePlateInput — from-cycle flooded charge ownership', () => {
  const chargeInventory: LoopResult['charge'] = {
    total: 0.5,
    items: [
      { segment: 'evaporator', volume: 1e-4, meanDensity: 900, mass: 0.3 },
      { segment: 'suctionLine', volume: 1e-5, meanDensity: 5, mass: 0.05 },
      { segment: 'liquidLine', volume: 2e-5, meanDensity: 1000, mass: 0.15 },
    ],
  };

  function chargedState(
    nodes: readonly PartNode[],
    loopOverrides: Partial<LoopResult> = {},
  ): PlateSelectorState {
    return makeState({
      plate: { wettedMode: 'floodedPool' },
      channels: fromCycleChannels(),
      nodes,
      cycleResult: cycle([
        loop({ loopId: 'compressor-low', charge: chargeInventory, ...loopOverrides }),
      ]),
    });
  }

  it('attaches chargeInverse from the compressor that owns loop zero', () => {
    const input = requireInput(
      chargedState([compressor('compressor-low', 'R404A', 250)]),
    );
    expect(input.flooded?.chargeInverse).toEqual({
      commandedKg: 0.25,
      externalInventoryKg: 0.2,
      mdotTotal: 0.012,
    });
  });

  it('never borrows charge from a sibling compressor', () => {
    const input = requireInput(
      chargedState([
        compressor('compressor-high', 'R23', 800),
        compressor('compressor-low', 'R404A'),
      ]),
    );
    expect(input.flooded).toBeDefined();
    expect('chargeInverse' in input.flooded!).toBe(false);
  });

  it('keeps chargeInverse absent without the owning loop inventory', () => {
    const input = requireInput(
      chargedState(
        [compressor('compressor-low', 'R404A', 250)],
        { charge: undefined },
      ),
    );
    expect(input.flooded).toBeDefined();
    expect('chargeInverse' in input.flooded!).toBe(false);
  });

  it('never attaches chargeInverse to a manual pool source', () => {
    const input = requireInput(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: manualChannels({ refrigerantManual: 'R290', inletPressureManual: 3e5 }),
        nodes: [compressor('compressor-low', 'R404A', 250)],
        cycleResult: cycle([loop({ charge: chargeInventory })]),
      }),
    );
    expect(input.flooded).toBeDefined();
    expect('chargeInverse' in input.flooded!).toBe(false);
  });
});

describe('E5γ solve-for-power — picker labels + run-request threading', () => {
  it('solveForSourceLabels lists labeled sources in load order and omits unlabeled/empty', () => {
    expect(solveForSourceLabels(LOAD)).toEqual(['plain', 'zero-contact']);
    expect(
      solveForSourceLabels({
        sources: [
          { x: 0, y: 0, w: 1, d: 1, power: 1, label: 'die' },
          { x: 0, y: 0, w: 1, d: 1, power: 1 }, // no label — cannot be designated
          { x: 0, y: 0, w: 1, d: 1, power: 1, label: '' }, // empty label — omitted
          { x: 0, y: 0, w: 1, d: 1, power: 1, label: 'die' }, // duplicate is legal, still listed
        ],
      }),
    ).toEqual(['die', 'die']);
  });

  it('carries solveFor onto the run request when enabled with a designated label (verbatim)', () => {
    const state = makeState({
      plate: { solveFor: { enabled: true, label: 'plain', maxJunctionTemp: 349.15 } },
    });
    expect(selectEffectiveSolveFor(state)).toEqual({ label: 'plain', maxJunctionTemp: 349.15 });
    const input = requireInput(state);
    expect(input.solveFor).toEqual({ label: 'plain', maxJunctionTemp: 349.15 });
  });

  it('omits solveFor when the toggle is off (absent ⇒ byte-identical forward solve)', () => {
    const state = makeState({
      plate: { solveFor: { enabled: false, label: 'plain', maxJunctionTemp: 349.15 } },
    });
    expect(selectEffectiveSolveFor(state)).toBeNull();
    const input = requireInput(state);
    expect('solveFor' in input).toBe(false);
  });

  it('omits solveFor when enabled but no source is designated (empty label)', () => {
    const state = makeState({
      plate: { solveFor: { enabled: true, label: '', maxJunctionTemp: 349.15 } },
    });
    expect(selectEffectiveSolveFor(state)).toBeNull();
    expect('solveFor' in requireInput(state)).toBe(false);
  });

  it('passes an unmatched designated label through verbatim (engine owns SOLVEFOR_BAD_SOURCE)', () => {
    const input = requireInput(
      makeState({
        plate: { solveFor: { enabled: true, label: 'gone', maxJunctionTemp: 300 } },
      }),
    );
    expect(input.solveFor).toEqual({ label: 'gone', maxJunctionTemp: 300 });
  });
});
// ---------------------------------------------------------------------------------------------
// E12beta (D-E12-1..6) jet-impingement lowering. The gap this closes (E12 review B-3): until this
// arc `selectEffectiveFloodedSpec` could not emit a `jet` block on EITHER branch, so the engine
// capability had no authoring path on the web side at all. The pins below are REALIZED-FIELD pins
// (deep-equal on the whole lowered spec, not field-by-field spot checks), so dropping any single
// field in the lowering fails a named test rather than silently shipping a partial spec.
// ---------------------------------------------------------------------------------------------

/** A fully-authored array whose every field differs from `defaultPlateJetUI()` (so a lowering that
 *  quietly substituted a default would be caught), on a footprint with real extent. */
function authoredJet(overrides: Partial<PlateJetUI> = {}): PlateJetUI {
  return {
    jets: 36,
    nozzleDiameter: 2e-3,
    pitch: 10e-3,
    standoff: 8e-3,
    target: { x: 0.001, y: 0.002, w: 0.058, d: 0.057 },
    drive: 'nozzleVelocity',
    nozzleVelocity: 1.25,
    volumetricFlow: 3e-5,
    ...overrides,
  };
}

describe('selectEffectiveFloodedSpec — E12beta jet lowering (D-E12-3)', () => {
  it('lowers every authored field onto flooded.jet on the MANUAL pool branch', () => {
    const state = makeState({
      plate: { wettedMode: 'floodedPool', jet: authoredJet() },
      channels: manualChannels({ refrigerantManual: 'R404A', inletPressureManual: 1.2e5 }),
    });
    // Realized-field pin: the WHOLE spec, so a dropped field fails here.
    expect(selectEffectiveFloodedSpec(state)).toEqual({
      refrigerant: 'R404A',
      pressure: 1.2e5,
      jet: {
        jets: 36,
        nozzleDiameter: 2e-3,
        pitch: 10e-3,
        standoff: 8e-3,
        target: { x: 0.001, y: 0.002, w: 0.058, d: 0.057 },
        nozzleVelocity: 1.25,
      },
    });
    // And it reaches the RUN REQUEST, not just the selector.
    expect(requireInput(state).flooded?.jet?.jets).toBe(36);
  });

  it('lowers the array on the FROM-CYCLE pool branch too (both branches, one authoring surface)', () => {
    const state = makeState({
      plate: { wettedMode: 'floodedPool', jet: authoredJet() },
      channels: fromCycleChannels(),
      cycleResult: cycle([loop({ refrigerant: 'R404A', Pe: 1.2e5 })]),
    });
    const spec = selectEffectiveFloodedSpec(state);
    expect(spec?.jet).toEqual({
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0.001, y: 0.002, w: 0.058, d: 0.057 },
      nozzleVelocity: 1.25,
    });
  });

  it('the drive lowers EXCLUSIVE — the unselected number is never manufactured (D-E12-5)', () => {
    const byVelocity = lowerJetUi(authoredJet());
    expect(byVelocity?.nozzleVelocity).toBe(1.25);
    expect('volumetricFlow' in byVelocity!).toBe(false);

    const byFlow = lowerJetUi(authoredJet({ drive: 'volumetricFlow' }));
    expect(byFlow?.volumetricFlow).toBe(3e-5);
    expect('nozzleVelocity' in byFlow!).toBe(false);
  });

  it('E12gamma (R7): the from-cycle drive lowers as the FLAG alone, with CR present-IFF-authored', () => {
    // Realized-field pin on the WHOLE lowered spec: the flag, no manufactured number, no CR.
    const bare = lowerJetUi(authoredJet({ drive: 'fromCycle' }));
    expect(bare).toEqual({
      jets: 36,
      nozzleDiameter: 2e-3,
      pitch: 10e-3,
      standoff: 8e-3,
      target: { x: 0.001, y: 0.002, w: 0.058, d: 0.057 },
      fromCycle: true,
    });
    expect('nozzleVelocity' in bare!).toBe(false);
    expect('volumetricFlow' in bare!).toBe(false);
    // Absent CR is the ABSENT KEY, not 1 written down — the resolver's own floor then applies.
    expect('circulationRatio' in bare!).toBe(false);
    const withCr = lowerJetUi(authoredJet({ drive: 'fromCycle', circulationRatio: 3.5 }));
    expect(withCr?.circulationRatio).toBe(3.5);
    // …and CR rides that drive ONLY: a ratio left over from a drive toggle never reaches the
    // resolver, which is the same exclusivity the writer and all three readers enforce.
    expect(
      'circulationRatio' in lowerJetUi(authoredJet({ circulationRatio: 3.5 }))!,
    ).toBe(false);
    expect(
      'circulationRatio' in
        lowerJetUi(authoredJet({ drive: 'volumetricFlow', circulationRatio: 3.5 }))!,
    ).toBe(false);
  });

  it('E12gamma (R7): the from-cycle drive reaches the RUN REQUEST on the cycle-linked pool', () => {
    const state = makeState({
      plate: {
        wettedMode: 'floodedPool',
        jet: authoredJet({ drive: 'fromCycle', circulationRatio: 2.5 }),
      },
      channels: fromCycleChannels(),
      cycleResult: cycle([loop({ refrigerant: 'R404A', Pe: 1.2e5 })]),
    });
    const jet = requireInput(state).flooded?.jet;
    expect(jet?.fromCycle).toBe(true);
    expect(jet?.circulationRatio).toBe(2.5);
    expect(jet !== undefined && 'nozzleVelocity' in jet).toBe(false);
    // The MANUAL branch lowers it unchanged too. The selector is what stops a user authoring this;
    // the lowering must not quietly rewrite the drive to something resolvable, because the engine's
    // visible fromCycleUnresolved hard drop is the honest answer and the backstop.
    const manual = selectEffectiveFloodedSpec(
      makeState({
        plate: { wettedMode: 'floodedPool', jet: authoredJet({ drive: 'fromCycle' }) },
        channels: manualChannels({ refrigerantManual: 'R404A', inletPressureManual: 1.2e5 }),
      }),
    );
    expect(manual?.jet?.fromCycle).toBe(true);
  });

  it('the labeled escape hatch rides present-IFF-authored (absent ⇒ the correlation path)', () => {
    expect('chfMultiplier' in lowerJetUi(authoredJet())!).toBe(false);
    expect(lowerJetUi(authoredJet({ chfMultiplier: 2.5 }))?.chfMultiplier).toBe(2.5);
  });

  it('BACK-COMPAT: with no authored array the lowered spec is deep-equal to the pre-arc object', () => {
    const manual = selectEffectiveFloodedSpec(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: manualChannels({ refrigerantManual: 'R290', inletPressureManual: 3.2e5 }),
      }),
    );
    expect(manual).toEqual({ refrigerant: 'R290', pressure: 3.2e5 });
    expect(manual !== null && 'jet' in manual).toBe(false);

    const fromCycle = selectEffectiveFloodedSpec(
      makeState({
        plate: { wettedMode: 'floodedPool' },
        channels: fromCycleChannels(),
        cycleResult: cycle([loop({ refrigerant: 'R404A', Pe: 1.2e5 })]),
      }),
    );
    expect(fromCycle !== null && 'jet' in fromCycle).toBe(false);
    expect(lowerJetUi(undefined)).toBeUndefined();
  });

  it('an authored array cannot leak out of floodedPool mode (the selector still refuses)', () => {
    expect(
      selectEffectiveFloodedSpec(
        makeState({ plate: { wettedMode: 'internalChannels', jet: authoredJet() } }),
      ),
    ).toBeNull();
    expect(
      selectEffectiveFloodedSpec(makeState({ plate: { wettedMode: 'bath', jet: authoredJet() } })),
    ).toBeNull();
  });

  it('the UI default seed is E1 reference array over a ZERO footprint (the enable action fills it)', () => {
    expect(defaultPlateJetUI()).toEqual({
      jets: 9,
      nozzleDiameter: 1e-3,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0, d: 0 },
      drive: 'nozzleVelocity',
      nozzleVelocity: 1.0,
      volumetricFlow: 1e-5,
    });
  });
});


it('E16 lowers raw discretization iff authored, preserving malformed content for refusal', () => {
  const absent = derivePlateInput(makeState())!;
  expect(absent).not.toHaveProperty('discretization');
  for (const raw of [null, { version: 1, mode: 'uniform' }, { version: 2, mode: 'future' }]) {
    expect(derivePlateInput(makeState({ plate: { discretizationRaw: raw } }))!.discretization).toBe(raw);
  }
});
