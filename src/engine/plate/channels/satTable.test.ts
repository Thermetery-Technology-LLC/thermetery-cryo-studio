/**
 * Tests for the per-solve saturation table + Fritsch–Carlson C¹ interpolation.
 *
 * Three groups:
 *  A. Pure interpolation on SYNTHETIC tables (no WASM) — exact linear-in-lnP
 *     reproduction, FC monotonicity/no-overshoot, and endpoint clamping.
 *  B. Real CoolProp WASM (same test-adapter pattern as cycle.test.ts): a built
 *     R134a table interpolates back to direct props() calls within tolerance,
 *     and two builds are JSON-identical (determinism).
 *  C. Degradation: stub PropsAPI throwing PropsError above a pressure threshold
 *     drives the >10% drop warning and the <8-point critical/null path.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../../props/api';
import type { PropsAPI } from '../../props/api';
import type { SatTable } from '../../types';
import { buildSatTable, makeSatInterp, CHANNEL_PROPS_RANGE } from './satTable';

// ---------------------------------------------------------------------------
// Synthetic-table helpers (Group A) — no WASM needed
// ---------------------------------------------------------------------------

/** Build a SatTable whose P is log-spaced and whose columns come from fns of lnP. */
function syntheticTable(
  P: number[],
  makeCol: (lnP: number, i: number) => Partial<Record<keyof SatTable, number>>,
): SatTable {
  const n = P.length;
  const arr = (): Float64Array => new Float64Array(n);
  const cols = {
    Tbubble: arr(),
    Tdew: arr(),
    hF: arr(),
    hG: arr(),
    rhoF: arr(),
    rhoG: arr(),
    muF: arr(),
    muG: arr(),
    kF: arr(),
    kG: arr(),
    cpF: arr(),
    cpG: arr(),
    sigma: arr(),
  };
  const keys = Object.keys(cols) as (keyof typeof cols)[];
  for (let i = 0; i < n; i++) {
    const lnP = Math.log(P[i]);
    const v = makeCol(lnP, i);
    for (const k of keys) {
      cols[k][i] = v[k] ?? 0;
    }
  }
  return {
    fluid: 'SYNTH',
    Pcrit: 5e6,
    Tcrit: 400,
    molarMass: 0.05,
    P: Float64Array.from(P),
    ...cols,
  };
}

function logSpaced(lo: number, hi: number, n: number): number[] {
  const out: number[] = [];
  const lnLo = Math.log(lo);
  const lnHi = Math.log(hi);
  for (let i = 0; i < n; i++) out.push(Math.exp(lnLo + ((lnHi - lnLo) * i) / (n - 1)));
  return out;
}

// ---------------------------------------------------------------------------
// Group A: pure interpolation
// ---------------------------------------------------------------------------

