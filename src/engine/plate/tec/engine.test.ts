/**
 * E7γ.1 — TEC engine unit tests: the datasheet→(α,R,K) derivation against HAND-computed module
 * values, the cold-side affine solve + energy balance, the thermal-runaway guard sign analysis,
 * the direct affine solve on the linear E0 path (self-consistency vs the final field + affine
 * linearity), and the current-sweep monotonicity (Tc drops then rises past the knee).
 *
 * Datasheet fixture: TEC1-12706 — the ubiquitous 40×40 mm single-stage Peltier module. Maxima
 * quoted at the hot-side reference Th_ref = 300 K: Qmax = 57 W, ΔTmax = 66 K, Imax = 6.4 A,
 * Vmax = 14.4 V (Hebei I.T. / TE-Tech TEC1-12706 datasheet, a representative published set).
 */
import { describe, expect, it } from 'vitest';
import { runPlateSim } from '../index';
import { generateBathPot, generateSamplePlate, makeBoxMesh } from '../sample';
import type {
  BathSpec,
  LiquidPropTable,
  PlateSimInput,
  SatTable,
  SupercriticalPropTable,
  TecStageSpec,
} from '../../types';
import {
  deriveTecModule,
  directSolveBaseTemps,
  tecCoefficients,
  tecColdSide,
  tecDatasheetInconsistent,
} from './model';

const TEC1_12706: TecStageSpec = { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3 };

function plateInput(tec: TecStageSpec, power = 20, overrides: Partial<PlateSimInput> = {}): PlateSimInput {
  return {
    mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.006]),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 5000,
    Tcoolant: 300,
    wettedMode: 'allExceptBase',
    load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power, label: 'die', tec }] },
    ...overrides,
  };
}

describe('E7γ.1 TEC derivation (D-E7-12)', () => {
  it('inverts the TEC1-12706 maxima to hand-computed (α, R, K)', () => {
    const m = deriveTecModule(TEC1_12706);
    // α = Vmax/Th = 14.4/300
    expect(m.alpha).toBeCloseTo(0.048, 12);
    // R = (Th−ΔTmax)·Vmax/(Th·Imax) = 234·14.4/(300·6.4) = 3369.6/1920
    expect(m.R).toBeCloseTo(1.755, 10);
    // K = (Th−ΔTmax)·Vmax·Imax/(2·Th·ΔTmax) = 21565.44/39600
    expect(m.K).toBeCloseTo(0.5445818181818182, 12);
    // qMaxImplied = α·Imax·Th − ½·Imax²·R = 92.16 − 35.9424
    expect(m.qMaxImplied).toBeCloseTo(56.2176, 8);
    // Consistent with the datasheet Qmax (57 W) — no inconsistency flag.
    expect(tecDatasheetInconsistent(m)).toBe(false);
  });

  it('modules scale α, R, K linearly (series/parallel array)', () => {
    const one = deriveTecModule(TEC1_12706);
    const three = deriveTecModule({ ...TEC1_12706, modules: 3 });
    expect(three.alpha).toBeCloseTo(3 * one.alpha, 12);
    expect(three.R).toBeCloseTo(3 * one.R, 12);
    expect(three.K).toBeCloseTo(3 * one.K, 12);
  });

  it('flags a mistyped qMax as inconsistent (info cross-check)', () => {
    expect(tecDatasheetInconsistent(deriveTecModule({ ...TEC1_12706, qMax: 30 }))).toBe(true);
  });
});

describe('E7γ.1 TEC cold-side solve + energy balance (D-E7-12/D-E7-13)', () => {
  it('pumps exactly Q_die and closes the first law Qh = Qc + P_elec, P_elec = V·I', () => {
    const m = deriveTecModule(TEC1_12706);
    const Th = 302;
    const Qdie = 20;
    const cold = tecColdSide(m, 3, Qdie, Th);
    // Cold load equals the die dissipation (fixed) and the die sits below the plate base.
    expect(cold.Qc).toBe(Qdie);
    expect(cold.Tc).toBeLessThan(Th);
    // First law (hand-recomputed, NOT read from an accumulator): Qh − Qc = P_elec = V·I.
    const V = m.alpha * (Th - cold.Tc) + 3 * m.R;
    expect(cold.V).toBeCloseTo(V, 12);
    expect(cold.powerElec).toBeCloseTo(V * 3, 9);
    expect(cold.Qh - cold.Qc).toBeCloseTo(cold.powerElec, 9);
    // COP present and positive here (P_elec > 0).
    expect(cold.COP).toBeCloseTo(cold.Qc / cold.powerElec, 12);
  });

  it('COP is undefined at I = 0 (P_elec = 0 — finite-guarded, D-E7-21)', () => {
    const m = deriveTecModule(TEC1_12706);
    const cold = tecColdSide(m, 0, 20, 302);
    expect(cold.powerElec).toBeCloseTo(0, 12);
    expect(cold.COP).toBeUndefined();
    // At zero current the "cooler" does nothing: Tc = Th + Qdie/K > Th.
    expect(cold.Tc).toBeGreaterThan(302);
  });
});

