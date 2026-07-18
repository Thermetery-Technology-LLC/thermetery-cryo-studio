/**
 * E7α.1 — bath engine unit + integration tests.
 *
 *  - correlations (D-E7-6): hand-computed Churchill-Chu / McAdams Nu + Rayleigh.
 *  - closures (D-E7-2/D-E7-6): the nucleate Cooper h and the natural-convection h against
 *    hand-computed values with cited constants.
 *  - fill (D-E7-3/D-E7-18): cavity-restricted profile + poured resolution + level bisection.
 *  - runBath (couple.ts): convergence on the sample-plate cavity for BOTH families with fixture
 *    props, the energy-closure check (poolDuty ≈ applied die load — NOT the circular ṁ·hfg≡Q),
 *    and the degenerate refusals (empty / overfilled / ambiguous / table-missing).
 *
 * No real CoolProp under vitest — the nucleate pool state is a synthetic constant-property
 * SatTable (the E4 flooded-test pattern) sized to sit inside the Cooper envelope; the IPA liquid
 * props are a constant fixture (the real film-T-band table lands in E7α.3).
 */
import { describe, expect, it } from 'vitest';
import type { BathSpec, PlateSimInput, SatTable } from '../../types';
import {
  churchillChuVerticalNu,
  cooperPoolH,
  horizontalPlateNu,
  rayleigh,
} from '../channels/correlations';
import { classifyVoidsSealed } from '../channels/label';
import { generateBathPot, generateSamplePlate, runPlateSim } from '../index';
import { collectBoundaryFaces, findLoadedCells, voxelize, VOID_INTERNAL, VOID_OUTSIDE } from '../voxelize';
import {
  makeNaturalConvectionClosure,
  makeNucleatePoolClosure,
  type BathLiquidProps,
} from './closures';
import { runBath, type BathArgs } from './couple';
import { buildCavityFreeVolumeProfile, resolvePouredVolume, solveBathLevel } from './fill';
import type { NeumannSource } from '../fdm';
import { moduleFor, type TecTrack } from '../tec/couple';
import { makeTecFold } from '../tec/fold';
import type { TecStageSpec } from '../../types';

// --- fixtures ----------------------------------------------------------------------------------

/** Nitrogen-like constant-property SatTable (pr ≈ 0.03, M = 28 g/mol — inside the Cooper envelope). */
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
    hG: c(77_000), // hfg = 199_000 J/kg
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

const IPA_FIXTURE: BathLiquidProps = {
  at: () => ({ rho: 800, mu: 3e-3, k: 0.14, cp: 2500, beta: 1e-3 }),
};

const SEAL: BathSpec['seal'] = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };

function bathInput(bath: BathSpec): PlateSimInput {
  return {
    mesh: generateSamplePlate(),
    voxelSize: 2e-3,
    material: { name: 'Cu', k: 400 },
    hCoolant: 0, // unused by bath (and deliberately invalid to prove it is not read)
    Tcoolant: NaN,
    wettedMode: 'bath',
    bath,
    load: { sources: [{ x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 80 }] },
  };
}

/** Build BathArgs directly from a bath input (mirrors the runPlateSim dispatch). */
function bathArgs(input: PlateSimInput, table: SatTable | null, naturalProps: BathLiquidProps | null): BathArgs {
  const vox = voxelize(input.mesh, input.voxelSize);
  if (!vox.ok) throw new Error('voxelize failed');
  const grid = vox.grid;
  const seal = input.bath!.seal;
  const cls = classifyVoidsSealed(grid, seal, seal);
  const faces = collectBoundaryFaces(grid, cls, 'internalChannels');
  const neumann: NeumannSource[] = [];
  let appliedPower = 0;
  for (const rect of input.load.sources) {
    const cells = findLoadedCells(grid, rect);
    const per = rect.power / cells.length;
    for (const cell of cells) neumann.push({ cell, Q: per });
    appliedPower += rect.power;
  }
  return { input, grid, cls, faces, table, naturalProps, neumann, appliedPower };
}

// --- correlations ------------------------------------------------------------------------------

