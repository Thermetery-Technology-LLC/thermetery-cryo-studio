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
import { generateBathPot, makeBoxMesh } from '../sample';
import type { BathSpec, PlateSimInput, TecStageSpec } from '../../types';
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
    expect(r.provenance?.engineVersion).toBe('e7-tec-0.1.0');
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
    expect(r.provenance?.engineVersion).toBe('e7-bath-0.2.0');
    expect(r.provenance?.tecEngineVersion).toBe('e7-tec-0.1.0');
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
