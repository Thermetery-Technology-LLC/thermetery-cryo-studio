import { describe, expect, it } from 'vitest';
import {
  computePhDomain,
  domeOutlinePoints,
  domePressureFloor,
  filterDomeToFloor,
  enthalpyTicks,
  FALLBACK_DOMAIN,
  makePhScale,
  pressureTicksBar,
  sanitizePhDomain,
  svgPath,
} from './phScale';

const MARGIN = { left: 62, right: 18, top: 26, bottom: 46 };

describe('computePhDomain', () => {
  it('autoscales to cover all samples with padding', () => {
    const d = computePhDomain([100e3, 450e3], [1e5, 20e5]);
    expect(d.hMin).toBeLessThan(100e3);
    expect(d.hMax).toBeGreaterThan(450e3);
    expect(d.pMin).toBeGreaterThan(0);
    expect(d.pMin).toBeLessThan(1e5);
    expect(d.pMax).toBeGreaterThan(20e5);
  });

  it('ignores NaN, Infinity and non-positive pressures', () => {
    const d = computePhDomain(
      [NaN, 200e3, Infinity, 300e3],
      [-5, 0, NaN, 2e5, Infinity, 8e5],
    );
    expect(Number.isFinite(d.hMin)).toBe(true);
    expect(Number.isFinite(d.hMax)).toBe(true);
    expect(d.hMin).toBeLessThan(200e3);
    expect(d.hMax).toBeGreaterThan(300e3);
    expect(d.pMin).toBeGreaterThan(0);
    expect(d.pMin).toBeLessThan(2e5);
    expect(d.pMax).toBeGreaterThan(8e5);
    expect(Number.isFinite(d.pMax)).toBe(true);
  });

  it('falls back to a sane finite domain when no data exists', () => {
    const d = computePhDomain([], []);
    expect(Number.isFinite(d.hMin)).toBe(true);
    expect(d.hMax).toBeGreaterThan(d.hMin);
    expect(d.pMin).toBeGreaterThan(0);
    expect(d.pMax).toBeGreaterThan(d.pMin);
  });

  it('expands degenerate single-point domains', () => {
    const d = computePhDomain([250e3, 250e3], [4e5, 4e5]);
    expect(d.hMax).toBeGreaterThan(d.hMin);
    expect(d.pMax).toBeGreaterThan(d.pMin);
    expect(d.hMin).toBeLessThan(250e3);
    expect(d.hMax).toBeGreaterThan(250e3);
    expect(d.pMin).toBeLessThan(4e5);
    expect(d.pMax).toBeGreaterThan(4e5);
  });

  it('handles all-zero enthalpy without collapsing', () => {
    const d = computePhDomain([0, 0], [1e5]);
    expect(d.hMax).toBeGreaterThan(d.hMin);
  });
});

describe('sanitizePhDomain', () => {
  it('repairs non-finite and inverted domains to the fallback', () => {
    const d = sanitizePhDomain({ hMin: NaN, hMax: 10, pMin: -1, pMax: 0 });
    expect(d).toEqual(FALLBACK_DOMAIN);
  });

  it('keeps valid domains untouched', () => {
    const good = { hMin: 1e5, hMax: 5e5, pMin: 1e5, pMax: 30e5 };
    expect(sanitizePhDomain(good)).toEqual(good);
  });
});