describe('E7α.1 natural-convection correlations (D-E7-6)', () => {
  it('Churchill-Chu vertical: Ra=0 → the conduction floor 0.825²', () => {
    expect(churchillChuVerticalNu(0, 10)).toBeCloseTo(0.825 * 0.825, 10);
  });
  it('Churchill-Chu vertical is monotone increasing in Ra', () => {
    const a = churchillChuVerticalNu(1e5, 10);
    const b = churchillChuVerticalNu(1e7, 10);
    expect(b).toBeGreaterThan(a);
  });
  it('McAdams horizontal hot-face-up switches branch at Ra=1e7', () => {
    expect(horizontalPlateNu(1e6, true)).toBeCloseTo(0.54 * Math.pow(1e6, 0.25), 8); // 17.076…
    expect(horizontalPlateNu(1e8, true)).toBeCloseTo(0.15 * Math.pow(1e8, 1 / 3), 8); // 69.62…
  });
  it('McAdams horizontal hot-face-down uses the single 0.27·Ra^¼ branch', () => {
    expect(horizontalPlateNu(1e6, false)).toBeCloseTo(0.27 * Math.pow(1e6, 0.25), 8); // 8.538…
  });
  it('McAdams horizontal floors Nu at the conduction limit 1 below its Ra band (physics#2)', () => {
    // rev. 2026-07-16 post-α-review: a low-drive face would drive Nu→0 (below pure conduction)
    // without the floor; Nu = max(McAdams, 1), mirroring the vertical 0.825² floor.
    expect(horizontalPlateNu(1, true)).toBe(1); // 0.54·1^¼ = 0.54 → floored to 1
    expect(horizontalPlateNu(1, false)).toBe(1); // 0.27·1^¼ = 0.27 → floored to 1
    expect(horizontalPlateNu(1e6, true)).toBeGreaterThan(1); // floor does not bind above the limit
    expect(horizontalPlateNu(0, true)).toBe(0); // Ra ≤ 0 (no buoyant drive) still returns 0
  });
  it('Rayleigh = g·β·ΔT·Lc³·Pr/ν²', () => {
    // 9.81·1e-3·20·(0.05)³·10 / (1e-6)² = 2.4525e8
    expect(rayleigh(1e-3, 20, 0.05, 10, 1e-6)).toBeCloseTo(2.4525e8, 0);
    expect(rayleigh(1e-3, -5, 0.05, 10, 1e-6)).toBe(0); // no buoyant drive
  });
});

// --- closures ----------------------------------------------------------------------------------

describe('E7α.1 bath closures (D-E7-2/D-E7-6)', () => {
  it('nucleate pool h = (K·ΔT)^(1/0.33)/ΔT with K = cooperPoolH(pr,M,1)', () => {
    const pr = 0.03;
    const molarG = 28;
    const Tsat = 77.4;
    const sub = Uint8Array.from([1, 0]);
    const closure = makeNucleatePoolClosure({ pr, molarG, Tsat, sub, nSubmerged: 1, faceArea: 4e-6, appliedPower: 80 });
    const w = Float64Array.from([Tsat + 10, 0]);
    const K = cooperPoolH(pr, molarG, 1);
    const expected = Math.pow(K * 10, 1 / 0.33) / 10;
    const h = closure.h(w);
    expect(h[0]).toBeCloseTo(expected, 6);
    expect(h[1]).toBe(0); // non-submerged
    expect(closure.TfluidRef).toBe(Tsat);
  });

  it('nucleate pool: a subcooled face (ΔT ≤ 0) gets h = 0', () => {
    const closure = makeNucleatePoolClosure({ pr: 0.03, molarG: 28, Tsat: 77.4, sub: Uint8Array.from([1]), nSubmerged: 1, faceArea: 4e-6, appliedPower: 80 });
    expect(closure.h(Float64Array.from([77.4]))[0]).toBe(0);
  });

  it('natural convection vertical face h = Nu·k/Lc at the film temperature', () => {
    const Tbath = 194.7;
    const dir = [0]; // vertical
    const sub = Uint8Array.from([1]);
    const Lc = 0.02;
    const closure = makeNaturalConvectionClosure({ Tbath, props: IPA_FIXTURE, sub, dir, Lvertical: Lc, Lhorizontal: 0.01 });
    const wallT = Tbath + 20;
    const p = IPA_FIXTURE.at(0);
    const nu = p.mu / p.rho;
    const Pr = (p.mu * p.cp) / p.k;
    const Ra = rayleigh(p.beta, 20, Lc, Pr, nu);
    const expected = (churchillChuVerticalNu(Ra, Pr) * p.k) / Lc;
    expect(closure.h(Float64Array.from([wallT]))[0]).toBeCloseTo(expected, 8);
    expect(closure.TfluidRef).toBe(Tbath);
  });

  it('natural convection: ΔT ≤ 0 or Lc ≤ 0 gives h = 0', () => {
    const c1 = makeNaturalConvectionClosure({ Tbath: 194.7, props: IPA_FIXTURE, sub: Uint8Array.from([1]), dir: [0], Lvertical: 0.02, Lhorizontal: 0.01 });
    expect(c1.h(Float64Array.from([194.7]))[0]).toBe(0); // ΔT = 0
    const c2 = makeNaturalConvectionClosure({ Tbath: 194.7, props: IPA_FIXTURE, sub: Uint8Array.from([1]), dir: [0], Lvertical: 0, Lhorizontal: 0.01 });
    expect(c2.h(Float64Array.from([214.7]))[0]).toBe(0); // Lc = 0
  });
});