describe('E7γ.1 direct affine solve + runaway guard (D-E7-20)', () => {
  it('scalar: 1 − A·C > 0 solves; A·C ≥ 1 is thermal runaway (sign analysis)', () => {
    // C for the TEC1-12706 at 3 A.
    const m = deriveTecModule(TEC1_12706);
    const { C, d } = tecCoefficients(m, 3, 20);
    // A just below 1/C ⇒ stable; just above ⇒ runaway.
    const Acrit = 1 / C;
    const stable = directSolveBaseTemps([[Acrit * 0.5]], [300], [C], [d]);
    expect(stable.runaway).toBe(false);
    expect(Number.isFinite(stable.Th[0])).toBe(true);
    const runaway = directSolveBaseTemps([[Acrit * 1.001]], [300], [C], [d]);
    expect(runaway.runaway).toBe(true);
    expect(runaway.Th.length).toBe(0);
    // Exactly at the boundary (1 − A·C = 0) is runaway (non-positive pivot).
    expect(directSolveBaseTemps([[Acrit]], [300], [C], [d]).runaway).toBe(true);
  });

  it('scalar direct solve equals the closed form Th = (A·d + b)/(1 − A·C)', () => {
    const A = 2,
      b = 305,
      C = 0.1,
      d = 12;
    const r = directSolveBaseTemps([[A]], [b], [C], [d]);
    expect(r.Th[0]).toBeCloseTo((A * d + b) / (1 - A * C), 12);
  });

  // F2 (γ-review math#F2 / parity#5 / contracts#4): the n ≥ 2 direct-solve path — (I − A·diag(C))
  // assembly, off-diagonal cross-coupling, forward-elim + back-sub — was shipped with ZERO coverage.
  it('2-rect: assembles (I − A·diag(C))·Th = A·d + b and back-solves both Th (hand-checked)', () => {
    // A = [[2,1],[1,2]] (real cross-coupling), C = [0.1,0.1], d = [12,8], b = [305,300].
    // M = I − A·diagC = [[0.8,−0.1],[−0.1,0.8]]; rhs = A·d + b = [2·12+1·8+305, 1·12+2·8+300] =
    // [337, 328]; det = 0.63 ⇒ Th = [302.4/0.63, 296.1/0.63] = [480, 470] exactly.
    const r = directSolveBaseTemps(
      [
        [2, 1],
        [1, 2],
      ],
      [305, 300],
      [0.1, 0.1],
      [12, 8],
    );
    expect(r.runaway).toBe(false);
    expect(r.Th[0]).toBeCloseTo(480, 9);
    expect(r.Th[1]).toBeCloseTo(470, 9);
    // The off-diagonals are load-bearing: dropping the cross-coupling changes both Th.
    const noCoupling = directSolveBaseTemps(
      [
        [2, 0],
        [0, 2],
      ],
      [305, 300],
      [0.1, 0.1],
      [12, 8],
    );
    expect(noCoupling.Th[0]).not.toBeCloseTo(480, 3);
    expect(noCoupling.Th[1]).not.toBeCloseTo(470, 3);
  });

  it('2-rect: an OFF-DIAGONAL-driven runaway trips with EVERY diagonal gain < 1 (F2 message fix)', () => {
    // A = [[0.5,0.7],[0.7,0.5]], C = [1,1]: diagonal gains A[r][r]·C[r] = 0.5 < 1 each, but the
    // Schur pivot at rect 1 = (1−0.5) − (0.7·0.7)/(1−0.5) = 0.5 − 0.98 = −0.48 ≤ 0 ⇒ ρ(A·diagC) ≥ 1.
    // The pre-fix message would print the max diagonal gain "0.500 ≥ 1"; the fix reports the pivot.
    const r = directSolveBaseTemps(
      [
        [0.5, 0.7],
        [0.7, 0.5],
      ],
      [300, 300],
      [1, 1],
      [10, 10],
    );
    expect(r.runaway).toBe(true);
    expect(r.Th.length).toBe(0);
    expect(r.runawayIndex).toBe(1);
    expect(r.runawayPivot).toBeCloseTo(-0.48, 9);
    // feedbackGain is NaN for the matrix case (no scalar A·C exists) — the criterion is the pivot.
    expect(Number.isNaN(r.feedbackGain)).toBe(true);
  });
});