describe('makePhScale', () => {
  const domain = { hMin: 100e3, hMax: 500e3, pMin: 1e5, pMax: 100e5 };
  const s = makePhScale(domain, 560, 420, MARGIN);

  it('maps domain corners to the plot rectangle', () => {
    expect(s.x(domain.hMin)).toBeCloseTo(MARGIN.left, 6);
    expect(s.x(domain.hMax)).toBeCloseTo(560 - MARGIN.right, 6);
    // higher pressure → higher on screen (smaller y)
    expect(s.y(domain.pMax)).toBeCloseTo(MARGIN.top, 6);
    expect(s.y(domain.pMin)).toBeCloseTo(420 - MARGIN.bottom, 6);
  });

  it('is logarithmic in pressure', () => {
    // 10x pressure steps are equidistant on a log axis
    const y1 = s.y(1e5);
    const y10 = s.y(10e5);
    const y100 = s.y(100e5);
    expect(y1 - y10).toBeCloseTo(y10 - y100, 6);
  });

  it('is monotonic and finite for in-range values', () => {
    expect(s.y(2e5)).toBeGreaterThan(s.y(10e5));
    expect(Number.isFinite(s.x(300e3))).toBe(true);
    expect(Number.isFinite(s.y(5e5))).toBe(true);
  });

  it('never divides by zero on a garbage domain', () => {
    const bad = makePhScale({ hMin: 5, hMax: 5, pMin: 0, pMax: 0 }, 560, 420, MARGIN);
    expect(Number.isFinite(bad.x(1e5))).toBe(true);
    expect(Number.isFinite(bad.y(1e5))).toBe(true);
  });
});

describe('pressureTicksBar', () => {
  it('produces the canonical 1-2-5 series across a typical dome range', () => {
    const ticks = pressureTicksBar(0.4e5, 60e5);
    for (const expected of [0.5, 1, 2, 5, 10, 20, 50]) {
      expect(ticks).toContain(expected);
    }
    for (const t of ticks) {
      expect(t).toBeGreaterThanOrEqual(0.4 * 0.999);
      expect(t).toBeLessThanOrEqual(60 * 1.001);
    }
    expect([...ticks].sort((a, b) => a - b)).toEqual(ticks);
  });

  it('falls back to a finer grid for narrow ranges', () => {
    // 6..9 bar contains no 1-2-5 tick
    const ticks = pressureTicksBar(6e5, 9e5);
    expect(ticks.length).toBeGreaterThanOrEqual(2);
    for (const t of ticks) {
      expect(t).toBeGreaterThanOrEqual(6 * 0.999);
      expect(t).toBeLessThanOrEqual(9 * 1.001);
    }
  });

  it('returns endpoints for ultra-narrow ranges', () => {
    const ticks = pressureTicksBar(1.02e5, 1.08e5);
    expect(ticks.length).toBeGreaterThanOrEqual(2);
    expect(ticks[0]).toBeCloseTo(1.02, 6);
    expect(ticks[ticks.length - 1]).toBeCloseTo(1.08, 6);
  });

  it('returns [] for invalid input', () => {
    expect(pressureTicksBar(NaN, 5e5)).toEqual([]);
    expect(pressureTicksBar(2e5, 1e5)).toEqual([]);
    expect(pressureTicksBar(0, 5e5)).toEqual([]);
    expect(pressureTicksBar(1e5, Infinity)).toEqual([]);
  });
});

describe('enthalpyTicks', () => {
  it('produces nice in-range ticks near the target count', () => {
    const ticks = enthalpyTicks(120e3, 480e3, 6);
    expect(ticks.length).toBeGreaterThanOrEqual(3);
    expect(ticks.length).toBeLessThanOrEqual(10);
    for (const t of ticks) {
      expect(t).toBeGreaterThanOrEqual(120e3);
      expect(t).toBeLessThanOrEqual(480e3 + 1);
    }
    // evenly spaced
    const step = ticks[1] - ticks[0];
    for (let i = 2; i < ticks.length; i++) {
      expect(ticks[i] - ticks[i - 1]).toBeCloseTo(step, 3);
    }
  });

  it('returns [] for degenerate or invalid ranges', () => {
    expect(enthalpyTicks(5, 5)).toEqual([]);
    expect(enthalpyTicks(10, 2)).toEqual([]);
    expect(enthalpyTicks(NaN, 100)).toEqual([]);
    expect(enthalpyTicks(0, Infinity)).toEqual([]);
  });
});

