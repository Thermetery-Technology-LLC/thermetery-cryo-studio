/**
 * Cycle-solver tests against the real CoolProp WASM backend.
 *
 * IMPORTANT: these tests deliberately do NOT import src/engine/props/index.ts
 * (owned by another agent, may be mid-flight). Instead a small test-only
 * adapter implements the PropsAPI contract directly over coolprop-wasm's
 * PropsSI, wrapping failures in PropsError exactly as the contract requires.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { LoopResult, StatePoint, SystemSpec } from '../types';
import { solveSystem } from './index';

// ---------------------------------------------------------------------------
// Test-only PropsAPI adapter over coolprop-wasm
// ---------------------------------------------------------------------------

interface CoolPropModule {
  PropsSI(o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number;
  Props1SI(fluid: string, output: string): number;
  get_global_param_string(param: string): string;
}

// The package's .d.ts is inconsistent with its runtime shape: index.js
// default-exports an async init function, not the module instance. Load
// dynamically and cast through unknown to the actual runtime shape.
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
  // PropsSI returns Infinity/NaN on failure instead of throwing; the contract
  // requires a PropsError instead. (A finite Q of -1 for single-phase states
  // is a legitimate CoolProp result and passes through.)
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
      throw new Error('saturationDome not needed in cycle tests');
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

function r134aImposedSpec(Q: number): SystemSpec {
  const spec = r134aThermalSpec();
  spec.loops[0].evaporator = { mode: 'imposedLoad', Q };
  return spec;
}

function cascadeSpec(): SystemSpec {
  return {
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
}

function point(loop: LoopResult, id: string): StatePoint {
  const p = loop.statePoints.find((sp) => sp.id === id);
  expect(p, `state point '${id}' present`).toBeDefined();
  return p!;
}

const relDiff = (a: number, b: number): number => Math.abs(a - b) / Math.abs(b);

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

describe('solveSystem — single stage', () => {
  it('R134a thermal evaporator: converges with consistent thermodynamics', { timeout: 120_000 }, () => {
    const res = solveSystem(r134aThermalSpec(), props);
    expect(res.ok).toBe(true);
    expect(res.error).toBeUndefined();
    expect(res.loops).toHaveLength(1);
    const loop = res.loops[0];

    // Pressures ordered and physical
    expect(loop.Pe).toBeGreaterThan(0);
    expect(loop.Pe).toBeLessThan(loop.Pc);

    // Recomputed superheat: T1 − Tdew(Pe) = 8 ± 0.05 K
    const p1 = point(loop, '1');
    const Tdew = props.TdewAtP('R134a', loop.Pe);
    expect(Math.abs(p1.T - Tdew - 8)).toBeLessThan(0.05);
    expect(Math.abs(loop.suctionSuperheat - 8)).toBeLessThan(0.05);

    // Recomputed subcooling: Tbubble(Pc) − T3 = 5 ± 0.05 K
    const p3 = point(loop, '3');
    const Tbub = props.TbubbleAtP('R134a', loop.Pc);
    expect(Math.abs(Tbub - p3.T - 5)).toBeLessThan(0.05);
    expect(Math.abs(loop.subcooling - 5)).toBeLessThan(0.05);

    // Energy balance: Qcond = Qevap + Wcomp·(1 − heatLossFraction) to < 0.2%
    const rhs = loop.Qevap + loop.Wcomp * (1 - 0.08);
    expect(Math.abs(loop.Qcond - rhs)).toBeLessThan(0.002 * loop.Qcond);

    // COP sanity for this operating envelope
    expect(loop.COP).toBeGreaterThan(1.5);
    expect(loop.COP).toBeLessThan(4.5);

    // m_dot equals the compressor equation at the solved state within 0.1%
    const rho1 = props.props('D', 'P', loop.Pe, 'T', p1.T, 'R134a');
    const PR = loop.Pc / loop.Pe;
    const etaVolEff = Math.min(1, Math.max(0.05, 0.85 - 0.015 * (PR - 1)));
    const mdotExpected = rho1 * 20e-6 * 48.33 * etaVolEff;
    expect(relDiff(loop.massFlow, mdotExpected)).toBeLessThan(0.001);

    // Solver metadata
    expect(res.iterations).toBeLessThanOrEqual(150);
    expect(res.residual).toBeLessThan(1e-3);

    // State points complete, point 4 inside the dome
    expect(loop.statePoints.map((p) => p.id).sort()).toEqual(['1', '2', '2s', '3', '4']);
    const p4 = point(loop, '4');
    expect(p4.quality).not.toBeNull();
    expect(p4.quality!).toBeGreaterThan(0);
    expect(p4.quality!).toBeLessThan(1);
    expect(point(loop, '1').quality).toBeNull(); // superheated
    expect(point(loop, '3').quality).toBeNull(); // subcooled
  });

  it('R134a imposed load 600 W: matches the load, ε-NTU not applied', { timeout: 120_000 }, () => {
    const res = solveSystem(r134aImposedSpec(600), props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];

    // Capacity matches the imposed load within 0.5%
    expect(relDiff(loop.Qevap, 600)).toBeLessThan(0.005);
    expect(relDiff(res.netCapacity, 600)).toBeLessThan(0.005);

    // Cross-check from state points: m_dot·(h1 − h4) = 600
    const p1 = point(loop, '1');
    const p4 = point(loop, '4');
    expect(relDiff(loop.massFlow * (p1.h - p4.h), 600)).toBeLessThan(0.005);

    // The ε-NTU relation is NOT what set the capacity: evaluating the thermal-
    // mode expression with the test-1 evaporator parameters at the solved
    // saturation temperature gives a very different number than 600 W.
    const TsatE = 0.5 * (props.TdewAtP('R134a', loop.Pe) + props.TbubbleAtP('R134a', loop.Pe));
    const entu = (1 - Math.exp(-250 / 800)) * 800 * (285.15 - TsatE);
    expect(relDiff(entu, 600)).toBeGreaterThan(0.5);
  });

  it('R404A glide: Tdew > Tbubble at Pe and suction T pinned to dew + superheat', { timeout: 120_000 }, () => {
    const spec = r134aThermalSpec();
    spec.loops[0].refrigerant = 'R404A';
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];

    // Temperature glide at the solved evaporating pressure
    const Tdew = props.TdewAtP('R404A', loop.Pe);
    const Tbub = props.TbubbleAtP('R404A', loop.Pe);
    expect(Tdew - Tbub).toBeGreaterThan(0.2);

    // Suction temperature is exactly Tdew(Pe) + superheat (glide-correct)
    const p1 = point(loop, '1');
    expect(Math.abs(p1.T - (Tdew + 8))).toBeLessThan(1e-9);
    // Loop Te reports the dew temperature per contract
    expect(Math.abs(loop.Te - Tdew)).toBeLessThan(1e-9);
  });

  it('R134a cap tube: converges with superheat as an output and CAPTUBE_APPROX warning', { timeout: 120_000 }, () => {
    const spec: SystemSpec = {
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
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];

    // Superheat is an output within its bounds
    expect(loop.suctionSuperheat).toBeGreaterThanOrEqual(0.5);
    expect(loop.suctionSuperheat).toBeLessThanOrEqual(40);

    // Info warning marking the approximate correlation
    const codes = loop.warnings.map((w) => w.code);
    expect(codes).toContain('CAPTUBE_APPROX');

    // Tube mass-flow correlation matches the compressor flow at the solution:
    // m = 0.7·A·sqrt(rho3·(Pc−Pe))·(L/D)^−0.48·(1 + 0.1·subcool)
    const p3 = point(loop, '3');
    const A = (Math.PI * 2.5e-3 * 2.5e-3) / 4;
    const mTube =
      0.7 *
      A *
      Math.sqrt(p3.rho * (loop.Pc - loop.Pe)) *
      Math.pow(2.0 / 2.5e-3, -0.48) *
      (1 + 0.1 * loop.subcooling);
    expect(relDiff(mTube, loop.massFlow)).toBeLessThan(0.01);
  });
});

describe('solveSystem — cascade', () => {
  it('R507A / R290 cascade at 400 W: converges with coupled balances', { timeout: 120_000 }, () => {
    const res = solveSystem(cascadeSpec(), props);
    expect(res.ok).toBe(true);
    expect(res.loops).toHaveLength(2);
    const [lowLoop, highLoop] = res.loops;

    // Positive cascade temperature difference: Te_H < Tc_L
    expect(highLoop.Te).toBeLessThan(lowLoop.Tc);

    // Cascade coupling: Q_evap,H = Q_cond,L within 0.5%
    expect(relDiff(highLoop.Qevap, lowLoop.Qcond)).toBeLessThan(0.005);

    // Cold-end capacity equals the imposed load
    expect(relDiff(res.netCapacity, 400)).toBeLessThan(0.005);
    expect(relDiff(lowLoop.Qevap, 400)).toBeLessThan(0.005);

    // Low-stage evaporating temperature below −35 °C
    expect(lowLoop.Te).toBeLessThan(238.15);

    // System COP plausible for a small two-stage machine
    expect(res.systemCOP).toBeGreaterThan(0.2);
    expect(res.systemCOP).toBeLessThan(2.5);

    // Cascade heat flow reported and consistent with the low-stage condenser duty
    expect(res.cascadeQ).toBeDefined();
    expect(relDiff(res.cascadeQ!, lowLoop.Qcond)).toBeLessThan(0.01);

    // Per-loop energy balances still hold exactly
    expect(
      Math.abs(lowLoop.Qcond - (lowLoop.Qevap + lowLoop.Wcomp * 0.9)),
    ).toBeLessThan(0.002 * lowLoop.Qcond);
    expect(
      Math.abs(highLoop.Qcond - (highLoop.Qevap + highLoop.Wcomp * 0.9)),
    ).toBeLessThan(0.002 * highLoop.Qcond);

    // Low-stage subcooling equals cascadeSubcooling
    expect(Math.abs(lowLoop.subcooling - 2)).toBeLessThan(0.05);
  });
});

describe('solveSystem — robustness', () => {
  it('impossible imposed load (100 kW on a tiny compressor) fails loudly, not silently', { timeout: 300_000 }, () => {
    const res = solveSystem(r134aImposedSpec(100_000), props);
    expect(res.ok).toBe(false);
    expect(res.error).toBeTruthy();
    const codes = res.warnings.map((w) => w.code);
    expect(codes).toContain('NO_CONVERGENCE');
    const noConv = res.warnings.find((w) => w.code === 'NO_CONVERGENCE')!;
    expect(noConv.severity).toBe('critical');
    // No garbage: residual honestly reported as large
    expect(res.residual).toBeGreaterThan(1e-3);
  });

  it('nonsense refrigerant name returns ok=false with a message', { timeout: 120_000 }, () => {
    const spec = r134aThermalSpec();
    spec.loops[0].refrigerant = 'UNOBTAINIUM-13';
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(false);
    expect(res.error).toBeTruthy();
    expect(res.loops).toHaveLength(0);
  });

  it('invalid spec (single loop without condenser) is rejected without props calls', () => {
    const spec = r134aThermalSpec();
    delete spec.loops[0].condenser;
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(false);
    expect(res.error).toMatch(/condenser/);
  });
});

describe('solveSystem — determinism', () => {
  it('identical specs produce byte-identical results', { timeout: 120_000 }, () => {
    const a = solveSystem(r134aThermalSpec(), props);
    const b = solveSystem(r134aThermalSpec(), props);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));

    const c = solveSystem(cascadeSpec(), props);
    const d = solveSystem(cascadeSpec(), props);
    expect(JSON.stringify(d)).toBe(JSON.stringify(c));
  });
});

// ---------------------------------------------------------------------------
// E4/P4 — flooded cycle exit (imposedLoad evaporator + suction accumulator)
// ---------------------------------------------------------------------------

function r134aFloodedSpec(Q: number, txvSetpoint: number): SystemSpec {
  const spec = r134aThermalSpec();
  spec.loops[0].evaporator = { mode: 'imposedLoad', Q, flooded: true };
  spec.loops[0].expansion = { kind: 'txv', superheat: txvSetpoint };
  return spec;
}

describe('solveSystem — flooded cycle exit (E4/P4)', () => {
  it('flooded loop pins suction to saturated vapor and bypasses the TXV setpoint', { timeout: 120_000 }, () => {
    // NONZERO setpoint proves the bypass: the solve must ignore the 8 K.
    const res = solveSystem(r134aFloodedSpec(600, 8), props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];

    // Suction superheat readout is exactly 0 (T1 = Tdew(Pe) in the fast path).
    expect(loop.suctionSuperheat).toBe(0);

    // State point 1 lands on the dome: h1 = hG(Pe), quality 1 (satEo branch).
    const p1 = point(loop, '1');
    const hG = props.props('H', 'P', loop.Pe, 'Q', 1, 'R134a');
    expect(p1.h).toBe(hG);
    expect(p1.quality).toBe(1);

    // Capacity still matches the imposed load.
    expect(relDiff(loop.Qevap, 600)).toBeLessThan(0.005);
  });

  it('extreme TXV setpoint on a flooded loop emits no superheat-limit warnings', { timeout: 120_000 }, () => {
    const res = solveSystem(r134aFloodedSpec(600, 40), props);
    expect(res.ok).toBe(true);
    const loop = res.loops[0];
    expect(loop.suctionSuperheat).toBe(0);
    const codes = loop.warnings.map((w) => w.code);
    expect(codes).not.toContain('NEGATIVE_SUPERHEAT_LIMIT');
    expect(codes).not.toContain('HIGH_SUPERHEAT_LIMIT');
  });

  it('non-flooded solve is byte-identical with the flag machinery present (determinism pin)', { timeout: 120_000 }, () => {
    // The flag is read ONLY as `flooded === true`: an absent key and an
    // explicit false must take the exact pre-existing path byte-for-byte.
    const absent = solveSystem(r134aImposedSpec(600), props);
    const spec = r134aImposedSpec(600);
    (spec.loops[0].evaporator as { flooded?: boolean }).flooded = false;
    const explicitFalse = solveSystem(spec, props);
    expect(JSON.stringify(explicitFalse)).toBe(JSON.stringify(absent));

    // And the non-flooded TXV setpoint still binds (not pinned to 0).
    expect(Math.abs(absent.loops[0].suctionSuperheat - 8)).toBeLessThan(0.05);
  });

  it('cascade: flooded low-stage evaporator pins the low suction only', { timeout: 120_000 }, () => {
    const spec = cascadeSpec();
    spec.loops[0].evaporator = { mode: 'imposedLoad', Q: 400, flooded: true };
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(true);
    const [lowLoop, highLoop] = res.loops;
    expect(lowLoop.suctionSuperheat).toBe(0);
    // High stage keeps its TXV setpoint (5 K) — the flag does not leak across.
    expect(Math.abs(highLoop.suctionSuperheat - 5)).toBeLessThan(0.05);
  });

  it('cap tube: the flooded flag is inert (D-P4-1, byte-identical to the non-flooded twin)', { timeout: 120_000 }, () => {
    // The cap-tube superheat unknown is closed by the tube/compressor mass-flow
    // residual; pinning it to 0 would overdetermine the system, and dropping the
    // residual would silently make the tube geometry inert (singleStage.ts comment).
    // So the flooded pin applies to fixed-superheat (TXV) loops only: a flooded
    // cap-tube loop keeps its superheat float and its honest warnings, byte-for-byte.
    const capSpec = (): SystemSpec => {
      const spec = r134aImposedSpec(600);
      // Generous bore drives the superheat unknown to a bound, so the inertness
      // check covers the warning-emitting case rather than a trivially quiet one.
      spec.loops[0].expansion = { kind: 'captube', diameter: 3e-3, length: 0.5 };
      return spec;
    };
    const base = solveSystem(capSpec(), props);
    const baseCodes = base.loops.flatMap((l) => l.warnings.map((w) => w.code));
    expect(
      baseCodes.includes('NEGATIVE_SUPERHEAT_LIMIT') || baseCodes.includes('HIGH_SUPERHEAT_LIMIT'),
    ).toBe(true);

    const spec = capSpec();
    (spec.loops[0].evaporator as { flooded?: boolean }).flooded = true;
    const flooded = solveSystem(spec, props);
    expect(JSON.stringify(flooded)).toBe(JSON.stringify(base));
  });
});
