/**
 * E7β — tests for prepareSinglePhaseRun, the worker-side glue that builds the LiquidPropTable
 * for the single-phase waterblock solve and resolves inletTemperature → inletEnthalpy. Stub
 * PropsAPI (the channelsPrep.test.ts / floodedPrep.test.ts pattern) — no CoolProp WASM.
 */
import { describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { PlateSimInput } from '../types';
import { prepareSinglePhaseRun } from './channelsPrep';

/** Water-like liquid stub: h/rho/mu/k/cp at (T,P); Tsat(1 bar) = 372.76 K. */
function waterStub(throwAboveT?: number): PropsAPI {
  const props = (o: string, n1: string, v1: number, _n2: string, _v2: number, _fluid: string): number => {
    if (n1 === 'P' && o === 'T') return 372.76; // Tsat at Q=0
    const T = n1 === 'T' ? v1 : 300;
    if (throwAboveT !== undefined && T > throwAboveT) throw new PropsError('out of range', 'stub');
    switch (o) {
      case 'H':
        return 4180 * (T - 290);
      case 'D':
        return 1000 - 0.5 * (T - 290);
      case 'V':
        return 1e-3;
      case 'L':
        return 0.6;
      case 'C':
        return 4180;
      default:
        return 0;
    }
  };
  return { props } as unknown as PropsAPI;
}

function spInput(): PlateSimInput {
  return {
    mesh: { positions: new Float32Array(9), indices: new Uint32Array([0, 1, 2]) } as unknown as PlateSimInput['mesh'],
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 300,
    wettedMode: 'internalChannels',
    load: { sources: [{ x: 0, y: 0, w: 0.04, d: 0.04, power: 200 }] },
    channels: {
      refrigerant: 'Water',
      mdotTotal: 0.005,
      inletPressure: 1e5,
      inletEnthalpy: 0, // authored 0 — the prep must overwrite it
      phase: 'singlePhase',
      inletTemperature: 300,
      inlet: { shape: 'box', min: [0, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
    },
  } as PlateSimInput;
}

describe('prepareSinglePhaseRun', () => {
  it('passes through when channels are absent or not single-phase', () => {
    const base = spInput();
    const twoPhase: PlateSimInput = {
      ...base,
      channels: { ...(base.channels as NonNullable<PlateSimInput['channels']>), phase: undefined },
    };
    const r1 = prepareSinglePhaseRun(waterStub(), twoPhase);
    expect(r1.liquidTable).toBeNull();
    expect(r1.warnings).toEqual([]);
    expect(r1.input).toBe(twoPhase);

    const noChannels: PlateSimInput = { ...base, channels: undefined };
    const r2 = prepareSinglePhaseRun(waterStub(), noChannels);
    expect(r2.liquidTable).toBeNull();
    expect(r2.input).toBe(noChannels);
  });

  it('builds the table, resolves inletTemperature → inletEnthalpy (copy, never mutates)', () => {
    const input = spInput();
    const out = prepareSinglePhaseRun(waterStub(), input);
    expect(out.liquidTable).not.toBeNull();
    if (!out.liquidTable) return;
    expect(out.liquidTable.fluid).toBe('Water');
    expect(out.liquidTable.pressure).toBe(1e5);
    expect(out.liquidTable.Tsat).toBeCloseTo(372.76, 6);
    // Resolved inlet enthalpy = h(300 K) = 4180·10 = 41800, and it is the table's low knot.
    expect(out.input.channels?.inletEnthalpy).toBeCloseTo(41800, 6);
    expect(out.input.channels?.inletEnthalpy).toBe(out.liquidTable.h[0]);
    // The original input is untouched (authored 0 preserved).
    expect(input.channels?.inletEnthalpy).toBe(0);
    expect(out.input).not.toBe(input);
    // Table span honors the adiabatic estimate: ΔT ≈ 200/(0.005·4180) = 9.57 K, ×1.5 = 14.3 K
    // (above the 10 K floor); top row is below Tsat.
    const T = out.liquidTable.T;
    expect(T[0]).toBeCloseTo(300, 9);
    expect(T[T.length - 1]).toBeGreaterThan(310);
    expect(T[T.length - 1]).toBeLessThan(out.liquidTable.Tsat);
  });

  it('build failure ⇒ null table, no prep-level SP_PROPS_RANGE (dispatch is sole emitter)', () => {
    // Everything above 300.1 K throws ⇒ only the low knot survives (< 4 points) over [300, 314].
    // Dedup (review contracts#1): the prep returns a null table with NO warning; the engine
    // dispatch (plate/index.ts) emits the single terminal SP_PROPS_RANGE on the null table.
    const out = prepareSinglePhaseRun(waterStub(300.1), spInput());
    expect(out.liquidTable).toBeNull();
    expect(out.warnings).toEqual([]);
    expect(out.input.channels?.inletEnthalpy).toBe(0); // unchanged pass-through
  });

  it('missing inletTemperature ⇒ null table, no prep-level SP_PROPS_RANGE (dispatch owns it)', () => {
    const base = spInput();
    const bad: PlateSimInput = {
      ...base,
      channels: { ...(base.channels as NonNullable<PlateSimInput['channels']>), inletTemperature: undefined },
    };
    const out = prepareSinglePhaseRun(waterStub(), bad);
    expect(out.liquidTable).toBeNull();
    expect(out.warnings).toEqual([]);
  });
});