describe('makeSatInterp — pure interpolation (synthetic)', () => {
  it('A1: exactly-linear column in lnP is reproduced to 1e-12 at arbitrary queries', () => {
    const P = logSpaced(1e5, 1e6, 24);
    // Tdew = a + b·lnP exactly; a monotone-cubic reproduces linear data exactly.
    const a = 12.5;
    const b = -3.25;
    const table = syntheticTable(P, (lnP) => ({ Tdew: a + b * lnP, hF: 100 + 7 * lnP }));
    const interp = makeSatInterp(table);

    // Arbitrary off-grid query pressures spanning the interior.
    const queries = [1.3e5, 2.7e5, 3.14159e5, 5e5, 7.77e5, 9.5e5];
    for (const Pq of queries) {
      const s = interp.at(Pq);
      const expTdew = a + b * Math.log(Pq);
      const expHF = 100 + 7 * Math.log(Pq);
      expect(Math.abs(s.Tdew - expTdew)).toBeLessThan(1e-12);
      expect(Math.abs(s.hF - expHF)).toBeLessThan(1e-12);
    }
    // No clamp flags for interior queries.
    expect(interp.clampedLow).toBe(false);
    expect(interp.clampedHigh).toBe(false);
  });

  it('A2: monotone-increasing column stays monotone (no overshoot) at 200 dense queries', () => {
    const P = logSpaced(1e5, 2e6, 16);
    // A monotone-increasing but nonlinear column with sharp curvature — a natural
    // cubic spline would overshoot here; Fritsch–Carlson must not.
    const table = syntheticTable(P, (_lnP, i) => {
      // strictly increasing, with a near-flat region then a jump
      const steps = [0, 0.01, 0.02, 0.03, 0.04, 0.05, 0.06, 5, 5.01, 5.02, 5.03, 8, 8.001, 8.002, 8.003, 12];
      return { rhoF: steps[i] };
    });
    const interp = makeSatInterp(table);

    let prev = -Infinity;
    let prevP = -Infinity;
    for (let q = 0; q < 200; q++) {
      const frac = q / 199;
      const Pq = Math.exp(Math.log(1e5) + frac * (Math.log(2e6) - Math.log(1e5)));
      const s = interp.at(Pq);
      // Monotone non-decreasing along increasing P.
      if (prevP > -Infinity) {
        expect(s.rhoF).toBeGreaterThanOrEqual(prev - 1e-9);
      }
      // Within the global data envelope (no overshoot beyond knot range).
      expect(s.rhoF).toBeGreaterThanOrEqual(0 - 1e-9);
      expect(s.rhoF).toBeLessThanOrEqual(12 + 1e-9);
      prev = s.rhoF;
      prevP = Pq;
    }
  });

  it('A3: step-like data — interpolant stays within [min,max] of bracketing knots', () => {
    const P = logSpaced(1e5, 1e6, 10);
    // A monotone step: FC must keep every sample within the two bracketing knots.
    const vals = [1, 1, 1, 1, 10, 10, 10, 10, 10, 10];
    const table = syntheticTable(P, (_lnP, i) => ({ kF: vals[i] }));
    const interp = makeSatInterp(table);
    const lnP = P.map((p) => Math.log(p));

    for (let q = 0; q <= 300; q++) {
      const frac = q / 300;
      const Pq = Math.exp(Math.log(1e5) + frac * (Math.log(1e6) - Math.log(1e5)));
      const xq = Math.log(Pq);
      // Locate bracketing knots.
      let seg = 0;
      while (seg < lnP.length - 2 && lnP[seg + 1] <= xq) seg++;
      const knotLo = Math.min(vals[seg], vals[seg + 1]);
      const knotHi = Math.max(vals[seg], vals[seg + 1]);
      const s = interp.at(Pq);
      expect(s.kF).toBeGreaterThanOrEqual(knotLo - 1e-9);
      expect(s.kF).toBeLessThanOrEqual(knotHi + 1e-9);
    }
  });

  it('A4: query below P[0] clamps to the P[0] sample and sets clampedLow', () => {
    const P = logSpaced(2e5, 2e6, 12);
    const table = syntheticTable(P, (lnP) => ({ Tdew: 3 + 2 * lnP, rhoG: 50 - 4 * lnP }));
    const interp = makeSatInterp(table);

    const endpoint = interp.at(P[0]);
    expect(interp.clampedLow).toBe(false); // exactly at P[0] is not "below"

    const below = interp.at(P[0] * 0.5);
    expect(interp.clampedLow).toBe(true);
    expect(interp.clampedHigh).toBe(false);
    // Clamped sample equals the P[0] sample exactly.
    expect(below.Tdew).toBeCloseTo(endpoint.Tdew, 12);
    expect(below.rhoG).toBeCloseTo(endpoint.rhoG, 12);
    // Everything finite.
    for (const v of Object.values(below)) expect(Number.isFinite(v)).toBe(true);
  });

  it('A4b: query above P[last] clamps to the P[last] sample and sets clampedHigh', () => {
    const P = logSpaced(2e5, 2e6, 12);
    const table = syntheticTable(P, (lnP) => ({ Tdew: 3 + 2 * lnP }));
    const interp = makeSatInterp(table);
    const top = interp.at(P[P.length - 1]);
    expect(interp.clampedHigh).toBe(false);
    const above = interp.at(P[P.length - 1] * 2);
    expect(interp.clampedHigh).toBe(true);
    expect(above.Tdew).toBeCloseTo(top.Tdew, 12);
  });

  it('A5: hfg is exactly hG − hF at every query', () => {
    const P = logSpaced(1e5, 1e6, 20);
    const table = syntheticTable(P, (lnP) => ({ hF: 200 + 3 * lnP, hG: 500 - 1.5 * lnP }));
    const interp = makeSatInterp(table);
    for (const Pq of [1.1e5, 4e5, 8e5]) {
      const s = interp.at(Pq);
      expect(s.hfg).toBeCloseTo(s.hG - s.hF, 12);
    }
  });
});

