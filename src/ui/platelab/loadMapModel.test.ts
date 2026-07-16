import { describe, expect, it } from 'vitest';
import type { HeatSourceRect } from '../../engine/types';
import {
  applyLoadPreset,
  beginDrag,
  beginMarquee,
  dragSources,
  endDrag,
  endMarquee,
  initialLoadMapUiState,
  marqueeBand,
  moveMarquee,
  plateFootprint,
  reindexAfterRemove,
  selectSource,
  sourceSvgRect,
  toggleSelected,
  withAddedSource,
  withDuplicatedSource,
  withoutSource,
  withPatchedSource,
  withPatchedTec,
  withToggledTec,
  withTypedGeom,
} from './loadMapModel';

function rect(
  x: number,
  y: number,
  w = 0.01,
  d = 0.01,
  power = 100,
  label?: string,
): HeatSourceRect {
  return { x, y, w, d, power, ...(label === undefined ? {} : { label }) };
}

describe('load-map footprint and selection policy', () => {
  it('uses mesh x/y extents and retains the 60 mm fallback', () => {
    expect(plateFootprint(null)).toEqual({ W: 0.06, D: 0.06 });
    expect(
      plateFootprint([
        [-0.02, 0.01, -0.005],
        [0.06, 0.07, 0.005],
      ]),
    ).toEqual({ W: 0.08, D: 0.060000000000000005 });
  });

  it('toggles, replaces, and reindexes selection without stale indices', () => {
    expect(toggleSelected(new Set([0, 2]), 2)).toEqual(new Set([0]));
    expect(toggleSelected(new Set([0]), 2)).toEqual(new Set([0, 2]));
    expect(selectSource(new Set([0]), 2, false)).toEqual(new Set([2]));
    expect(selectSource(new Set([0]), 2, true)).toEqual(new Set([0, 2]));
    expect(reindexAfterRemove(new Set([0, 2, 3]), 1)).toEqual(new Set([0, 1, 2]));
    expect(reindexAfterRemove(new Set([1, 3, 4]), 3)).toEqual(new Set([1, 3]));
  });
});

