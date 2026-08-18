/**
 * E5γ (D-E5-6) — solve-for-power under a junction-temperature limit.
 *
 * Pins the orchestrator contract on every mandated path:
 *  - round-trip property (solve for power → the returned result IS the forward solve at that
 *    power → Tj within tolerance of the limit) on E0 (affine closed form), E1 coupled channels
 *    (bisection), and an LN2-pot nucleate-pool bath (bisection) — plus flooded/single-phase/TEC
 *    spot checks;
 *  - absent-`solveFor` byte-identity (the standard fast-path discipline) and the stronger
 *    equivalence: the solveFor result minus `solveForResult` is byte-identical to a plain
 *    forward solve at the found power;
 *  - label-ambiguity SOLVEFOR_BAD_SOURCE paths (zero and multiple matches, invalid limit);
 *  - affine-path exactness: the E0 closed form cross-checked against the generic bisection
 *    (forced by a channels-present input that falls back to the SAME E0 solve);
 *  - absent contactResistance ⇒ R″ = 0 (a base-temperature limit) with NO contactSources
 *    leakage (solveFor alone must not create the α decoration);
 *  - SOLVEFOR_LIMIT_UNREACHABLE (allowable power 0, converged).
 *
 * All tables are synthetic constant-property fixtures (the flooded/E1/bath test pattern) —
 * no WASM. Determinism rulebook: no Date.now / Math.random (grep-guard covered).
 */
import { describe, expect, it } from 'vitest';
import type { HeatSourceRect, PlateSimInput, PlateSimResult, SatTable } from '../types';
import {
  SOLVEFOR_CHF_RESOLUTION_REL,
  generateSamplePlate,
  runPlateSim,
  runPlateSimForward,
  type ForwardPlateDiagnostics,
} from './index';
import { makeBoxMesh } from './sample';
import { findLoadedCells } from './voxelize';
import { canonicalStringify } from '../validation/goldens';
import { fixtureTable } from './channels/singlePhase/liquidTable.test';

// ---------------------------------------------------------------------------
// fixtures
// ---------------------------------------------------------------------------

/** Constant-property TESTFLUID SatTable (the flooded/E1 synthetic-test pattern). */
function syntheticTable(): SatTable {
  const n = 16;
  const P = new Float64Array(n);
  const pLo = 5e4;
  const pHi = 5e5;
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
  const c = (v: number) => {
    const a = new Float64Array(n);
    a.fill(v);
    return a;
  };
  return {
    fluid: 'TESTFLUID',
    Pcrit: 4e6,
    Tcrit: 374,
    molarMass: 0.102,
    P,
    Tbubble: c(250),
    Tdew: c(250),
    hF: c(200_000),
    hG: c(400_000),
    rhoF: c(1200),
    rhoG: c(10),
    muF: c(2e-4),
    muG: c(1e-5),
    kF: c(0.09),
    kG: c(0.012),
    cpF: c(1400),
    cpG: c(900),
    sigma: c(0.01),
  };
}

/** Nitrogen-like constant-property SatTable (the bath engine-test fixture; Cooper-envelope pr). */
function nitrogenTable(): SatTable {
  const n = 8;
  const P = new Float64Array(n);
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(5e4) + ((Math.log(3e5) - Math.log(5e4)) * i) / (n - 1));
  const c = (v: number) => Float64Array.from({ length: n }, () => v);
  return {
    fluid: 'Nitrogen',
    Pcrit: 3.4e6,
    Tcrit: 126.2,
    molarMass: 0.028,
    P,
    Tbubble: c(77.4),
    Tdew: c(77.4),
    hF: c(-122_000),
    hG: c(77_000),
    rhoF: c(807),
    rhoG: c(4.6),
    muF: c(1.6e-4),
    muG: c(5.5e-6),
    kF: c(0.145),
    kG: c(0.0073),
    cpF: c(2040),
    cpG: c(1120),
    sigma: c(0.0089),
  };
}

/** Single-source E0 input on the sample plate (Tj(0) = Tcoolant exactly — no other loads). */
function e0Input(overrides: Partial<PlateSimInput> = {}): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 0.002,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 250,
    wettedMode: 'internalChannels',
    load: {
      sources: [{ x: 0.015, y: 0.01, w: 0.026, d: 0.033, power: 340, label: 'die', contactResistance: 20 }],
    },
    ...overrides,
  };
}

/** E1 coupled-channels input (the plate-e1-sample-synthetic golden shape, coarsened). */
function e1Input(overrides: Partial<PlateSimInput> = {}): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 250,
    wettedMode: 'internalChannels',
    load: {
      sources: [{ x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200, label: 'die', contactResistance: 25 }],
    },
    channels: {
      refrigerant: 'TESTFLUID',
      mdotTotal: 0.005,
      inletPressure: 3e5,
      inletEnthalpy: 220_000,
      inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
    },
    ...overrides,
  };
}

