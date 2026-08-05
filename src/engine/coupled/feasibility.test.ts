import { describe, expect, it } from 'vitest';
import { loopCapacity, turndownFloorOf } from './feasibility';

describe('coupled stage-one bracketing', () => {
  it('starts the capacity search above its feasible seed and returns the feasible side', () => {
    const calls: number[] = [];
    const result = loopCapacity((Q) => {
      calls.push(Q);
      return Q <= 100;
    }, 100);

    expect(result).toEqual({ x: 100, bounded: true });
    expect(calls[0]).toBe(200);
    expect(calls).not.toContain(0);
  });

  it('keeps capacity absent beyond the fixed search cap', () => {
    const result = loopCapacity(() => true, 750_000);

    expect(result).toEqual({ x: 1_000_000, bounded: false });
  });

  it('starts the turndown search below its feasible seed and returns the feasible side', () => {
    const calls: number[] = [];
    const floor = turndownFloorOf((Q) => {
      calls.push(Q);
      return Q >= 100;
    }, 100);

    expect(floor).toBe(100);
    expect(calls[0]).toBe(50);
    expect(calls).not.toContain(0);
  });
});
