/**
 * M11.3 — distributed-line decoration tests (profiles + per-segment charge).
 *
 *   S7  charge continuity — a uniform 8-segment suction line vs the SAME line
 *       lumped: total mass within 5%, exactly one ChargeItem for suctionLine,
 *       `model` tags correct on every item when segmented, and `model` absent
 *       everywhere when no role is segmented.
 *   S8  profile shape — boundaries length n+1, s strictly increasing from 0,
 *       P monotone in the flow direction per role, x null on vapor roles and
 *       x ∈ [0,1] on liquid/two-phase roles.
 *   Byte-identity — a lined (but un-segmented) spec solved twice is
 *       JSON.stringify-equal (the decoration is inert without segments).
 *   Determinism — a segmented spec solved twice is byte-identical incl.
 *       profiles + charge.
 *
 * Real CoolProp WASM via the same test-only PropsAPI adapter as evapDP.test.ts.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { PropsError } from '../props/api';
import type { PropsAPI } from '../props/api';
import type { ChargeItem, LineSegment, LineSpec, LoopSpec, SystemSpec } from '../types';
import { solveSystem } from './index';

// ---------------------------------------------------------------------------
// Test-only PropsAPI adapter — same proven pattern as evapDP.test.ts.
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

// ---------------------------------------------------------------------------
// Spec helpers
// ---------------------------------------------------------------------------

const FLUID = 'R134a';

/** Uniform N-segment split of a straight line (no bends, no heat gain). */
function uniformSegments(length: number, innerDiameter: number, n: number): LineSegment[] {
  const segs: LineSegment[] = [];
  for (let i = 0; i < n; i++) {
    segs.push({ length: length / n, innerDiameter, bendCount: 0 });
  }
  return segs;
}

function loop(lines?: LoopSpec['lines'], volumes?: LoopSpec['volumes']): LoopSpec {
  return {
    id: 'L',
    refrigerant: FLUID,
    compressor: {
      displacement: 30e-6,
      speed: 50,
      etaVolumetric: 0.92,
      etaIsentropic: 0.7,
      heatLossFraction: 0.1,
    },
    condenser: { UA: 250, mediumInletT: 305, mediumFlowCapacity: Infinity, subcooling: 4 },
    evaporator: { mode: 'thermal', UA: 180, mediumInletT: 278, mediumFlowCapacity: Infinity },
    expansion: { kind: 'txv', superheat: 6 },
    ...(lines ? { lines } : {}),
    ...(volumes ? { volumes } : {}),
  };
}

function sys(lines?: LoopSpec['lines'], volumes?: LoopSpec['volumes']): SystemSpec {
  return { kind: 'single', loops: [loop(lines, volumes)] };
}

// A straight suction line and its uniform 8-segment refinement.
const SUC_L = 6;
const SUC_ID = 0.01;
const suctionLumped: LineSpec = { length: SUC_L, innerDiameter: SUC_ID, bendCount: 0 };
const suctionSeg8: LineSpec = {
  ...suctionLumped,
  segments: uniformSegments(SUC_L, SUC_ID, 8),
};