/** LN2-pot bath input (the bath engine-test pattern: sample plate, sealed bores as the pot). */
function bathInput(): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 0, // unused by bath (deliberately invalid to prove it is not read)
    Tcoolant: NaN,
    wettedMode: 'bath',
    bath: {
      family: 'nucleatePool',
      fluid: 'Nitrogen',
      pressure: 101325,
      poured: { volumeM3: 1e-6 },
      seal: { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] },
    },
    load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 80, label: 'die', contactResistance: 30 }] },
  };
}

const codesOf = (r: PlateSimResult): string[] => r.warnings.map((w) => w.code);

/**
 * The designated source's PEAK junction temp read from the α decoration (label-matched). D-V4-1:
 * measureJunction (and thus achievedJunctionTemp) constrains junctionTempPeak — the honest "Max
 * junction temperature" — so the round-trip limit and the bit-equality checks read it here too.
 */
function junctionOf(r: PlateSimResult, label: string): number {
  const e = r.contactSources?.find((c) => c.label === label);
  if (!e) throw new Error(`no contactSources entry for "${label}"`);
  return e.junctionTempPeak;
}

/**
 * PEAK finite base T over a rect's loaded cells from the PUBLISHED f32 field — the exact walk the
 * R″-absent measureJunction fallback performs (v0.4 gate review MAJOR-1), so equality against
 * achievedJunctionTemp is bit-exact. Mean returned alongside for the peak-vs-mean assertions.
 */
function basePeakMeanOf(r: PlateSimResult, rect: HeatSourceRect): { peak: number; mean: number } {
  const cells = findLoadedCells({ ...r.grid, solid: r.solid }, rect);
  let maxT = -Infinity;
  let sum = 0;
  let n = 0;
  for (const cell of cells) {
    const v = r.T[cell];
    if (Number.isFinite(v)) {
      if (v > maxT) maxT = v;
      sum += v;
      n++;
    }
  }
  return { peak: n > 0 ? maxT : NaN, mean: n > 0 ? sum / n : NaN };
}

// ---------------------------------------------------------------------------
// E0 — affine closed form
// ---------------------------------------------------------------------------