// ---------------------------------------------------------------------------
// Real CoolProp WASM adapter (same pattern as cycle.test.ts)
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
      throw new Error('saturationDome not needed in satTable tests');
    },
    fluids: () => [],
  };
}

// ---------------------------------------------------------------------------
// Group B: real WASM
// ---------------------------------------------------------------------------

describe('buildSatTable — real CoolProp WASM (R134a)', () => {
  let props: PropsAPI;
  beforeAll(async () => {
    const cp = await initCoolProp();
    props = makeTestProps(cp);
  }, 120_000);

  it('B1: interpolates Tdew/rhoF/rhoG/hF/hG within 0.1% of direct props at 25 off-grid P', () => {
    const pLo = 1.0e5;
    const pHi = 9.0e5;
    const { table, warnings } = buildSatTable(props, 'R134a', pLo, pHi, 64);
    expect(table).not.toBeNull();
    // No critical warnings for a healthy range.
    expect(warnings.some((w) => w.severity === 'critical')).toBe(false);
    const interp = makeSatInterp(table!);

    // molarMass in kg/mol (R134a ≈ 0.102 kg/mol).
    expect(table!.molarMass).toBeGreaterThan(0.10);
    expect(table!.molarMass).toBeLessThan(0.11);

    // 25 off-grid pressures strictly inside [P[0], P[last]] (avoid clamping).
    const p0 = table!.P[0];
    const pN = table!.P[table!.P.length - 1];
    const lnLo = Math.log(p0 * 1.001);
    const lnHi = Math.log(pN * 0.999);
    for (let i = 0; i < 25; i++) {
      // Non-uniform sampling that never lands exactly on a grid node.
      const frac = (i + 0.37) / 25;
      const Pq = Math.exp(lnLo + frac * (lnHi - lnLo));
      const s = interp.at(Pq);

      const relTdew = Math.abs(s.Tdew - props.props('T', 'P', Pq, 'Q', 1, 'R134a')) / props.props('T', 'P', Pq, 'Q', 1, 'R134a');
      const relRhoF = Math.abs(s.rhoF - props.props('D', 'P', Pq, 'Q', 0, 'R134a')) / props.props('D', 'P', Pq, 'Q', 0, 'R134a');
      const relRhoG = Math.abs(s.rhoG - props.props('D', 'P', Pq, 'Q', 1, 'R134a')) / props.props('D', 'P', Pq, 'Q', 1, 'R134a');
      const hFd = props.props('H', 'P', Pq, 'Q', 0, 'R134a');
      const hGd = props.props('H', 'P', Pq, 'Q', 1, 'R134a');
      // Enthalpies are relative to an arbitrary reference (can be ~0), so compare
      // against the local span (hfg) rather than the absolute value.
      const hfgD = hGd - hFd;
      const relHF = Math.abs(s.hF - hFd) / Math.abs(hfgD);
      const relHG = Math.abs(s.hG - hGd) / Math.abs(hfgD);

      expect(relTdew, `Tdew relerr at ${Pq.toFixed(0)} Pa`).toBeLessThan(1e-3);
      expect(relRhoF, `rhoF relerr at ${Pq.toFixed(0)} Pa`).toBeLessThan(1e-3);
      expect(relRhoG, `rhoG relerr at ${Pq.toFixed(0)} Pa`).toBeLessThan(1e-3);
      expect(relHF, `hF relerr at ${Pq.toFixed(0)} Pa`).toBeLessThan(1e-3);
      expect(relHG, `hG relerr at ${Pq.toFixed(0)} Pa`).toBeLessThan(1e-3);

      // hfg consistent with direct latent heat.
      expect(Math.abs(s.hfg - hfgD) / Math.abs(hfgD)).toBeLessThan(1e-3);
    }
  });

  it('B2: two builds produce JSON-identical tables (determinism)', () => {
    const a = buildSatTable(props, 'R134a', 1.0e5, 9.0e5, 64).table!;
    const b = buildSatTable(props, 'R134a', 1.0e5, 9.0e5, 64).table!;
    const dump = (t: SatTable) => ({
      fluid: t.fluid,
      Pcrit: t.Pcrit,
      Tcrit: t.Tcrit,
      molarMass: t.molarMass,
      P: Array.from(t.P),
      Tbubble: Array.from(t.Tbubble),
      Tdew: Array.from(t.Tdew),
      hF: Array.from(t.hF),
      hG: Array.from(t.hG),
      rhoF: Array.from(t.rhoF),
      rhoG: Array.from(t.rhoG),
      muF: Array.from(t.muF),
      muG: Array.from(t.muG),
      kF: Array.from(t.kF),
      kG: Array.from(t.kG),
      cpF: Array.from(t.cpF),
      cpG: Array.from(t.cpG),
      sigma: Array.from(t.sigma),
    });
    expect(JSON.stringify(dump(b))).toBe(JSON.stringify(dump(a)));
  });

  it('B3: pHi is clamped below 0.95·Pcrit even when the caller asks for more', () => {
    const Pcrit = props.Pcrit('R134a');
    // Ask for a top well above Pcrit; the table must not exceed 0.95·Pcrit.
    const { table } = buildSatTable(props, 'R134a', 1.0e5, 2 * Pcrit, 48);
    expect(table).not.toBeNull();
    const pTop = table!.P[table!.P.length - 1];
    expect(pTop).toBeLessThanOrEqual(0.95 * Pcrit + 1);
    expect(pTop).toBeGreaterThan(0.5 * Pcrit); // sanity: it did reach high P
  });
});

