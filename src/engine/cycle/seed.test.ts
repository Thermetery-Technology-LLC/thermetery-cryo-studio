/**
 * Cycle warm-start seed seam (v0.7, `seed.ts`). NO production caller passes `seed` — the coupled
 * two-stage search was wired to it and unwired the same day (see seed.ts STATUS) — so this file is what
 * keeps the seam honest for its next consumer. It pins the three properties the contract promises:
 *
 *  1. ABSENT ⇒ byte-identical. The frozen non-coupled goldens depend on this, so it is asserted on the
 *     serialized result, not on a hand-picked field.
 *  2. A solve hands its own solved unknown vector back (non-enumerably — invisible to `Object.keys`,
 *     hence to `canonicalize()` and `JSON.stringify`), for BOTH the single-stage and cascade shapes.
 *  3. Seeding from a nearby solve lands the SAME operating point as the cold path, and a garbage seed
 *     is rejected rather than believed (the accept-or-rerun-cold rule).
 *
 * REAL CoolProp via getProps — the seed path is about Newton's start point, which a stub cannot model.
 */
import { beforeAll, describe, expect, it } from 'vitest';
import { getProps } from '../props';
import type { PropsAPI } from '../props/api';
import type { SystemSpec } from '../types';
import { solveSystem } from './index';
import { readSystemSeed, type SystemSeed } from './seed';

let props: PropsAPI;
beforeAll(async () => {
  props = await getProps();
}, 120_000);

/** A generous single-stage R134a loop (the coupled tests' SINGLE_GENEROUS_SPEC shape). */
function singleAt(Q: number): SystemSpec {
  return {
    kind: 'single',
    loops: [
      {
        id: 'loop-ss',
        refrigerant: 'R134a',
        compressor: { displacement: 1.5e-5, speed: 50, etaVolumetric: 0.9, etaIsentropic: 0.7, heatLossFraction: 0.1 },
        condenser: { UA: 800, mediumInletT: 300, mediumFlowCapacity: 3000, subcooling: 3 },
        evaporator: { mode: 'imposedLoad', Q, flooded: true },
        expansion: { kind: 'txv', superheat: 5 },
      },
    ],
  };
}

/** A 1hp/1hp R404A/R1150 cascade (the coupled rig's shape, hand-built to stay engine-local). */
function cascadeAt(Q: number): SystemSpec {
  return {
    kind: 'cascade',
    cascadeHX: { UA: 19 },
    loops: [
      {
        id: 'low',
        refrigerant: 'R1150',
        compressor: { displacement: 1.68e-5, speed: 48.33, etaVolumetric: 0.234, etaIsentropic: 0.55, heatLossFraction: 0.1 },
        evaporator: { mode: 'imposedLoad', Q, flooded: true },
        expansion: { kind: 'txv', superheat: 6 },
      },
      {
        id: 'high',
        refrigerant: 'R404A',
        compressor: { displacement: 1.571e-5, speed: 48.33, etaVolumetric: 0.958, etaIsentropic: 0.65, heatLossFraction: 0.1 },
        condenser: { UA: 300, mediumInletT: 303.15, mediumFlowCapacity: 1200, subcooling: 3 },
        expansion: { kind: 'txv', superheat: 5 },
      },
    ],
  };
}

