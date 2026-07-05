/**
 * M9.3 — LoopSpec.evapDP: plate-derived evaporator ΔP as a constant term in
 * pass 2's suction drop ([F]). Real WASM via the same test adapter pattern as
 * cycle.test.ts.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { SystemSpec } from '../types';
import { solveSystem } from './index';

// Test-only PropsAPI adapter — same proven pattern as cycle.test.ts.
interface CoolPropModule {
  PropsSI(o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number;
  Props1SI(fluid: string, output: string): number;
  get_global_param_string(param: string): string;
}

let props: PropsAPI;

beforeAll(async () => {
  const mod = (await import('coolprop-wasm')) as unknown as { default: () => Promise<CoolPropModule> };
  const cp = await mod.default();
  const errstring = (): string => {
    try {
      return cp.get_global_param_string('errstring');
    } catch {
      return '';
    }
  };
  const raw = (o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number => {
    const v = cp.PropsSI(o, n1, v1, n2, v2, fluid);
    if (!Number.isFinite(v)) {
      const call = `PropsSI('${o}','${n1}',${v1},'${n2}',${v2},'${fluid}')`;
      throw new PropsError(errstring() || `${call} returned ${v}`, call);
    }
    return v;
  };
  const one = (fluid: string, output: string): number => {
    const v = cp.Props1SI(fluid, output);
    if (!Number.isFinite(v)) {
      const call = `Props1SI('${fluid}','${output}')`;
      throw new PropsError(errstring() || `${call} returned ${v}`, call);
    }
    return v;
  };
  props = {
    props: raw,
    TdewAtP: (f, P) => raw('T', 'P', P, 'Q', 1, f),
    TbubbleAtP: (f, P) => raw('T', 'P', P, 'Q', 0, f),
    PdewAtT: (f, T) => raw('P', 'T', T, 'Q', 1, f),
    PbubbleAtT: (f, T) => raw('P', 'T', T, 'Q', 0, f),
    Tcrit: (f) => one(f, 'Tcrit'),
    Pcrit: (f) => one(f, 'Pcrit'),
    Tmin: (f) => one(f, 'Tmin'),
    Pmin: (f) => {
      try {
        return one(f, 'pmin');
      } catch {
        return one(f, 'ptriple');
      }
    },
    saturationDome: () => {
      throw new Error('saturationDome not needed here');
    },
    fluids: () => [],
  };
}, 120_000);

function spec(evapDP?: number): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'L',
        refrigerant: 'R134a',
        compressor: {
          displacement: 30e-6,
          speed: 50,
          etaVolumetric: 0.92,
          etaIsentropic: 0.7,
          heatLossFraction: 0.1,
        },
        condenser: { UA: 250, mediumInletT: 305, mediumFlowCapacity: Infinity, subcooling: 3 },
        evaporator: { mode: 'thermal', UA: 180, mediumInletT: 278, mediumFlowCapacity: Infinity },
        expansion: { kind: 'txv', superheat: 6 },
        ...(evapDP !== undefined ? { evapDP } : {}),
      },
    ],
  };
}

describe('LoopSpec.evapDP', () => {
  it('evapDP: 0 is byte-identical to the field being absent (fast path)', { timeout: 120_000 }, () => {
    const a = solveSystem(spec(), props);
    const b = solveSystem(spec(0), props);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));
    expect(a.loops[0].P1).toBeUndefined(); // fast path exposes no flange fields
  });

  it('evapDP without lines: P1 = Pe − evapDP, capacity penalty, deterministic', { timeout: 120_000 }, () => {
    const base = solveSystem(spec(), props);
    const withDp = solveSystem(spec(20_000), props);
    expect(withDp.ok).toBe(true);
    const loop = withDp.loops[0];
    // Flange pressure carries the constant evaporator drop (floor far away).
    expect(loop.P1).toBeDefined();
    expect(loop.P1 as number).toBeCloseTo(loop.Pe - 20_000, 0);
    // lineDrops.suction stays line-only (no lines here ⇒ 0).
    expect(loop.lineDrops?.suction).toBe(0);
    // Physically: lower flange density ⇒ less flow ⇒ lower capacity/COP.
    expect(loop.Qevap).toBeLessThan(base.loops[0].Qevap);
    expect(loop.COP).toBeLessThan(base.loops[0].COP);
    // Byte-identical repeat.
    const again = solveSystem(spec(20_000), props);
    expect(JSON.stringify(again)).toBe(JSON.stringify(withDp));
  });

  it('rejects a negative/non-finite evapDP at validation', { timeout: 120_000 }, () => {
    const bad = solveSystem(spec(-5), props);
    expect(bad.ok).toBe(false);
    expect(bad.error).toContain('evapDP');
  });
});
