/**
 * Tests for prepareChannelsRun — the worker-side glue that builds the
 * saturation table for the E1 per-channel march and resolves an optional
 * inlet-quality spec into inletEnthalpy.
 *
 * Uses stub PropsAPI adapters (same pattern as satTable.test.ts section C) —
 * no CoolProp WASM needed.
 */
import { describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { PlateSimInput } from '../types';
import { prepareChannelsRun, CHANNEL_TABLE_MISSING } from './channelsPrep';

// ---------------------------------------------------------------------------
// Stub PropsAPI helpers
// ---------------------------------------------------------------------------

/**
 * Stub that returns constant, simple values for every saturation column so
 * hF/hfg are exactly predictable: hF = 200000, hG = 400000 ⇒ hfg = 200000.
 */
function makeConstantStubProps(): PropsAPI {
  const props = (o: string, _n1: string, _v1: number, _n2: string, _v2: number, _fluid: string): number => {
    switch (o) {
      case 'M':
        return 0.05;
      case 'T':
        return 250; // Tbubble/Tdew alike; irrelevant to this test
      case 'H':
        // Q is always the 4th positional arg pair here (n2/v2); use v2 to
        // distinguish Q=0 (liquid) vs Q=1 (vapor) — but simplest is: callers
        // ask H at Q=0 then Q=1 in buildSatTable, always in that order per
        // grid point. We can't easily tell here, so key off v2 (the Q value).
        return _v2 === 0 ? 200000 : 400000;
      case 'D':
        return _v2 === 0 ? 1100 : 25;
      case 'V':
        return _v2 === 0 ? 2e-4 : 1.1e-5;
      case 'L':
        return _v2 === 0 ? 0.08 : 0.015;
      case 'C':
        return _v2 === 0 ? 1400 : 900;
      case 'I':
        return 0.01;
      default:
        return 100;
    }
  };
  return {
    props,
    TdewAtP: (f, P) => props('T', 'P', P, 'Q', 1, f),
    TbubbleAtP: (f, P) => props('T', 'P', P, 'Q', 0, f),
    PdewAtT: () => 1e5,
    PbubbleAtT: () => 1e5,
    Tcrit: () => 400,
    Pcrit: () => 5e6,
    Tmin: () => 200,
    Pmin: () => 1e4,
    saturationDome: () => {
      throw new Error('not used');
    },
    fluids: () => [],
  };
}

/** Stub whose props() call throws PropsError unconditionally. */
function makeThrowingStubProps(): PropsAPI {
  const throwErr = (): number => {
    throw new PropsError('stub: always fails', "PropsSI('X','P',0,'Q',0,'FAKE')");
  };
  return {
    props: throwErr,
    TdewAtP: throwErr,
    TbubbleAtP: throwErr,
    PdewAtT: throwErr,
    PbubbleAtT: throwErr,
    Tcrit: throwErr,
    Pcrit: throwErr,
    Tmin: throwErr,
    Pmin: throwErr,
    saturationDome: () => {
      throw new Error('not used');
    },
    fluids: () => [],
  };
}

// ---------------------------------------------------------------------------
// A minimal but well-formed PlateSimInput (mesh contents are irrelevant here —
// prepareChannelsRun never touches mesh/voxel fields).
// ---------------------------------------------------------------------------

function makeInput(overrides?: Partial<PlateSimInput>): PlateSimInput {
  return {
    mesh: { positions: new Float32Array() },
    voxelSize: 0.001,
    material: { name: 'Al', k: 200 },
    hCoolant: 500,
    Tcoolant: 250,
    wettedMode: 'internalChannels',
    load: { sources: [] },
    ...overrides,
  };
}

describe('prepareChannelsRun', () => {
  it('(a) pass-through when input.channels is absent', () => {
    const props = makeConstantStubProps();
    const input = makeInput();
    const result = prepareChannelsRun(props, input);

    expect(result.input).toBe(input); // same reference — verbatim pass-through
    expect(result.table).toBeNull();
    expect(result.warnings).toEqual([]);
  });

  it('(b) inletQuality 0.2 resolves inletEnthalpy = hF + 0.2·hfg from the stub constants', () => {
    const props = makeConstantStubProps();
    const input = makeInput({
      channels: {
        refrigerant: 'R134a',
        mdotTotal: 0.01,
        inletPressure: 3e5,
        inletEnthalpy: 0, // placeholder; overwritten by inletQuality resolution
        inletQuality: 0.2,
        inlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
        outlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
      },
    });

    const result = prepareChannelsRun(props, input);

    expect(result.table).not.toBeNull();
    expect(result.warnings.some((w) => w.severity === 'critical')).toBe(false);

    // hF = 200000, hG = 400000 ⇒ hfg = 200000 ⇒ h = 200000 + 0.2*200000 = 240000
    const expectedH = 200000 + 0.2 * 200000;
    expect(result.input.channels).toBeDefined();
    expect(result.input.channels!.inletEnthalpy).toBeCloseTo(expectedH, 6);
  });

  it('(c) a stub that throws for every point yields table:null + a critical warning, verbatim from the builder', () => {
    // makeThrowingStubProps throws PropsError on every props() call, including
    // the Pcrit/Tcrit/molarMass scalar reads buildSatTable does first. That
    // failure is caught INSIDE buildSatTable (never propagates as a throw),
    // so prepareChannelsRun's own try/catch never fires here — it passes the
    // builder's { table: null, warnings } straight through, unmodified.
    const props = makeThrowingStubProps();
    const input = makeInput({
      channels: {
        refrigerant: 'R134a',
        mdotTotal: 0.01,
        inletPressure: 3e5,
        inletEnthalpy: 1e5,
        inlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
        outlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
      },
    });

    const result = prepareChannelsRun(props, input);

    expect(result.table).toBeNull();
    expect(result.warnings.length).toBeGreaterThan(0);
    expect(result.warnings.every((w) => w.severity === 'critical')).toBe(true);
    // No CHANNEL_TABLE_MISSING added on top of the builder's own warning(s) —
    // prepareChannelsRun's try/catch wrapper only fires on a genuine throw,
    // not on buildSatTable's internal (caught) degradation path.
    expect(result.warnings.some((w) => w.code === CHANNEL_TABLE_MISSING)).toBe(false);
  });

  it('(c2) a props() call that throws something OTHER than PropsError from buildSatTable\'s own re-throw path still yields table:null + a critical CHANNEL_TABLE_MISSING warning', () => {
    // Force a genuine catch in prepareChannelsRun itself by making Pcrit throw
    // a plain Error (not a PropsError) — buildSatTable re-throws anything that
    // isn't a PropsError, so this exercises prepareChannelsRun's own try/catch.
    const props: PropsAPI = {
      ...makeThrowingStubProps(),
      Pcrit: () => {
        throw new Error('boom: not a PropsError');
      },
    };
    const input = makeInput({
      channels: {
        refrigerant: 'R134a',
        mdotTotal: 0.01,
        inletPressure: 3e5,
        inletEnthalpy: 1e5,
        inlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
        outlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
      },
    });

    const result = prepareChannelsRun(props, input);

    expect(result.table).toBeNull();
    const w = result.warnings.find((x) => x.code === CHANNEL_TABLE_MISSING);
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toContain('boom: not a PropsError');
  });

  it('(d) the original input (and its channels sub-object) is never mutated', () => {
    const props = makeConstantStubProps();
    const channelsSpec: NonNullable<PlateSimInput['channels']> = {
      refrigerant: 'R134a',
      mdotTotal: 0.01,
      inletPressure: 3e5,
      inletEnthalpy: 0,
      inletQuality: 0.5,
      inlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
      outlet: { shape: 'box', min: [0, 0, 0], max: [0.001, 0.001, 0.001] },
    };
    const input = makeInput({ channels: { ...channelsSpec } });
    Object.freeze(input);
    Object.freeze(input.channels);

    // Must not throw (would throw in strict mode if mutation were attempted
    // on a frozen object) and the frozen original must retain its own values.
    const result = prepareChannelsRun(props, input);

    expect(input.channels!.inletEnthalpy).toBe(0); // untouched
    expect(input.channels!.inletQuality).toBe(0.5); // untouched
    expect(result.input).not.toBe(input); // a copy was returned instead
    expect(result.input.channels).not.toBe(input.channels);
    expect(result.input.channels!.inletEnthalpy).not.toBe(0);
  });
});
