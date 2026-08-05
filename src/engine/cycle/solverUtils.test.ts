import { describe, expect, it } from 'vitest';
import { solveBounded, type BoundedProblem } from './solverUtils';

describe('solveBounded — NaN residual fails closed', () => {
  // Defense-in-depth for the normInf NaN-blindness fix: a residual that is NaN
  // must NOT report convergence. Before the fix, `NaN > m` was false so normInf
  // returned 0, and `bestNorm < tol` reported a spurious converged solve.
  it('does not report convergence when the residual is NaN', () => {
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      residuals: () => [NaN],
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 5, tol: 1e-6 });

    expect(out.converged).toBe(false);
    expect(Number.isFinite(out.norm)).toBe(false);
  });

  // A finite residual is unaffected: the max |r_i| is still reported exactly.
  it('reports the max abs residual for finite inputs', () => {
    const problem: BoundedProblem = {
      n: 2,
      lower: [0, 0],
      upper: [1, 1],
      fdStep: [1e-3, 1e-3],
      residuals: () => [0.25, -0.5],
    };

    const out = solveBounded(problem, [0.5, 0.5], { maxIterations: 1, tol: 1e-6 });

    expect(out.norm).toBe(0.5);
    expect(out.converged).toBe(false);
  });
});

describe('solveBounded — residual-evaluation budget', () => {
  it('caps a finite but unsolved problem at maxEvals and keeps its best point', () => {
    let calls = 0;
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      residuals: () => {
        calls++;
        return [1];
      },
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 1, tol: 1e-6 });

    expect(out.evals).toBe(5);
    expect(calls).toBe(5);
    expect(out.x).toEqual([0.5]);
    expect(out.r).toEqual([1]);
    expect(out.converged).toBe(false);
  });

  it('caps a never-evaluable recovery scan at maxEvals', () => {
    let calls = 0;
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      residuals: () => {
        calls++;
        return null;
      },
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 1, tol: 1e-6 });

    expect(out.evals).toBe(5);
    expect(calls).toBe(5);
    expect(out.r).toEqual([]);
    expect(out.norm).toBe(Infinity);
    expect(out.converged).toBe(false);
  });

  it('keeps a valid line-search improvement that consumes the final evaluation slot', () => {
    let calls = 0;
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      residuals: (x) => {
        calls++;
        // Force the finite-difference Jacobian to use its backward probe,
        // then reject alpha = 1 while accepting alpha = 0.5.
        if (x[0] > 0.5) return null;
        if (x[0] >= 0.499) return [10 + 1000 * (x[0] - 0.5)];
        if (x[0] < 0.492) return [11];
        return [5];
      },
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 1, tol: 1e-6 });

    expect(out.evals).toBe(5);
    expect(calls).toBe(5);
    expect(out.x[0]).toBeCloseTo(0.495);
    expect(out.r).toEqual([5]);
    expect(out.norm).toBe(5);
  });

  it('evaluates a grid-aligned coordinate only once during a fallback sweep', () => {
    const visits: number[] = [];
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      residuals: (x) => {
        visits.push(x[0]);
        return [(x[0] - 0.5) ** 2 + 0.1];
      },
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 5, tol: 1e-6 });

    // Initial evaluation + one grid sample + post-sweep evaluation. The old
    // candidate list evaluated 0.5 twice inside the sweep.
    expect(visits.filter((x) => x === 0.5)).toHaveLength(3);
    expect(out.evals).toBe(25);
    expect(out.x).toEqual([0.5]);
    expect(out.norm).toBe(0.1);
  });
});

describe('solveBounded — projected Jacobian probes', () => {
  it('never evaluates residuals outside the coupled projection manifold', () => {
    const calls: number[][] = [];
    const problem: BoundedProblem = {
      n: 2,
      lower: [0, 0],
      upper: [1, 1],
      fdStep: [1e-3, 1e-3],
      project: (x) => {
        x[1] = x[0];
      },
      residuals: (x) => {
        calls.push(x.slice());
        return [x[0] - 0.6, x[1] - 0.6];
      },
    };

    const out = solveBounded(problem, [0.2, 0.2], { maxIterations: 20, tol: 1e-7 });

    expect(calls.every(([x0, x1]) => x0 === x1)).toBe(true);
    expect(out.converged).toBe(true);
    expect(out.x[0]).toBeCloseTo(0.6, 6);
    expect(out.x[1]).toBeCloseTo(0.6, 6);
  });

  it('probes the opposite direction when projection collapses the preferred direction', () => {
    const calls: number[] = [];
    const problem: BoundedProblem = {
      n: 1,
      lower: [0],
      upper: [1],
      fdStep: [1e-3],
      project: (x) => {
        x[0] = Math.min(x[0], 0.5);
      },
      residuals: (x) => {
        calls.push(x[0]);
        return [x[0] - 0.25];
      },
    };

    const out = solveBounded(problem, [0.5], { maxIterations: 1, tol: 1e-7 });

    // Initial, preferred (collapsed), opposite, then accepted alpha=1 Newton point.
    expect(calls).toEqual([0.5, 0.5, 0.499, 0.25]);
    expect(out.evals).toBe(4);
    expect(out.converged).toBe(true);
    expect(out.x[0]).toBeCloseTo(0.25, 7);
  });
});