describe('load-map drag state machine', () => {
  const sources = [rect(0.0073, 0.0041, 0.01, 0.01, 100, 'a'), rect(0.02, 0.02, 0.01, 0.01, 200, 'b')];

  it('treats ctrl/meta move-down as a selection edit, not a drag', () => {
    const next = beginDrag(initialLoadMapUiState(), sources, 1, 'move', true, 5, 5);
    expect(next.drag).toBeNull();
    expect(next.selected).toEqual(new Set([1]));
    const toggled = beginDrag(next, sources, 1, 'move', true, 5, 5);
    expect(toggled.drag).toBeNull();
    expect(toggled.selected).toEqual(new Set());
  });

  it('moves a group rigidly with snapping anchored to the grabbed member', () => {
    const start = { ...initialLoadMapUiState(), selected: new Set([0, 1]) };
    const down = beginDrag(start, sources, 0, 'move', false, 0, 0);
    expect(down.drag?.members).toHaveLength(2);
    expect(down.drag?.collapseTo).toBe(0);

    const moved = dragSources(down, sources, 1.1, -1.1, 0.06, 0.06);
    expect(moved.state.drag?.moved).toBe(true);
    expect(moved.sources?.[0].x).toBeCloseTo(0.0085, 12);
    expect(moved.sources?.[0].y).toBeCloseTo(0.005, 12);
    expect(moved.sources?.[1].x).toBeCloseTo(0.0212, 12);
    expect(moved.sources?.[1].y).toBeCloseTo(0.0209, 12);
    expect((moved.sources?.[1].x ?? 0) - (moved.sources?.[0].x ?? 0)).toBeCloseTo(
      sources[1].x - sources[0].x,
      12,
    );
    expect(moved.sources?.map(({ power, label }) => ({ power, label }))).toEqual([
      { power: 100, label: 'a' },
      { power: 200, label: 'b' },
    ]);
  });

  it('uses pointer-down geometry while preserving metadata committed during a drag', () => {
    const originals: HeatSourceRect[] = [
      { ...sources[0], contactResistance: 10 },
      { ...sources[1], contactResistance: 20 },
    ];
    const down = beginDrag(
      { ...initialLoadMapUiState(), selected: new Set([0, 1]) },
      originals,
      0,
      'move',
      false,
      0,
      0,
    );
    const current: HeatSourceRect[] = [
      {
        ...originals[0],
        x: 0.03,
        y: 0.03,
        w: 0.02,
        d: 0.02,
        power: 111,
        label: 'edited a',
        contactResistance: 11,
      },
      {
        ...originals[1],
        x: 0.04,
        y: 0.04,
        w: 0.015,
        d: 0.015,
        power: 222,
        label: 'edited b',
        contactResistance: 22,
      },
    ];

    const moved = dragSources(down, current, 1.1, -1.1, 0.06, 0.06).sources!;
    expect(moved[0].x).toBeCloseTo(0.0085, 12);
    expect(moved[0].y).toBeCloseTo(0.005, 12);
    expect(moved[0]).toMatchObject({
      w: originals[0].w,
      d: originals[0].d,
      power: 111,
      label: 'edited a',
      contactResistance: 11,
    });
    expect(moved[1].x).toBeCloseTo(0.0212, 12);
    expect(moved[1].y).toBeCloseTo(0.0209, 12);
    expect(moved[1]).toMatchObject({
      w: originals[1].w,
      d: originals[1].d,
      power: 222,
      label: 'edited b',
      contactResistance: 22,
    });

    const resizeDown = beginDrag(initialLoadMapUiState(), originals, 0, 'resize', false, 0, 0);
    const resized = dragSources(resizeDown, current, 10, -10, 0.06, 0.06).sources![0];
    expect(resized).toMatchObject({
      x: originals[0].x,
      y: originals[0].y,
      w: 0.02,
      d: 0.02,
      power: 111,
      label: 'edited a',
      contactResistance: 11,
    });
  });

  it('collapses a group only for a no-move click', () => {
    const start = { ...initialLoadMapUiState(), selected: new Set([0, 1]) };
    const down = beginDrag(start, sources, 1, 'move', false, 0, 0);
    expect(endDrag(down).selected).toEqual(new Set([1]));

    const dragged = dragSources(down, sources, 0.5, 0, 0.06, 0.06);
    expect(dragged.state.drag?.moved).toBe(true); // threshold is inclusive
    expect(endDrag(dragged.state).selected).toEqual(new Set([0, 1]));
  });

  it('applies sub-threshold geometry while retaining click classification', () => {
    const start = { ...initialLoadMapUiState(), selected: new Set([0, 1]) };
    const down = beginDrag(start, sources, 0, 'move', false, 0, 0);
    const transition = dragSources(down, sources, 0.1, 0, 0.06, 0.06);
    expect(transition.sources).not.toBeNull();
    expect(transition.sources?.[0].x).toBeCloseTo(0.0075, 12);
    expect(transition.state.drag?.moved).toBe(false);
    expect(endDrag(transition.state).selected).toEqual(new Set([0]));
  });

  it('resizes only the grabbed source and leaves selection untouched', () => {
    const start = { ...initialLoadMapUiState(), selected: new Set([0, 1]) };
    const down = beginDrag(start, sources, 0, 'resize', false, 0, 0);
    expect(down.selected).toEqual(new Set([0, 1]));
    expect(down.drag?.members.map((member) => member.idx)).toEqual([0]);

    const shrunk = dragSources(down, sources, -50, 50, 0.06, 0.06).sources;
    expect(shrunk?.[0]).toMatchObject({ x: sources[0].x, y: sources[0].y, w: 0.0005, d: 0.0005 });
    expect(shrunk?.[1]).toEqual(sources[1]);
  });

  it('selects and moves one source on a plain down outside a group', () => {
    const start = { ...initialLoadMapUiState(), selected: new Set([0]) };
    const down = beginDrag(start, sources, 1, 'move', false, 10, 10);
    expect(down.selected).toEqual(new Set([1]));
    expect(down.drag?.members.map((member) => member.idx)).toEqual([1]);
    const moved = dragSources(down, sources, 1_000, -1_000, 0.06, 0.06).sources;
    expect(moved?.[1].x).toBeCloseTo(0.05, 12);
    expect(moved?.[1].y).toBeCloseTo(0.05, 12);
    expect(moved?.[0]).toEqual(sources[0]);
  });

  it('ignores missing/dead drags', () => {
    const idle = initialLoadMapUiState();
    expect(dragSources(idle, sources, 5, 5, 0.06, 0.06)).toEqual({ state: idle, sources: null });
    const dead = beginDrag(idle, sources, 1, 'move', false, 0, 0);
    expect(dragSources(dead, sources.slice(0, 1), 5, 5, 0.06, 0.06).sources).toBeNull();
    expect(beginDrag(idle, sources, 9, 'move', false, 0, 0)).toBe(idle);
  });

  it('pins JS rounding, snap-before-clamp, and oversized-source boundaries', () => {
    const negative = [rect(0, 0.005)];
    const negativeDown = beginDrag(initialLoadMapUiState(), negative, 0, 'move', false, 0, 0);
    expect(dragSources(negativeDown, negative, -0.25, 0, 0.06, 0.06).sources?.[0].x).toBe(0);

    const offGrid = [rect(0.01, 0, 0.005, 0.005)];
    const offGridDown = beginDrag(initialLoadMapUiState(), offGrid, 0, 'move', false, 0, 0);
    const clamped = dragSources(offGridDown, offGrid, 100, 0, 0.0247, 0.06).sources?.[0].x;
    expect(clamped).toBeCloseTo(0.0197, 12);
    expect(clamped).not.toBeCloseTo(0.0195, 12);

    const oversized = [rect(0.02, 0.02, 0.08, 0.08)];
    const oversizedDown = beginDrag(initialLoadMapUiState(), oversized, 0, 'move', false, 0, 0);
    expect(dragSources(oversizedDown, oversized, 50, -50, 0.06, 0.06).sources?.[0]).toMatchObject({
      x: 0,
      y: 0,
    });
  });
});