describe('E5γ solveFor — E0 affine path', () => {
  it('round trip: the result IS the forward solve at the found power; Tj hits the limit', { timeout: 120_000 }, () => {
    // Self-calibrated limit: strictly between Tj(0) = 250 (single source) and Tj(340 W).
    const fwd = runPlateSim(e0Input());
    const TjAuth = junctionOf(fwd, 'die');
    expect(TjAuth).toBeGreaterThan(253); // sanity: the rise leaves room for the -3 K limit
    const limit = TjAuth - 3;

    const r = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: limit } }));
    expect(r.ok).toBe(true);
    const sfr = r.solveForResult;
    expect(sfr).toBeDefined();
    if (!sfr) return;
    expect(sfr.label).toBe('die');
    expect(sfr.method).toBe('affine');
    expect(sfr.converged).toBe(true);
    expect(sfr.solves).toBe(3); // two probes + one verification (D-E5-6)
    expect(sfr.allowablePower).toBeDefined();
    expect(sfr.achievedJunctionTemp).toBeDefined();
    expect(sfr.allowablePower!).toBeGreaterThan(0);
    expect(sfr.allowablePower!).toBeLessThan(340);

    // Round-trip gate: the achieved junction temperature meets the limit.
    expect(Math.abs(sfr.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.05);

    // The achieved value is BIT-equal to the α decoration on the returned solve (same
    // expression, same accumulation order — the D-E5-6 measurement rule).
    expect(sfr.achievedJunctionTemp!).toBe(junctionOf(r, 'die'));

    // STRONG equivalence: minus solveForResult, the result is byte-identical to a plain
    // forward solve at the found power (warnings ride through untouched).
    const at = e0Input();
    at.load.sources[0].power = sfr.allowablePower!;
    const fwdAt = runPlateSim(at);
    const stripped: Record<string, unknown> = { ...r };
    delete stripped.solveForResult;
    expect(canonicalStringify(stripped, 0)).toBe(canonicalStringify(fwdAt, 0));
  });

  it('D-V4-1: the limit constrains the PEAK — achieved peak = limit while the mean junction sits below it', { timeout: 120_000 }, () => {
    // The reported bug's shape: a single die with a spatial hot spot. Pre-V4 the MEAN junction was
    // pinned to the limit and the true peak overshot (die "achieved 85 °C" while the peak hit
    // 118.7 °C). Now the solve constrains junctionTempPeak; the returned mean junction is strictly
    // below the limit.
    const fwd = runPlateSim(e0Input());
    const dieFwd = fwd.contactSources!.find((c) => c.label === 'die')!;
    expect(dieFwd.junctionTempPeak).toBeGreaterThan(dieFwd.junctionTemp); // nonuniform footprint
    const limit = dieFwd.junctionTempPeak - 4;

    const r = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: limit } }));
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    const dieSolved = r.contactSources!.find((c) => c.label === 'die')!;
    // The achieved PEAK meets the limit (the honest objective) and is bit-equal to the readout.
    expect(Math.abs(dieSolved.junctionTempPeak - limit)).toBeLessThanOrEqual(0.05);
    expect(sfr.achievedJunctionTemp!).toBe(dieSolved.junctionTempPeak);
    // The MEAN junction sits BELOW the limit — the quantity pre-V4 mistakenly pinned to it.
    expect(dieSolved.junctionTemp).toBeLessThan(limit);
    expect(dieSolved.junctionTempPeak).toBeGreaterThan(dieSolved.junctionTemp);
  });

  it('absent solveFor ⇒ no solveForResult key (presence rule) and byte-identical reruns', { timeout: 120_000 }, () => {
    const a = runPlateSim(e0Input());
    expect('solveForResult' in a).toBe(false);
    const b = runPlateSim(e0Input());
    expect(canonicalStringify(a, 0)).toBe(canonicalStringify(b, 0));
  });

  it('affine exactness: closed form matches the generic bisection forced onto the same E0 solve', { timeout: 120_000 }, () => {
    const fwd = runPlateSim(e0Input());
    const limit = junctionOf(fwd, 'die') - 3;

    const affine = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: limit } }));
    // A channels-present input classifies as bisection; with NO SatTable it degrades to the
    // SAME uniform-h E0 solve (CHANNEL_TABLE_MISSING), so the two methods share one Tj(P).
    const bisect = runPlateSim(
      e1Input({
        voxelSize: 0.002,
        load: e0Input().load,
        solveFor: { label: 'die', maxJunctionTemp: limit },
      }),
      undefined,
      null,
    );
    expect(codesOf(bisect)).toContain('CHANNEL_TABLE_MISSING');
    expect(affine.solveForResult?.method).toBe('affine');
    expect(bisect.solveForResult?.method).toBe('bisection');
    expect(affine.solveForResult?.converged).toBe(true);
    expect(bisect.solveForResult?.converged).toBe(true);

    const pA = affine.solveForResult!.allowablePower!;
    const pB = bisect.solveForResult!.allowablePower!;
    // Bisection stops at interval width ≤ max(1e-4·hi, 1e-4 W) and reports the feasible side,
    // so it may sit up to one interval below the exact affine answer.
    expect(Math.abs(pA - pB)).toBeLessThanOrEqual(2e-4 * pA + 2e-4);
  });

  it('R″-absent designated source: a PEAK base-temperature limit; solveFor creates NO contactSources', { timeout: 120_000 }, () => {
    const base = e0Input();
    delete base.load.sources[0].contactResistance;
    const fwd = runPlateSim(base);
    expect(fwd.contactSources).toBeUndefined();
    // v0.4 gate review MAJOR-1: the R″-absent objective is the PEAK base T over the rect's cells
    // (was the mean — the D-V4-1 bug class in the bare-base corner). Self-calibrate off the
    // forward solve's f32-field peak (single source ⇒ the rect's cells are the aggregate's cells).
    const limit = basePeakMeanOf(fwd, base.load.sources[0]).peak - 2;
    expect(limit).toBeGreaterThan(250);

    const withSolve = structuredClone(base);
    withSolve.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(withSolve);
    const sfr = r.solveForResult;
    expect(sfr?.converged).toBe(true);
    expect(sfr?.method).toBe('affine'); // bare SINGLE source: uniform P=0 field ⇒ peak affine-exact
    // The α presence rule is untouched: no rect carries R″ ⇒ no contactSources, even under solveFor.
    expect(r.contactSources).toBeUndefined();
    // Round trip: the achieved PEAK meets the limit and is bit-equal to the f32-field walk the
    // fallback performs; the MEAN sits strictly below it (nonuniform footprint).
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.05);
    const { peak, mean } = basePeakMeanOf(r, base.load.sources[0]);
    expect(sfr!.achievedJunctionTemp!).toBe(peak);
    expect(mean).toBeLessThan(sfr!.achievedJunctionTemp!);
  });

  it('D-V4-1 (gate review MAJOR-1): bare die — the limit constrains the PEAK base T, mean strictly below', { timeout: 120_000 }, () => {
    // The bare-die shape of the reported bug: a plain source (no R″, no slab, no TEC) with a real
    // center-to-edge gradient over its footprint, designated under a "Max junction temperature"
    // limit. Pre-review the fallback drove the MEAN to the limit while the hotspot sat above it.
    const base = e0Input();
    delete base.load.sources[0].contactResistance;
    const fwd = runPlateSim(base);
    const fwdBase = basePeakMeanOf(fwd, base.load.sources[0]);
    expect(fwdBase.peak).toBeGreaterThan(fwdBase.mean); // nonuniform footprint sanity
    const limit = fwdBase.peak - 4;

    const withSolve = structuredClone(base);
    withSolve.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(withSolve);
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    const at = basePeakMeanOf(r, base.load.sources[0]);
    // Achieved PEAK == limit (the honest objective), bit-equal to the field walk; the mean — the
    // quantity the pre-review fallback pinned to the limit — sits strictly below it.
    expect(Math.abs(at.peak - limit)).toBeLessThanOrEqual(0.05);
    expect(sfr.achievedJunctionTemp!).toBe(at.peak);
    expect(at.mean).toBeLessThan(limit);
  });

  it('over-range limit on the affine path clamps to the 1e6 W cap as a lower bound (review NOTE-2)', { timeout: 120_000 }, () => {
    // A limit of 1e6 K puts the closed-form power around 1e7 W — far past the cap. The affine
    // path must report the SAME over-range semantics as the bisection bracket cap: the cap as
    // a lower bound, converged false, SOLVEFOR_NOT_CONVERGED — never "converged, 1e7 W".
    const r = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: 1e6 } }));
    expect(codesOf(r)).toContain('SOLVEFOR_NOT_CONVERGED');
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('affine');
    expect(sfr?.converged).toBe(false);
    expect(sfr?.allowablePower).toBe(1e6); // the cap exactly, not the closed-form power
    expect(sfr?.solves).toBe(3);
    expect(r.totalPower).toBe(1e6); // the returned solve ran at the cap
  });

  it('authored power above the cap: the bracket starts AT the cap and reports it accurately (review NOTE-3)', { timeout: 120_000 }, () => {
    // Bisection path (channels + no table ⇒ the same E0 solve) with a 2 MW authored power and
    // a limit above Tj(1e6): the initial hi is clamped to the cap, so the cap-reached
    // NOT_CONVERGED branch reports allowablePower = 1e6 W — never the authored 2e6 W.
    const input = e1Input({ voxelSize: 0.002, load: e0Input().load });
    input.load.sources[0].power = 2e6;
    input.solveFor = { label: 'die', maxJunctionTemp: 2e5 };
    const r = runPlateSim(input, undefined, null);
    expect(codesOf(r)).toContain('CHANNEL_TABLE_MISSING'); // the E0-fallback bisection route
    expect(codesOf(r)).toContain('SOLVEFOR_NOT_CONVERGED');
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection');
    expect(sfr?.converged).toBe(false);
    expect(sfr?.allowablePower).toBe(1e6); // the cap invariant holds
    expect(sfr?.solves).toBe(3); // zero probe + the clamped hi probe + verification
  });

  it('SOLVEFOR_LIMIT_UNREACHABLE: a limit below the zero-power junction ⇒ allowable power 0', { timeout: 120_000 }, () => {
    // Tcoolant = 250 K; a 200 K limit is unreachable at any non-negative power.
    const r = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: 200 } }));
    expect(codesOf(r)).toContain('SOLVEFOR_LIMIT_UNREACHABLE');
    const sfr = r.solveForResult;
    expect(sfr?.converged).toBe(true);
    expect(sfr?.allowablePower).toBe(0);
    expect(sfr?.solves).toBe(2); // zero probe + verification
    expect(r.totalPower).toBe(0); // the returned solve ran at 0 W
  });
});

