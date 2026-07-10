/**
 * E4/P2 M1 — tests for prepareFloodedRun, the worker-side glue that builds the
 * saturation table for the flooded-pool solve. Stub PropsAPI adapters (same
 * pattern as channelsPrep.test.ts) — no CoolProp WASM needed.
 */
import { describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { PlateSimInput } from '../types';
import { prepareFloodedRun, CHANNEL_TABLE_MISSING } from './channelsPrep';

/** Constant-property stub (channelsPrep.test.ts pattern). */
function makeConstantStubProps(): PropsAPI {
  const props = (o: string, _n1: string, _v1: number, _n2: string, _v2: number, _fluid: string): number => {
    switch (o) {
      case 'M':
        return 0.05;
      case 'T':
        return 250;
      case 'H':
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

function makeInput(overrides?: Partial<PlateSimInput>): PlateSimInput {
  return {
    mesh: { positions: new Float32Array() },
    voxelSize: 0.001,
    material: { name: 'Al', k: 200 },
    hCoolant: 500,
    Tcoolant: 250,
    wettedMode: 'floodedPool',
    flooded: { refrigerant: 'R134a', pressure: 3e5 },
    load: { sources: [] },
    ...overrides,
  };
}

describe('prepareFloodedRun', () => {
  it('(a) floodedPool + flooded spec triggers a table build over [0.4, 1.6]·pressure', () => {
    const props = makeConstantStubProps();
    const input = makeInput();
    const result = prepareFloodedRun(props, input);

    expect(result.input).toBe(input); // never copied — nothing to resolve
    expect(result.table).not.toBeNull();
    expect(result.warnings.some((w) => w.severity === 'critical')).toBe(false);
    const table = result.table!;
    expect(table.fluid).toBe('R134a');
    // Range: lo = max(0.4·3e5, Pmin 1e4) = 1.2e5; hi = min(1.6·3e5, 0.95·Pcrit) = 4.8e5.
    expect(table.P[0]).toBeCloseTo(1.2e5, 3);
    expect(table.P[table.P.length - 1]).toBeCloseTo(4.8e5, 3);
  });

  it('(b) pass-through when the input is not a solvable floodedPool run', () => {
    const props = makeConstantStubProps();
    // floodedPool but no flooded spec (engine diagnoses FLOODED_SOURCE_MISSING).
    const noSpec = makeInput({ flooded: undefined });
    const r1 = prepareFloodedRun(props, noSpec);
    expect(r1.input).toBe(noSpec);
    expect(r1.table).toBeNull();
    expect(r1.warnings).toEqual([]);
    // flooded spec present but a different wetted mode.
    const otherMode = makeInput({ wettedMode: 'allExceptBase' });
    const r2 = prepareFloodedRun(props, otherMode);
    expect(r2.input).toBe(otherMode);
    expect(r2.table).toBeNull();
    expect(r2.warnings).toEqual([]);
  });

  it('(c) a PropsError-everywhere stub yields table:null + the builder\'s own critical warning(s)', () => {
    const props = makeThrowingStubProps();
    const result = prepareFloodedRun(props, makeInput());

    expect(result.table).toBeNull();
    expect(result.warnings.length).toBeGreaterThan(0);
    expect(result.warnings.every((w) => w.severity === 'critical')).toBe(true);
    // buildSatTable catches PropsError itself — no extra CHANNEL_TABLE_MISSING on top.
    expect(result.warnings.some((w) => w.code === CHANNEL_TABLE_MISSING)).toBe(false);
  });

  it('(d) a non-PropsError throw is caught here → table:null + critical CHANNEL_TABLE_MISSING', () => {
    const props: PropsAPI = {
      ...makeThrowingStubProps(),
      Pcrit: () => {
        throw new Error('boom: not a PropsError');
      },
    };
    const result = prepareFloodedRun(props, makeInput());

    expect(result.table).toBeNull();
    const w = result.warnings.find((x) => x.code === CHANNEL_TABLE_MISSING);
    expect(w).toBeDefined();
    expect(w!.severity).toBe('critical');
    expect(w!.message).toContain("prepareFloodedRun('R134a')");
    expect(w!.message).toContain('boom: not a PropsError');
  });
});