// ---------------------------------------------------------------------------
// S7 — charge continuity: 8-seg suction vs lumped
// ---------------------------------------------------------------------------
describe('S7: segmented-suction charge continuity', () => {
  it('total mass within 5% of the lumped line, exactly one suctionLine item, model tags correct', () => {
    const lumped = solveSystem(sys({ suction: suctionLumped }), props);
    const seg = solveSystem(sys({ suction: suctionSeg8 }), props);
    expect(lumped.ok).toBe(true);
    expect(seg.ok).toBe(true);

    const lumpedItems = lumped.loops[0].charge!.items;
    const segItems = seg.loops[0].charge!.items;

    // Exactly one ChargeItem for suctionLine in each result.
    const lumpedSuc = lumpedItems.filter((i) => i.segment === 'suctionLine');
    const segSuc = segItems.filter((i) => i.segment === 'suctionLine');
    expect(lumpedSuc).toHaveLength(1);
    expect(segSuc).toHaveLength(1);

    // Mass continuity: the discretized inventory tracks the lumped estimate.
    const mLump = lumpedSuc[0].mass;
    const mSeg = segSuc[0].mass;
    const relErr = Math.abs(mSeg - mLump) / mLump;
    expect(relErr).toBeLessThan(0.05);

    // Model tags: the SEGMENTED loop stamps every item; the lumped loop omits.
    expect(segSuc[0].model).toBe('segmented');
    expect(segSuc[0].segments).toBeDefined();
    expect(segSuc[0].segments!).toHaveLength(8);
    // Per-segment masses sum to the item mass (exact bookkeeping).
    const segSum = segSuc[0].segments!.reduce((a, s) => a + s.mass, 0);
    expect(segSum).toBeCloseTo(mSeg, 12);

    // No segments anywhere ⇒ `model` absent on EVERY item (byte-compat).
    for (const it of lumpedItems) {
      expect(it.model).toBeUndefined();
      expect((it as ChargeItem).segments).toBeUndefined();
    }
  });

  it("segmented loop stamps model:'lumped' on the OTHER (non-segmented) items", () => {
    // Segmented suction + a NON-segmented discharge line + a component volume:
    // the other line/volume items must carry model:'lumped'.
    const spec = sys(
      { suction: suctionSeg8, discharge: { length: 1.5, innerDiameter: 0.01, bendCount: 0 } },
      { condenser: 2e-4 },
    );
    const res = solveSystem(spec, props);
    expect(res.ok).toBe(true);
    const items = res.loops[0].charge!.items;

    const suc = items.find((i) => i.segment === 'suctionLine')!;
    const dis = items.find((i) => i.segment === 'dischargeLine')!;
    const cond = items.find((i) => i.segment === 'condenser')!;
    expect(suc.model).toBe('segmented');
    expect(dis.model).toBe('lumped');
    expect(cond.model).toBe('lumped');
    // 'lumped' and 'segmented' never coexist for a role: one item per role.
    expect(items.filter((i) => i.segment === 'suctionLine')).toHaveLength(1);
    expect(items.filter((i) => i.segment === 'dischargeLine')).toHaveLength(1);
  });
});