// ---------------------------------------------------------------------------
// label designation
// ---------------------------------------------------------------------------

describe('E5γ solveFor — designation validation', () => {
  it('zero matches ⇒ SOLVEFOR_BAD_SOURCE (critical), no solveForResult, forward at input powers', { timeout: 120_000 }, () => {
    const r = runPlateSim(e0Input({ solveFor: { label: 'nope', maxJunctionTemp: 260 } }));
    const w = r.warnings.find((x) => x.code === 'SOLVEFOR_BAD_SOURCE');
    expect(w?.severity).toBe('critical');
    expect('solveForResult' in r).toBe(false);
    expect(r.totalPower).toBe(340); // solved at the authored power
    // Minus the appended warning, byte-identical to the plain forward solve.
    const fwd = runPlateSim(e0Input());
    const strippedWarnings = r.warnings.filter((x) => x.code !== 'SOLVEFOR_BAD_SOURCE');
    expect(canonicalStringify({ ...r, warnings: strippedWarnings }, 0)).toBe(canonicalStringify(fwd, 0));
  });

  it('multiple matches ⇒ SOLVEFOR_BAD_SOURCE', { timeout: 120_000 }, () => {
    const input = e0Input();
    input.load.sources.push({ x: 0.005, y: 0.005, w: 0.008, d: 0.011, power: 10, label: 'die' });
    input.solveFor = { label: 'die', maxJunctionTemp: 260 };
    const r = runPlateSim(input);
    expect(codesOf(r)).toContain('SOLVEFOR_BAD_SOURCE');
    expect('solveForResult' in r).toBe(false);
    expect(r.totalPower).toBe(350);
  });

  it('non-finite maxJunctionTemp ⇒ SOLVEFOR_BAD_SOURCE', { timeout: 120_000 }, () => {
    const r = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: NaN } }));
    expect(codesOf(r)).toContain('SOLVEFOR_BAD_SOURCE');
    expect('solveForResult' in r).toBe(false);
  });
});

// ---------------------------------------------------------------------------
// E1 coupled channels — bisection (mandatory round trip)
// ---------------------------------------------------------------------------