describe('E7γ.1 TEC × E0 composition (runPlateSim)', () => {
  it('a healthy TEC stage cools the die below the plate base and reports finite stages', () => {
    const r = runPlateSim(plateInput(TEC1_12706, 20));
    expect(r.ok).toBe(true);
    expect(r.tecStages).toBeDefined();
    const s = r.tecStages![0];
    expect(s.label).toBe('die');
    expect(Number.isFinite(s.Tc)).toBe(true);
    expect(Number.isFinite(s.Th)).toBe(true);
    expect(s.Tc).toBeLessThan(s.Th); // cooling
    expect(s.Qc).toBeCloseTo(20, 6); // pumps the die load
    // Energy balance closes on the reported stage (hand-recomputed).
    expect(s.Qh - s.Qc).toBeCloseTo(s.powerElec, 6);
    expect(s.COP).toBeCloseTo(s.Qc / s.powerElec, 9);
    // TEC provenance stamped on the (otherwise provenance-free) E0 path, engineVersion = TEC.
    expect(r.provenance?.engineVersion).toBe('e7-tec-0.2.0');
    // No honesty warnings on a healthy point.
    const codes = r.warnings.map((w) => w.code);
    expect(codes).not.toContain('TEC_NO_COOLING');
    expect(codes).not.toContain('TEC_OVERCURRENT');
    expect(codes).not.toContain('TEC_THERMAL_RUNAWAY');
  });

  it('the direct-solved Th matches the final field base temp under the rect (self-consistency)', () => {
    const r = runPlateSim(plateInput(TEC1_12706, 20));
    const s = r.tecStages![0];
    // finalizeResult reports the plate-wide TbaseAvg over the single loaded rect = the field base
    // temp under it. The direct-solved Th must agree with the field it produced.
    expect(s.Th).toBeCloseTo(r.TbaseAvg, 3);
  });

  it('raising current: Tc drops then rises past the knee (monotonicity)', () => {
    // The optimal-current knee for TEC1-12706 at a 20 W load sits near ~7 A (½αR·I² + KR·I −
    // α(Qdie + K·Th) = 0), so the sweep must run past Imax to capture the rise (over-current there
    // is expected — this test only reads Tc).
    const currents = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10];
    const tcs = currents.map((current) => {
      const r = runPlateSim(plateInput({ ...TEC1_12706, current }, 20));
      return r.tecStages![0].Tc;
    });
    // Strictly decreasing then increasing — a single interior minimum (the optimal-current knee).
    let minIdx = 0;
    for (let i = 1; i < tcs.length; i++) if (tcs[i] < tcs[minIdx]) minIdx = i;
    expect(minIdx).toBeGreaterThan(0);
    expect(minIdx).toBeLessThan(tcs.length - 1);
    for (let i = 1; i <= minIdx; i++) expect(tcs[i]).toBeLessThan(tcs[i - 1]);
    for (let i = minIdx + 1; i < tcs.length; i++) expect(tcs[i]).toBeGreaterThan(tcs[i - 1]);
  });

  it('round-trip warnings fire across a current sweep (TEC_NO_COOLING + TEC_DELTA_T_EXCEEDED)', () => {
    // A near-zero die load lets the lift approach ΔTmax as current rises (Gate γ round-trip
    // property): at I=0 the stage does nothing (Tc ≥ Th ⇒ TEC_NO_COOLING); near/past the knee the
    // lift meets 0.9·ΔTmax then ΔTmax ⇒ TEC_DELTA_T_EXCEEDED (warn then crit).
    const codesAt = (current: number): string[] =>
      runPlateSim(plateInput({ ...TEC1_12706, current }, 0.5)).warnings.map((w) => w.code);
    expect(codesAt(0)).toContain('TEC_NO_COOLING');
    expect(codesAt(0)).not.toContain('TEC_DELTA_T_EXCEEDED');
    expect(codesAt(4)).toContain('TEC_DELTA_T_EXCEEDED'); // lift ≈ 61 K ≥ 0.9·66 (warn)
    expect(codesAt(6)).toContain('TEC_DELTA_T_EXCEEDED'); // lift ≈ 73 K ≥ 66 (crit)
    // The mid-sweep healthy point fires neither.
    expect(codesAt(2)).not.toContain('TEC_NO_COOLING');
    expect(codesAt(2)).not.toContain('TEC_DELTA_T_EXCEEDED');
  });

  it('is deterministic across a double solve (byte-stable field + stages)', () => {
    const inp = plateInput(TEC1_12706, 20);
    const a = runPlateSim(inp);
    const b = runPlateSim(inp);
    expect(a.tecStages![0]).toEqual(b.tecStages![0]);
    expect(Array.from(a.T)).toEqual(Array.from(b.T));
  });
});