describe('load-map marquee state machine', () => {
  const sources = [rect(0.01, 0.01), rect(0.04, 0.045)];

  it('renders the normalized band and replaces selection with hits', () => {
    const start = beginMarquee(
      { ...initialLoadMapUiState(), selected: new Set([5]) },
      false,
      60,
      60,
    );
    const moved = moveMarquee(start, 0, 0);
    expect(marqueeBand(moved.marquee!)).toEqual({ x: 0, y: 0, w: 60, d: 60 });
    const ended = endMarquee(moved, sources, 60, 0, 0);
    expect(ended.marquee).toBeNull();
    expect(ended.selected).toEqual(new Set([0, 1]));
  });

  it('unions additive hits and distinguishes bare from ctrl background clicks', () => {
    const base = { ...initialLoadMapUiState(), selected: new Set([5]) };
    const moved = moveMarquee(beginMarquee(base, true, 8, 38), 22, 52);
    expect(endMarquee(moved, sources, 60, 22, 52).selected).toEqual(new Set([5, 0]));

    const selected = { ...initialLoadMapUiState(), selected: new Set([0]) };
    expect(endMarquee(beginMarquee(selected, false, 5, 5), sources, 60, 5, 5).selected).toEqual(
      new Set(),
    );
    expect(endMarquee(beginMarquee(selected, true, 5, 5), sources, 60, 5, 5).selected).toEqual(
      new Set([0]),
    );
  });
});