describe('E5γ solveFor — E1 coupled channels (bisection)', () => {
  it('round trip on the synthetic-table E1 path', { timeout: 240_000 }, () => {
    const fwd = runPlateSim(e1Input(), undefined, syntheticTable());
    expect(fwd.channels).toBeDefined();
    const TjAuth = junctionOf(fwd, 'die');
    const limit = TjAuth - 1.5;

    const r = runPlateSim(
      e1Input({ solveFor: { label: 'die', maxJunctionTemp: limit } }),
      undefined,
      syntheticTable(),
    );
    expect(r.ok).toBe(true);
    expect(r.channels).toBeDefined(); // the returned solve is a REAL E1 solve at the found power
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection');
    expect(sfr?.converged).toBe(true);
    expect(sfr!.allowablePower!).toBeGreaterThan(0);
    expect(sfr!.allowablePower!).toBeLessThan(200);
    // Round-trip gate (bisection returns the feasible side: achieved ≤ limit).
    expect(sfr!.achievedJunctionTemp!).toBeLessThanOrEqual(limit + 1e-9);
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.05);
    // Bit-equal to the α decoration on the returned solve.
    expect(sfr!.achievedJunctionTemp!).toBe(junctionOf(r, 'die'));
  });
});

// ---------------------------------------------------------------------------
// LN2-pot bath — bisection (mandatory round trip)
// ---------------------------------------------------------------------------

describe('E5γ solveFor — LN2-pot bath (bisection)', () => {
  it('round trip on the nucleate-pool bath path', { timeout: 240_000 }, () => {
    // D-V4-8: keep the fixture in the NUCLEATE regime (40 W ⇒ peak superheat ~8 K < the 10 K Nitrogen
    // film-boiling ceiling) so the junction stays the binding constraint and the round trip holds; the
    // film-boiling-bound case is covered by its own dedicated test below.
    const base = bathInput();
    base.load.sources[0].power = 40;
    const fwd = runPlateSim(base, undefined, nitrogenTable());
    expect(fwd.bath).toBeDefined();
    const TjAuth = junctionOf(fwd, 'die');
    expect(TjAuth).toBeGreaterThan(77.4);
    const limit = TjAuth - 0.5;

    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, nitrogenTable());
    expect(r.ok).toBe(true);
    expect(r.bath).toBeDefined(); // the returned solve is a REAL bath solve at the found power
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection');
    expect(sfr?.converged).toBe(true);
    expect(sfr?.bindingConstraint).toBe('junction');
    expect(sfr!.allowablePower!).toBeGreaterThan(0);
    expect(sfr!.allowablePower!).toBeLessThan(80);
    expect(sfr!.achievedJunctionTemp!).toBeLessThanOrEqual(limit + 1e-9);
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.05);
    expect(sfr!.achievedJunctionTemp!).toBe(junctionOf(r, 'die'));
  });
});

// ---------------------------------------------------------------------------
// spot checks — flooded (E4), single-phase (E7β), TEC-on-E0 (E7γ)
// ---------------------------------------------------------------------------