// F1 (γ-review math#F1 MAJOR): the E0 A-extraction subtracted `Tcoolant`, so an ambient/heat-loss
// Robin face (Tambient ≠ Tcoolant) that pulls the zero-load field T0 off Tcoolant baked a spurious
// (T0 − Tcoolant) offset into every A column, silently corrupting Th/Tc/Qh. The fix makes A a
// DIFFERENCE OF TWO SOLVES (baseline b vs baseline + probe), exact for any Robin set.
describe('E7γ.1 F1 — exact A-extraction under ambient heat loss (T0 ≠ Tcoolant)', () => {
  function ambientInput(extra: Partial<PlateSimInput> = {}): PlateSimInput {
    // allExceptBase wets the top/sides at Tcoolant=300; the unwetted base takes ambient at 250, so
    // the zero-load field is pulled well below 300 under the die (T0 ≠ Tcoolant).
    return plateInput({ ...TEC1_12706, current: 3 }, 20, { hAmbient: 1500, Tambient: 250, ...extra });
  }

  it('the direct-solved Th is self-consistent with the final field it produced (fails pre-F1)', () => {
    const r = runPlateSim(ambientInput());
    expect(r.ok).toBe(true);
    const s = r.tecStages![0];
    expect(Number.isFinite(s.Tc)).toBe(true);
    expect(s.Tc).toBeLessThan(s.Th);
    // Single loaded rect ⇒ r.TbaseAvg is the base temp under it. Exact A ⇒ the direct Th matches
    // the field it produced; the pre-F1 Tcoolant-subtraction is off by the ambient offset × ΣQh.
    expect(s.Th).toBeCloseTo(r.TbaseAvg, 3);
    // First law still closes on the reported stage.
    expect(s.Qh - s.Qc).toBeCloseTo(s.powerElec, 6);
  });

  it('superposition: re-solving with the resolved Qh as a PLAIN load reproduces Th (hand-check)', () => {
    const inp = ambientInput();
    const s = runPlateSim(inp).tecStages![0];
    // Th = b + A·Qh (affine). Applying Qh as a plain die load (no tec) under the same Robin set must
    // give the same base temp — only true when A is the exact response, not the Tcoolant-offset one.
    const plain = runPlateSim({
      ...inp,
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: s.Qh, label: 'die' }] },
    });
    expect(plain.TbaseAvg).toBeCloseTo(s.Th, 3);
  });

  it('non-TEC rect present in the probe solve: the incremental A stays exact', () => {
    // A second, NON-TEC heater makes nonTecNeumann non-empty (the other facet F1 names). The
    // difference-of-two-solves cancels its baseline contribution; the tec stage stays first-law sound.
    const r = runPlateSim(
      ambientInput({
        load: {
          sources: [
            { x: 0.005, y: 0.005, w: 0.008, d: 0.008, power: 20, label: 'die', tec: { ...TEC1_12706, current: 3 } },
            { x: 0.015, y: 0.015, w: 0.006, d: 0.006, power: 15, label: 'heater' },
          ],
        },
      }),
    );
    expect(r.ok).toBe(true);
    const s = r.tecStages![0];
    expect(Number.isFinite(s.Tc) && s.Tc < s.Th).toBe(true);
    expect(s.Qc).toBeCloseTo(20, 6);
    expect(s.Qh - s.Qc).toBeCloseTo(s.powerElec, 6);
  });
});