describe('svgPath', () => {
  it('builds an M/L path from points', () => {
    const d = svgPath([
      [0, 0],
      [10, 20],
      [30, 40],
    ]);
    expect(d).toBe('M0.00 0.00 L10.00 20.00 L30.00 40.00');
  });

  it('closes the path when asked', () => {
    const d = svgPath(
      [
        [0, 0],
        [10, 0],
        [10, 10],
      ],
      true,
    );
    expect(d.endsWith(' Z')).toBe(true);
  });

  it('drops non-finite points instead of emitting NaN', () => {
    const d = svgPath([
      [0, 0],
      [NaN, 5],
      [10, Infinity],
      [20, 20],
    ]);
    expect(d).toBe('M0.00 0.00 L20.00 20.00');
    expect(d).not.toContain('NaN');
  });

  it('returns empty string when fewer than 2 valid points remain', () => {
    expect(svgPath([])).toBe('');
    expect(svgPath([[1, 2]])).toBe('');
    expect(
      svgPath([
        [1, 2],
        [NaN, NaN],
      ]),
    ).toBe('');
  });
});

describe('domeOutlinePoints', () => {
  it('walks the bubble line up and the dew line back down, joined at the top', () => {
    const dome = {
      P: [1e5, 5e5, 10e5],
      hLiq: [100e3, 150e3, 200e3],
      hVap: [500e3, 450e3, 400e3],
    };
    const pts = domeOutlinePoints(dome);
    expect(pts).toHaveLength(6);
    expect(pts[0]).toEqual([100e3, 1e5]); // bubble start (low P)
    expect(pts[2]).toEqual([200e3, 10e5]); // bubble end (top)
    expect(pts[3]).toEqual([400e3, 10e5]); // dew top — joined at the same P
    expect(pts[5]).toEqual([500e3, 1e5]); // dew end (low P)
  });

  it('tolerates mismatched array lengths', () => {
    const pts = domeOutlinePoints({ P: [1e5, 2e5], hLiq: [1, 2, 3], hVap: [9] });
    expect(pts).toHaveLength(2); // min length 1 → 2 points
  });
});

describe('domePressureFloor / filterDomeToFloor', () => {
  const dome = {
    P: [1e-4, 10, 2000, 5e4, 1.2e5, 8e5, 30e5],
    Tbubble: [80, 100, 150, 200, 230, 280, 330],
    Tdew: [80, 100, 150, 200, 231, 281, 331],
    hLiq: [1e3, 5e3, 2e4, 8e4, 1.2e5, 2.4e5, 4e5],
    hVap: [4e5, 4.2e5, 4.5e5, 5e5, 5.2e5, 5.6e5, 5.8e5],
  };

  it('anchors the floor a factor below the lowest relevant pressure', () => {
    expect(domePressureFloor([1.2e5, 10e5])).toBeCloseTo(1.2e5 / 6, 6);
  });

  it('falls back to the absolute floor with no cycle pressures', () => {
    expect(domePressureFloor([])).toBe(2000);
    expect(domePressureFloor([NaN, -1, 0])).toBe(2000);
  });

  it('never returns below the absolute floor (nano-bar EOS tails)', () => {
    expect(domePressureFloor([3000])).toBe(2000);
  });

  it('filters all dome arrays consistently', () => {
    const f = filterDomeToFloor(dome, 1.2e5 / 6);
    expect(f.P).toEqual([5e4, 1.2e5, 8e5, 30e5]);
    expect(f.hLiq).toEqual([8e4, 1.2e5, 2.4e5, 4e5]);
    expect(f.hVap).toEqual([5e5, 5.2e5, 5.6e5, 5.8e5]);
    expect(f.Tdew).toEqual([200, 231, 281, 331]);
  });

  it('keeps ticks sane after clipping a propane-like dome', () => {
    const f = filterDomeToFloor(dome, domePressureFloor([1.4e5, 10.3e5]));
    const d = computePhDomain([...f.hLiq, ...f.hVap], [...f.P, 1.4e5, 10.3e5]);
    const ticks = pressureTicksBar(d.pMin, d.pMax);
    expect(ticks[0]).toBeGreaterThanOrEqual(0.2);
    expect(ticks.length).toBeLessThan(12);
  });
});
