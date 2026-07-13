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