// --- fill --------------------------------------------------------------------------------------

describe('E7α.1 bath fill (D-E7-3/D-E7-18)', () => {
  it('cavity profile counts only VOID_INTERNAL cells per layer', () => {
    // 2×2 columns, 3 layers; one internal cell in layer 0, two in layer 1, none in layer 2.
    const nx = 2;
    const ny = 2;
    const dx = 1e-3;
    const cls = new Uint8Array(nx * ny * 3); // all CELL_SOLID (0)
    cls[0] = VOID_INTERNAL; // layer 0
    cls[nx * ny + 0] = VOID_INTERNAL; // layer 1
    cls[nx * ny + 1] = VOID_INTERNAL; // layer 1
    const profile = buildCavityFreeVolumeProfile({ nx, ny, dx }, cls, 0, 2);
    const cell = dx * dx * dx;
    expect(Array.from(profile.layerFreeVolume)).toEqual([cell, 2 * cell, 0]);
    expect(profile.totalFreeVolume).toBeCloseTo(3 * cell, 15);
  });

  it('resolvePouredVolume: volume wins over mass (ambiguous) and mass converts by ρ', () => {
    expect(resolvePouredVolume({ volumeM3: 2e-6 }, 800)).toEqual({ volumeM3: 2e-6, massKg: 2e-6 * 800, ambiguous: false });
    expect(resolvePouredVolume({ massKg: 0.001 }, 800)).toEqual({ volumeM3: 0.001 / 800, massKg: 0.001, ambiguous: false });
    const both = resolvePouredVolume({ volumeM3: 2e-6, massKg: 0.001 }, 800);
    expect(both.volumeM3).toBe(2e-6);
    expect(both.ambiguous).toBe(true);
    expect(resolvePouredVolume({}, 800)).toEqual({ volumeM3: 0, massKg: 0, ambiguous: false });
  });

  it('solveBathLevel: edges pin to 0 (empty) / 1 (overfilled); a mid pour bisects', () => {
    const profile = buildCavityFreeVolumeProfile(
      { nx: 1, ny: 1, dx: 1e-3 },
      Uint8Array.from([VOID_INTERNAL, VOID_INTERNAL, VOID_INTERNAL, VOID_INTERNAL]),
      0,
      3,
    );
    expect(solveBathLevel(profile, 0)).toEqual({ levelFraction: 0, edge: 'empty' });
    expect(solveBathLevel(profile, 1)).toEqual({ levelFraction: 1, edge: 'overfilled' });
    const half = solveBathLevel(profile, profile.totalFreeVolume / 2);
    expect(half.edge).toBeNull();
    expect(half.levelFraction).toBeCloseTo(0.5, 4);
  });
});

// --- runBath integration -----------------------------------------------------------------------

const NUCLEATE: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 101325, poured: { volumeM3: 3e-7 }, seal: SEAL };
const NATURAL: BathSpec = { family: 'naturalConvection', fluid: 'IPA', bathTemp: 194.7, poured: { volumeM3: 3e-7 }, seal: SEAL };

