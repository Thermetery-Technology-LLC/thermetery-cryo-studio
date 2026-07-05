/**
 * Refrigerant-charge inventory tests (PLAN-v2 §1.5), against the real CoolProp
 * WASM backend via a small test-only PropsAPI adapter (same pattern as
 * cycle.test.ts — deliberately not importing src/engine/props/index.ts, which
 * is owned by another agent).
 *
 * Asserts:
 *   - liquid-line mass = ρ·A·L exactly (given the module's own mean density);
 *   - Zivi mass > homogeneous mass > all-vapor mass for the two-phase line;
 *   - evaporator inventory decreases as inlet quality x4 rises;
 *   - reported total = Σ item masses.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { LoopSpec } from '../types';
import { computeCharge, type ChargeStateInputs } from './charge';
import { ziviMeanDensity } from './lineLoss';

// ---------------------------------------------------------------------------
// Test-only PropsAPI adapter over coolprop-wasm (mirrors cycle.test.ts)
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
      throw new Error('saturationDome not needed in charge tests');
    },
    fluids: () => [],
  };
}

let props: PropsAPI;
const FLUID = 'R134a';

// A representative R134a state: Pe ≈ dew(263 K), Pc ≈ dew(313 K), 8 K superheat,
// 5 K subcool. Enthalpies pulled directly so the inputs are self-consistent.
let baseState: ChargeStateInputs;

function buildState(cp: PropsAPI): ChargeStateInputs {
  const Pe = cp.PdewAtT(FLUID, 263.15);
  const Pc = cp.PdewAtT(FLUID, 313.15);
  const TdewE = cp.TdewAtP(FLUID, Pe);
  const TbubC = cp.TbubbleAtP(FLUID, Pc);
  const T1 = TdewE + 8;
  const hEvapOut = cp.props('H', 'P', Pe, 'T', T1, FLUID);
  const s1 = cp.props('S', 'P', Pe, 'T', T1, FLUID);
  const h2s = cp.props('H', 'P', Pc, 'S', s1, FLUID);
  const h2 = hEvapOut + (h2s - hEvapOut) / 0.7;
  const T3 = TbubC - 5;
  const h3 = cp.props('H', 'P', Pc, 'T', T3, FLUID);
  const h4 = h3; // isenthalpic expansion
  return {
    Pe,
    Pc,
    P1: Pe,
    P2: Pc,
    hEvapOut,
    h1: hEvapOut,
    h2,
    T3,
    h3,
    h4,
    dpLiquid: 0,
    dpTwoPhase: 0,
  };
}

beforeAll(async () => {
  const cp = await initCoolProp();
  props = makeTestProps(cp);
  baseState = buildState(props);
}, 120_000);

// ---------------------------------------------------------------------------
// Spec helpers
// ---------------------------------------------------------------------------

function line(length: number, innerDiameter = 0.01) {
  return { length, innerDiameter, bendCount: 0 };
}

function baseSpec(): LoopSpec {
  return {
    id: 'main',
    refrigerant: FLUID,
    compressor: {
      displacement: 20e-6,
      speed: 48.33,
      etaVolumetric: 0.85,
      etaIsentropic: 0.7,
      heatLossFraction: 0.08,
    },
    expansion: { kind: 'txv', superheat: 8 },
  };
}

const PI4 = Math.PI / 4;

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

describe('computeCharge — liquid line', () => {
  it('liquid-line mass equals ρ·A·L exactly', () => {
    const L = 3;
    const ID = 0.008;
    const spec = baseSpec();
    spec.lines = { liquid: line(L, ID) };

    const res = computeCharge(props, FLUID, spec, baseState);
    const item = res.items.find((i) => i.segment === 'liquidLine');
    expect(item).toBeDefined();

    // The module evaluates liquid density at (Pc − ΔP_liq/2, T3); ΔP_liq = 0 here.
    const rho = props.props('D', 'P', baseState.Pc, 'T', baseState.T3, FLUID);
    const V = PI4 * ID * ID * L;
    expect(item!.volume).toBeCloseTo(V, 12);
    expect(item!.meanDensity).toBeCloseTo(rho, 6);
    expect(item!.mass).toBeCloseTo(rho * V, 12);
  });
});

describe('computeCharge — liquid-line phase guard (long line / low subcool)', () => {
  // PLAN-v2 §1.5 scenario: R134a, 15 m × 4 mm liquid line, 0.2 K subcool,
  // ΔP_liq ≈ 40.2 kPa. The mid-line saturation shift exceeds the subcooling,
  // so T3 > Tsat(Pc − ΔP/2) and an UNGUARDED (P,T) flash lands on the
  // superheated-vapor root (~50 kg/m³ instead of ~1145 — a ~23× mass
  // under-count on the largest single inventory item).
  function lowSubcoolState(dpLiquid: number): ChargeStateInputs {
    const TbubC = props.TbubbleAtP(FLUID, baseState.Pc);
    const T3 = TbubC - 0.2;
    const h3 = props.props('H', 'P', baseState.Pc, 'T', T3, FLUID);
    return { ...baseState, T3, h3, h4: h3, dpLiquid };
  }

  it('keeps a liquid-dominated density when Tsat(Pmid) shifts below T3', () => {
    const st = lowSubcoolState(40.2e3);
    const spec = baseSpec();
    spec.lines = { liquid: line(15, 0.004) };

    const res = computeCharge(props, FLUID, spec, st);
    const item = res.items.find((i) => i.segment === 'liquidLine')!;
    expect(item).toBeDefined();

    const Pmid = st.Pc - 0.5 * st.dpLiquid;
    const rhoF = props.props('D', 'P', Pmid, 'Q', 0, FLUID);
    const rhoG = props.props('D', 'P', Pmid, 'Q', 1, FLUID);
    // Sanity: this really is the flip regime (T3 above Tsat at mid-line).
    expect(st.T3).toBeGreaterThan(props.TdewAtP(FLUID, Pmid));
    // Not the superheated-vapor root…
    expect(item.meanDensity).toBeGreaterThan(10 * rhoG);
    // …but a liquid-dominated two-phase mean for a barely-flashed line.
    expect(item.meanDensity).toBeGreaterThan(0.8 * rhoF);
    expect(item.meanDensity).toBeLessThanOrEqual(rhoF);
  });

  it('is continuous in ΔP_liq across the flip threshold (no ~20× cliff)', () => {
    const spec = baseSpec();
    spec.lines = { liquid: line(15, 0.004) };
    const densityAt = (dp: number): number => {
      const res = computeCharge(props, FLUID, spec, lowSubcoolState(dp));
      return res.items.find((i) => i.segment === 'liquidLine')!.meanDensity;
    };
    // Sweep across the threshold (~11 kPa at 0.2 K subcool for R134a).
    const dps = [0, 5e3, 10e3, 12e3, 15e3, 20e3, 30e3, 40e3];
    const rhos = dps.map(densityAt);
    for (let i = 1; i < rhos.length; i++) {
      const ratio = rhos[i - 1] / rhos[i];
      expect(ratio).toBeGreaterThan(1 / 1.1);
      expect(ratio).toBeLessThan(1.1);
    }
  });
});

describe('computeCharge — two-phase line ordering', () => {
  it('Zivi mass > homogeneous mass > all-vapor mass', () => {
    const spec = baseSpec();
    spec.lines = { twoPhase: line(2, 0.01) };
    const res = computeCharge(props, FLUID, spec, baseState);
    const item = res.items.find((i) => i.segment === 'twoPhaseLine')!;
    expect(item).toBeDefined();

    const rhoG = props.props('D', 'P', baseState.Pe, 'Q', 1, FLUID);
    const rhoF = props.props('D', 'P', baseState.Pe, 'Q', 0, FLUID);
    const x4 = props.props('Q', 'P', baseState.Pe, 'H', baseState.h4, FLUID);
    expect(x4).toBeGreaterThan(0);
    expect(x4).toBeLessThan(1);

    const V = item.volume;
    // Zivi (used by the module).
    const massZivi = item.mass;
    // Homogeneous mixture density 1/ρ = x/ρg + (1−x)/ρf.
    const rhoHom = 1 / (x4 / rhoG + (1 - x4) / rhoF);
    const massHom = rhoHom * V;
    // All-vapor.
    const massVap = rhoG * V;

    // Confirm the module used the Zivi mean density.
    expect(item.meanDensity).toBeCloseTo(ziviMeanDensity(x4, rhoG, rhoF), 6);

    expect(massZivi).toBeGreaterThan(massHom);
    expect(massHom).toBeGreaterThan(massVap);
  });
});

describe('computeCharge — evaporator inventory vs inlet quality', () => {
  it('inventory decreases as inlet quality x4 rises', () => {
    const spec = baseSpec();
    spec.volumes = { evaporator: 1e-4 };

    // Build three states with increasing inlet quality by choosing h4 between
    // the saturated-liquid and saturated-vapor enthalpies at Pe.
    const hLiq = props.props('H', 'P', baseState.Pe, 'Q', 0, FLUID);
    const hVap = props.props('H', 'P', baseState.Pe, 'Q', 1, FLUID);
    const massForQuality = (x: number): number => {
      const h4 = hLiq + x * (hVap - hLiq);
      const st: ChargeStateInputs = { ...baseState, h4, h3: h4 };
      const res = computeCharge(props, FLUID, spec, st);
      return res.items.find((i) => i.segment === 'evaporator')!.mass;
    };

    const mLow = massForQuality(0.1);
    const mMid = massForQuality(0.3);
    const mHigh = massForQuality(0.5);

    expect(mLow).toBeGreaterThan(mMid);
    expect(mMid).toBeGreaterThan(mHigh);
  });
});

describe('computeCharge — total consistency', () => {
  it('total equals the sum of item masses over all segments', () => {
    const spec = baseSpec();
    spec.lines = {
      suction: line(4, 0.012),
      discharge: line(1.5, 0.01),
      liquid: line(2, 0.008),
      twoPhase: line(1, 0.01),
    };
    spec.volumes = { condenser: 2e-4, evaporator: 1e-4 };

    const res = computeCharge(props, FLUID, spec, baseState);
    // All six segments present.
    expect(res.items).toHaveLength(6);

    const sum = res.items.reduce((acc, i) => acc + i.mass, 0);
    expect(res.total).toBeCloseTo(sum, 12);
    // Every mass positive and finite.
    for (const i of res.items) {
      expect(Number.isFinite(i.mass)).toBe(true);
      expect(i.mass).toBeGreaterThan(0);
    }
  });

  it('emits no items when neither lines nor volumes are given', () => {
    const res = computeCharge(props, FLUID, baseSpec(), baseState);
    expect(res.items).toHaveLength(0);
    expect(res.total).toBe(0);
  });
});
