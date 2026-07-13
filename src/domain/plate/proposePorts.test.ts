import { describe, expect, it } from 'vitest';
import { proposePorts } from './proposePorts';

describe('proposePorts', () => {
  it('bands the longest horizontal axis (x) and writes plate-local box coords', () => {
    // bbox min offset from origin; extent 100 mm (x) × 40 mm (y) × 10 mm (z)
    const min: [number, number, number] = [0.01, 0.02, 0.03];
    const max: [number, number, number] = [0.11, 0.06, 0.04];
    const p = proposePorts(min, max);
    expect(p).not.toBeNull();
    const { inlet, outlet } = p!;
    // x is the longest axis: band = 6% of 0.1 = 0.006 m; local coords 0..extent
    expect(inlet.shape).toBe('box');
    if (inlet.shape !== 'box' || outlet.shape !== 'box') throw new Error('expected boxes');
    expect(inlet.min).toEqual([0, 0, 0]);
    expect(inlet.max[0]).toBeCloseTo(0.006, 9);
    expect(inlet.max[1]).toBeCloseTo(0.04, 9); // full y cross-section
    expect(inlet.max[2]).toBeCloseTo(0.01, 9); // full z cross-section
    // outlet at the high end of x
    expect(outlet.min[0]).toBeCloseTo(0.1 - 0.006, 9);
    expect(outlet.min[1]).toBeCloseTo(0, 9);
    expect(outlet.max[0]).toBeCloseTo(0.1, 9);
    expect(outlet.max[1]).toBeCloseTo(0.04, 9);
    expect(outlet.max[2]).toBeCloseTo(0.01, 9);
  });

  it('chooses y when it is the longer horizontal axis and ignores z thickness', () => {
    // y extent 200 mm dwarfs x 30 mm; z 50 mm must never be chosen
    const p = proposePorts([0, 0, 0], [0.03, 0.2, 0.05]);
    expect(p).not.toBeNull();
    const { inlet, outlet } = p!;
    if (inlet.shape !== 'box' || outlet.shape !== 'box') throw new Error('expected boxes');
    const band = 0.2 * 0.06;
    expect(inlet.max[1]).toBeCloseTo(band, 9); // banded on y
    expect(inlet.max[0]).toBeCloseTo(0.03, 9); // full x
    expect(outlet.min[1]).toBeCloseTo(0.2 - band, 9);
  });

  it('returns null for degenerate horizontal extent', () => {
    expect(proposePorts([0, 0, 0], [0, 0, 0.01])).toBeNull();
  });
});