// F2 / contracts#4 (γ-review): the multi-TEC-rect path exercised end-to-end (two dies with real
// thermal cross-talk on one E0 plate — the A off-diagonals, the (I − A·diagC) assembly, both Th).
describe('E7γ.1 F2 — two TEC rects on one E0 plate (runPlateSim)', () => {
  function twoDieInput(current = 2): PlateSimInput {
    const tec = { ...TEC1_12706, current };
    return {
      mesh: makeBoxMesh([0, 0, 0], [0.04, 0.02, 0.006]),
      voxelSize: 2e-3,
      material: { name: 'Cu', k: 400 },
      hCoolant: 4000,
      Tcoolant: 300,
      wettedMode: 'allExceptBase',
      load: {
        // `x`/`y` are the min corner. Symmetric about the box centre x = 0.02: A spans [0.008,0.016]
        // (cell centres 0.009…0.015), B spans [0.024,0.032] (0.025…0.031) — exact voxel mirrors.
        sources: [
          { x: 0.008, y: 0.01, w: 0.008, d: 0.008, power: 12, label: 'A', tec },
          { x: 0.024, y: 0.01, w: 0.008, d: 0.008, power: 12, label: 'B', tec },
        ],
      },
    };
  }

  it('both rects report finite cooling stages and (by symmetry) equal Th', () => {
    const r = runPlateSim(twoDieInput());
    expect(r.ok).toBe(true);
    expect(r.tecStages).toHaveLength(2);
    const [a, b] = r.tecStages!;
    expect(a.Tc).toBeLessThan(a.Th);
    expect(b.Tc).toBeLessThan(b.Th);
    expect(a.Qc).toBeCloseTo(12, 6);
    expect(b.Qc).toBeCloseTo(12, 6);
    // The two dies are geometrically symmetric on the box ⇒ identical Th (the composed solve + the
    // symmetric cross-coupling A off-diagonals must agree). A per-rect bug would break the symmetry.
    expect(a.Th).toBeCloseTo(b.Th, 6);
    expect(a.Tc).toBeCloseTo(b.Tc, 6);
    // Each stage closes the first law.
    expect(a.Qh - a.Qc).toBeCloseTo(a.powerElec, 6);
  });

  it('is byte-deterministic across a double solve', () => {
    const inp = twoDieInput();
    const a = runPlateSim(inp);
    const b = runPlateSim(inp);
    expect(a.tecStages).toEqual(b.tecStages);
    expect(Array.from(a.T)).toEqual(Array.from(b.T));
  });
});

