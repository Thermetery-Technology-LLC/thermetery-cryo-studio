import { describe, expect, it } from 'vitest';
import type { ChannelResult, HeatSourceRect, VoxelGridInfo } from '../../engine/types';
import {
  centerPresetSources,
  channelColor,
  channelProfileValue,
  clamp,
  extractSurfaceVoxels,
  finiteTempRange,
  fluxWcm2,
  groupMoveDelta,
  marqueeHits,
  junctionEstimates,
  proposePorts,
  qualityColor,
  rectsIntersect,
  snapM,
  tempColor,
  totalPower,
} from './geometry';

describe('snapM', () => {
  it('snaps to 0.5 mm grid', () => {
    expect(snapM(0.01234)).toBeCloseTo(0.0125, 9);
    expect(snapM(0.01224)).toBeCloseTo(0.012, 9);
    expect(snapM(0)).toBe(0);
    expect(snapM(-0.00026)).toBeCloseTo(-0.0005, 9);
  });
  it('supports custom step', () => {
    expect(snapM(0.0107, 0.001)).toBeCloseTo(0.011, 9);
  });
});

describe('clamp', () => {
  it('clamps to range', () => {
    expect(clamp(5, 0, 3)).toBe(3);
    expect(clamp(-1, 0, 3)).toBe(0);
    expect(clamp(2, 0, 3)).toBe(2);
  });
});

describe('fluxWcm2 / totalPower', () => {
  it('computes W/cm² from SI rect', () => {
    // 400 W over 30×30 mm = 9 cm² → 44.44 W/cm²
    const s: HeatSourceRect = { x: 0, y: 0, w: 0.03, d: 0.03, power: 400 };
    expect(fluxWcm2(s)).toBeCloseTo(400 / 9, 6);
  });
  it('returns NaN for degenerate rects', () => {
    expect(fluxWcm2({ x: 0, y: 0, w: 0, d: 0.01, power: 10 })).toBeNaN();
  });
  it('sums power', () => {
    expect(
      totalPower([
        { x: 0, y: 0, w: 0.01, d: 0.01, power: 150 },
        { x: 0, y: 0, w: 0.01, d: 0.01, power: 250 },
      ]),
    ).toBe(400);
  });
});

describe('rectsIntersect', () => {
  const a = { x: 0, y: 0, w: 10, d: 10 };

  it('detects overlap and nesting', () => {
    expect(rectsIntersect(a, { x: 5, y: 5, w: 10, d: 10 })).toBe(true); // partial overlap
    expect(rectsIntersect(a, { x: 2, y: 2, w: 3, d: 3 })).toBe(true); // b inside a
    expect(rectsIntersect({ x: 2, y: 2, w: 3, d: 3 }, a)).toBe(true); // a contains b (order-free)
  });

  it('returns false when separated on either axis', () => {
    expect(rectsIntersect(a, { x: 11, y: 0, w: 5, d: 5 })).toBe(false); // gap in x
    expect(rectsIntersect(a, { x: 0, y: 11, w: 5, d: 5 })).toBe(false); // gap in y
  });

  it('counts edge and corner touching as intersecting (inclusive rule)', () => {
    expect(rectsIntersect(a, { x: 10, y: 0, w: 5, d: 5 })).toBe(true); // right edge touches
    expect(rectsIntersect(a, { x: 10, y: 10, w: 5, d: 5 })).toBe(true); // corner touches
    expect(rectsIntersect(a, { x: -5, y: 0, w: 5, d: 5 })).toBe(true); // left edge touches
  });
});