describe('E7α.1 runBath (couple.ts)', () => {
  it('nucleatePool converges and the pool duty closes on the applied load (non-tautological)', () => {
    const input = bathInput(NUCLEATE);
    const out = runBath(bathArgs(input, nitrogenTable(), null));
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.sol.ok).toBe(true);
    expect(out.TfluidRef).toBeCloseTo(77.4, 6);
    expect(out.readouts.poolDuty).toBeGreaterThan(0);
    // Energy closure: at steady state the pool duty equals the applied die load (adiabatic vapor,
    // no ambient) — NOT the circular ṁ·hfg ≡ Q identity.
    expect(out.readouts.poolDuty).toBeCloseTo(80, 1);
    expect(out.readouts.Tsat).toBeCloseTo(77.4, 6);
    expect(out.readouts.hfg).toBeCloseTo(199_000, 0);
    expect(out.readouts.peakWallSuperheat).toBeGreaterThan(0);
    expect(out.readouts.qCHF).toBeGreaterThan(0);
    expect(out.readouts.submergedArea).toBeGreaterThan(0);
  });

  it('naturalConvection converges with fixture IPA props and closes energy', () => {
    const input = bathInput(NATURAL);
    const out = runBath(bathArgs(input, null, IPA_FIXTURE));
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.sol.ok).toBe(true);
    expect(out.TfluidRef).toBeCloseTo(194.7, 6);
    expect(out.readouts.Tbath).toBeCloseTo(194.7, 6);
    expect(out.readouts.poolDuty).toBeCloseTo(80, 1);
    // natural-convection readouts carry no nucleate-only CHF/superheat.
    expect(out.readouts.peakWallSuperheat).toBeUndefined();
    expect(out.readouts.qCHF).toBeUndefined();
  });

  it('nucleatePool without a SatTable refuses with BATH_TABLE_MISSING', () => {
    const out = runBath(bathArgs(bathInput(NUCLEATE), null, null));
    expect(out.ok).toBe(false);
    if (out.ok) return;
    expect(out.warnings.map((w) => w.code)).toContain('BATH_TABLE_MISSING');
  });

  it('empty pour → BATH_EMPTY + BATH_NO_SUBMERGED (nothing to solve)', () => {
    const input = bathInput({ ...NUCLEATE, poured: { volumeM3: 0 } });
    const out = runBath(bathArgs(input, nitrogenTable(), null));
    expect(out.ok).toBe(false);
    if (out.ok) return;
    const codes = out.warnings.map((w) => w.code);
    expect(codes).toContain('BATH_EMPTY');
    expect(codes).toContain('BATH_NO_SUBMERGED');
  });

  it('overfilled pour → BATH_OVERFILLED, level 1, solves', () => {
    const input = bathInput({ ...NUCLEATE, poured: { volumeM3: 1 } });
    const out = runBath(bathArgs(input, nitrogenTable(), null));
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.warnings.map((w) => w.code)).toContain('BATH_OVERFILLED');
    expect(out.readouts.levelFraction).toBe(1);
  });

  it('both volume and mass poured → BATH_POURED_AMBIGUOUS (volume wins)', () => {
    // A well-typed BathSpec cannot express both (D-E7-3a); the defensive resolver path is reached
    // only via loosely-typed data (native two-optionals / hand-authored JSON), simulated here.
    const poured = { volumeM3: 3e-7, massKg: 0.004 } as unknown as BathSpec['poured'];
    const input = bathInput({ ...NUCLEATE, poured });
    const out = runBath(bathArgs(input, nitrogenTable(), null));
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.warnings.map((w) => w.code)).toContain('BATH_POURED_AMBIGUOUS');
  });

  it('naturalConvection: an out-of-band film-T sets ipaFilmTOutOfBand (BATH_IPA_PROPS_RANGE detect)', () => {
    // An IPA fixture whose inBand always reports out-of-band forces the couple.ts film-T band check
    // to flag the transient — which the α.2 decoration turns into BATH_IPA_PROPS_RANGE (D-E7-5).
    // The IPA_FIXTURE above has no inBand (⇒ never out of band), so the golden dryice stays silent.
    const oobProps: BathLiquidProps = {
      at: () => ({ rho: 800, mu: 3e-3, k: 0.14, cp: 2500, beta: 1e-3 }),
      inBand: () => false,
    };
    const out = runBath(bathArgs(bathInput(NATURAL), null, oobProps));
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    expect(out.readouts.ipaFilmTOutOfBand).toBe(true);
  });

  it('D-E7-18 interior-only wetted set: the pot wets its cavity, NEVER the exterior (hand-count)', () => {
    // Independent of the golden bytes (Gate α check b): a wetted-set regression that let the pot
    // wet its OUTER walls (the D-E7-18 blocker) would inflate the submerged area ~2× and depress
    // the wall superheat. Assert the sealed-cavity wetted set is EXACTLY the hand-counted interior
    // faces and that every wetted face neighbours a VOID_INTERNAL cell — no exterior/boundary face.
    // Seal over the pot's open top rim (mouth at k=11), NOT the sample-plate channel seal SEAL.
    const POT_SEAL: BathSpec['seal'] = { shape: 'box', min: [0.006, 0.006, 0.0225], max: [0.034, 0.034, 0.05] };
    const vox = voxelize(generateBathPot(), 2e-3);
    expect(vox.ok).toBe(true);
    if (!vox.ok) return;
    const grid = vox.grid;
    const cls = classifyVoidsSealed(grid, POT_SEAL, POT_SEAL);
    const faces = collectBoundaryFaces(grid, cls, 'internalChannels');
    // Hand count: cavity floor 14×14 = 196 (dir 5) + four walls 14×9 = 126 each (dir 0-3) = 700.
    expect(faces.wetted.length).toBe(700);
    const dirHist = [0, 0, 0, 0, 0, 0];
    for (const d of faces.dir) dirHist[d]++;
    expect(dirHist).toEqual([126, 126, 126, 126, 0, 196]);
    // EVERY wetted face neighbours a VOID_INTERNAL cell (in-grid), never VOID_OUTSIDE / boundary.
    for (let f = 0; f < faces.wetted.length; f++) {
      const vc = faces.wettedVoid[f];
      expect(vc >= 0 && cls[vc] === VOID_INTERNAL).toBe(true);
      if (vc >= 0) expect(cls[vc]).not.toBe(VOID_OUTSIDE);
    }
    // Sanity: the WRONG collection mode (allExceptBase — the flooded/immersion set) would wet a
    // different, exterior-heavy set, so the interior choice is not vacuous.
    const wrong = collectBoundaryFaces(grid, cls, 'allExceptBase');
    expect(wrong.wetted.length).not.toBe(faces.wetted.length);
  });

  it('D-E7-18/energy gate: overfilled LN2 pot submerges all 700 interior faces, poolDuty ≈ load', () => {
    // Full fill (overfilled → level 1): all 700 interior faces submerged, submergedArea = 700·dx².
    // The energy closure poolDuty ≈ Σ die Neumann load is the non-tautological check (NOT ṁ·hfg≡Q).
    const POT_SEAL: BathSpec['seal'] = { shape: 'box', min: [0.006, 0.006, 0.0225], max: [0.034, 0.034, 0.05] };
    const bath: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 101325, poured: { volumeM3: 1 }, seal: POT_SEAL };
    const input: PlateSimInput = {
      mesh: generateBathPot(),
      voxelSize: 2e-3,
      material: { name: 'Cu', k: 390 },
      hCoolant: 0,
      Tcoolant: 77.4,
      wettedMode: 'bath',
      bath,
      load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 60, label: 'die' }] },
    };
    const r = runPlateSim(input, undefined, nitrogenTable());
    expect(r.ok).toBe(true);
    expect(r.warnings.map((w) => w.code)).toContain('BATH_OVERFILLED');
    const faceArea = 2e-3 * 2e-3;
    expect(r.bath?.submergedArea).toBeCloseTo(700 * faceArea, 12);
    expect(r.bath?.levelFraction).toBe(1);
    // Energy closure: pool duty carries the full applied die load (adiabatic vapor, no ambient).
    expect(r.bath?.poolDuty).toBeCloseTo(60, 1);
    expect(r.energyBalance.relError).toBeLessThan(0.01);
  });

  it('end-to-end via runPlateSim: LN2 bath present-IFF result.bath, energy closes, Rjc finite', () => {
    const result = runPlateSim(bathInput(NUCLEATE), undefined, nitrogenTable());
    expect(result.ok).toBe(true);
    expect(result.bath).toBeDefined();
    expect(result.bath?.family).toBe('nucleatePool');
    expect(result.bath?.poolDuty).toBeCloseTo(result.totalPower, 1);
    expect(Number.isFinite(result.Rjc)).toBe(true);
    // Rjc reference is Tsat (77.4 K), not the unused Tcoolant (NaN).
    expect(result.bath?.levelFraction).toBeGreaterThan(0);
    expect(result.energyBalance.relError).toBeLessThan(0.01);
    // D-E7-15: the bath engine version rides result.provenance (present-IFF-bath-solved), NOT
    // the shared golden engine block.
    expect(result.provenance?.engineVersion).toBe('e7-bath-0.3.0');
  });
});