// BLOCKER 1 (γ-review contracts#1 / math#F3 / parity#3): a usable `tec` rect on E1 / E4-flooded is
// applied as a plain die load, but must NOT be silent — TEC_UNSUPPORTED_MODE (critical) fires and
// no tecStages are produced (the deferred compositions).
describe('E7γ TEC on an unsupported base mode — TEC_UNSUPPORTED_MODE (D-E7-14 rev.)', () => {
  function syntheticTable(): SatTable {
    const n = 16;
    const P = new Float64Array(n);
    for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(5e4) + ((Math.log(5e5) - Math.log(5e4)) * i) / (n - 1));
    const c = (v: number): Float64Array => {
      const a = new Float64Array(n);
      a.fill(v);
      return a;
    };
    return {
      fluid: 'TESTFLUID', Pcrit: 4e6, Tcrit: 374, molarMass: 0.102, P,
      Tbubble: c(250), Tdew: c(250), hF: c(200_000), hG: c(400_000), rhoF: c(1200), rhoG: c(10),
      muF: c(2e-4), muG: c(1e-5), kF: c(0.09), kG: c(0.012), cpF: c(1400), cpG: c(900), sigma: c(0.01),
    };
  }

  it('E1 coupled channels: fires per rect, no tecStages, rect rides its plain die load', () => {
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 0.001,
      material: { name: 'copper', k: 390 },
      hCoolant: 5000,
      Tcoolant: 250,
      wettedMode: 'internalChannels',
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 60, label: 'die', tec: { ...TEC1_12706, current: 3 } }] },
      channels: {
        refrigerant: 'TESTFLUID',
        mdotTotal: 0.005,
        inletPressure: 3e5,
        inletEnthalpy: 220_000,
        inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
        outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
      },
    };
    const r = runPlateSim(input, undefined, syntheticTable());
    expect(r.ok).toBe(true);
    expect(r.channels).toBeDefined(); // the E1 solve actually ran (not the E0 fall-through)
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('TEC_UNSUPPORTED_MODE');
    const w = r.warnings.find((x) => x.code === 'TEC_UNSUPPORTED_MODE')!;
    expect(w.severity).toBe('critical');
    expect(w.message).toContain('coupled channels (E1)');
    // Deferred composition ⇒ no tecStages (present-IFF a TEC solve ran).
    expect(r.tecStages).toBeUndefined();
  });

  it('E4 flooded pool: fires per rect, no tecStages', () => {
    const input: PlateSimInput = {
      mesh: makeBoxMesh([0, 0, 0], [0.02, 0.02, 0.01]),
      voxelSize: 1e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: Number.NaN,
      wettedMode: 'floodedPool',
      floodLevel: 0.5,
      floodVaporH: 40,
      flooded: { refrigerant: 'TESTFLUID', pressure: 2e5 },
      load: { sources: [{ x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 100, label: 'die', tec: { ...TEC1_12706, current: 3 } }] },
    };
    const r = runPlateSim(input, undefined, syntheticTable());
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('TEC_UNSUPPORTED_MODE');
    expect(r.warnings.find((x) => x.code === 'TEC_UNSUPPORTED_MODE')!.message).toContain('flooded pool (E4)');
    expect(r.tecStages).toBeUndefined();
  });

  it('E0 and the bath compose fully — no TEC_UNSUPPORTED_MODE there', () => {
    const e0 = runPlateSim(plateInput(TEC1_12706, 20));
    expect(e0.warnings.map((w) => w.code)).not.toContain('TEC_UNSUPPORTED_MODE');
  });

  // Constant-cp LiquidPropTable, inlined (NOT imported from liquidTable.test — importing a test
  // file re-executes its describes in this suite): T 290..360, cp 4180, h = 4180·(T−290) exactly.
  // Mirror of the native tec_unit_test.cpp testUnsupportedModeSinglePhase fixture.
  function spFixtureTable(): LiquidPropTable {
    const n = 8;
    const T = new Float64Array(n);
    const h = new Float64Array(n);
    const rho = new Float64Array(n);
    const mu = new Float64Array(n);
    const k = new Float64Array(n);
    const cp = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      const Ti = 290 + ((360 - 290) * i) / (n - 1);
      T[i] = Ti;
      h[i] = 4180 * (Ti - 290);
      rho[i] = 1000 - 0.5 * (Ti - 290);
      mu[i] = 1e-3;
      k[i] = 0.6;
      cp[i] = 4180;
    }
    return { fluid: 'Water', pressure: 1e5, Tsat: 372.76, T, h, rho, mu, k, cp };
  }

  // Integration β+γ: the E7β single-phase channel mode is the THIRD deferred composition — the sp
  // SUCCESS path must fire the same honesty signal as E1/E4 (the fatal-sp fall-through to E0
  // legitimately runs the full TEC solve, so only the success path defers).
  it('E7β single-phase channels: fires per rect, no tecStages, the sp solve still runs', () => {
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 0.001,
      material: { name: 'copper', k: 390 },
      hCoolant: 5000,
      Tcoolant: 300,
      wettedMode: 'internalChannels',
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 60, label: 'die', tec: { ...TEC1_12706, current: 3 } }] },
      channels: {
        refrigerant: 'Water',
        mdotTotal: 0.02,
        inletPressure: 2e5,
        // The synthetic fixture's h(300 K) = 4180·(300 − 290).
        inletEnthalpy: 41_800,
        phase: 'singlePhase',
        inletTemperature: 300,
        inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
        outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
      },
    };
    const r = runPlateSim(input, undefined, null, spFixtureTable());
    expect(r.ok).toBe(true);
    expect(r.channels?.phase).toBe('singlePhase'); // the sp solve actually ran (not the E0 fall-through)
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('TEC_UNSUPPORTED_MODE');
    const w = r.warnings.find((x) => x.code === 'TEC_UNSUPPORTED_MODE')!;
    expect(w.severity).toBe('critical');
    expect(w.message).toContain('single-phase channels (E7β)');
    // Deferred composition ⇒ no tecStages (present-IFF a TEC solve ran).
    expect(r.tecStages).toBeUndefined();
  });

  // Constant-props supercritical fixture, inlined (same rationale as spFixtureTable): T 300..360
  // at 8 MPa (> R744 Pcrit 7.377 MPa), cp 4000 with a mild 4400 bump at 330 K so Tpc/cpMax/ipc are
  // well-defined, h = exact trapezoid of cp, smooth sCO2-ish rho/mu/k. Mirror of the native
  // tec_unit_test.cpp testUnsupportedModeSupercritical fixture.
  function scFixtureTable(): SupercriticalPropTable {
    const n = 8;
    const T = new Float64Array(n);
    const h = new Float64Array(n);
    const rho = new Float64Array(n);
    const mu = new Float64Array(n);
    const k = new Float64Array(n);
    const cp = new Float64Array(n);
    for (let i = 0; i < n; i++) {
      const Ti = 300 + ((360 - 300) * i) / (n - 1);
      T[i] = Ti;
      cp[i] = i === 4 ? 4400 : 4000; // mild peak at the 4th knot (T ≈ 334.29 K)
      rho[i] = 700 - (Ti - 300);
      mu[i] = 4e-5;
      k[i] = 0.08;
    }
    h[0] = 0;
    for (let i = 1; i < n; i++) h[i] = h[i - 1] + 0.5 * (cp[i] + cp[i - 1]) * (T[i] - T[i - 1]);
    return { fluid: 'R744', pressure: 8e6, Pcrit: 7.3773e6, Tpc: T[4], cpMax: 4400, ipc: h[4], T, h, rho, mu, k, cp };
  }

  // Integration ζ: the E7ζ supercritical channel mode is the FOURTH deferred composition — the sc
  // SUCCESS path must fire the same honesty signal as E1/sp/E4 (the fatal-sc fall-through to E0
  // legitimately runs the full TEC solve, so only the success path defers).
  it('E7ζ supercritical channels: fires per rect, no tecStages, the sc solve still runs', () => {
    const t = scFixtureTable();
    const input: PlateSimInput = {
      mesh: generateSamplePlate(),
      voxelSize: 0.001,
      material: { name: 'copper', k: 390 },
      hCoolant: 5000,
      Tcoolant: 305,
      wettedMode: 'internalChannels',
      load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 60, label: 'die', tec: { ...TEC1_12706, current: 3 } }] },
      channels: {
        refrigerant: 'R744',
        mdotTotal: 0.02,
        inletPressure: 8e6,
        // The fixture's h(305 K) = 4000·(305 − 300) (constant cp below the 330 K bump).
        inletEnthalpy: 20_000,
        phase: 'supercritical',
        inletTemperature: 305,
        inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
        outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
      },
    };
    const r = runPlateSim(input, undefined, null, null, t);
    expect(r.ok).toBe(true);
    expect(r.channels?.phase).toBe('supercritical'); // the sc solve actually ran (not the E0 fall-through)
    const codes = r.warnings.map((w) => w.code);
    expect(codes).toContain('SC_EXPERIMENTAL'); // the solved-path badge — proves the sc branch ran
    expect(codes).toContain('TEC_UNSUPPORTED_MODE');
    const w = r.warnings.find((x) => x.code === 'TEC_UNSUPPORTED_MODE')!;
    expect(w.severity).toBe('critical');
    expect(w.message).toContain('supercritical channels (E7ζ)');
    // Deferred composition ⇒ no tecStages (present-IFF a TEC solve ran).
    expect(r.tecStages).toBeUndefined();
  });
});