describe('cycle warm-start seed seam (v0.7)', () => {
  it('an ABSENT seed is byte-identical to an explicit undefined — the frozen-goldens guarantee', () => {
    const spec = singleAt(300);
    const a = solveSystem(spec, props);
    const b = solveSystem(spec, props, undefined);
    expect(JSON.stringify(b)).toBe(JSON.stringify(a));
  }, 120_000);

  it('the solved unknown vector rides back NON-ENUMERABLY (invisible to canonicalize/JSON)', () => {
    const r = solveSystem(singleAt(300), props);
    const seed = readSystemSeed(r);
    expect(seed).toBeDefined();
    expect(seed!.loops).toHaveLength(1);
    // The stash IS the solver's unknown vector, so it must agree with the reported loop state.
    expect(seed!.loops[0].Pe).toBeCloseTo(r.loops[0].Pe, 6);
    expect(seed!.loops[0].Pc).toBeCloseTo(r.loops[0].Pc, 6);
    // A TXV loop has no superheat UNKNOWN (it is a fixed setpoint) — the key stays absent.
    expect(seed!.loops[0].superheat).toBeUndefined();
    // Non-enumerable: the golden canonicalizer walks Object.keys, so it must not appear there.
    expect(Object.keys(r)).not.toContain('__cycleSolvedSeed');
    expect(JSON.stringify(r)).not.toContain('__cycleSolvedSeed');
  }, 120_000);

  it('a CASCADE stash carries both loops in SystemSpec.loops order', () => {
    const r = solveSystem(cascadeAt(300), props);
    const seed = readSystemSeed(r);
    expect(seed).toBeDefined();
    expect(seed!.loops).toHaveLength(2);
    expect(seed!.loops[0].Pe).toBeCloseTo(r.loops[0].Pe, 6); // low stage
    expect(seed!.loops[1].Pe).toBeCloseTo(r.loops[1].Pe, 6); // high stage
  }, 120_000);

  it('seeding from a NEARBY solve reaches the same operating point as the cold path', () => {
    // 300 W → 305 W is the ~2 % step a monotone parameter sweep takes.
    const seed = readSystemSeed(solveSystem(singleAt(300), props)) as SystemSeed;
    const cold = solveSystem(singleAt(305), props);
    const warm = solveSystem(singleAt(305), props, seed);
    expect(warm.ok).toBe(true);
    expect(warm.residual).toBeLessThan(cold.residual * 1e6 + 1e-6); // both are true roots, not stalls
    // Same root: pressures agree far tighter than the solver's own tolerance band.
    expect(warm.loops[0].Pe).toBeCloseTo(cold.loops[0].Pe, 2);
    expect(warm.loops[0].Pc).toBeCloseTo(cold.loops[0].Pc, 2);
    expect(warm.warnings.some((w) => w.code === 'NO_CONVERGENCE')).toBe(false);
    expect(warm.warnings.some((w) => w.code === 'LOOSE_CONVERGENCE')).toBe(false);
  }, 180_000);

  it('an UNUSABLE seed (non-finite / non-positive) is treated as ABSENT — byte-identical to cold', () => {
    const cold = JSON.stringify(solveSystem(singleAt(300), props));
    for (const bad of [
      { Pe: Number.NaN, Pc: Number.NaN },
      { Pe: 0, Pc: 716077 },
      { Pe: 59383, Pc: -1 },
      { Pe: Number.POSITIVE_INFINITY, Pc: 716077 },
    ]) {
      const seeded = solveSystem(singleAt(300), props, { loops: [bad] } as SystemSeed);
      expect(JSON.stringify(seeded)).toBe(cold);
    }
  }, 180_000);

  it('a seed missing a loop entry is treated as ABSENT (cascade needs BOTH loops)', () => {
    const cold = JSON.stringify(solveSystem(cascadeAt(300), props));
    const lowOnly = readSystemSeed(solveSystem(cascadeAt(300), props)) as SystemSeed;
    const truncated: SystemSeed = { loops: [lowOnly.loops[0]] };
    expect(JSON.stringify(solveSystem(cascadeAt(300), props, truncated))).toBe(cold);
  }, 180_000);

  it('an OUT-OF-BOX seed is CLAMPED into the pressure box, not rejected — and still lands the same root', () => {
    // The seam's one non-obvious semantic, and the reason "absurd seed" is not the same as "rejected
    // seed": a finite, positive but wildly out-of-range pair passes the usability guard and is then
    // clamped by clampProjectPoint onto the SAME box solveBounded would clamp its own x0 onto. The
    // clamped corner is evaluable, so a solve is spent — and Newton from a box corner still converges
    // here, so the accept test (clean convergence below SOLVE_TOL) rightly ACCEPTS it.
    const cold = solveSystem(singleAt(305), props);
    const outOfBox: SystemSeed = { loops: [{ Pe: 1e-9, Pc: 1e12 }] };
    const seeded = solveSystem(singleAt(305), props, outOfBox);
    expect(seeded.ok).toBe(true);
    expect(seeded.warnings.some((w) => w.code === 'NO_CONVERGENCE')).toBe(false);
    expect(seeded.warnings.some((w) => w.code === 'LOOSE_CONVERGENCE')).toBe(false);
    // Same root — but NOT byte-identical: a different Newton path reaches the root from a different
    // side, so the two solutions agree to the solver's tolerance, not to the ulp. This is exactly why
    // wiring a seed into a GOLDENED search path forces an engine-version bump + regeneration, and why
    // the coupled module's unwired state is the byte-safe one.
    expect(seeded.loops[0].Pe).toBeCloseTo(cold.loops[0].Pe, 2);
    expect(seeded.loops[0].Pc).toBeCloseTo(cold.loops[0].Pc, 2);
    expect(JSON.stringify(seeded)).not.toBe(JSON.stringify(cold));
  }, 180_000);
});
