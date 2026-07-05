/**
 * M8.3 coupled-integration test: the real sample plate (voxelized) with a
 * synthetic constant-property SatTable — no WASM needed, every anchor
 * analytic. Deep physics invariants live in the M8.5 suite; this pins the
 * orchestration: convergence, symmetry, energy closure, determinism.
 */
import { describe, expect, it } from 'vitest';
import type { PlateSimInput, SatTable } from '../../types';
import type { NeumannSource } from '../fdm';
import { generateSamplePlate } from '../sample';
import { findLoadedCells, voxelize } from '../voxelize';
import { runCoupledChannels } from './couple';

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

/** Typed-array-safe snapshot for byte-determinism comparison. */
function snap(v: unknown): unknown {
  return JSON.parse(
    JSON.stringify(v, (_k, val) =>
      ArrayBuffer.isView(val) ? Array.from(val as unknown as ArrayLike<number>) : val,
    ),
  );
}

function setup() {
  const mesh = generateSamplePlate();
  const vox = voxelize(mesh, 0.001);
  if (!vox.ok) throw new Error('sample plate voxelization failed');
  const grid = vox.grid;
  const rect = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200 };
  const cells = findLoadedCells(grid, rect);
  const perCell = rect.power / cells.length;
  const neumann: NeumannSource[] = cells.map((cell) => ({ cell, Q: perCell }));
  const input: PlateSimInput = {
    mesh,
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 250,
    wettedMode: 'internalChannels',
    load: { sources: [rect] },
    channels: {
      refrigerant: 'TESTFLUID',
      mdotTotal: 0.005,
      inletPressure: 3e5,
      inletEnthalpy: 220_000, // x = 0.1
      inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
    },
  };
  return { input, grid, neumann };
}

describe('runCoupledChannels (sample plate, synthetic table)', () => {
  it('converges, splits symmetrically, closes the energy balance, flags nothing critical', { timeout: 120_000 }, () => {
    const { input, grid, neumann } = setup();
    const out = runCoupledChannels({ input, grid, table: syntheticTable(), neumann, appliedPower: 200 });
    expect(out.ok).toBe(true);
    if (!out.ok) return;

    expect(out.channels.channels.length).toBe(5);
    expect(out.channels.converged).toBe(true);
    expect(out.channels.outerIterations).toBeLessThanOrEqual(12);

    // The load rect (y 10–50 mm) heats the middle channels more than the
    // outer pair, so the equal-ΔP split is NOT uniform — but the problem is
    // mirror-symmetric in y: outer pair and inner pair must match, and mass
    // must be conserved exactly.
    // ṁ is the SOFT variable of an equal-ΔP split: near-flat ΔP(ṁ)
    // characteristics leave it loosely determined inside the split's 1e-3
    // ΔP-spread tolerance, so mirror pairs match only to a few percent.
    // ΔP is the controlled quantity — assert it tightly, plus exact mass.
    const md = out.channels.channels.map((c) => c.mdot);
    const dp = out.channels.channels.map((c) => c.dP);
    expect(Math.abs(md[0] - md[4]) / md[0]).toBeLessThan(0.05);
    expect(Math.abs(md[1] - md[3]) / md[1]).toBeLessThan(0.05);
    expect(Math.abs(dp[0] - dp[4]) / dp[0]).toBeLessThan(2e-3);
    expect(Math.abs(dp[1] - dp[3]) / dp[1]).toBeLessThan(2e-3);
    expect(Math.abs(md.reduce((a, b) => a + b, 0) - 0.005) / 0.005).toBeLessThan(1e-12);

    // All heat leaves through the fed channels (exterior is adiabatic):
    // converged duty must equal the applied 200 W within the gate.
    expect(Math.abs(out.channels.duty - 200) / 200).toBeLessThan(0.02);

    // Mixed exit quality rises by ΣQ/(ṁ·hfg) = 200/(0.005·2e5) = 0.2 from
    // x_in = 0.1 — a global energy anchor. Per-channel exit quality varies
    // with the uneven heating but stays two-phase, dryout-free.
    const table = syntheticTable();
    const xMix = (out.channels.mixedExitEnthalpy - 200_000) / 200_000;
    expect(xMix).toBeGreaterThan(0.29);
    expect(xMix).toBeLessThan(0.31);
    for (const ch of out.channels.channels) {
      expect(ch.exitQuality).not.toBeNull();
      expect(ch.exitQuality as number).toBeGreaterThan(0.12);
      expect(ch.exitQuality as number).toBeLessThan(0.5);
      expect(ch.dryout).toBe(false);
      expect(ch.hMean).toBeGreaterThan(0);
      expect(ch.dP).toBeGreaterThan(0);
    }
    void table;

    // Voxel overlays: exactly the channel cells are labeled (5600 at 1 mm).
    let labeled = 0;
    for (let i = 0; i < out.channels.channelId.length; i++) {
      if (out.channels.channelId[i] >= 0) {
        labeled++;
        expect(out.channels.sBin[i]).toBeGreaterThanOrEqual(0);
      }
    }
    expect(labeled).toBe(5600);

    expect(out.warnings.filter((w) => w.severity === 'critical')).toEqual([]);
    expect(out.sol.ok).toBe(true);
    expect(out.provenance.deterministic).toBe('byte');
    expect(out.provenance.audits.map((a) => a.level)).toContain('outerCHT');
  });

  it('byte-identical repeat solve', { timeout: 120_000 }, () => {
    const { input, grid, neumann } = setup();
    const table = syntheticTable();
    const a = runCoupledChannels({ input, grid, table, neumann, appliedPower: 200 });
    const b = runCoupledChannels({ input, grid, table, neumann, appliedPower: 200 });
    expect(a.ok).toBe(true);
    expect(b.ok).toBe(true);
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
        // Regions in empty space above the plate: nothing matched.
        inlet: { shape: 'box', min: [0.02, 0.02, 0.02], max: [0.021, 0.021, 0.021] },
        outlet: { shape: 'box', min: [0.03, 0.03, 0.02], max: [0.031, 0.031, 0.021] },
      },
    };
    const out = runCoupledChannels({ input: bad, grid, table: syntheticTable(), neumann, appliedPower: 200 });
    expect(out.ok).toBe(false);
    if (out.ok) return;
    expect(out.warnings.some((w) => w.severity === 'critical')).toBe(true);
  });
});
