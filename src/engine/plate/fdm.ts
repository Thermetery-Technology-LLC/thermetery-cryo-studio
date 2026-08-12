/**
 * FDM core: steady 3-D heat conduction on a uniform voxel grid.
 *
 * Discretization — 7-point finite volume, single material:
 *  - Face conductance between two adjacent solid cells: G = k·A/d = k·dx²/dx
 *    = k·dx (harmonic averaging is a no-op for uniform k, but the structure is
 *    kept so a per-cell k would slot in cleanly).
 *  - Robin (convective) face: contributes h·A to the diagonal and h·A·Tfluid
 *    to the RHS, with face area A = dx². No half-cell correction is applied
 *    (the fluid film is attached to the cell CENTER rather than the face —
 *    a ~dx/(2k)·h relative error, negligible at this fidelity for metallic
 *    plates where h·dx/(2k) ≪ 1).
 *  - Neumann load: adds the source power (W) directly to the cell's RHS.
 *
 * The resulting system is symmetric positive definite provided every solid
 * component has at least one Robin face. Solid components with NO Robin
 * coupling would make the matrix singular (pure-Neumann block), so they are
 * detected up front and EXCLUDED from the solve (their T stays NaN and any
 * Neumann power on them is reported back as `excludedPower`).
 *
 * Solver: matrix-free Jacobi-preconditioned Conjugate Gradient on Float64Array.
 * Convergence: ‖r‖₂/‖b‖₂ ≤ tolerance (default 1e-6), maxIterations default 5000.
 */

export interface RobinFace {
  /** Linear cell index (i + nx*(j + ny*k)) of the solid cell owning the face. */
  cell: number;
  /** Convection coefficient, W/(m²·K). */
  h: number;
  /** Fluid temperature, K. */
  Tf: number;
}

export interface NeumannSource {
  cell: number;
  /** Power INTO the cell, W. */
  Q: number;
}

export interface ConductionProblem {
  nx: number;
  ny: number;
  nz: number;
  /** Voxel edge length, m. */
  dx: number;
  /** 1 = solid, 0 = void; length nx·ny·nz, x-fastest. */
  solid: Uint8Array;
  /** Thermal conductivity, W/(m·K) (uniform). */
  k: number;
  /** One entry per Robin face (a cell may appear multiple times). Area = dx². */
  robin: RobinFace[];
  neumann: NeumannSource[];
  /** Relative residual target, default 1e-6. */
  tolerance?: number;
  /** Default 5000. */
  maxIterations?: number;
  /**
   * Optional warm start: full-grid temperature field (NaN entries ignored).
   * Cells without a finite entry fall back to the constant-field guess —
   * absent ⇒ behavior is byte-identical to the pre-E1 solver (E0 guarantee).
   * Used by the E1 outer loop (couple.ts), where successive conduction solves
   * differ only by relaxed Robin coefficients.
   */
  initialT?: Float64Array;
  /**
   * E9/α transient primitive (D-E9-3): volumetric heat capacity ρ·cp, J/(m³·K). The lumped-mass
   * backward-Euler term is ACTIVE iff `rhoCp > 0 && dt > 0 && prevT` is non-empty; when active,
   * assembly adds `mC = (rhoCp * dx³) / dt` to every active diagonal and `mC · prevT[idx]` to
   * the RHS. Absent (or any of the trio absent/zero/empty) ⇒ the term is SKIPPED entirely and
   * the result is byte-identical to the steady solver.
   */
  rhoCp?: number;
  /** E9/α (D-E9-3): backward-Euler step, seconds. See `rhoCp`. */
  dt?: number;
  /**
   * E9/α (D-E9-3): Tⁿ — full-grid temperature at the previous step, length nx·ny·nz, indexed
   * like `initialT`. PRECONDITION: finite on every active cell (a previous solve's `T` is —
   * NaN lives only on voids/excluded components, which are never active under unchanged
   * geometry). See `rhoCp`.
   */
  prevT?: Float64Array;
  /**
   * Called every ~50 CG iterations. `progress01` is monotone in [0,1]:
   * max(iteration fraction, log-scaled residual progress).
   */
  onProgress?: (progress01: number, iteration: number, relResidual: number) => void;
}

export interface ConductionSolution {
  /** True iff the CG converged to the requested tolerance. */
  ok: boolean;
  /** Length nx·ny·nz; NaN for void cells and for excluded solid components. */
  T: Float64Array;
  iterations: number;
  /** Final relative residual ‖r‖/‖b‖. */
  residual: number;
  /** Solid cells excluded because their component has no Robin face. */
  excludedSolidCells: number;
  /** Neumann power (W) dropped along with excluded cells. */
  excludedPower: number;
  error?: string;
}

