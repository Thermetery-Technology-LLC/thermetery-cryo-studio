/**
 * E7β single-phase orchestrator integration test: the real sample plate (voxelized) with a
 * fixture LiquidPropTable — no WASM. Pins the orchestration (convergence, energy closure,
 * determinism), the single-phase result contract (phase discriminant, mixed exit TEMPERATURE,
 * exitQuality null), the honesty warnings (SP_BOILING_ONSET on a hot block), and that the
 * boiling closure is never reached (no two-phase warning codes ever appear).
 */
import { describe, expect, it } from 'vitest';
import type { PlateSimInput } from '../../../types';
import type { NeumannSource } from '../../fdm';
import { generateSamplePlate } from '../../sample';
import { findLoadedCells, voxelize } from '../../voxelize';
import { runSinglePhaseChannels } from './couple';
import { runPlateSim } from '../../index';
import { fixtureTable } from './liquidTable.test';
import { E7_SP_ENGINE_VERSION } from './version';

/** Codes that only the two-phase boiling path can emit — must NEVER appear on the sp path. */
const BOILING_CODES = ['DRYOUT_RISK', 'LEDINEGG_RISK', 'CORRELATION_RANGE', 'KANDLIKAR_FFL_FALLBACK'];

function snap(v: unknown): unknown {
  return JSON.parse(
    JSON.stringify(v, (_k, val) => (ArrayBuffer.isView(val) ? Array.from(val as unknown as ArrayLike<number>) : val)),
  );
}

function setup(power = 200, mdot = 0.005) {
  const mesh = generateSamplePlate();
  const vox = voxelize(mesh, 0.001);
  if (!vox.ok) throw new Error('sample plate voxelization failed');
  const grid = vox.grid;
  const rect = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power };
  const cells = findLoadedCells(grid, rect);
  const perCell = rect.power / cells.length;
  const neumann: NeumannSource[] = cells.map((cell) => ({ cell, Q: perCell }));
  const input: PlateSimInput = {
    mesh,
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 300,
    wettedMode: 'internalChannels',
    load: { sources: [rect] },
    channels: {
      refrigerant: 'Water',
      mdotTotal: mdot,
      inletPressure: 1e5,
      inletEnthalpy: 4180 * (300 - 290), // resolved h(300 K) for the constant-cp fixture
      phase: 'singlePhase',
      inletTemperature: 300,
      inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
    },
  };
  return { input, grid, neumann };
}

