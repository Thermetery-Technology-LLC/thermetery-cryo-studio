/**
 * Line-loss integration tests (PLAN-v2 §1.5) against the real CoolProp WASM
 * backend. Six cases:
 *   1. zero-length lines are JSON-identical to the no-lines spec;
 *   2. R134a 6 m × 10 mm suction line strictly decreases mdot and Qevap, and
 *      the reported drop matches a hand Darcy/Churchill calculation ±2%;
 *   3. 50 W suction heat gain: energy invariant to 0.2%, discharge T rises;
 *   4. 15 m liquid line at 0.2 K subcool emits LIQUID_LINE_FLASH;
 *   5. cap tube satisfies its correlation at (P3', P4), not at (Pc, Pe);
 *   6. cascade with lines on both loops converges deterministically.
 *
 * Uses the same test-only PropsAPI adapter pattern as cycle.test.ts (no
 * import of src/engine/props/index.ts, which is owned by another agent).
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { LoopLines, LoopResult, StatePoint, SystemSpec } from '../types';
import { solveSystem } from './index';

// ---------------------------------------------------------------------------
// Test-only PropsAPI adapter over coolprop-wasm
// ---------------------------------------------------------------------------

interface CoolPropModule {
  PropsSI(o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number;
  Props1SI(fluid: string, output: string): number;
  get_global_param_string(param: string): string;
}

async function initCoolProp(): Promise<CoolPropModule> {
  const mod = (await import('coolprop-wasm')) as unknown as {
    default: () => Promise<CoolPropModule>;
  };
  return mod.default();
}

function makeTestProps(cp: CoolPropModule): PropsAPI {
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
  return {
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
      throw new Error('saturationDome not needed in line-loss tests');
    },
    fluids: () => [],
  };
}

let props: PropsAPI;

beforeAll(async () => {
  const cp = await initCoolProp();
  props = makeTestProps(cp);
}, 120_000);

// ---------------------------------------------------------------------------
// Spec builders (fresh objects per call — solver must not mutate its input)
// ---------------------------------------------------------------------------

function r134aThermalSpec(): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'main',
        refrigerant: 'R134a',
        compressor: {
          displacement: 20e-6,
          speed: 48.33,
          etaVolumetric: 0.85,
          etaVolSlope: 0.015,
          etaIsentropic: 0.7,
          heatLossFraction: 0.08,
        },
        condenser: { UA: 300, mediumInletT: 305.15, mediumFlowCapacity: 1000, subcooling: 5 },
        evaporator: { mode: 'thermal', UA: 250, mediumInletT: 285.15, mediumFlowCapacity: 800 },
        expansion: { kind: 'txv', superheat: 8 },
      },
    ],
  };
}

function withLines(spec: SystemSpec, lines: LoopLines, loopIndex = 0): SystemSpec {
  spec.loops[loopIndex].lines = lines;
  return spec;
}

function capTubeSpec(): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'captube-loop',
        refrigerant: 'R134a',
        compressor: {
          displacement: 5e-6,
          speed: 48.33,
          etaVolumetric: 0.85,
          etaVolSlope: 0.015,
          etaIsentropic: 0.7,
          heatLossFraction: 0.08,
        },
        condenser: { UA: 200, mediumInletT: 305.15, mediumFlowCapacity: 800, subcooling: 5 },
        evaporator: { mode: 'thermal', UA: 120, mediumInletT: 298.15, mediumFlowCapacity: 400 },
        expansion: { kind: 'captube', diameter: 2.5e-3, length: 2.0 },
      },
    ],
  };
}

function cascadeWithLinesSpec(): SystemSpec {
  const spec: SystemSpec = {
    kind: 'cascade',
    loops: [
      {
        id: 'low',
        refrigerant: 'R507A',
        compressor: {
          displacement: 9e-6,
          speed: 48.33,
          etaVolumetric: 0.8,
          etaIsentropic: 0.6,
          heatLossFraction: 0.1,
        },
        evaporator: { mode: 'imposedLoad', Q: 400 },
        expansion: { kind: 'txv', superheat: 6 },
        cascadeSubcooling: 2,
      },
      {
        id: 'high',
        refrigerant: 'R290',
        compressor: {
          displacement: 14e-6,
          speed: 48.33,
          etaVolumetric: 0.85,
          etaIsentropic: 0.65,
          heatLossFraction: 0.1,
        },
        condenser: { UA: 250, mediumInletT: 298.15, mediumFlowCapacity: 800, subcooling: 3 },
        expansion: { kind: 'txv', superheat: 5 },
      },
    ],
    cascadeHX: { UA: 120 },
  };
  spec.loops[0].lines = {
    suction: { length: 2, innerDiameter: 0.01, bendCount: 2 },
    discharge: { length: 1.5, innerDiameter: 0.008, bendCount: 2 },
    liquid: { length: 2, innerDiameter: 0.006, bendCount: 1 },
    twoPhase: { length: 1, innerDiameter: 0.008, bendCount: 1 },
  };
  spec.loops[1].lines = {
    suction: { length: 2.5, innerDiameter: 0.012, bendCount: 2 },
    discharge: { length: 1.5, innerDiameter: 0.01, bendCount: 2 },
    liquid: { length: 2, innerDiameter: 0.008, bendCount: 1 },
    twoPhase: { length: 0.8, innerDiameter: 0.01, bendCount: 1 },
  };
  return spec;
}

function point(loop: LoopResult, id: string): StatePoint {
  const p = loop.statePoints.find((sp) => sp.id === id);
  expect(p, `state point '${id}' present`).toBeDefined();
  return p!;
}

const relDiff = (a: number, b: number): number => Math.abs(a - b) / Math.abs(b);

/** Independent Churchill (1977) friction factor for the hand Darcy check. */
function handChurchillF(Re: number, relRough: number): number {
  const a = Math.pow(2.457 * Math.log(1 / (Math.pow(7 / Re, 0.9) + 0.27 * relRough)), 16);
  const b = Math.pow(37530 / Re, 16);
  return 8 * Math.pow(Math.pow(8 / Re, 12) + 1 / Math.pow(a + b, 1.5), 1 / 12);
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

describe('line-loss integration', () => {
  it('zero-length lines are JSON-identical to the no-lines spec', { timeout: 180_000 }, () => {
    const noLines = solveSystem(r134aThermalSpec(), props);
    const zeroLines = solveSystem(
      withLines(r134aThermalSpec(), {
        suction: { length: 0, innerDiameter: 0.01, bendCount: 0 },
        discharge: { length: 0, innerDiameter: 0.008, bendCount: 0 },
        liquid: { length: 0, innerDiameter: 0.006, bendCount: 0 },
        twoPhase: { length: 0, innerDiameter: 0.008, bendCount: 0 },
      }),
      props,
    );
    expect(noLines.ok).toBe(true);
    expect(JSON.stringify(zeroLines)).toBe(JSON.stringify(noLines));
    // Fast path: no line decoration at all
    expect(zeroLines.loops[0].lineDrops).toBeUndefined();
    expect(zeroLines.loops[0].P1).toBeUndefined();
    expect(zeroLines.loops[0].charge).toBeUndefined();
  });

  it('R134a 6 m × 10 mm suction line strictly decreases mdot and Qevap; drop matches hand Darcy ±2%', { timeout: 180_000 }, () => {
    const base = solveSystem(r134aThermalSpec(), props);
    const res = solveSystem(
      withLines(r134aThermalSpec(), {
        suction: { length: 6, innerDiameter: 0.01, bendCount: 0 },
      }),
      props,
    );
    expect(base.ok).toBe(true);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];

    // Physical capacity penalty: strictly lower mass flow and capacity.
    expect(loop.massFlow).toBeLessThan(base.loops[0].massFlow);
    expect(loop.Qevap).toBeLessThan(base.loops[0].Qevap);

    // Reported drops: only the suction segment is active.
    expect(loop.lineDrops).toBeDefined();
    const drops = loop.lineDrops!;
    expect(drops.suction).toBeGreaterThan(0);
    expect(drops.discharge).toBe(0);
    expect(drops.liquid).toBe(0);
    expect(drops.twoPhase).toBe(0);

    // Flange pressures: P1 = Pe − ΔP_suc (no clamp at this drop), P2 = Pc.
    expect(loop.P1).toBeDefined();
    expect(Math.abs(loop.P1! - (loop.Pe - drops.suction)) / loop.Pe).toBeLessThan(1e-12);
    expect(loop.P2).toBe(loop.Pc);

    // Hand Darcy–Weisbach/Churchill at the solved state, following the
    // documented two-pass construction: ΔP_suc is evaluated at mdot⁰ (the
    // compressor flow at ΔP = 0) with evaporator-outlet properties.
    const Teo = props.TdewAtP('R134a', loop.Pe) + 8;
    const rhoEo = props.props('D', 'P', loop.Pe, 'T', Teo, 'R134a');
    const muEo = props.props('V', 'P', loop.Pe, 'T', Teo, 'R134a');
    const PR0 = loop.Pc / loop.Pe;
    const etaVol = Math.min(1, Math.max(0.05, 0.85 - 0.015 * (PR0 - 1)));
    const mdot0 = rhoEo * 20e-6 * 48.33 * etaVol;
    const D = 0.01;
    const L = 6;
    const A = (Math.PI * D * D) / 4;
    const Re = (4 * mdot0) / (Math.PI * muEo * D);
    const f = handChurchillF(Re, 1.5e-6 / D);
    const vel = mdot0 / (rhoEo * A);
    const dpHand = f * (L / D) * 0.5 * rhoEo * vel * vel;
    expect(relDiff(drops.suction, dpHand)).toBeLessThan(0.02);

    // Charge inventory present (suction line item only).
    expect(loop.charge).toBeDefined();
    expect(loop.charge!.items.map((i) => i.segment)).toEqual(['suctionLine']);
    expect(loop.charge!.total).toBeGreaterThan(0);
  });

  it('50 W suction heat gain: energy invariant to 0.2% and discharge T rises', { timeout: 180_000 }, () => {
    const line = { length: 2, innerDiameter: 0.012, bendCount: 0 };
    const noGain = solveSystem(withLines(r134aThermalSpec(), { suction: { ...line } }), props);
    const withGain = solveSystem(
      withLines(r134aThermalSpec(), { suction: { ...line, heatGain: 50 } }),
      props,
    );
    expect(noGain.ok).toBe(true);
    expect(withGain.ok).toBe(true);
    const loop = withGain.loops[0];

    // New invariant: Qcond = Qevap + Wcomp·(1 − heatLossFraction) + heatGain.
    const rhs = loop.Qevap + loop.Wcomp * (1 - 0.08) + 50;
    expect(Math.abs(loop.Qcond - rhs)).toBeLessThan(0.002 * loop.Qcond);

    // The gained heat superheats the suction gas further → hotter discharge.
    expect(loop.dischargeT).toBeGreaterThan(noGain.loops[0].dischargeT + 0.5);
  });

  it('15 m liquid line at 0.2 K subcool emits LIQUID_LINE_FLASH', { timeout: 180_000 }, () => {
    const spec = withLines(r134aThermalSpec(), {
      liquid: { length: 15, innerDiameter: 0.004, bendCount: 0 },
    });
    spec.loops[0].condenser!.subcooling = 0.2;
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];
    expect(loop.lineDrops!.liquid).toBeGreaterThan(0);

    const flash = loop.warnings.find((w) => w.code === 'LIQUID_LINE_FLASH');
    expect(flash).toBeDefined();
    expect(flash!.severity).toBe('warning');

    // Cross-check the flash condition at the solved state:
    // h3 must exceed the saturated-liquid enthalpy at P3' = Pc − ΔP_liq.
    const p3 = point(loop, '3');
    const hSatExit = props.props('H', 'P', loop.Pc - loop.lineDrops!.liquid, 'Q', 0, 'R134a');
    expect(p3.h).toBeGreaterThan(hSatExit);
  });

  it('cap tube satisfies its correlation at (P3′, P4), not at (Pc, Pe)', { timeout: 180_000 }, () => {
    const res = solveSystem(
      withLines(capTubeSpec(), {
        liquid: { length: 15, innerDiameter: 0.003, bendCount: 4 },
        twoPhase: { length: 3, innerDiameter: 0.006, bendCount: 2 },
      }),
      props,
    );
    expect(res.ok).toBe(true);
    const loop = res.loops[0];
    const drops = loop.lineDrops!;
    expect(drops.liquid).toBeGreaterThan(0);
    expect(drops.twoPhase).toBeGreaterThan(0);

    // Post-line conditions per PLAN-v2 §1.2: P3' = Pc − ΔP_liq, P4 = Pe + ΔP_2ph,
    // rho3' = D(P3', h3), subcoolEff = max(0, Tbubble(P3') − T3).
    const p3 = point(loop, '3');
    const P3p = loop.Pc - drops.liquid;
    const P4 = loop.Pe + drops.twoPhase;
    const rho3p = props.props('D', 'P', P3p, 'H', p3.h, 'R134a');
    const subEff = Math.max(0, props.TbubbleAtP('R134a', P3p) - p3.T);

    const d = 2.5e-3;
    const A = (Math.PI * d * d) / 4;
    const LD = Math.pow(2.0 / d, -0.48);
    const mPrimed = 0.7 * A * Math.sqrt(rho3p * (P3p - P4)) * LD * (1 + 0.1 * subEff);
    const mUnprimed =
      0.7 * A * Math.sqrt(p3.rho * (loop.Pc - loop.Pe)) * LD * (1 + 0.1 * loop.subcooling);

    // The solver balanced the tube against the compressor at the PRIMED state...
    expect(relDiff(mPrimed, loop.massFlow)).toBeLessThan(0.01);
    // ...and the unprimed v1 form is measurably wrong for this loop.
    expect(relDiff(mUnprimed, loop.massFlow)).toBeGreaterThan(0.02);
  });

  it('cascade with lines on both loops converges deterministically', { timeout: 300_000 }, () => {
    const a = solveSystem(cascadeWithLinesSpec(), props);
    const b = solveSystem(cascadeWithLinesSpec(), props);
    expect(a.ok).toBe(true);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));

    const [lowLoop, highLoop] = a.loops;
    expect(lowLoop.lineDrops!.suction).toBeGreaterThan(0);
    expect(highLoop.lineDrops!.suction).toBeGreaterThan(0);

    // Cold-end capacity still matches the imposed load.
    expect(relDiff(a.netCapacity, 400)).toBeLessThan(0.005);

    // Per-loop invariant with zero heat gain: Qcond = Qevap + 0.9·Wcomp.
    expect(
      Math.abs(lowLoop.Qcond - (lowLoop.Qevap + lowLoop.Wcomp * 0.9)),
    ).toBeLessThan(0.002 * lowLoop.Qcond);
    expect(
      Math.abs(highLoop.Qcond - (highLoop.Qevap + highLoop.Wcomp * 0.9)),
    ).toBeLessThan(0.002 * highLoop.Qcond);
  });
});