describe('groupMoveDelta', () => {
  it('returns the anchor-snapped delta unclamped for an empty selection', () => {
    const anchor: HeatSourceRect = { x: 0.01, y: 0.02, w: 0.01, d: 0.01, power: 100 };
    // on-grid anchor + grid-multiple deltas ⇒ snap is a value-preserving round trip
    // (snapM(a + d) − a re-derives the delta, so compare with FP tolerance)
    const r = groupMoveDelta(anchor, [], 0.003, -0.002, 0.06, 0.06);
    expect(r.dx).toBeCloseTo(0.003, 12);
    expect(r.dy).toBeCloseTo(-0.002, 12);
  });

  it('single member reproduces the plain single-rect move clamp', () => {
    const m: HeatSourceRect = { x: 0.01, y: 0.02, w: 0.01, d: 0.01, power: 100 };
    // in-range delta passes through (snap round-trip ⇒ FP tolerance)
    const thru = groupMoveDelta(m, [m], 0.005, -0.005, 0.06, 0.06);
    expect(thru.dx).toBeCloseTo(0.005, 12);
    expect(thru.dy).toBeCloseTo(-0.005, 12);
    // clamp at the far edge: x can grow to plateW - w - x = 0.04; y to -0.02 (down to 0)
    const far = groupMoveDelta(m, [m], 0.1, -0.1, 0.06, 0.06);
    expect(far.dx).toBeCloseTo(0.04, 9);
    expect(far.dy).toBeCloseTo(-0.02, 9);
    // clamp at the near edge (x down to 0 ⇒ dx = -0.01)
    const near = groupMoveDelta(m, [m], -0.1, 0.1, 0.06, 0.06);
    expect(near.dx).toBeCloseTo(-0.01, 9);
    expect(near.dy).toBeCloseTo(0.03, 9); // y up to plateD - d - y = 0.03
  });

  it('an OFF-GRID anchor lands on the 0.5 mm grid, matching clamp(snapM(o.x + dxM), …)', () => {
    // Preset-centered sources are generically off-grid (centerPresetSources offsets by
    // (plateW − presetW)/2). The single-rect path lands them back on the grid on the next
    // drag; the group path must reproduce that exactly. x = 7.3 mm, drag +1.1 mm:
    // old single-rect result = snapM(8.4 mm) = 8.5 mm (ON grid) — NOT 7.3 + snapM(1.1) = 8.3.
    const m: HeatSourceRect = { x: 0.0073, y: 0.0041, w: 0.01, d: 0.01, power: 100 };
    const r = groupMoveDelta(m, [m], 0.0011, 0.0011, 0.06, 0.06);
    expect(m.x + r.dx).toBeCloseTo(0.0085, 12); // snapM(0.0084) = 0.0085 (16.8 → 17)
    expect(m.y + r.dy).toBeCloseTo(0.005, 12); // snapM(0.0052) = 0.0050 (10.4 → 10)
    // and the landing positions are exact grid multiples
    expect((m.x + r.dx) / 0.0005).toBeCloseTo(Math.round((m.x + r.dx) / 0.0005), 9);
    expect((m.y + r.dy) / 0.0005).toBeCloseTo(Math.round((m.y + r.dy) / 0.0005), 9);
  });

  it('clamps to the tightest member on each axis without deforming', () => {
    // A pinned at the left/top, B further right/down — the group can move right/down
    // only until B hits the edge, and left/up only until A hits 0.
    const A: HeatSourceRect = { x: 0, y: 0, w: 0.01, d: 0.01, power: 1 };
    const B: HeatSourceRect = { x: 0.02, y: 0.03, w: 0.01, d: 0.01, power: 1 };
    // rightward: B allows +(0.06-0.01-0.02)=0.03; A allows +0.05 → min 0.03
    expect(groupMoveDelta(A, [A, B], 0.1, 0, 0.06, 0.06).dx).toBeCloseTo(0.03, 9);
    // downward (y): B allows +(0.06-0.01-0.03)=0.02; A allows +0.05 → min 0.02
    expect(groupMoveDelta(A, [A, B], 0, 0.1, 0.06, 0.06).dy).toBeCloseTo(0.02, 9);
    // leftward/up: A at 0 blocks any negative move → clamp to 0
    const blocked = groupMoveDelta(A, [A, B], -0.1, -0.1, 0.06, 0.06);
    expect(blocked.dx).toBeCloseTo(0, 9);
    expect(blocked.dy).toBeCloseTo(0, 9);
  });

  it('clamps both axes simultaneously for a partial-range delta', () => {
    const A: HeatSourceRect = { x: 0.005, y: 0.005, w: 0.01, d: 0.01, power: 1 };
    const B: HeatSourceRect = { x: 0.04, y: 0.045, w: 0.01, d: 0.01, power: 1 };
    // x: B allows +(0.06-0.01-0.04)=0.01 → dx clamped from 0.02 to 0.01
    // y: B allows +(0.06-0.01-0.045)=0.005 → dy clamped from 0.02 to 0.005
    const r = groupMoveDelta(A, [A, B], 0.02, 0.02, 0.06, 0.06);
    expect(r.dx).toBeCloseTo(0.01, 9);
    expect(r.dy).toBeCloseTo(0.005, 9);
  });
});