describe('E5γ solveFor — mode spot checks', () => {
  it('flooded pool (E4): bisection round-trips', { timeout: 240_000 }, () => {
    // D-V4-8: 30 W keeps the pool BELOW Zuber CHF (chfRatio < 1) so the junction remains the binding
    // constraint and the round trip holds; the CHF-bound case has its own dedicated test.
    const base: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 30, label: 'die', contactResistance: 20 }] },
    };
    const fwd = runPlateSim(base, undefined, syntheticTable());
    const limit = junctionOf(fwd, 'die') - 1;
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, syntheticTable());
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection');
    expect(sfr?.converged).toBe(true);
    expect(sfr?.bindingConstraint).toBe('junction');
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.1);
  });

  it('single-phase channels (E7β): bisection round-trips', { timeout: 240_000 }, () => {
    const base = e1Input({ voxelSize: 0.002, Tcoolant: 300 });
    base.channels = {
      ...base.channels!,
      refrigerant: 'Water',
      inletPressure: 1e5,
      inletEnthalpy: 4180 * (300 - 290),
      phase: 'singlePhase',
      inletTemperature: 300,
    };
    const fwd = runPlateSim(base, undefined, null, fixtureTable());
    expect(fwd.channels?.phase).toBe('singlePhase');
    const limit = junctionOf(fwd, 'die') - 1;
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, null, fixtureTable());
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection');
    expect(sfr?.converged).toBe(true);
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.1);
  });

  it('flooded pool (E4): Tj-binding solve carries bindingConstraint "junction"', { timeout: 240_000 }, () => {
    // D-V4-8: a LOW junction limit binds before CHF ⇒ the pool solve-for classifies 'junction'
    // (achieved ≈ limit), the honest signal that the die temperature — not burnout — capped the power.
    const base: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 20, label: 'die', contactResistance: 20 }] },
    };
    const fwd = runPlateSim(base, undefined, syntheticTable());
    const limit = junctionOf(fwd, 'die') - 1; // binds at a low power, well below CHF
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, syntheticTable());
    const sfr = r.solveForResult!;
    // Burnout diagnostics are carried beside the public result, never through a hidden key.
    expect('__solveForFloodedChf' in r).toBe(false);
    expect(sfr.converged).toBe(true);
    expect(sfr.bindingConstraint).toBe('junction');
    expect(Math.abs(sfr.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.1);
    // No FLOODED_CHF_MARGIN critical at this low power — CHF did NOT bind.
    expect(r.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')?.severity).not.toBe('critical');
  });

  it('flooded pool (E4): CHF binds below the junction limit ⇒ bindingConstraint "chf", achieved < limit', { timeout: 240_000 }, () => {
    // D-V4-8, the 7,983 W absurdity's fix: with an ABSURDLY HIGH junction limit the junction never
    // binds, so the allowable power is set by the Zuber-CHF burnout bound (chfRatio ≥ 1) — a far
    // smaller power than the junction alone would permit, and the die sits well below the limit.
    const base: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100, label: 'die', contactResistance: 20 }] },
    };
    const limit = 1250; // Tsat = 250 K + 1000 K headroom: the junction cannot bind here
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, syntheticTable());
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    expect(sfr.bindingConstraint).toBe('chf');
    expect(sfr.allowablePower!).toBeGreaterThan(0);
    // The die is honestly BELOW the limit — CHF, not junction temperature, capped the power.
    expect(sfr.achievedJunctionTemp!).toBeLessThan(limit);
    expect(limit - sfr.achievedJunctionTemp!).toBeGreaterThan(100); // comfortably below, not faked to L
    // CHF-resolution exit pin (2026-08-17, both engines): the midpoint tail on [0, 100] now
    // terminates once the bracket's stashed-chfRatio span is inside SOLVEFOR_CHF_RESOLUTION_REL —
    // realized after 8 tail probes, so t0 + th(100 W, over) + 8 + verification = 11 (17 under the
    // pure width() rule). The native twin pins the identical count (solvefor_test) — the two
    // engines run the same midpoint sequence and exit at the same probe on CHF-bound brackets.
    expect(sfr.solves).toBe(11);
    // The landing is CONSERVATIVE within the band: the exit's landing power is below the CHF
    // crossing, so no critical FLOODED_CHF_MARGIN fires at the returned solve (its ratio sits in
    // (1 − band, 1) — the warning-band 0.7 threshold makes it a plain warning).
    expect(r.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')?.severity).toBe('warning');
    // F8 landing-band pin (the native solvefor_test twin): the landing's OWN stashed chfRatio —
    // read through the same forward + diagnostics seam the controller's verdicts used — sits
    // strictly inside (1 − band, 1). over(hi) ⇒ ratio(hi) ≥ 1 and the exit ⇒ span < band, so
    // this is the "same operating point within the closure's margin resolution" invariant.
    {
      const atLanding = structuredClone(base);
      atLanding.load.sources[0].power = sfr.allowablePower!;
      const diagnostics: ForwardPlateDiagnostics = {};
      runPlateSimForward(atLanding, undefined, syntheticTable(), null, null, diagnostics);
      const ratio = diagnostics.floodedChf?.ratio;
      expect(ratio).toBeDefined();
      expect(ratio!).toBeLessThan(1);
      expect(ratio!).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
    }
    // "allowable < Tj-only allowable": a higher power the junction alone would permit BURNS OUT
    // (chfRatio ≥ 1 ⇒ FLOODED_CHF_MARGIN critical) while its junction is still under the limit.
    const hotter = structuredClone(base);
    hotter.load.sources[0].power = sfr.allowablePower! * 1.3;
    const hot = runPlateSim(hotter, undefined, syntheticTable());
    expect(hot.warnings.find((w) => w.code === 'FLOODED_CHF_MARGIN')?.severity).toBe('critical');
    expect(junctionOf(hot, 'die')).toBeLessThan(limit); // junction alone would still allow it
  });

  // E12 (D-E12-7): THE COMPOSITION-INVARIANT PIN, web half. A jet-enabled CHF-bound solve-for must
  // inherit the effective ceiling with ZERO change to solveFor.ts — no second constant, no new
  // branch, no edit to the exit. The invariant that buys this is the one committed in
  // docs/PLAN-v2.md Amendment 2026-08-17: the resolution constant is expressed RELATIVE to the CHF
  // denominator (a chfRatio band), and the exit consumes the SAME stashed chfRatio that
  // measureBurnout decides `over` from. Under a jet that stash is already the EFFECTIVE-CHF ratio,
  // so verdict and exit rescale together.
  //
  // Verified BY TEST, never by edit — three realized claims (the native twin, solvefor_test's
  // testFloodedJetChfInheritance, pins the identical three on the identical rig):
  //   (1) allowable power RISES (the ceiling really moved, and in the right direction);
  //   (2) the binding constraint STAYS 'chf' (the jet raised the CHF bound, it did not hand the
  //       binding over to the junction limit — which would silently change what the number means);
  //   (3) the landing's own stashed chfRatio sits in (1 − SOLVEFOR_CHF_RESOLUTION_REL, 1) — the
  //       SAME band the jet-absent rig lands in, now measured against the EFFECTIVE ceiling. That
  //       is the exit doing its job on a denominator it has never heard of.
  it('flooded pool (E12): a jet-enabled CHF-bound solve-for INHERITS the effective ceiling', { timeout: 240_000 }, () => {
    const base: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100, label: 'die', contactResistance: 20 }] },
    };
    const limit = 1250; // as in the CHF-binding case above: the junction cannot bind
    // The whole submerged surface is inside the footprint, so the ceiling rises everywhere: the
    // reference array on the TESTFLUID pool at 1 m/s gives M = 2.3443605927573712.
    // A-2: the 4x4 array at a 5 mm pitch TILES the 20x20 mm target exactly (16·25 mm² = 400 mm²),
    // so the spec is realizable — its 15 mm span fits, and A_r = N·A_n/A_s is the identity form.
    const jet = {
      jets: 16,
      nozzleDiameter: 1e-3,
      nozzleVelocity: 1.0,
      pitch: 5e-3,
      standoff: 4e-3,
      target: { x: 0, y: 0, w: 0.02, d: 0.02 },
    };

    const noJet = structuredClone(base);
    noJet.solveFor = { label: 'die', maxJunctionTemp: limit };
    const rBase = runPlateSim(noJet, undefined, syntheticTable());
    expect(rBase.solveForResult!.converged).toBe(true);
    const pBase = rBase.solveForResult!.allowablePower!;

    const jetIn = structuredClone(base);
    jetIn.solveFor = { label: 'die', maxJunctionTemp: limit };
    jetIn.flooded!.jet = jet;
    const r = runPlateSim(jetIn, undefined, syntheticTable());
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    // (2) binding stays 'chf'.
    expect(sfr.bindingConstraint).toBe('chf');
    // (1) allowable power rises. Realized band, not a bare `>`: the crossing moves as
    // M^(1/slope) with the measured dln(ratio)/dln(P) slope ~1.09-1.13, so M = 2.344 buys
    // roughly 2.1-2.2x. A band this tight fails if the multiplier is silently 1, if it is applied
    // twice, or if the cap leaked in.
    expect(sfr.allowablePower!).toBeGreaterThan(1.9 * pBase);
    expect(sfr.allowablePower!).toBeLessThan(2.7 * pBase);
    // The junction is still honestly below the limit — the rise is a CHF story, not a Tj story.
    expect(sfr.achievedJunctionTemp!).toBeLessThan(limit);

    // (3) THE INHERITANCE PIN: the landing sits in the SAME resolution band, against the effective
    // ceiling, read from the SAME stash the verdicts used.
    {
      const atLanding = structuredClone(jetIn);
      atLanding.solveFor = undefined;
      atLanding.load.sources[0].power = sfr.allowablePower!;
      const diagnostics: ForwardPlateDiagnostics = {};
      runPlateSimForward(atLanding, undefined, syntheticTable(), null, null, diagnostics);
      const chf = diagnostics.floodedChf!;
      expect(chf.evaluable).toBe(true);
      expect(chf.ratio).toBeLessThan(1);
      expect(chf.ratio).toBeGreaterThan(1 - SOLVEFOR_CHF_RESOLUTION_REL);
      // The stash reports WHY the ceiling moved, so a reader is never left guessing.
      expect(chf.jetApplied).toBe(true);
      expect(Math.abs(chf.jetMultiplier - 2.3443605927573712)).toBeLessThan(1e-12);
    }

    // A DROPPED jet credit must leave the whole search bit-identical to the jet-absent rig — the
    // drop semantics reaching all the way through the controller.
    const deadIn = structuredClone(base);
    deadIn.solveFor = { label: 'die', maxJunctionTemp: limit };
    deadIn.flooded!.jet = { ...jet, standoff: 30e-3 }; // past min(30 mm, 25·D_n), A-7
    const rDead = runPlateSim(deadIn, undefined, syntheticTable());
    expect(rDead.solveForResult!.allowablePower!).toBe(pBase);
    expect(rDead.solveForResult!.solves).toBe(rBase.solveForResult!.solves);
  });

  it('flooded pool (E4): σ unavailable ⇒ SOLVEFOR_BURNOUT_UNBOUNDED + Tj-only "junction" binding', { timeout: 240_000 }, () => {
    // D-V4-8: when qCHF cannot be evaluated (all-invalid σ — the γ-review residual), the burnout
    // bound is NOT silently dropped: solve-for warns and falls back to the junction limit only.
    const noSigma = syntheticTable();
    noSigma.sigma.fill(NaN); // Zuber CHF → non-finite ⇒ chfEvaluable false
    const base: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 3e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100, label: 'die', contactResistance: 20 }] },
    };
    const fwd = runPlateSim(base, undefined, noSigma);
    const limit = junctionOf(fwd, 'die') - 1;
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, noSigma);
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    expect(codesOf(r)).toContain('SOLVEFOR_BURNOUT_UNBOUNDED');
    expect(sfr.bindingConstraint).toBe('junction'); // Tj-only fallback, honestly labelled
    expect(Math.abs(sfr.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.1);
  });

  it('nucleatePool bath: film boiling binds below the junction limit ⇒ bindingConstraint "filmBoiling"', { timeout: 240_000 }, () => {
    // D-V4-8: the bath analog — a high junction limit lets the per-fluid film-boiling superheat
    // ceiling (Nitrogen 10 K, BATH_FILM_BOILING_RISK) bind first.
    const input = bathInput();
    input.solveFor = { label: 'die', maxJunctionTemp: 400 }; // Tsat = 77.4 K + huge headroom
    const r = runPlateSim(input, undefined, nitrogenTable());
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    expect(sfr.bindingConstraint).toBe('filmBoiling');
    expect(sfr.achievedJunctionTemp!).toBeLessThan(400);
    // At the found power the peak wall superheat sits AT/just below the 10 K ceiling (feasible side).
    expect(r.bath?.peakWallSuperheat).toBeLessThanOrEqual(10 + 1e-6);
    // A higher power crosses the ceiling (BATH_FILM_BOILING_RISK) while the junction is still under 400.
    const hotter = bathInput();
    hotter.load.sources[0].power = sfr.allowablePower! * 1.4;
    const hot = runPlateSim(hotter, undefined, nitrogenTable());
    expect(codesOf(hot)).toContain('BATH_FILM_BOILING_RISK');
    expect(junctionOf(hot, 'die')).toBeLessThan(400);
  });

  it('nucleatePool bath: a low junction limit binds first ⇒ bindingConstraint "junction"', { timeout: 240_000 }, () => {
    const base = bathInput();
    base.load.sources[0].power = 40; // nucleate regime (superheat < 10 K)
    const fwd = runPlateSim(base, undefined, nitrogenTable());
    const limit = junctionOf(fwd, 'die') - 0.5; // junction binds before film boiling
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input, undefined, nitrogenTable());
    const sfr = r.solveForResult!;
    expect(sfr.converged).toBe(true);
    expect(sfr.bindingConstraint).toBe('junction');
    expect(codesOf(r)).not.toContain('BATH_FILM_BOILING_RISK');
  });

  it('E0 / E1 solve-for carry NO bindingConstraint key (presence rule)', { timeout: 240_000 }, () => {
    // Non-pool modes never post-assign bindingConstraint ⇒ the two frozen E0/E1 solve-for goldens
    // are byte-identical (they gain no key).
    const e0 = runPlateSim(e0Input({ solveFor: { label: 'die', maxJunctionTemp: junctionOf(runPlateSim(e0Input()), 'die') - 3 } }));
    expect(e0.solveForResult).toBeDefined();
    expect('bindingConstraint' in e0.solveForResult!).toBe(false);
    const e1fwd = runPlateSim(e1Input(), undefined, syntheticTable());
    const e1 = runPlateSim(
      e1Input({ solveFor: { label: 'die', maxJunctionTemp: junctionOf(e1fwd, 'die') - 1.5 } }),
      undefined,
      syntheticTable(),
    );
    expect(e1.solveForResult).toBeDefined();
    expect('bindingConstraint' in e1.solveForResult!).toBe(false);
  });

  it('TEC on E0 (D-E7-13): the junction anchors on the cold side Tc and round-trips', { timeout: 240_000 }, () => {
    const base = e0Input({ Tcoolant: 300 });
    base.load.sources = [
      {
        x: 0.02,
        y: 0.02,
        w: 0.02,
        d: 0.02,
        power: 20,
        label: 'die',
        contactResistance: 15,
        tec: { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3 },
      },
    ];
    const fwd = runPlateSim(base);
    expect(fwd.tecStages).toBeDefined();
    const TjAuth = junctionOf(fwd, 'die');
    // The TEC cold side sits BELOW the plate base at moderate current — the anchor is Tc.
    expect(TjAuth).toBeLessThan(fwd.tecStages![0].Th + 20);
    const limit = TjAuth + 2; // allow MORE die power than authored (Tj rises with P)
    const input = structuredClone(base);
    input.solveFor = { label: 'die', maxJunctionTemp: limit };
    const r = runPlateSim(input);
    const sfr = r.solveForResult;
    expect(sfr?.method).toBe('bisection'); // a usable TEC is never the affine path
    expect(sfr?.converged).toBe(true);
    expect(sfr!.allowablePower!).toBeGreaterThan(20);
    expect(Math.abs(sfr!.achievedJunctionTemp! - limit)).toBeLessThanOrEqual(0.1);
    // Bit-agreement with the Tc-anchored α decoration on the returned solve.
    expect(sfr!.achievedJunctionTemp!).toBeCloseTo(junctionOf(r, 'die'), 9);
  });
});