// ---------------------------------------------------------------------------
// S8 — profile shape
// ---------------------------------------------------------------------------
describe('S8: line profile shape', () => {
  // All four roles segmented so both vapor (suction/discharge) and
  // liquid/two-phase (liquid/twoPhase) profiles are produced. A TXV loop with
  // isenthalpic expansion puts state 4 (evaporator inlet) squarely in the wet
  // region, so the two-phase line carries a real quality x4 ∈ (0,1).
  function allRolesSegmented(): SystemSpec {
    const lines: LoopSpec['lines'] = {
      suction: { length: 4, innerDiameter: 0.012, bendCount: 0, segments: uniformSegments(4, 0.012, 5) },
      discharge: { length: 2, innerDiameter: 0.01, bendCount: 0, segments: uniformSegments(2, 0.01, 4) },
      liquid: { length: 3, innerDiameter: 0.008, bendCount: 0, segments: uniformSegments(3, 0.008, 6) },
      twoPhase: { length: 1, innerDiameter: 0.01, bendCount: 0, segments: uniformSegments(1, 0.01, 3) },
    };
    return sys(lines);
  }

  it('boundaries n+1, s strictly increasing from 0, P monotone per role, x null on vapor / ∈[0,1] elsewhere', () => {
    const res = solveSystem(allRolesSegmented(), props);
    expect(res.ok).toBe(true);
    const profiles = res.loops[0].lineDrops!.profiles!;
    expect(profiles).toBeDefined();

    const checkCommon = (pts: NonNullable<typeof profiles.suction>, nSeg: number): void => {
      // n+1 boundaries.
      expect(pts).toHaveLength(nSeg + 1);
      // s strictly increasing, starting at 0.
      expect(pts[0].s).toBe(0);
      for (let i = 1; i < pts.length; i++) {
        expect(pts[i].s).toBeGreaterThan(pts[i - 1].s);
        expect(Number.isFinite(pts[i].P)).toBe(true);
        expect(pts[i].rho).toBeGreaterThan(0);
      }
    };

    // Suction (5 seg) — vapor role: x null, P falls with flow (downstream).
    const suc = profiles.suction!;
    checkCommon(suc, 5);
    for (const p of suc) expect(p.x).toBeNull();
    for (let i = 1; i < suc.length; i++) expect(suc[i].P).toBeLessThanOrEqual(suc[i - 1].P);

    // Discharge (4 seg) — vapor role: x null. Discharge is marched AGAINST flow
    // from the condenser inlet, so the boundary pressure RISES along s.
    const dis = profiles.discharge!;
    checkCommon(dis, 4);
    for (const p of dis) expect(p.x).toBeNull();
    for (let i = 1; i < dis.length; i++) expect(dis[i].P).toBeGreaterThanOrEqual(dis[i - 1].P);

    // Liquid (6 seg) — x ∈ [0,1], P falls with flow (downstream).
    const liq = profiles.liquid!;
    checkCommon(liq, 6);
    for (const p of liq) {
      expect(p.x).not.toBeNull();
      expect(p.x!).toBeGreaterThanOrEqual(0);
      expect(p.x!).toBeLessThanOrEqual(1);
    }
    for (let i = 1; i < liq.length; i++) expect(liq[i].P).toBeLessThanOrEqual(liq[i - 1].P);

    // Two-phase (3 seg) — x ∈ [0,1], marched against flow ⇒ P rises along s.
    const tp = profiles.twoPhase!;
    checkCommon(tp, 3);
    for (const p of tp) {
      expect(p.x).not.toBeNull();
      expect(p.x!).toBeGreaterThanOrEqual(0);
      expect(p.x!).toBeLessThanOrEqual(1);
    }
    for (let i = 1; i < tp.length; i++) expect(tp[i].P).toBeGreaterThanOrEqual(tp[i - 1].P);
  });
});

// ---------------------------------------------------------------------------
// Byte-identity (no segments) + determinism (segments)
// ---------------------------------------------------------------------------
describe('decoration byte-identity and determinism', () => {
  it('a lined but un-segmented spec is byte-identical solved twice (decoration inert)', () => {
    const spec = sys(
      {
        suction: { length: 4, innerDiameter: 0.012, bendCount: 0 },
        liquid: { length: 2, innerDiameter: 0.008, bendCount: 0 },
      },
      { condenser: 2e-4, evaporator: 1e-4 },
    );
    const a = solveSystem(spec, props);
    const b = solveSystem(spec, props);
    expect(a.ok).toBe(true);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));
    // No `model`/`profiles` fields anywhere (byte-compat with pre-M11).
    expect(JSON.stringify(a)).not.toContain('"model"');
    expect(JSON.stringify(a)).not.toContain('"profiles"');
    for (const it of a.loops[0].charge!.items) expect(it.model).toBeUndefined();
  });

  it('a segmented spec is byte-identical solved twice, including profiles + charge', () => {
    const spec = sys({ suction: suctionSeg8, liquid: { length: 2, innerDiameter: 0.008, bendCount: 0, segments: uniformSegments(2, 0.008, 4) } });
    const a = solveSystem(spec, props);
    const b = solveSystem(spec, props);
    expect(a.ok).toBe(true);
    // Profiles and segmented charge present.
    expect(a.loops[0].lineDrops!.profiles!.suction).toBeDefined();
    expect(a.loops[0].charge!.items.find((i) => i.segment === 'suctionLine')!.model).toBe(
      'segmented',
    );
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));
  });
});