describe('marqueeHits', () => {
  // 60×60 mm plate (Dmm = 60). Source at plate-local (x=10mm, y=10mm, 10×10mm):
  // svg AABB = { x: 10, y: 60 − 20 = 40, w: 10, d: 10 }.
  const src: HeatSourceRect[] = [
    { x: 0.01, y: 0.01, w: 0.01, d: 0.01, power: 100 },
    { x: 0.04, y: 0.045, w: 0.01, d: 0.01, power: 50 },
  ];

  it('selects via the y-FLIPPED svg AABB (a band at raw plate-y misses)', () => {
    // Band over svg-y [38, 52] × svg-x [8, 22] intersects source 0's flipped AABB…
    expect([...marqueeHits({ x: 8, y: 38, w: 14, d: 14 }, src, 60)]).toEqual([0]);
    // …while a band drawn at the UNflipped y (plate-y 10 ⇒ svg 8-22) hits nothing there.
    expect(marqueeHits({ x: 8, y: 8, w: 6, d: 6 }, src, 60).size).toBe(0);
  });

  it('edge contact counts (inclusive rule) and multi-hit bands select every member', () => {
    // Band's right edge exactly touches source 0's left edge (x: 10).
    expect([...marqueeHits({ x: 0, y: 40, w: 10, d: 5 }, src, 60)]).toEqual([0]);
    // A full-plate band selects both.
    expect([...marqueeHits({ x: 0, y: 0, w: 60, d: 60 }, src, 60)].sort()).toEqual([0, 1]);
  });

  it('a hairline source is still selectable through its 0.1 mm minimum visual extent', () => {
    const hair: HeatSourceRect[] = [{ x: 0.01, y: 0.01, w: 0, d: 0, power: 10 }];
    // Rendered AABB = { x: 10, y: 60 − 10 = 50, w: 0.1, d: 0.1 }; a band grazing
    // x ∈ [10.05, 12] overlaps only because of the min visual extent.
    expect(marqueeHits({ x: 10.05, y: 49, w: 2, d: 2 }, hair, 60).size).toBe(1);
  });
});

describe('centerPresetSources', () => {
  const src: HeatSourceRect[] = [{ x: 0.005, y: 0.01, w: 0.01, d: 0.01, power: 100 }];

  it('centers a smaller preset on a larger plate', () => {
    // preset 40×40 mm on plate 60×60 mm → offset +10 mm each axis
    const { sources, fits } = centerPresetSources(src, 0.04, 0.04, 0.06, 0.06);
    expect(fits).toBe(true);
    expect(sources[0].x).toBeCloseTo(0.015, 9);
    expect(sources[0].y).toBeCloseTo(0.02, 9);
    // untouched fields
    expect(sources[0].w).toBe(0.01);
    expect(sources[0].power).toBe(100);
  });

  it('flags a preset larger than the plate and does not mutate input', () => {
    const { sources, fits } = centerPresetSources(src, 0.08, 0.04, 0.06, 0.06);
    expect(fits).toBe(false);
    expect(sources[0].x).toBeCloseTo(0.005 - 0.01, 9); // negative offset, still centered
    expect(src[0].x).toBe(0.005); // input untouched
  });

  it('treats exact fit as fitting', () => {
    expect(centerPresetSources(src, 0.06, 0.06, 0.06, 0.06).fits).toBe(true);
  });
});

describe('extractSurfaceVoxels', () => {
  const idxOf = (i: number, j: number, k: number, nx: number, ny: number) => i + nx * (j + ny * k);

  it('3×3×3 solid cube: everything but the center is surface', () => {
    const solid = new Uint8Array(27).fill(1);
    const { indices, cumByLayer } = extractSurfaceVoxels(3, 3, 3, solid);
    expect(indices.length).toBe(26);
    expect(indices).not.toContain(idxOf(1, 1, 1, 3, 3));
    expect(cumByLayer).toEqual([0, 9, 17, 26]);
  });

  it('single voxel is surface', () => {
    const { indices, cumByLayer } = extractSurfaceVoxels(1, 1, 1, new Uint8Array([1]));
    expect(indices).toEqual([0]);
    expect(cumByLayer).toEqual([0, 1]);
  });

  it('void voxels never appear; interior void exposes its neighbors', () => {
    // 3×3×3 solid with a void center: all 26 remaining are still surface
    const solid = new Uint8Array(27).fill(1);
    solid[idxOf(1, 1, 1, 3, 3)] = 0;
    const { indices } = extractSurfaceVoxels(3, 3, 3, solid);
    expect(indices.length).toBe(26);
    expect(indices).not.toContain(idxOf(1, 1, 1, 3, 3));
  });

  it('indices are sorted ascending by z layer', () => {
    const solid = new Uint8Array(27).fill(1);
    const { indices } = extractSurfaceVoxels(3, 3, 3, solid);
    const layers = indices.map((idx) => Math.floor(idx / 9));
    const sorted = [...layers].sort((a, b) => a - b);
    expect(layers).toEqual(sorted);
  });

  it('handles mismatched buffer length gracefully', () => {
    const { indices, cumByLayer } = extractSurfaceVoxels(2, 2, 2, new Uint8Array(3));
    expect(indices).toEqual([]);
    expect(cumByLayer.length).toBe(3);
  });
});