// ---------------------------------------------------------------------------
// Group C: degradation with stub PropsAPI
// ---------------------------------------------------------------------------

/**
 * Stub PropsAPI that returns simple finite numbers, but throws PropsError for
 * any props() call whose pressure exceeds `failAbove`. Scalars are constant.
 */
function makeStubProps(failAbove: number): PropsAPI {
  const props = (o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number => {
    // The pressure is whichever of the two state values is the 'P' input.
    const P = n1 === 'P' ? v1 : n2 === 'P' ? v2 : NaN;
    if (Number.isFinite(P) && P > failAbove) {
      throw new PropsError(`stub: no props above ${failAbove} Pa`, `PropsSI('${o}','${n1}',${v1},'${n2}',${v2},'${fluid}')`);
    }
    // Return something plausible and finite; the exact value is irrelevant here.
    if (o === 'M') return 0.05;
    return 100 + Math.log(P) * (o === 'D' ? 5 : 1);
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

describe('buildSatTable — degradation', () => {
  it('C1: >10% of points dropped ⇒ a warning-severity CHANNEL_PROPS_RANGE, table still built', () => {
    // Grid [1e5, 1e6], n=100. Fail above 7e5 ⇒ 16 of 100 log-spaced points are
    // dropped (> 10%), but far more than 8 remain ⇒ table is non-null.
    const stub = makeStubProps(7e5);
    const { table, warnings } = buildSatTable(stub, 'R134a', 1e5, 1e6, 100);
    expect(table).not.toBeNull();
    const w = warnings.find((x) => x.code === CHANNEL_PROPS_RANGE);
    expect(w, 'expected a CHANNEL_PROPS_RANGE warning').toBeDefined();
    expect(w!.severity).toBe('warning');
    // Table's top pressure is below the fail threshold (dropped points really gone).
    expect(table!.P[table!.P.length - 1]).toBeLessThanOrEqual(7e5);
    // And it interpolates finitely.
    const interp = makeSatInterp(table!);
    for (const v of Object.values(interp.at(5e5))) expect(Number.isFinite(v)).toBe(true);
  });

  it('C2: fewer than 8 valid points ⇒ table null + critical CHANNEL_PROPS_RANGE', () => {
    // Only 5 of 100 log-spaced points survive: fail just above the 5th grid point.
    const n = 100;
    const lo = 1e5;
    const hi = 1e6;
    const lnLo = Math.log(lo);
    const lnHi = Math.log(hi);
    const p5 = Math.exp(lnLo + ((lnHi - lnLo) * 4) / (n - 1)); // 5th point (index 4)
    const p6 = Math.exp(lnLo + ((lnHi - lnLo) * 5) / (n - 1));
    const failAbove = (p5 + p6) / 2; // keeps indices 0..4 (5 points), drops the rest
    const stub = makeStubProps(failAbove);
    const { table, warnings } = buildSatTable(stub, 'R134a', lo, hi, n);
    expect(table).toBeNull();
    const w = warnings.find((x) => x.code === CHANNEL_PROPS_RANGE);
    expect(w, 'expected a critical CHANNEL_PROPS_RANGE warning').toBeDefined();
    expect(w!.severity).toBe('critical');
  });

  it('C3: sigma-only failure keeps the row (nearest-neighbor sigma fill)', () => {
    // Stub that succeeds for every column EXCEPT surface tension ('I'), which
    // fails above a mid pressure — those rows must survive with filled sigma.
    const failSigmaAbove = 5e5;
    const props: PropsAPI = {
      props: (o, n1, v1, n2, v2, fluid) => {
        const P = n1 === 'P' ? v1 : n2 === 'P' ? v2 : NaN;
        if (o === 'I' && Number.isFinite(P) && P > failSigmaAbove) {
          throw new PropsError('stub: no sigma up here', `PropsSI('I',…,'${fluid}')`);
        }
        if (o === 'M') return 0.05;
        if (o === 'I') return 0.02 - 1e-8 * P; // decreasing, finite
        return 100 + Math.log(P) * (o === 'D' ? 5 : 1);
      },
      TdewAtP: () => 250,
      TbubbleAtP: () => 250,
      PdewAtT: () => 1e5,
      PbubbleAtT: () => 1e5,
      Tcrit: () => 400,
      Pcrit: () => 5e6,
      Tmin: () => 200,
      Pmin: () => 1e4,
      saturationDome: () => {
        throw new Error('nope');
      },
      fluids: () => [],
    };
    const n = 40;
    const { table, warnings } = buildSatTable(props, 'R134a', 1e5, 1e6, n);
    expect(table).not.toBeNull();
    // No point dropped (sigma-only failures keep the row), so no drop warning.
    expect(warnings.length).toBe(0);
    expect(table!.P.length).toBe(n);
    // Every sigma value is finite (filled from a valid neighbor).
    for (let i = 0; i < table!.sigma.length; i++) {
      expect(Number.isFinite(table!.sigma[i]), `sigma[${i}] finite`).toBe(true);
    }
    // Rows above the sigma-fail pressure were filled from the last valid sigma.
    const idxFirstFail = Array.from(table!.P).findIndex((p) => p > failSigmaAbove);
    if (idxFirstFail > 0) {
      const lastValid = table!.sigma[idxFirstFail - 1];
      expect(table!.sigma[idxFirstFail]).toBeCloseTo(lastValid, 12);
    }
  });

  it('C4: unreadable scalars (Pcrit throws) ⇒ table null + critical warning', () => {
    const props = makeStubProps(1e12);
    const broken: PropsAPI = {
      ...props,
      Pcrit: () => {
        throw new PropsError('stub: no Pcrit', "Props1SI('X','PCRIT')");
      },
    };
    const { table, warnings } = buildSatTable(broken, 'X', 1e5, 1e6, 32);
    expect(table).toBeNull();
    expect(warnings.some((w) => w.code === CHANNEL_PROPS_RANGE && w.severity === 'critical')).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Group D: D-E8γ-4 'eos' column mode (transport soft like sigma; R1150 unblock)
// ---------------------------------------------------------------------------

/**
 * Stub whose transport props ('V' viscosity, 'L' conductivity) FAIL per a predicate on pressure,
 * while every EOS / cp / sigma prop stays finite — the shape of R1150/Ethylene (μ, k non-finite
 * in both phases; T/ρ/h/cp/σ all valid). Transport values vary with P so back-fill is meaningful.
 */
function makeTransportStub(transportFails: (P: number) => boolean): PropsAPI {
  const props = (o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number => {
    const P = n1 === 'P' ? v1 : n2 === 'P' ? v2 : NaN;
    if ((o === 'V' || o === 'L') && Number.isFinite(P) && transportFails(P)) {
      throw new PropsError(`stub: no ${o} at ${P} Pa`, `PropsSI('${o}',…,'${fluid}')`);
    }
    if (o === 'M') return 0.028; // ~ethylene molar mass, kg/mol
    if (o === 'V') return 1e-5 + 1e-11 * P; // viscosity, varies with P
    if (o === 'L') return 0.01 + 1e-9 * P; // conductivity, varies with P
    if (o === 'I') return 0.02 - 1e-8 * P; // sigma, finite
    return 100 + Math.log(P) * (o === 'D' ? 5 : o === 'C' ? 3 : 1); // T/h/rho/cp, finite & distinct
  };
  return {
    props,
    TdewAtP: (f, P) => props('T', 'P', P, 'Q', 1, f),
    TbubbleAtP: (f, P) => props('T', 'P', P, 'Q', 0, f),
    PdewAtT: () => 1e5,
    PbubbleAtT: () => 1e5,
    Tcrit: () => 282,
    Pcrit: () => 5e6,
    Tmin: () => 110,
    Pmin: () => 1e4,
    saturationDome: () => {
      throw new Error('not used');
    },
    fluids: () => [],
  };
}

describe("buildSatTable — 'eos' column mode (D-E8γ-4)", () => {
  const ALL_KEYS = [
    'P',
    'Tbubble',
    'Tdew',
    'hF',
    'hG',
    'rhoF',
    'rhoG',
    'muF',
    'muG',
    'kF',
    'kG',
    'cpF',
    'cpG',
    'sigma',
  ] as const;

  it("eos == full byte-for-byte when transport is fully valid ('full' behavior unchanged)", () => {
    const stub = makeTransportStub(() => false); // transport always valid
    const n = 24;
    const full = buildSatTable(stub, 'R1150', 1e5, 1e6, n, 'full');
    const eos = buildSatTable(stub, 'R1150', 1e5, 1e6, n, 'eos');
    expect(eos.warnings).toEqual(full.warnings);
    expect('transportValid' in (eos.table as object)).toBe(false);
    for (const key of ALL_KEYS) {
      expect(Array.from(eos.table![key])).toEqual(Array.from(full.table![key]));
    }
  });

  it('eos: a transport-only failure KEEPS the row (full row-gates it away) and back-fills', () => {
    const stub = makeTransportStub((P) => P > 5e5);
    const n = 40;
    const full = buildSatTable(stub, 'R1150', 1e5, 1e6, n, 'full');
    const eos = buildSatTable(stub, 'R1150', 1e5, 1e6, n, 'eos');
    // full DROPS every row above 5e5 (transport row-gates); eos keeps them all.
    expect(full.table!.P.length).toBeLessThan(n);
    expect(eos.table!.P.length).toBe(n);
    // Some rows still have valid transport ⇒ no zero-fill, no flag, no transport warning.
    expect('transportValid' in (eos.table as object)).toBe(false);
    for (let i = 0; i < eos.table!.muF.length; i++) {
      expect(Number.isFinite(eos.table!.muF[i])).toBe(true);
      expect(Number.isFinite(eos.table!.kG[i])).toBe(true);
    }
    // The first back-filled row carries the nearest (left) valid neighbor's value exactly.
    const idxFail = Array.from(eos.table!.P).findIndex((p) => p > 5e5);
    expect(idxFail).toBeGreaterThan(0);
    expect(eos.table!.muF[idxFail]).toBe(eos.table!.muF[idxFail - 1]);
    expect(eos.table!.kF[idxFail]).toBe(eos.table!.kF[idxFail - 1]);
  });

  it('eos: a ZERO-valid transport column ⇒ zero-fill + transportValid:false + ONE warning naming the columns', () => {
    const stub = makeTransportStub(() => true); // μ/k fail at EVERY pressure, both phases (R1150)
    const n = 32;
    const { table, warnings } = buildSatTable(stub, 'R1150', 1e5, 1e6, n, 'eos');
    expect(table).not.toBeNull();
    // Every row kept — the EOS/cp/sigma columns gate, and they are all valid.
    expect(table!.P.length).toBe(n);
    // Transport zero-filled.
    for (const col of [table!.muF, table!.muG, table!.kF, table!.kG]) {
      for (let i = 0; i < col.length; i++) expect(col[i]).toBe(0);
    }
    // The table flag + EXACTLY ONE warning naming all four columns.
    expect(table!.transportValid).toBe(false);
    const range = warnings.filter((w) => w.code === CHANNEL_PROPS_RANGE);
    expect(range).toHaveLength(1);
    expect(range[0].severity).toBe('warning');
    for (const c of ['muF', 'muG', 'kF', 'kG']) expect(range[0].message).toContain(c);
    // The EOS / cp / sigma columns remain usable (the flooded closure consumes only these).
    for (const col of [table!.Tbubble, table!.Tdew, table!.hF, table!.rhoF, table!.cpF, table!.sigma]) {
      for (let i = 0; i < col.length; i++) expect(Number.isFinite(col[i])).toBe(true);
    }
  });
});