// --- E7γ TEC folded into the bath outer loop (D-E7-13 / γ-review reconcile + contracts MINOR 3) --
//
// The γ-review folded-exit reconciliation (math#F5 vs contracts#2): the bath outer-loop exit
// requires BOTH `fNorm < W_TOL_K` AND `qRes < Q_TOL_REL` (couple.ts). Because the pool duty
// Q ≈ Σ applied Neumann (adiabatic exterior, energy conservation), qRes bounds the per-iterate Qh
// step, so a CONVERGED exit is not Qh-lagged — math's lens is right, the exit is sound. The fix is
// COVERAGE: the stiff nucleatePool (LN2 Cooper) + folded-TEC case the review says was ungoldened.
// And contracts MINOR 3: TEC_NOT_CONVERGED fires only when the loop CAPS (best-iterate fallback).
describe('E7γ TEC folded into the bath outer loop (D-E7-13, γ-review)', () => {
  const POT_SEAL: BathSpec['seal'] = { shape: 'box', min: [0.006, 0.006, 0.0225], max: [0.034, 0.034, 0.05] };
  const TEC1_12706: TecStageSpec = { qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 1 };

  /** A nucleatePool (LN2) pot with one TEC-staged die, driven straight into runBath with a folded
   *  TEC helper at the given relaxation ω (default = production TEC_FOLD_OMEGA). */
  function ln2Folded(current: number, omega?: number): { out: ReturnType<typeof runBath>; fold: ReturnType<typeof makeTecFold> } {
    const bath: BathSpec = { family: 'nucleatePool', fluid: 'Nitrogen', pressure: 101325, poured: { volumeM3: 1 }, seal: POT_SEAL };
    const input: PlateSimInput = {
      mesh: generateBathPot(),
      voxelSize: 2e-3,
      material: { name: 'Cu', k: 390 },
      hCoolant: 0,
      Tcoolant: 77.4,
      wettedMode: 'bath',
      bath,
      load: { sources: [{ x: 0.014, y: 0.014, w: 0.012, d: 0.012, power: 4, label: 'die', tec: { ...TEC1_12706, current } }] },
    };
    const vox = voxelize(input.mesh, input.voxelSize);
    if (!vox.ok) throw new Error('voxelize failed');
    const grid = vox.grid;
    const seal = bath.seal;
    const cls = classifyVoidsSealed(grid, seal, seal);
    const faces = collectBoundaryFaces(grid, cls, 'internalChannels');
    const neumann: NeumannSource[] = [];
    const nonTecNeumann: NeumannSource[] = [];
    const tracks: TecTrack[] = [];
    let appliedPower = 0;
    for (const rect of input.load.sources) {
      const cells = findLoadedCells(grid, rect);
      const per = rect.power / cells.length;
      for (const cell of cells) neumann.push({ cell, Q: per });
      appliedPower += rect.power;
      if (rect.tec) tracks.push({ rect, cells, Qdie: rect.power, mod: moduleFor(rect) });
      else for (const cell of cells) nonTecNeumann.push({ cell, Q: per });
    }
    const fold = makeTecFold(tracks, nonTecNeumann, omega);
    const args: BathArgs = { input, grid, cls, faces, table: nitrogenTable(), naturalProps: null, neumann, appliedPower, tecFold: fold };
    return { out: runBath(args), fold };
  }

  it('branch A (coverage): the stiff LN2 Cooper + folded TEC converges — no cap, first-law closes', () => {
    const { out, fold } = ln2Folded(1);
    if (!out.ok) throw new Error('bath solve failed');
    const codes = out.warnings.map((w) => w.code);
    // A converged exit (both gates met) ⇒ neither the bath nor the TEC cap warning fires.
    expect(codes).not.toContain('BATH_OUTER_NOT_CONVERGED');
    expect(codes).not.toContain('TEC_NOT_CONVERGED');
    const fin = fold.finalize(out.sol.T);
    const s = fin.stages[0];
    expect(Number.isFinite(s.Tc) && Number.isFinite(s.Th)).toBe(true);
    // NOTE: the room-temperature (300 K) datasheet module applied at the ~77 K LN2 base is an
    // extrapolation (recorded fidelity limitation), so this case need not net-cool — the point is
    // the folded composition's convergence + energy closure, not cryo-TEC accuracy.
    expect(s.Qc).toBeCloseTo(4, 6); // pumps the die load
    expect(s.Qh - s.Qc).toBeCloseTo(s.powerElec, 6); // first law
    // Explicit Qh-lag delta at exit (γ-review folded-exit reconcile): the reported Qh (finalize,
    // fresh from the converged Th) differs from the pool duty the field actually rejected by a small
    // but NONZERO amount, bounded by the qRes exit gate (< Q_TOL_REL = 1% of duty). This is the
    // honest folded-exit lag — it is real (contracts#2 is right that a lag exists) but BOUNDED by
    // the qRes conjunct (math#F5 is right that the exit is sound), so it does not trip ENERGY_IMBALANCE.
    const qhLag = Math.abs(out.readouts.poolDuty - fin.appliedPower) / fin.appliedPower;
    expect(qhLag).toBeGreaterThan(0); // the lag is real, not hand-waved away
    expect(qhLag).toBeLessThan(0.01); // but bounded by the qRes gate — a converged exit is sound
  });

  it('branch A: the folded LN2 solve is byte-deterministic across a double run', () => {
    const a = ln2Folded(1);
    const b = ln2Folded(1);
    if (!a.out.ok || !b.out.ok) throw new Error('bath solve failed');
    expect(Array.from(a.out.sol.T)).toEqual(Array.from(b.out.sol.T));
    expect(a.fold.finalize(a.out.sol.T).stages[0]).toEqual(b.fold.finalize(b.out.sol.T).stages[0]);
  });

  it('contracts MINOR 3: when the folded loop CAPS, TEC_NOT_CONVERGED fires beside BATH_OUTER_NOT_CONVERGED', () => {
    // A high drive current (large Joule Qh ⇒ a large target-vs-current Qh gap relative to duty) with
    // a tiny fold relaxation (ω = 0.02) crawls Qh toward its target so slowly that the qRes gate
    // stays open past the outer cap — a deterministic "slow case" that exercises the cap path.
    const { out } = ln2Folded(6, 0.02);
    if (!out.ok) throw new Error('bath solve failed');
    const codes = out.warnings.map((w) => w.code);
    expect(codes).toContain('BATH_OUTER_NOT_CONVERGED');
    expect(codes).toContain('TEC_NOT_CONVERGED');
    // TEC_NOT_CONVERGED is a warning (distinct from the critical E0 TEC_THERMAL_RUNAWAY).
    expect(out.warnings.find((w) => w.code === 'TEC_NOT_CONVERGED')!.severity).toBe('warning');
  });
});

// --- warning factories (byte-pinned for the native mirror) ------------------------------------

describe('E7α bath warning factories', () => {
  it('BATH_OUTER_NOT_CONVERGED reports the wall-field residual in kelvin (toExponential mirror)', async () => {
    // The flooded floodedOuterNotConverged precedent (flooded.test.ts): pin the byte-identical
    // message + the toExponential(2) formatting the native custom mirror must reproduce. The
    // couple.ts best-iterate fallback emits this on a non-converging outer loop.
    const { bathOuterNotConverged } = await import('./warnings');
    const w = bathOuterNotConverged(0.23, 12);
    expect(w.code).toBe('BATH_OUTER_NOT_CONVERGED');
    expect(w.severity).toBe('warning');
    expect(w.message).toBe(
      'bath: outer CHT loop did not converge after 12 iterations (wall-field residual 2.30e-1 K) ' +
        '— reporting the best-iterate fallback rather than a converged solution.',
    );
  });
});