// contracts NOTE 6 (γ-review): positively assert the two codes that were only fired incidentally —
// TEC_OVERCURRENT (was buried in the monotonicity sweep) and TEC_DATASHEET_INCONSISTENT (only its
// predicate was unit-tested, not its emission through runPlateSim).
describe('E7γ warning-code coverage — positive emission through runPlateSim (contracts NOTE 6)', () => {
  it('TEC_OVERCURRENT: a drive current above Imax fires the over-driven warning', () => {
    const codes = runPlateSim(plateInput({ ...TEC1_12706, current: 8 }, 20)).warnings.map((w) => w.code);
    expect(codes).toContain('TEC_OVERCURRENT'); // 8 A > iMax 6.4 A
  });

  it('TEC_DATASHEET_INCONSISTENT: a mistyped qMax (still-usable spec) fires the info cross-check', () => {
    // qMax 30 disagrees with the ~56 W implied by ΔTmax/Imax/Vmax (> 15%); the spec stays physically
    // usable (positive maxima, thRef > ΔTmax), so the TEC solve runs and emits the info.
    const r = runPlateSim(plateInput({ ...TEC1_12706, qMax: 30, current: 3 }, 20));
    expect(r.tecStages).toBeDefined();
    const w = r.warnings.find((x) => x.code === 'TEC_DATASHEET_INCONSISTENT');
    expect(w).toBeDefined();
    expect(w!.severity).toBe('info');
  });
});