describe('finiteTempRange', () => {
  it('ignores void voxels and NaN', () => {
    const solid = new Uint8Array([1, 1, 0, 1]);
    const T = new Float32Array([250, 300, 9999, NaN]);
    expect(finiteTempRange(solid, T)).toEqual([250, 300]);
  });
  it('returns null when nothing finite', () => {
    expect(finiteTempRange(new Uint8Array([1]), new Float32Array([NaN]))).toBeNull();
    expect(finiteTempRange(new Uint8Array(0), new Float32Array(0))).toBeNull();
  });
});

describe('tempColor', () => {
  it('hits the four anchor colors', () => {
    expect(tempColor(0)).toEqual([0, 0, 1]); // blue
    const cyan = tempColor(1 / 3);
    expect(cyan[0]).toBeCloseTo(0, 6);
    expect(cyan[1]).toBeCloseTo(1, 6);
    expect(cyan[2]).toBeCloseTo(1, 6);
    const yellow = tempColor(2 / 3);
    expect(yellow[0]).toBeCloseTo(1, 6);
    expect(yellow[1]).toBeCloseTo(1, 6);
    expect(yellow[2]).toBeCloseTo(0, 6);
    expect(tempColor(1)).toEqual([1, 0, 0]); // red
  });
  it('clamps out-of-range and guards NaN', () => {
    expect(tempColor(-5)).toEqual([0, 0, 1]);
    expect(tempColor(7)).toEqual([1, 0, 0]);
    const gray = tempColor(NaN);
    expect(gray.every((c) => Number.isFinite(c))).toBe(true);
  });
});

describe('junctionEstimates', () => {
  // 4×4×2 grid, 1 mm voxels, origin at world 0, mesh bbox min at world 0.
  const grid: VoxelGridInfo = { nx: 4, ny: 4, nz: 2, dx: 0.001, origin: [0, 0, 0] };
  const n = 4 * 4 * 2;

  it('averages the lowest solid voxel under the rect', () => {
    const solid = new Uint8Array(n).fill(1);
    const T = new Float32Array(n);
    // bottom layer (k=0): T = 300 + i + 10*j, top layer: 999 (must be ignored)
    for (let j = 0; j < 4; j++)
      for (let i = 0; i < 4; i++) {
        T[i + 4 * j] = 300 + i + 10 * j;
        T[i + 4 * (j + 4)] = 999;
      }
    const sources: HeatSourceRect[] = [
      { x: 0, y: 0, w: 0.002, d: 0.002, power: 100, label: 'die' },
    ];
    const [est] = junctionEstimates(grid, solid, T, [0, 0, 0], sources);
    // columns (0,0),(1,0),(0,1),(1,1) → T = 300, 301, 310, 311 → mean 305.5
    expect(est.label).toBe('die');
    expect(est.columns).toBe(4);
    expect(est.meanT).toBeCloseTo(305.5, 6);
  });

  it('skips void bottom cells and uses the next solid voxel up', () => {
    const solid = new Uint8Array(n).fill(1);
    solid[0] = 0; // column (0,0) void at k=0
    const T = new Float32Array(n).fill(NaN);
    T[1] = 350; // (1,0,0)
    T[4] = 352; // (0,1,0)
    T[5] = 354; // (1,1,0)
    T[0 + 16] = 400; // (0,0,1) — lowest solid in column (0,0)
    const sources: HeatSourceRect[] = [{ x: 0, y: 0, w: 0.002, d: 0.002, power: 100 }];
    const [est] = junctionEstimates(grid, solid, T, [0, 0, 0], sources);
    expect(est.columns).toBe(4);
    expect(est.meanT).toBeCloseTo((350 + 352 + 354 + 400) / 4, 6);
    expect(est.label).toBe('source 1');
  });

  it('respects mesh bbox offset from grid origin', () => {
    const solid = new Uint8Array(n).fill(1);
    const T = new Float32Array(n);
    for (let j = 0; j < 4; j++) for (let i = 0; i < 4; i++) T[i + 4 * j] = 300 + i + 10 * j;
    // bbox min at world (0.001, 0.001): source at local (0,0) covers world [0.001, 0.002]
    const sources: HeatSourceRect[] = [{ x: 0, y: 0, w: 0.001, d: 0.001, power: 50 }];
    const [est] = junctionEstimates(grid, solid, T, [0.001, 0.001, 0], sources);
    expect(est.columns).toBe(1); // only column (1,1)
    expect(est.meanT).toBeCloseTo(311, 6);
  });

  it('returns NaN mean for a rect off the grid', () => {
    const solid = new Uint8Array(n).fill(1);
    const T = new Float32Array(n).fill(300);
    const sources: HeatSourceRect[] = [{ x: 0.05, y: 0.05, w: 0.001, d: 0.001, power: 50 }];
    const [est] = junctionEstimates(grid, solid, T, [0, 0, 0], sources);
    expect(est.columns).toBe(0);
    expect(est.meanT).toBeNaN();
  });
});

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

