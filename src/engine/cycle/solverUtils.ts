/**
 * Generic bounded root-finder used by the cycle solver: damped Newton with a
 * finite-difference Jacobian, plus a coordinate-bisection fallback for when
 * Newton stalls or the Jacobian is not evaluable/singular.
 *
 * The residual function may return null for points where the thermodynamic
 * state is not evaluable (property call out of EOS range); the solver treats
 * those points as "worse than anything evaluable".
 */

export function clamp(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

export interface BoundedProblem {
  /** Number of unknowns (= number of residuals). */
  n: number;
  lower: number[];
  upper: number[];
  /** Absolute finite-difference step per unknown. */
  fdStep: number[];
  /** Residual vector at x, or null when the point is not evaluable. */
  residuals(x: number[]): number[] | null;
  /**
   * Optional in-place projection enforcing coupled constraints
   * (e.g. ln Pc >= ln Pe + ln 1.02). Applied before every residual evaluation,
   * including finite-difference probes; must keep x inside [lower, upper].
   */
  project?(x: number[]): void;
}

export interface SolveOptions {
  /** Outer iteration cap (Newton iterations + bisection sweeps). */
  maxIterations: number;
  /** Converged when max |r_i| < tol. */
  tol: number;
  /** Coordinate-bisection sweeps run up-front to shape the initial guess. */
  presweeps?: number;
}

export interface SolveOutcome {
  x: number[];
  /** Residual vector at x; empty when no point was ever evaluable. */
  r: number[];
  /** max |r_i| at x (Infinity when never evaluated). */
  norm: number;
  iterations: number;
  /**
   * `norm < tol` at the returned point. NOT the authoritative convergence gate:
   * the reported result is decided downstream in `report.ts` from `norm` alone
   * (NO_CONVERGENCE at `norm >= OK_RESIDUAL`, LOOSE_CONVERGENCE at
   * `norm >= SOLVE_TOL`), so this flag is stricter than the shipped acceptance
   * band. Kept as a defensive convenience signal (used by solverUtils tests).
   */
  converged: boolean;
  /** Residual-vector evaluations actually made; never exceeds maxIterations * (n + 4). */
  evals: number;
}

function normInf(r: number[]): number {
  let m = 0;
  for (const v of r) {
    const a = Math.abs(v);
    // A NaN residual must fail closed (like norm2, whose NaN propagates through
    // the sqrt): `NaN > m` is false, so without this a NaN would leave m at 0
    // and masquerade as converged. Return Infinity so `norm < tol` is false.
    if (Number.isNaN(a)) return Infinity;
    if (a > m) m = a;
  }
  return m;
}

function norm2(r: number[]): number {
  let s = 0;
  for (const v of r) s += v * v;
  return Math.sqrt(s);
}

/** Gaussian elimination with partial pivoting. Returns null when singular. */
export function solveLinear(A: number[][], b: number[], n: number): number[] | null {
  const M = A.map((row, i) => [...row, b[i]]);
  for (let col = 0; col < n; col++) {
    let piv = col;
    for (let row = col + 1; row < n; row++) {
      if (Math.abs(M[row][col]) > Math.abs(M[piv][col])) piv = row;
    }
    if (!Number.isFinite(M[piv][col]) || Math.abs(M[piv][col]) < 1e-14) return null;
    if (piv !== col) {
      const t = M[piv];
      M[piv] = M[col];
      M[col] = t;
    }
    for (let row = col + 1; row < n; row++) {
      const f = M[row][col] / M[col][col];
      for (let c = col; c <= n; c++) M[row][c] -= f * M[col][c];
    }
  }
  const sol = new Array<number>(n).fill(0);
  for (let i = n - 1; i >= 0; i--) {
    let acc = M[i][n];
    for (let c = i + 1; c < n; c++) acc -= M[i][c] * sol[c];
    sol[i] = acc / M[i][i];
  }
  return sol.every(Number.isFinite) ? sol : null;
}

/** Deterministic quasi-random fractions for initial-point recovery. */
const IRRATIONALS = [
  0.6180339887498949, 0.4142135623730951, 0.7320508075688772, 0.3162277660168379,
  0.5477225575051661, 0.2645751311064591,
];

/**
 * Bring `x` in-place into the problem's feasible box: clamp to [lower, upper], apply the coupled
 * projection, clamp again (the projection may push a coordinate back out). Exported (v0.7) so a
 * caller can land a WARM-START point on exactly the same box the solver would, and then test that
 * point for evaluability before spending a solve on it — solveBounded uses this very function on its
 * own initial point, so there is no second copy to drift.
 */
export function clampProjectPoint(p: BoundedProblem, x: number[]): void {
  for (let i = 0; i < p.n; i++) x[i] = clamp(x[i], p.lower[i], p.upper[i]);
  p.project?.(x);
  for (let i = 0; i < p.n; i++) x[i] = clamp(x[i], p.lower[i], p.upper[i]);
}

export function solveBounded(p: BoundedProblem, x0: number[], opts: SolveOptions): SolveOutcome {
  const maxEvals = opts.maxIterations * (p.n + 4);
  let evals = 0;

  const clampProject = (x: number[]): void => clampProjectPoint(p, x);

  const evalR = (x: number[]): number[] | null => {
    // This guard belongs at the call boundary rather than only at the outer
    // iteration loops: recovery, finite-difference probes, line search, and
    // coordinate bisection all evaluate residuals too.
    if (evals >= maxEvals) return null;
    evals++;
    return p.residuals(x);
  };

  const x = x0.slice();
  clampProject(x);
  let r = evalR(x);

  // Initial point not evaluable: deterministic quasi-random recovery scan.
  if (!r) {
    for (let k = 1; k <= 24 && !r && evals < maxEvals; k++) {
      const xc = new Array<number>(p.n);
      for (let i = 0; i < p.n; i++) {
        const f = (0.5 + k * IRRATIONALS[i % IRRATIONALS.length]) % 1;
        xc[i] = p.lower[i] + f * (p.upper[i] - p.lower[i]);
      }
      clampProject(xc);
      const rc = evalR(xc);
      if (rc) {
        for (let i = 0; i < p.n; i++) x[i] = xc[i];
        r = rc;
      }
    }
    if (!r) return { x, r: [], norm: Infinity, iterations: 0, converged: false, evals };
  }

  let best = { x: x.slice(), r: r.slice() };
  let bestNorm = normInf(r);
  const updateBest = (xx: number[], rr: number[]): void => {
    const nn = normInf(rr);
    if (nn < bestNorm) {
      bestNorm = nn;
      best = { x: xx.slice(), r: rr.slice() };
    }
  };

  let iterations = 0;

  const runSweep = (): void => {
    coordinateSweep(p, x, evalR, clampProject);
    if (evals >= maxEvals) {
      // A partially sampled sweep cannot establish a new best point. Keep the
      // best fully evaluated point rather than exposing its tentative x.
      for (let i = 0; i < p.n; i++) x[i] = best.x[i];
      r = best.r.slice();
      return;
    }
    const rs = evalR(x);
    if (rs) {
      r = rs;
      updateBest(x, r);
    } else {
      // Sweep left x at a non-evaluable point (should not happen) — revert to best.
      for (let i = 0; i < p.n; i++) x[i] = best.x[i];
      r = best.r.slice();
    }
  };

  // Pre-sweeps: robust coordinate-wise shaping of the initial guess.
  for (let s = 0; s < (opts.presweeps ?? 0) && evals < maxEvals; s++) {
    if (normInf(r) < opts.tol) break;
    iterations++;
    runSweep();
  }

  let sweepFails = 0;
  while (iterations < opts.maxIterations && evals < maxEvals) {
    if (normInf(r) < opts.tol) break;
    iterations++;

    // --- Newton step with finite-difference Jacobian ---
    const J = jacobian(p, x, r, evalR, clampProject);
    let step: number[] | null = null;
    if (J) step = solveLinear(J, r.map((v) => -v), p.n);

    let accepted = false;
    if (step) {
      const base2 = norm2(r);
      let alpha = 1;
      for (let ls = 0; ls < 8 && evals < maxEvals; ls++, alpha *= 0.5) {
        const xn = x.map((v, i) => v + alpha * step![i]);
        clampProject(xn);
        const rn = evalR(xn);
        if (rn && norm2(rn) < base2 * (1 - 1e-4 * alpha)) {
          for (let i = 0; i < p.n; i++) x[i] = xn[i];
          r = rn;
          accepted = true;
          updateBest(x, r);
          break;
        }
      }
    }

    if (accepted) {
      sweepFails = 0;
      continue;
    }

    // --- Newton stalled (or J unusable): coordinate-bisection fallback ---
    const before = normInf(r);
    runSweep();
    const after = normInf(r);
    if (after < before * 0.99) {
      sweepFails = 0;
    } else {
      sweepFails++;
      if (sweepFails >= 2) break; // no further progress possible
    }
  }

  return {
    x: best.x.slice(),
    r: best.r.slice(),
    norm: bestNorm,
    iterations,
    converged: bestNorm < opts.tol,
    evals,
  };
}

function jacobian(
  p: BoundedProblem,
  x: number[],
  r: number[],
  evalR: (x: number[]) => number[] | null,
  clampProject: (x: number[]) => void,
): number[][] | null {
  const J: number[][] = Array.from({ length: p.n }, () => new Array<number>(p.n).fill(0));
  for (let j = 0; j < p.n; j++) {
    let h = p.fdStep[j];
    if (x[j] + h > p.upper[j]) h = -h;
    const probe = (step: number): { xp: number[]; rp: number[] | null } => {
      const xp = x.slice();
      xp[j] = clamp(x[j] + step, p.lower[j], p.upper[j]);
      clampProject(xp);
      return { xp, rp: evalR(xp) };
    };

    let { xp, rp } = probe(h);
    let dh = xp[j] - x[j];
    // A coupled projection can collapse the preferred finite-difference direction. As with an
    // unevaluable preferred point, probe the opposite direction before abandoning this column.
    // The preferred-then-opposite order remains fixed for deterministic residual sequencing.
    if (!rp || dh === 0) {
      ({ xp, rp } = probe(-h));
      if (!rp) return null;
      dh = xp[j] - x[j];
    }
    if (dh === 0) return null;
    for (let i = 0; i < p.n; i++) J[i][j] = (rp[i] - r[i]) / dh;
  }
  return J;
}

/**
 * One Gauss–Seidel sweep: for each unknown i, 1-D solve residual component i
 * (unknowns and residuals are paired index-wise by problem construction:
 * ln Pe ↔ evaporator balance, ln Pc ↔ condenser balance, superheat ↔ cap-tube
 * mass-flow balance, ...). Mutates x in place.
 */
function coordinateSweep(
  p: BoundedProblem,
  x: number[],
  evalR: (x: number[]) => number[] | null,
  clampProject: (x: number[]) => void,
): void {
  for (let i = 0; i < p.n; i++) {
    solve1D(p, x, i, evalR, clampProject);
  }
}

function solve1D(
  p: BoundedProblem,
  x: number[],
  i: number,
  evalR: (x: number[]) => number[] | null,
  clampProject: (x: number[]) => void,
): void {
  const lo = p.lower[i];
  const hi = p.upper[i];

  const evalAt = (t: number): number | null => {
    const xt = x.slice();
    xt[i] = t;
    clampProject(xt);
    const rt = evalR(xt);
    return rt && Number.isFinite(rt[i]) ? rt[i] : null;
  };

  // Coarse grid across the full range, plus the current position.
  const GRID = 9;
  const ts: number[] = [clamp(x[i], lo, hi)];
  for (let k = 0; k < GRID; k++) ts.push(lo + ((hi - lo) * k) / (GRID - 1));
  ts.sort((a, b) => a - b);
  const uniqueTs: number[] = [];
  for (const t of ts) {
    if (uniqueTs.length === 0 || t !== uniqueTs[uniqueTs.length - 1]) uniqueTs.push(t);
  }

  interface Sample {
    t: number;
    f: number;
  }
  const samples: Sample[] = [];
  for (const t of uniqueTs) {
    const f = evalAt(t);
    if (f !== null) samples.push({ t, f });
  }
  if (samples.length === 0) return;

  // Prefer the sign-change bracket nearest the current position.
  let a: Sample | null = null;
  let b: Sample | null = null;
  let bestDist = Infinity;
  for (let k = 0; k + 1 < samples.length; k++) {
    const s0 = samples[k];
    const s1 = samples[k + 1];
    if ((s0.f < 0 && s1.f > 0) || (s0.f > 0 && s1.f < 0)) {
      const d = Math.abs(0.5 * (s0.t + s1.t) - x[i]);
      if (d < bestDist) {
        bestDist = d;
        a = s0;
        b = s1;
      }
    }
  }

  if (a && b) {
    let sa: Sample = a;
    let sb: Sample = b;
    for (let k = 0; k < 20; k++) {
      const tm = 0.5 * (sa.t + sb.t);
      const fm = evalAt(tm);
      if (fm === null) break;
      if (Math.abs(fm) < 1e-13) {
        sa = { t: tm, f: fm };
        break;
      }
      if (fm < 0 === sa.f < 0) sa = { t: tm, f: fm };
      else sb = { t: tm, f: fm };
    }
    x[i] = Math.abs(sa.f) <= Math.abs(sb.f) ? sa.t : sb.t;
  } else {
    let bestS = samples[0];
    for (const s of samples) if (Math.abs(s.f) < Math.abs(bestS.f)) bestS = s;
    x[i] = bestS.t;
  }
  clampProject(x);
}