// parity NOTE 7 / contracts NOTE 7 (γ-review): pin the runaway convention — the two present-IFF
// predicates DIVERGE on the runaway row. Provenance is present-IFF-tec (survives runaway), while
// tecStages is present-IFF-a-solve-produced-valid-stages (absent on runaway — no steady state).
describe('E7γ runaway provenance/tecStages convention (D-E7-20)', () => {
  it('E0 runaway: provenance present (engineVersion = TEC) but tecStages ABSENT', () => {
    // TEC1-12706 ×3 modules @ 6 A on a weak (h=30) plate ⇒ A·C ≥ 1 (the plate-tec-runaway config).
    const r = runPlateSim(plateInput({ ...TEC1_12706, modules: 3, current: 6 }, 20, { hCoolant: 30 }));
    expect(r.warnings.map((w) => w.code)).toContain('TEC_THERMAL_RUNAWAY');
    // tecStages absent (no valid stage), provenance still stamped present-IFF-tec.
    expect(r.tecStages).toBeUndefined();
    expect(r.provenance).toBeDefined();
    expect(r.provenance?.engineVersion).toBe('e7-tec-0.2.0');
    expect(r.provenance?.tecEngineVersion).toBeUndefined(); // E0 base ⇒ the version rides engineVersion
  });
});

describe('E7γ.1 TEC folded into a NONLINEAR base (dry-ice bath, D-E7-13)', () => {
  const SEAL: BathSpec['seal'] = { shape: 'box', min: [0.006, 0.006, 0.0225], max: [0.034, 0.034, 0.05] };
  const DRYICE: BathSpec = {
    family: 'naturalConvection',
    fluid: 'IPA',
    bathTemp: 194.7,
    poured: { volumeM3: 7e-6 },
    seal: SEAL,
  };
  function potInput(tec?: TecStageSpec): PlateSimInput {
    return {
      mesh: generateBathPot(),
      voxelSize: 2e-3,
      material: { name: 'copper', k: 390 },
      hCoolant: 0,
      Tcoolant: NaN,
      wettedMode: 'bath',
      bath: DRYICE,
      load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 4, label: 'die', tec }] },
    };
  }

  it('the folded outer loop converges deterministically and pumps the die below the base', () => {
    // A modest current so the ideal room-temp-datasheet module still pumps the 4 W die at the cold
    // bath base (the constant-property model is used off its 300 K reference — a recorded fidelity
    // limitation; the point of this case is the folded composition, not cryo-TEC accuracy).
    const r = runPlateSim(potInput({ ...TEC1_12706, current: 2 }));
    expect(r.ok).toBe(true);
    const codes = r.warnings.map((w) => w.code);
    // The bath outer loop (with the TEC load folded in) converged — no outer-cap warnings.
    expect(codes).not.toContain('BATH_OUTER_NOT_CONVERGED');
    expect(codes).not.toContain('TEC_NOT_CONVERGED');
    expect(codes).not.toContain('ENERGY_IMBALANCE');
    // Present-IFF-tec on the bath path; the base keeps its bath engineVersion, TEC rides tecEngineVersion.
    expect(r.tecStages).toBeDefined();
    const s = r.tecStages![0];
    expect(Number.isFinite(s.Tc)).toBe(true);
    expect(Number.isFinite(s.Th)).toBe(true);
    expect(s.Tc).toBeLessThan(s.Th);
    expect(s.Qc).toBeCloseTo(4, 6);
    // e7-bath bumped 0.2.0 → 0.3.0 by ε (D-E7-22..24); reconciled at the δ+ε integration merge.
    expect(r.provenance?.engineVersion).toBe('e7-bath-0.3.0');
    expect(r.provenance?.tecEngineVersion).toBe('e7-tec-0.2.0');
    // The bath solve still reports its bath readouts.
    expect(r.bath).toBeDefined();
  });

  it('the folded bath solve is byte-deterministic across a double run', () => {
    const inp = potInput({ ...TEC1_12706, current: 2 });
    const a = runPlateSim(inp);
    const b = runPlateSim(inp);
    expect(a.tecStages![0]).toEqual(b.tecStages![0]);
    expect(Array.from(a.T)).toEqual(Array.from(b.T));
  });
});

describe('D-V4-1 peak junction on a TEC-anchored contact source', () => {
  it('junctionTempPeak === junctionTemp EXACTLY (the cold-side Tc is a scalar, no spatial field)', () => {
    // A rect carrying BOTH `tec` and `contactResistance` gets a contactSources entry anchored on the
    // scalar TEC cold-side Tc (tecColdByRect), not the plate-base field. Peak and mean anchors are
    // then the SAME scalar bit-for-bit, so the two junction expressions must coincide exactly.
    const r = runPlateSim(
      plateInput(TEC1_12706, 20, {
        load: {
          sources: [
            { x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 20, label: 'die', tec: TEC1_12706, contactResistance: 30 },
          ],
        },
      }),
    );
    expect(r.ok).toBe(true);
    const die = r.contactSources?.find((c) => c.label === 'die');
    expect(die).toBeDefined();
    expect(die!.junctionTempPeak).toBe(die!.junctionTemp);
  });
});
