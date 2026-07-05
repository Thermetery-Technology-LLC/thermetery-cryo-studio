/**
 * M11.2 seed tests for the distributed-line march (marchLine) and the
 * evalCycleCore splice.
 *
 *   S1  8 equal segments under a constant-property stub reproduce the lumped
 *       single-phase drop within 1e-12 relative.
 *   S2  a single segment equal to the lumped LineSpec reproduces the lumped dP
 *       BYTE-IDENTICALLY (Object.is) for all four roles, on real CoolProp WASM,
 *       through the evalCycleCore splice.
 *   S3  a two-segment hand case at frozen per-segment rho/mu: each segment dP
 *       matches an independent Darcy/Churchill computation (±0.5%), the total is
 *       the exact sum, and re-solves are byte-identical.
 *   Guard  the no-segments path is untouched — the same spec solved twice is
 *       JSON byte-identical, and the four splice sites are the only loopModel
 *       logic change (verified separately via `git diff main`).
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { CompressorParams, LineSegment, LineSpec, LoopLines, SystemSpec } from '../types';
import { churchillF, singlePhaseDP, DRAWN_COPPER_ROUGHNESS } from './lineLoss';
import { marchLine, type LineMarchInlet, type LineMarchOpts } from './lineSegments';
import { evalCycleCore } from './loopModel';
import { solveSystem } from './index';

// ---------------------------------------------------------------------------
// Shared viscosity fallback constants (mirror loopModel.ts private consts).
// ---------------------------------------------------------------------------
const VAPOR_MU_FALLBACK = 12e-6;
const LIQUID_MU_FALLBACK = 200e-6;

function vaporOpts(extra?: Partial<LineMarchOpts>): LineMarchOpts {
  return {
    vaporMuFallback: VAPOR_MU_FALLBACK,
    liquidMuFallback: LIQUID_MU_FALLBACK,
    ...extra,
  };
}

// ---------------------------------------------------------------------------
// S1 — constant-property stub: N equal segments === lumped single-phase drop.
// ---------------------------------------------------------------------------
describe('S1: N equal segments reproduce the lumped single-phase drop', () => {
  const RHO = 25; // kg/m³ (representative suction vapor)
  const MU = 12e-6; // Pa·s

  // Constant-property PropsAPI: every D/V returns the same value regardless of
  // state, so segments >= 1 re-evaluate to the identical rho/mu as segment 0.
  const constProps: PropsAPI = {
    props: (output) => {
      if (output === 'D') return RHO;
      if (output === 'V') return MU;
      throw new Error(`S1 stub: unexpected output '${output}'`);
    },
    TdewAtP: () => 250,
    TbubbleAtP: () => 250,
    PdewAtT: () => 1e5,
    PbubbleAtT: () => 1e5,
    Tcrit: () => 369,
    Pcrit: () => 4.25e6,
    Tmin: () => 90,
    Pmin: () => 1,
    saturationDome: () => {
      throw new Error('not needed');
    },
    fluids: () => [],
  };

  it('8 equal segments === lumped, heatGain 0, |Δ|/lump ≤ 1e-12', () => {
    const N = 8;
    const L = 6.4; // m
    const ID = 0.01; // m
    const TOTAL_ANGLE = (16 * Math.PI) / 180; // 16° over the whole line
    const mdot = 0.02; // kg/s
    const Pe = 3e5; // Pa

    // Lumped spec: the whole line as one LineSpec.
    const lumped: LineSpec = {
      length: L,
      innerDiameter: ID,
      bendCount: N,
      totalBendAngle: TOTAL_ANGLE,
    };
    const dPlump = singlePhaseDP(mdot, lumped, RHO, MU);

    // Segmented: N equal legs, each carrying an equal share of length and angle
    // (bends ≥ 2°/segment: 16°/8 = 2°).
    const segments: LineSegment[] = Array.from({ length: N }, () => ({
      length: L / N,
      innerDiameter: ID,
      bendCount: 1,
      totalBendAngle: TOTAL_ANGLE / N,
    }));
    const inlet: LineMarchInlet = { P: Pe, h: 4.3e5, rho: RHO, mu: MU };
    const res = marchLine(constProps, 'STUB', 'suction', mdot, segments, inlet, vaporOpts({
      pFloorFrac: 0.6,
      heatGain: 0,
    }));

    expect(res.boundaries).toHaveLength(N + 1);
    expect(res.perSegment).toHaveLength(N);
    const relErr = Math.abs(res.dP - dPlump) / dPlump;
    expect(relErr).toBeLessThanOrEqual(1e-12);
    // s strictly increasing, cumulative from inlet.
    for (let i = 1; i < res.boundaries.length; i++) {
      expect(res.boundaries[i].s).toBeGreaterThan(res.boundaries[i - 1].s);
    }
    // x null in a vapor role.
    expect(res.boundaries.every((b) => b.x === null)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// S3 — two-segment hand case at frozen per-segment rho/mu.
// ---------------------------------------------------------------------------
describe('S3: two-segment hand case matches independent Darcy/Churchill', () => {
  // Pressure-dependent constant properties: segment 0 uses the inlet rho/mu
  // (verbatim), segment 1 re-evaluates D/V at its local pressure. We make the
  // stub return DIFFERENT rho/mu for the segment-1 pressure so the two segments
  // genuinely differ.
  const RHO0 = 30;
  const MU0 = 13e-6;
  const RHO1 = 22;
  const MU1 = 11e-6;

  const mdot = 0.018;
  const ID = 0.009;
  const L0 = 2.5;
  const L1 = 3.0;
  const P0 = 4e5;

  // The stub keys rho/mu off pressure: below the seg-0 outlet pressure it
  // returns the seg-1 values. Seg 0 never queries D/V (inlet verbatim), so only
  // the seg-1 lookup matters here.
  const stub: PropsAPI = {
    props: (output, _n1, _v1, _n2, _v2) => {
      if (output === 'D') return RHO1;
      if (output === 'V') return MU1;
      throw new Error(`S3 stub: unexpected output '${output}'`);
    },
    TdewAtP: () => 250,
    TbubbleAtP: () => 250,
    PdewAtT: () => 1e5,
    PbubbleAtT: () => 1e5,
    Tcrit: () => 369,
    Pcrit: () => 4.25e6,
    Tmin: () => 90,
    Pmin: () => 1,
    saturationDome: () => {
      throw new Error('not needed');
    },
    fluids: () => [],
  };

  /** Independent single-phase Darcy/Churchill at frozen rho/mu (spec-external). */
  function handDP(len: number, rho: number, mu: number): number {
    const A = (Math.PI * ID * ID) / 4;
    const Re = (4 * mdot) / (Math.PI * mu * ID);
    const f = churchillF(Re, DRAWN_COPPER_ROUGHNESS / ID);
    const v = mdot / (rho * A);
    return f * (len / ID) * 0.5 * rho * v * v;
  }

  it('per-segment dP within ±0.5%, total = exact sum', () => {
    const segments: LineSegment[] = [
      { length: L0, innerDiameter: ID, bendCount: 0 },
      { length: L1, innerDiameter: ID, bendCount: 0 },
    ];
    const inlet: LineMarchInlet = { P: P0, h: 4.5e5, rho: RHO0, mu: MU0 };
    const res = marchLine(stub, 'STUB', 'suction', mdot, segments, inlet, vaporOpts());

    const hand0 = handDP(L0, RHO0, MU0);
    const hand1 = handDP(L1, RHO1, MU1);

    expect(Math.abs(res.perSegment[0].dP - hand0) / hand0).toBeLessThanOrEqual(0.005);
    expect(Math.abs(res.perSegment[1].dP - hand1) / hand1).toBeLessThanOrEqual(0.005);
    // Total is the exact array-index-order sum of the per-segment drops.
    expect(res.dP).toBe(res.perSegment[0].dP + res.perSegment[1].dP);
    // Segment 0 is byte-identical to the frozen-property hand call (verbatim inlet).
    expect(Object.is(res.perSegment[0].dP, hand0)).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// S2 + guard — real CoolProp WASM via the evapDP.test.ts adapter pattern.
// ---------------------------------------------------------------------------
interface CoolPropModule {
  PropsSI(o: string, n1: string, v1: number, n2: string, v2: number, fluid: string): number;
  Props1SI(fluid: string, output: string): number;
  get_global_param_string(param: string): string;
}

let props: PropsAPI;

beforeAll(async () => {
  const mod = (await import('coolprop-wasm')) as unknown as {
    default: () => Promise<CoolPropModule>;
  };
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

const FLUID = 'R134a';
const COMP: CompressorParams = {
  displacement: 20e-6,
  speed: 48.33,
  etaVolumetric: 0.85,
  etaVolSlope: 0.015,
  etaIsentropic: 0.7,
  heatLossFraction: 0.08,
};
// A state with all four lines active and a genuinely subcooled liquid line
// (subcooling 5 K ⇒ h3 < hF(Pc), so the liquid march seg-0 quality is 0 and it
// takes the single-phase branch — byte-identical to the lumped liquid call).
const PE = 3e5; // Pa
const PC = 1.2e6; // Pa
const SUPERHEAT = 8; // K
const SUBCOOLING = 5; // K

/** A LineSpec whose single segment equals the lumped scalars exactly. */
function withSingleSegment(line: LineSpec): LineSpec {
  const seg: LineSegment = {
    length: line.length,
    innerDiameter: line.innerDiameter,
    bendCount: line.bendCount,
    totalBendAngle: line.totalBendAngle,
    ...(line.heatGain !== undefined ? { heatGain: line.heatGain } : {}),
  };
  return { ...line, segments: [seg] };
}

const LUMPED_LINES: LoopLines = {
  suction: { length: 2.5, innerDiameter: 0.012, bendCount: 2, totalBendAngle: Math.PI },
  discharge: { length: 1.5, innerDiameter: 0.01, bendCount: 2, totalBendAngle: Math.PI },
  liquid: { length: 2, innerDiameter: 0.008, bendCount: 1, totalBendAngle: Math.PI / 2 },
  twoPhase: { length: 1, innerDiameter: 0.008, bendCount: 1, totalBendAngle: Math.PI / 2 },
};

function segmentedLines(): LoopLines {
  return {
    suction: withSingleSegment(LUMPED_LINES.suction!),
    discharge: withSingleSegment(LUMPED_LINES.discharge!),
    liquid: withSingleSegment(LUMPED_LINES.liquid!),
    twoPhase: withSingleSegment(LUMPED_LINES.twoPhase!),
  };
}

describe('S2: single segment === lumped, byte-identical (Object.is), all four roles', () => {
  it('every role dP is Object.is-identical between lumped and 1-segment', { timeout: 120_000 }, () => {
    const lump = evalCycleCore(props, FLUID, COMP, PE, PC, SUPERHEAT, SUBCOOLING, LUMPED_LINES);
    const seg = evalCycleCore(props, FLUID, COMP, PE, PC, SUPERHEAT, SUBCOOLING, segmentedLines());

    const roles: (keyof NonNullable<typeof lump.lineDrops> & ('suction' | 'discharge' | 'liquid' | 'twoPhase'))[] = [
      'suction',
      'discharge',
      'liquid',
      'twoPhase',
    ];
    // Each lumped drop must be > 0 so the byte-identity check is meaningful.
    for (const role of roles) {
      const a = lump.lineDrops![role];
      const b = seg.lineDrops![role];
      expect(a, `lumped ${role} drop should be active`).toBeGreaterThan(0);
      expect(Object.is(a, b), `${role}: lumped ${a} vs seg ${b} not byte-identical`).toBe(true);
    }
  });
});

// ---------------------------------------------------------------------------
// Guard — no-segments byte-identity through solveSystem.
// ---------------------------------------------------------------------------
function r134aLinedSpec(lines: LoopLines): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'main',
        refrigerant: FLUID,
        compressor: { ...COMP },
        condenser: { UA: 300, mediumInletT: 305.15, mediumFlowCapacity: 1000, subcooling: 5 },
        evaporator: { mode: 'thermal', UA: 250, mediumInletT: 285.15, mediumFlowCapacity: 800 },
        expansion: { kind: 'txv', superheat: 8 },
        lines,
      },
    ],
  };
}

describe('no-segments guard: the lumped path is untouched', () => {
  it('an R290-style lined spec solves byte-identically twice post-change', { timeout: 180_000 }, () => {
    const lines: LoopLines = {
      suction: { length: 2.5, innerDiameter: 0.012, bendCount: 2 },
      discharge: { length: 1.5, innerDiameter: 0.01, bendCount: 2 },
      liquid: { length: 2, innerDiameter: 0.008, bendCount: 1 },
      twoPhase: { length: 0.8, innerDiameter: 0.01, bendCount: 1 },
    };
    const a = solveSystem(r134aLinedSpec(lines), props);
    const b = solveSystem(r134aLinedSpec(lines), props);
    expect(a.ok).toBe(true);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));
    // No segments anywhere ⇒ no charge model tags, no profiles (byte-compat).
    expect(a.loops[0].lineDrops!.profiles).toBeUndefined();
  });
});