describe('load-map list and geometry policy', () => {
  it('snaps and clamps every typed geometry field like pointer edits', () => {
    const sources = [rect(0.01, 0.01, 0.01, 0.01, 100, 's')];
    expect(withTypedGeom(sources, 0, 'x', 20, 0.06, 0.06)?.[0].x).toBeCloseTo(0.02, 12);
    expect(withTypedGeom(sources, 0, 'x', 100, 0.06, 0.06)?.[0].x).toBeCloseTo(0.05, 12);
    expect(withTypedGeom(sources, 0, 'y', 20, 0.06, 0.06)?.[0].y).toBeCloseTo(0.02, 12);
    expect(withTypedGeom(sources, 0, 'w', 0, 0.06, 0.06)?.[0].w).toBe(0.0005);
    expect(withTypedGeom(sources, 0, 'd', 100, 0.06, 0.06)?.[0].d).toBeCloseTo(0.05, 12);
    expect(withTypedGeom(sources, 3, 'x', 20, 0.06, 0.06)).toBeNull();
  });

  it('patches, adds, duplicates, and removes without mutating the input', () => {
    const sources = [rect(0, 0, 0.01, 0.01, 400, 'die')];
    expect(withPatchedSource(sources, 0, { power: 250 })?.[0].power).toBe(250);
    expect(sources[0].power).toBe(400);

    const added = withAddedSource(sources, 0.06, 0.06);
    expect(added).toHaveLength(2);
    expect(added[1]).toMatchObject({ x: 0.025, y: 0.025, w: 0.01, d: 0.01, power: 100, label: 'src 2' });

    const duplicated = withDuplicatedSource(sources, 0, 0.06, 0.06);
    expect(duplicated[1]).toMatchObject({ x: 0.002, y: 0.002, label: 'die copy' });
    expect(withDuplicatedSource([rect(0, 0)], 0, 0.06, 0.06)[1]).not.toHaveProperty('label');
    expect(withoutSource([rect(0, 0), rect(0.02, 0.02)], 0)).toEqual([rect(0.02, 0.02)]);
  });

  it('centers known presets, clears warnings on fit, and reports overhang byte-exactly', () => {
    expect(applyLoadPreset('', 400, 0.06, 0.06)).toBeNull();
    const uniform = applyLoadPreset('uniform', 400, 0.06, 0.06);
    expect(uniform?.warn).toBeNull();
    expect(uniform?.sources).toHaveLength(1);
    expect(uniform?.sources[0].x).toBeCloseTo(0.01, 12);
    expect(uniform?.sources[0].y).toBeCloseTo(0.01, 12);
    expect(uniform?.sources[0].power).toBe(400);

    const a100 = applyLoadPreset('a100', 500, 0.04, 0.04);
    expect(a100?.sources).toHaveLength(7);
    expect(a100?.warn).toBe(
      'Preset footprint 55 mm × 45 mm exceeds the plate (40 mm × 40 mm) — sources overhang the base.',
    );
  });

  it('maps source geometry into the exact rendered SVG rectangle', () => {
    expect(sourceSvgRect(rect(0.01, 0.015, 0.02, 0.005), 60)).toEqual({
      x: 10,
      y: 40,
      w: 20,
      d: 5,
    });
    expect(sourceSvgRect(rect(0, 0, 0, 0), 60)).toMatchObject({ w: 0.1, d: 0.1 });
  });

  it('preserves contact metadata through geometry edits and canonicalizes cleared optionals', () => {
    const contacted: HeatSourceRect = {
      ...rect(0.01, 0.01, 0.01, 0.01, 100, 'die'),
      contactResistance: 25,
    };
    const start = beginDrag(initialLoadMapUiState(), [contacted], 0, 'move', false, 0, 0);
    expect(dragSources(start, [contacted], 1, -1, 0.06, 0.06).sources?.[0].contactResistance).toBe(
      25,
    );
    const resize = beginDrag(initialLoadMapUiState(), [contacted], 0, 'resize', false, 0, 0);
    expect(dragSources(resize, [contacted], 1, -1, 0.06, 0.06).sources?.[0].contactResistance).toBe(
      25,
    );
    expect(withTypedGeom([contacted], 0, 'x', 20, 0.06, 0.06)?.[0].contactResistance).toBe(25);
    expect(withDuplicatedSource([contacted], 0, 0.06, 0.06)[1].contactResistance).toBe(25);

    const cleared = withPatchedSource([contacted], 0, {
      label: undefined,
      contactResistance: undefined,
    })![0];
    expect('label' in cleared).toBe(false);
    expect('contactResistance' in cleared).toBe(false);

    const noncanonical: HeatSourceRect = {
      ...rect(0.01, 0.01),
      label: undefined,
      contactResistance: undefined,
    };
    const moved = dragSources(
      beginDrag(initialLoadMapUiState(), [noncanonical], 0, 'move', false, 0, 0),
      [noncanonical],
      1,
      -1,
      0.06,
      0.06,
    ).sources![0];
    const typed = withTypedGeom([noncanonical], 0, 'x', 20, 0.06, 0.06)![0];
    for (const output of [moved, typed]) {
      expect('label' in output).toBe(false);
      expect('contactResistance' in output).toBe(false);
    }
  });
});

describe('E7γ per-source TEC stage helpers (D-E7-11)', () => {
  const sources = [rect(0, 0), rect(0.02, 0.02)];

  it('toggles a TEC on with a seeded default module, and off (canonical-absent)', () => {
    const on = withToggledTec(sources, 1, true);
    expect(on![1].tec).toEqual({ qMax: 57, dtMax: 66, iMax: 6.4, vMax: 14.4, thRef: 300, current: 3 });
    expect(on![0].tec).toBeUndefined();
    const off = withToggledTec(on!, 1, false);
    expect('tec' in off![1]).toBe(false);
  });

  it('preserves an existing TEC when re-toggled on (no reseed)', () => {
    const on = withToggledTec(sources, 0, true)!;
    const edited = withPatchedTec(on, 0, { current: 5 })!;
    const reOn = withToggledTec(edited, 0, true)!;
    expect(reOn[0].tec!.current).toBe(5);
  });

  it('patches TEC fields and drops modules≤1 (canonical form of the default is absent)', () => {
    const on = withToggledTec(sources, 0, true)!;
    const withModules = withPatchedTec(on, 0, { modules: 3 })!;
    expect(withModules[0].tec!.modules).toBe(3);
    const backToOne = withPatchedTec(withModules, 0, { modules: 1 })!;
    expect('modules' in backToOne[0].tec!).toBe(false);
  });

  it('is a no-op patch when the source carries no TEC', () => {
    expect(withPatchedTec(sources, 0, { current: 4 })).toBeNull();
  });
});