describe('runSinglePhaseChannels (sample plate, fixture LiquidPropTable)', () => {
  it('converges; single-phase contract; energy closure; boiling closure never reached', { timeout: 120_000 }, () => {
    const { input, grid, neumann } = setup();
    const out = runSinglePhaseChannels({ input, grid, table: fixtureTable(), neumann, appliedPower: 200 });
    expect(out.ok).toBe(true);
    if (!out.ok) return;

    expect(out.channels.channels.length).toBe(5);
    expect(out.channels.converged).toBe(true);
    expect(out.channels.outerIterations).toBeLessThanOrEqual(12);

    // Single-phase result contract (D-E7-10).
    expect(out.channels.phase).toBe('singlePhase');
    expect(out.channels.mixedExitTemperature).toBeGreaterThan(300); // heated above inlet
    expect(out.channels.mixedExitSuperheat).toBe(0);
    for (const ch of out.channels.channels) {
      expect(ch.phase).toBe('singlePhase');
      expect(ch.exitQuality).toBeNull();
      expect(ch.exitSuperheat).toBe(0);
      expect(ch.dryout).toBe(false);
      expect(ch.hMean).toBeGreaterThan(0);
      expect(ch.dP).toBeGreaterThan(0);
    }

    // Mixed exit T rise ≈ ΣQ/(ṁ·cp) = 200/(0.005·4180) = 9.57 K (a global energy anchor).
    expect(out.channels.mixedExitTemperature).toBeCloseTo(300 + 200 / (0.005 * 4180), 1);
    // All heat leaves through the fed channels (exterior adiabatic): duty ≈ 200 W.
    expect(Math.abs(out.channels.duty - 200) / 200).toBeLessThan(0.02);
    // Exact mass conservation across the split.
    const md = out.channels.channels.map((c) => c.mdot);
    expect(Math.abs(md.reduce((a, b) => a + b, 0) - 0.005) / 0.005).toBeLessThan(1e-12);

    // The boiling closure is NEVER reached — no two-phase code appears, walls stay < Tsat.
    const codes = out.warnings.map((w) => w.code);
    for (const c of BOILING_CODES) expect(codes).not.toContain(c);
    expect(codes).not.toContain('SP_BOILING_ONSET');
    expect(out.warnings.filter((w) => w.severity === 'critical')).toEqual([]);

    expect(out.sol.ok).toBe(true);
    expect(out.provenance.engineVersion).toBe(E7_SP_ENGINE_VERSION);
    expect(out.provenance.deterministic).toBe('byte');
  });

  it('hot block: SP_BOILING_ONSET fires and h stays honestly single-phase', { timeout: 120_000 }, () => {
    // Low fixture Tsat (305 K) so the wall crosses it while the reported h stays single-phase.
    const { input, grid, neumann } = setup(400, 0.004);
    const out = runSinglePhaseChannels({ input, grid, table: fixtureTable({ Tsat: 305 }), neumann, appliedPower: 400 });
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    const codes = out.warnings.map((w) => w.code);
    expect(codes).toContain('SP_BOILING_ONSET');
    // The low-Tsat block also drives the exit ΔT past half the (small) subcooling ⇒ SP_HIGH_EXIT_DT
    // (this is the code's emitting test — warning-code coverage completeness for β).
    expect(codes).toContain('SP_HIGH_EXIT_DT');
    // h stays single-phase: the boiling closure never ran (no two-phase codes), phase discriminant set.
    for (const c of BOILING_CODES) expect(codes).not.toContain(c);
    expect(out.channels.phase).toBe('singlePhase');
    for (const ch of out.channels.channels) expect(ch.exitQuality).toBeNull();
  });

  it('props-range clamp: SP_PROPS_RANGE (info) fires ONCE when a march lookup leaves the band (physics#1)', { timeout: 120_000 }, () => {
    // A large duty drives the bulk enthalpy past the fixture's top knot (T 290..360): the local-T
    // lookup clamps to the endpoint and sets the sticky LiquidInterp flags, so the orchestrator now
    // emits SP_PROPS_RANGE (info) — the honesty flag the sp path previously omitted entirely.
    const { input, grid, neumann } = setup(1500, 0.004); // exit ΔT ≈ 90 K ⇒ bulk exceeds the 360 K top
    const out = runSinglePhaseChannels({ input, grid, table: fixtureTable(), neumann, appliedPower: 1500 });
    expect(out.ok).toBe(true);
    if (!out.ok) return;
    const spr = out.warnings.filter((w) => w.code === 'SP_PROPS_RANGE');
    expect(spr.length).toBe(1); // deduplicated — one emission per solve
    expect(spr[0].severity).toBe('info'); // the clamp form is info, not the critical build-failure form
  });

  it('byte-identical repeat solve', { timeout: 120_000 }, () => {
    const { input, grid, neumann } = setup();
    const table = fixtureTable();
    const a = runSinglePhaseChannels({ input, grid, table, neumann, appliedPower: 200 });
    const b = runSinglePhaseChannels({ input, grid, table, neumann, appliedPower: 200 });
    expect(a.ok && b.ok).toBe(true);
    if (!a.ok || !b.ok) return;
    expect(snap(a.channels)).toEqual(snap(b.channels));
    expect(snap(a.provenance)).toEqual(snap(b.provenance));
  });

  it('falls back (ok:false) when no channel is fed', { timeout: 120_000 }, () => {
    const { input, grid, neumann } = setup();
    const bad: PlateSimInput = {
      ...input,
      channels: {
        ...(input.channels as NonNullable<PlateSimInput['channels']>),
        inlet: { shape: 'box', min: [0.02, 0.02, 0.02], max: [0.021, 0.021, 0.021] },
        outlet: { shape: 'box', min: [0.03, 0.03, 0.02], max: [0.031, 0.031, 0.021] },
      },
    };
    const out = runSinglePhaseChannels({ input: bad, grid, table: fixtureTable(), neumann, appliedPower: 200 });
    expect(out.ok).toBe(false);
    if (out.ok) return;
    expect(out.warnings.some((w) => w.severity === 'critical')).toBe(true);
  });
});

describe('runPlateSim single-phase dispatch (Rjc reference + prep-failure fallback)', () => {
  it('Rjc references inletTemperature, NOT Tcoolant (parity#2 — distinct Tcoolant)', { timeout: 120_000 }, () => {
    const { input } = setup();
    // Tcoolant deliberately ≠ inletTemperature (300) so a regression to TfluidRef=Tcoolant — e.g.
    // dropping the finalizeResult TfluidRef arg — is visible. The golden coincides Tcoolant==Tin, so
    // it cannot catch this (parity#2). runPlateSim voxelizes the mesh and drives the sp dispatch.
    const distinct: PlateSimInput = { ...input, Tcoolant: 280 };
    const result = runPlateSim(distinct, undefined, null, fixtureTable());
    expect(result.ok).toBe(true);
    expect(result.channels?.phase).toBe('singlePhase');
    // Rjc = (TbaseAvg − TfluidRef)/totalPower ⟹ TfluidRef = TbaseAvg − Rjc·totalPower (exact,
    // independent of the T field / fallback faces). It must equal the inlet T, not Tcoolant.
    const impliedTfluidRef = result.TbaseAvg - result.Rjc * result.totalPower;
    expect(impliedTfluidRef).toBeCloseTo(300, 3); // inletTemperature
    expect(Math.abs(impliedTfluidRef - 280)).toBeGreaterThan(10); // NOT Tcoolant
  });

  it('prep failure ⇒ exactly ONE SP_PROPS_RANGE + ok:true E0 fallback (dedup, contracts#1)', { timeout: 120_000 }, () => {
    const { input } = setup();
    // liquidTable=null models a table-build failure (prepareSinglePhaseRun now emits nothing). The
    // engine dispatch is the SOLE SP_PROPS_RANGE emitter, so the code appears exactly once, and the
    // solve degrades to the uniform-h (E0) path (no single-phase channels result).
    const result = runPlateSim(input, undefined, null, null);
    expect(result.ok).toBe(true);
    const spRange = result.warnings.filter((w) => w.code === 'SP_PROPS_RANGE');
    expect(spRange.length).toBe(1);
    expect(spRange[0].severity).toBe('critical');
    expect(result.channels).toBeUndefined();
  });
});