describe('channelColor', () => {
  it('neutral gray for id < 0 (not a fed channel)', () => {
    expect(channelColor(-1)).toEqual([0.35, 0.35, 0.4]);
  });
  it('distinct finite colors for non-negative ids', () => {
    const a = channelColor(0);
    const b = channelColor(1);
    expect(a.every((c) => c >= 0 && c <= 1)).toBe(true);
    expect(b.every((c) => c >= 0 && c <= 1)).toBe(true);
    expect(a).not.toEqual(b);
  });
  it('is deterministic', () => {
    expect(channelColor(3)).toEqual(channelColor(3));
  });
});

describe('qualityColor', () => {
  it('blue at x=0, white at x=0.5, red at x=1', () => {
    expect(qualityColor(0)).toEqual([0, 0, 1]);
    expect(qualityColor(0.5)).toEqual([1, 1, 1]);
    expect(qualityColor(1)).toEqual([1, 0, 0]);
  });
  it('clamps out of range and guards NaN', () => {
    expect(qualityColor(-1)).toEqual([0, 0, 1]);
    expect(qualityColor(2)).toEqual([1, 0, 0]);
    expect(qualityColor(NaN).every((c) => Number.isFinite(c))).toBe(true);
  });
});

describe('channelProfileValue', () => {
  const mk = (id: number, x: number[], h: number[]): ChannelResult =>
    ({
      id,
      cellCount: 0,
      length: 0,
      volume: 0,
      avgHydraulicDiameter: 0,
      mdot: 0,
      dP: 0,
      exitQuality: null,
      exitSuperheat: 0,
      dryout: false,
      dryoutS: null,
      dryoutMarginK: 0,
      hMean: 0,
      charge: 0,
      s: new Float64Array(x.length),
      h: new Float64Array(h),
      x: new Float64Array(x),
      P: new Float64Array(x.length),
      Tf: new Float64Array(x.length),
      qpp: new Float64Array(x.length),
    }) as ChannelResult;

  const channels = [mk(0, [0.1, 0.5, 0.9], [1000, 2000, 3000]), mk(2, [0.2, 0.4], [500, 600])];

  it('maps a voxel to the right channel/bin quality value', () => {
    expect(channelProfileValue(channels, 0, 1, 'x')).toBe(0.5);
    expect(channelProfileValue(channels, 2, 0, 'x')).toBe(0.2);
  });
  it('maps h from the profile', () => {
    expect(channelProfileValue(channels, 0, 2, 'h')).toBe(3000);
  });
  it('finds channels by id, not array index', () => {
    // id 2 lives at array index 1 — value must come from id lookup
    expect(channelProfileValue(channels, 2, 1, 'h')).toBe(600);
  });
  it('NaN for id < 0 (neutral), missing id, or out-of-range bin', () => {
    expect(channelProfileValue(channels, -1, 0, 'x')).toBeNaN();
    expect(channelProfileValue(channels, 5, 0, 'x')).toBeNaN();
    expect(channelProfileValue(channels, 0, 9, 'x')).toBeNaN();
    expect(channelProfileValue(channels, 0, -1, 'x')).toBeNaN();
  });
});
