/**
 * Test 1 — FDM core vs 1-D analytic slab.
 *
 * 40×40×5 mm solid slab (built directly, no STL), k = 390 W/(m·K), dx = 1 mm.
 * Uniform 100 W flux over the whole bottom, top face ONLY wetted with
 * h = 5000 W/m²K, Tfluid = 250 K.
 *
 * Analytic 1-D: Rjc = t/(kA) + 1/(hA), A = 1.6e-3 m²
 *   → TbaseAvg − Tfluid = 100 · (0.00801 + 0.125) K = 13.301 K (within 3%,
 *     tolerance dominated by the cell-centered discretization, not the solver).
 */
import { describe, expect, it } from 'vitest';
import { solveConduction, type NeumannSource, type RobinFace } from './fdm';

describe('solveConduction — analytic slab', () => {
  const nx = 40;
  const ny = 40;
  const nz = 5;
  const dx = 1e-3;
  const k = 390;
  const h = 5000;
  const Tf = 250;
  const Q = 100;
  const A = nx * ny * dx * dx; // 1.6e-3 m²

  function buildSlab() {
    const solid = new Uint8Array(nx * ny * nz).fill(1);
    const robin: RobinFace[] = [];
    const neumann: NeumannSource[] = [];
    const perCell = Q / (nx * ny);
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        robin.push({ cell: i + nx * j + nx * ny * (nz - 1), h, Tf }); // top faces
        neumann.push({ cell: i + nx * j, Q: perCell }); // bottom flux
      }
    }
    return { solid, robin, neumann };
  }

  it('matches the 1-D analytic resistance within 3%', () => {
    const { solid, robin, neumann } = buildSlab();
    const sol = solveConduction({ nx, ny, nz, dx, solid, k, robin, neumann, tolerance: 1e-8 });
    expect(sol.ok).toBe(true);
    expect(sol.excludedSolidCells).toBe(0);

    // area-weighted (equal areas → plain) mean over the bottom layer
    let sum = 0;
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) sum += sol.T[i + nx * j];
    }
    const TbaseAvg = sum / (nx * ny);
    const dT = TbaseAvg - Tf;
    const analytic = Q * ((nz * dx) / (k * A) + 1 / (h * A)); // 13.3013 K
    expect(analytic).toBeCloseTo(13.3013, 3);
    expect(Math.abs(dT - analytic) / analytic).toBeLessThan(0.03);
  });

  it('closes the energy balance to < 0.5%', () => {
    const { solid, robin, neumann } = buildSlab();
    const sol = solveConduction({ nx, ny, nz, dx, solid, k, robin, neumann, tolerance: 1e-8 });
    expect(sol.ok).toBe(true);
    let Qout = 0;
    for (const f of robin) Qout += f.h * dx * dx * (sol.T[f.cell] - f.Tf);
    expect(Math.abs(Q - Qout) / Q).toBeLessThan(0.005);
  });

  it('fails cleanly when no Robin face exists (singular system)', () => {
    const { solid, neumann } = buildSlab();
    const sol = solveConduction({ nx, ny, nz, dx, solid, k, robin: [], neumann });
    expect(sol.ok).toBe(false);
    expect(sol.error).toBeTruthy();
    expect(sol.excludedPower).toBeCloseTo(Q, 9);
  });

  it('excludes solid islands with no Robin coupling instead of diverging', () => {
    // Two 1×1×1 blocks: one wetted+loaded, one isolated+loaded.
    const solid = new Uint8Array([1, 0, 1]); // nx=3, ny=1, nz=1; middle void
    const sol = solveConduction({
      nx: 3,
      ny: 1,
      nz: 1,
      dx: 1e-3,
      solid,
      k: 390,
      robin: [{ cell: 0, h: 1000, Tf: 300 }],
      neumann: [
        { cell: 0, Q: 1 },
        { cell: 2, Q: 5 },
      ],
    });
    expect(sol.ok).toBe(true);
    expect(sol.excludedSolidCells).toBe(1);
    expect(sol.excludedPower).toBeCloseTo(5, 12);
    expect(Number.isNaN(sol.T[2])).toBe(true);
    expect(Number.isNaN(sol.T[1])).toBe(true); // void
    // wetted cell: T = Tf + Q/(hA) = 300 + 1/(1000·1e-6) = 1300 K
    expect(sol.T[0]).toBeCloseTo(1300, 3);
  });
});