export function solveConduction(problem: ConductionProblem): ConductionSolution {
  const { nx, ny, nz, dx, solid, k, robin, neumann } = problem;
  const tolerance = problem.tolerance ?? 1e-6;
  const maxIterations = problem.maxIterations ?? 5000;
  const total = nx * ny * nz;
  const nxny = nx * ny;
  const T = new Float64Array(total).fill(NaN);

  if (robin.length === 0) {
    return {
      ok: false,
      T,
      iterations: 0,
      residual: NaN,
      excludedSolidCells: countSolid(solid),
      excludedPower: sumPower(neumann),
      error: 'No Robin faces: the conduction system is singular (nothing carries heat away)',
    };
  }

  // --- per-cell Robin accumulation -----------------------------------------
  const area = dx * dx;
  const sumHA = new Map<number, number>(); // cell → Σ h·A
  const sumHAT = new Map<number, number>(); // cell → Σ h·A·Tf
  for (const f of robin) {
    sumHA.set(f.cell, (sumHA.get(f.cell) ?? 0) + f.h * area);
    sumHAT.set(f.cell, (sumHAT.get(f.cell) ?? 0) + f.h * area * f.Tf);
  }

  // --- connected components; keep only those with Robin coupling ------------
  // comp: -1 void/unvisited; otherwise component id.
  const comp = new Int32Array(total).fill(-1);
  const compRobin: number[] = [];
  const stack: number[] = [];
  let nComp = 0;
  for (let s = 0; s < total; s++) {
    if (solid[s] === 0 || comp[s] !== -1) continue;
    const c = nComp++;
    let rSum = 0;
    comp[s] = c;
    stack.push(s);
    while (stack.length > 0) {
      const idx = stack.pop() as number;
      rSum += sumHA.get(idx) ?? 0;
      const i = idx % nx;
      const j = ((idx - i) / nx) % ny;
      const kk = (idx - i - nx * j) / nxny;
      if (i > 0) {
        const nb = idx - 1;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
      if (i < nx - 1) {
        const nb = idx + 1;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
      if (j > 0) {
        const nb = idx - nx;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
      if (j < ny - 1) {
        const nb = idx + nx;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
      if (kk > 0) {
        const nb = idx - nxny;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
      if (kk < nz - 1) {
        const nb = idx + nxny;
        if (solid[nb] === 1 && comp[nb] === -1) {
          comp[nb] = c;
          stack.push(nb);
        }
      }
    }
    compRobin.push(rSum);
  }

  // --- active-cell numbering -------------------------------------------------
  const active = new Int32Array(total).fill(-1);
  let n = 0;
  let excludedSolidCells = 0;
  for (let idx = 0; idx < total; idx++) {
    if (solid[idx] === 0) continue;
    if (compRobin[comp[idx]] > 0) active[idx] = n++;
    else excludedSolidCells++;
  }
  let excludedPower = 0;
  if (n === 0) {
    return {
      ok: false,
      T,
      iterations: 0,
      residual: NaN,
      excludedSolidCells,
      excludedPower: sumPower(neumann),
      error: 'No solid cells are thermally coupled to a fluid (all components excluded)',
    };
  }

  // --- assemble diag, RHS, neighbor table ------------------------------------
  const G = k * dx; // k·dx²/dx
  // E9/α lumped-mass backward-Euler term (D-E9-3). ACTIVE iff rhoCp > 0 && dt > 0 && prevT
  // non-empty; the mass coefficient is computed ONCE here and the per-cell adds live behind
  // the guard below — when the trio is absent/zero/empty the term is SKIPPED entirely (never
  // "+ 0.0"), so the steady result stays byte-identical. Expression shape mirrors
  // assemble.cpp character-for-character (exact-FP-parity rule).
  const rhoCp = problem.rhoCp ?? 0;
  const dtStep = problem.dt ?? 0;
  const massPrevT =
    rhoCp > 0 && dtStep > 0 && problem.prevT !== undefined && problem.prevT.length > 0
      ? problem.prevT
      : undefined;
  const mC = massPrevT ? (rhoCp * dx * dx * dx) / dtStep : 0;
  const diag = new Float64Array(n);
  const b = new Float64Array(n);
  const nbTable = new Int32Array(n * 6).fill(-1);
  for (let idx = 0; idx < total; idx++) {
    const m = active[idx];
    if (m < 0) continue;
    const i = idx % nx;
    const j = ((idx - i) / nx) % ny;
    const kk = (idx - i - nx * j) / nxny;
    let deg = 0;
    const base = m * 6;
    if (i > 0) {
      const nb = active[idx - 1];
      if (nb >= 0) {
        nbTable[base] = nb;
        deg++;
      }
    }
    if (i < nx - 1) {
      const nb = active[idx + 1];
      if (nb >= 0) {
        nbTable[base + 1] = nb;
        deg++;
      }
    }
    if (j > 0) {
      const nb = active[idx - nx];
      if (nb >= 0) {
        nbTable[base + 2] = nb;
        deg++;
      }
    }
    if (j < ny - 1) {
      const nb = active[idx + nx];
      if (nb >= 0) {
        nbTable[base + 3] = nb;
        deg++;
      }
    }
    if (kk > 0) {
      const nb = active[idx - nxny];
      if (nb >= 0) {
        nbTable[base + 4] = nb;
        deg++;
      }
    }
    if (kk < nz - 1) {
      const nb = active[idx + nxny];
      if (nb >= 0) {
        nbTable[base + 5] = nb;
        deg++;
      }
    }
    diag[m] = G * deg + (sumHA.get(idx) ?? 0);
    b[m] = sumHAT.get(idx) ?? 0;
    if (massPrevT) {
      // E9/α (D-E9-3): diag[m] += mC; b[m] += mC·Tⁿ[idx] — SPD preserved (diag grows).
      diag[m] += mC;
      b[m] += mC * massPrevT[idx];
    }
  }
  for (const src of neumann) {
    const m = active[src.cell];
    if (m >= 0) b[m] += src.Q;
    else excludedPower += src.Q;
  }

  // --- PCG (Jacobi) -----------------------------------------------------------
  // Initial guess: conductance-weighted mean fluid temperature (constant field).
  let hAll = 0;
  let hTAll = 0;
  for (const f of robin) {
    if (active[f.cell] >= 0) {
      hAll += f.h * area;
      hTAll += f.h * area * f.Tf;
    }
  }
  const x0 = hAll > 0 ? hTAll / hAll : 0;

  const x = new Float64Array(n).fill(x0);
  if (problem.initialT) {
    const init = problem.initialT;
    for (let idx = 0; idx < total; idx++) {
      const m = active[idx];
      if (m >= 0 && Number.isFinite(init[idx])) x[m] = init[idx];
    }
  }
  const r = new Float64Array(n);
  const z = new Float64Array(n);
  const p = new Float64Array(n);
  const q = new Float64Array(n);

  const applyA = (input: Float64Array, out: Float64Array): void => {
    for (let m = 0; m < n; m++) {
      let s = diag[m] * input[m];
      const base = m * 6;
      for (let d = 0; d < 6; d++) {
        const nb = nbTable[base + d];
        if (nb >= 0) s -= G * input[nb];
      }
      out[m] = s;
    }
  };

  const bNorm = Math.sqrt(dot(b, b));
  applyA(x, q);
  for (let m = 0; m < n; m++) r[m] = b[m] - q[m];

  const finish = (ok: boolean, iterations: number, residual: number, error?: string): ConductionSolution => {
    for (let idx = 0; idx < total; idx++) {
      const m = active[idx];
      if (m >= 0) T[idx] = x[m];
    }
    return { ok, T, iterations, residual, excludedSolidCells, excludedPower, error };
  };

  if (bNorm === 0) {
    // b = 0 → x = 0 is the exact solution (only possible when all Tf = 0, no load).
    x.fill(0);
    return finish(true, 0, 0);
  }

  let relRes = Math.sqrt(dot(r, r)) / bNorm;
  const rel0 = relRes;
  if (relRes <= tolerance) return finish(true, 0, relRes);

  for (let m = 0; m < n; m++) z[m] = r[m] / diag[m];
  p.set(z);
  let rz = dot(r, z);
  let maxProgress = 0;
  const logSpan = Math.max(1e-12, Math.log10(Math.max(rel0 / tolerance, 1 + 1e-12)));

  let it = 0;
  while (it < maxIterations) {
    it++;
    applyA(p, q);
    const pq = dot(p, q);
    if (!(pq > 0)) {
      return finish(false, it, relRes, `CG breakdown at iteration ${it} (pᵀAp = ${pq})`);
    }
    const alpha = rz / pq;
    for (let m = 0; m < n; m++) {
      x[m] += alpha * p[m];
      r[m] -= alpha * q[m];
    }
    relRes = Math.sqrt(dot(r, r)) / bNorm;
    if (it % 50 === 0 && problem.onProgress) {
      const logProgress = Math.log10(Math.max(rel0 / Math.max(relRes, 1e-300), 1)) / logSpan;
      maxProgress = Math.max(maxProgress, Math.min(1, Math.max(it / maxIterations, logProgress)));
      problem.onProgress(maxProgress, it, relRes);
    }
    if (relRes <= tolerance) return finish(true, it, relRes);
    for (let m = 0; m < n; m++) z[m] = r[m] / diag[m];
    const rzNew = dot(r, z);
    const beta = rzNew / rz;
    for (let m = 0; m < n; m++) p[m] = z[m] + beta * p[m];
    rz = rzNew;
  }
  return finish(
    false,
    it,
    relRes,
    `CG did not converge in ${maxIterations} iterations (relative residual ${relRes.toExponential(2)}, target ${tolerance.toExponential(0)})`,
  );
}

function dot(a: Float64Array, bb: Float64Array): number {
  let s = 0;
  for (let i = 0; i < a.length; i++) s += a[i] * bb[i];
  return s;
}

function countSolid(solid: Uint8Array): number {
  let c = 0;
  for (let i = 0; i < solid.length; i++) c += solid[i];
  return c;
}

function sumPower(neumann: NeumannSource[]): number {
  let s = 0;
  for (const src of neumann) s += src.Q;
  return s;
}
