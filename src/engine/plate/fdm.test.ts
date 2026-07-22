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
import { solveConduction, type ConductionProblem, type NeumannSource, type RobinFace } from './fdm';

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

// ---------------------------------------------------------------------------------------------
// E9/α — lumped-mass backward-Euler term (D-E9-3)
// ---------------------------------------------------------------------------------------------

describe('solveConduction — E9/α lumped-mass backward-Euler term (D-E9-3)', () => {
  /** Bit-level equality of two Float64Arrays (NaN bit patterns included). */
  function bytesEqual(a: Float64Array, b: Float64Array): boolean {
    if (a.byteLength !== b.byteLength) return false;
    const ua = new Uint8Array(a.buffer, a.byteOffset, a.byteLength);
    const ub = new Uint8Array(b.buffer, b.byteOffset, b.byteLength);
    for (let i = 0; i < ua.length; i++) {
      if (ua[i] !== ub[i]) return false;
    }
    return true;
  }

  it('single-cell BE step matches the closed-form update T¹ = (ΣhA·Tf + Q + mC·T⁰)/(ΣhA + mC)', () => {
    // One cell ⇒ deg = 0, so the assembled system is (hA + mC)·T¹ = hA·Tf + Q + mC·T⁰ —
    // exactly the backward-Euler update of the lumped capacitance ODE
    // ρcp·V·dT/dt = Q + hA·(Tf − T) with mC = ρcp·dx³/dt. Derived from the assembly, not
    // hand-waved: diag[m] = G·deg + ΣhA + mC and b[m] = ΣhA·Tf + Q + mC·T⁰.
    const dx = 1e-3;
    const h = 1000;
    const Tf = 300;
    const Q = 2;
    const rhoCp = 3449600; // 8960 kg/m³ · 385 J/(kg·K) — the copper preset product
    const dt = 0.01;
    const T0 = 350;
    const sol = solveConduction({
      nx: 1,
      ny: 1,
      nz: 1,
      dx,
      solid: new Uint8Array([1]),
      k: 390,
      robin: [{ cell: 0, h, Tf }],
      neumann: [{ cell: 0, Q }],
      tolerance: 1e-12,
      rhoCp,
      dt,
      prevT: Float64Array.of(T0),
    });
    expect(sol.ok).toBe(true);
    const hA = h * dx * dx;
    const mC = (rhoCp * dx * dx * dx) / dt;
    const closedForm = (hA * Tf + Q + mC * T0) / (hA + mC);
    expect(Math.abs(sol.T[0] - closedForm) / closedForm).toBeLessThan(1e-12);
    // Physics sanity: one BE step from 350 K toward the (Q-shifted) steady point moves the
    // right way and cannot overshoot it (L-stability of BE on this scalar ODE).
    const steady = Tf + Q / hA;
    expect(sol.T[0]).toBeGreaterThan(Math.min(T0, steady) - 1e-9);
    expect(sol.T[0]).toBeLessThan(Math.max(T0, steady) + 1e-9);
  });

  function steadySlabProblem(): ConductionProblem {
    const nx = 8;
    const ny = 6;
    const nz = 4;
    const dx = 1e-3;
    const solid = new Uint8Array(nx * ny * nz).fill(1);
    const robin: RobinFace[] = [];
    const neumann: NeumannSource[] = [];
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        robin.push({ cell: i + nx * j + nx * ny * (nz - 1), h: 3000, Tf: 250 });
        neumann.push({ cell: i + nx * j, Q: 40 / (nx * ny) });
      }
    }
    return { nx, ny, nz, dx, solid, k: 390, robin, neumann, tolerance: 1e-8 };
  }

  it('absent fields ⇒ BIT-identical steady result (the guard skips the term, never adds 0.0)', () => {
    const bare = solveConduction(steadySlabProblem());
    // Fields present but at their absent-equivalents (0 / 0 / undefined).
    const zeroed = solveConduction({ ...steadySlabProblem(), rhoCp: 0, dt: 0, prevT: undefined });
    expect(bare.ok).toBe(true);
    expect(zeroed.ok).toBe(true);
    expect(bytesEqual(bare.T, zeroed.T)).toBe(true);
    expect(zeroed.iterations).toBe(bare.iterations);
    expect(Object.is(zeroed.residual, bare.residual)).toBe(true);

    // Partial opt-in does NOT activate the term: rhoCp+dt without prevT, prevT without dt.
    const noPrevT = solveConduction({ ...steadySlabProblem(), rhoCp: 3449600, dt: 0.05 });
    expect(bytesEqual(bare.T, noPrevT.T)).toBe(true);
    const total = 8 * 6 * 4;
    const noDt = solveConduction({
      ...steadySlabProblem(),
      rhoCp: 3449600,
      prevT: new Float64Array(total).fill(300),
    });
    expect(bytesEqual(bare.T, noDt.T)).toBe(true);
  });

  it('the full trio DOES change the result (the guard actually fires)', () => {
    const bare = solveConduction(steadySlabProblem());
    const total = 8 * 6 * 4;
    const transient = solveConduction({
      ...steadySlabProblem(),
      rhoCp: 3449600,
      dt: 0.05,
      prevT: new Float64Array(total).fill(300),
    });
    expect(transient.ok).toBe(true);
    expect(bytesEqual(bare.T, transient.T)).toBe(false);
  });
});
