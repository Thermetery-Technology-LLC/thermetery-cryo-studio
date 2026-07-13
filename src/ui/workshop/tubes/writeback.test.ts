/**
 * Route → engine writeback tests (PLAN-v2 §3.5 GATE).
 *
 * Asserts that on a route commit the store's `setEdgeLine` receives the correct
 * engine-facing numbers derived from a KNOWN two-elbow route:
 *   { length = developedLength, innerDiameter = od − 2·wall, bendCount = 2,
 *     totalBendAngle = π }.
 *
 * The two-elbow route is the §3.5 hand case: a 3D dogleg with two 90° fillets
 * (developedLength = 1.5 − 4·r + 2·(π/2)·r for legs summing to 1.5 m, r = 50 mm).
 * The store is mocked; the debounced writer is driven synchronously via flush.
 */
import { describe, expect, it, vi } from 'vitest';
import { Vector3 } from 'three';
import { buildRoute, type PortPose, type RouteInput } from './routeMath';
import { gaugeById, innerDiameter, type TubeGauge } from '../../../domain/workshop/gauges';
import {
  createRouteWriteback,
  deriveLineSpec,
  lineSpecEquals,
  WRITEBACK_DEBOUNCE_MS,
  type SetEdgeLine,
} from './writeback';
import type { LineSpec } from '../../../engine/types';

const R = 0.05; // minBendRadius, m
const LEAD = 0.1; // leadOut, m

function pose(position: [number, number, number], direction: [number, number, number]): PortPose {
  return { position: new Vector3(...position), direction: new Vector3(...direction) };
}

/** The §3.5 known two-elbow route: two 90° bends in different planes. */
function twoElbowRoute(): RouteInput {
  return {
    start: pose([0, 0, 0], [1, 0, 0]),
    end: pose([0.5, 0.5, 0.5], [0, 0, -1]),
    waypoints: [new Vector3(0.5, 0, 0), new Vector3(0.5, 0.5, 0)],
    minBendRadius: R,
    leadOut: LEAD,
  };
}

const GAUGE: TubeGauge = gaugeById('3/8')!;
const EXPECTED_LENGTH = 1.5 - 4 * R + 2 * (Math.PI / 2) * R;

describe('deriveLineSpec — two-elbow route', () => {
  const geom = buildRoute(twoElbowRoute());
  const line = deriveLineSpec(geom, GAUGE);

  it('the route itself is the two-elbow hand case', () => {
    expect(geom.bendCount).toBe(2);
    expect(geom.totalBendAngle).toBeCloseTo(Math.PI, 12);
    expect(geom.violations).toEqual([]);
    expect(geom.developedLength).toBeCloseTo(EXPECTED_LENGTH, 12);
  });

  it('length = developed centerline length', () => {
    expect(line.length).toBeCloseTo(EXPECTED_LENGTH, 12);
  });

  it('innerDiameter = od − 2·wall', () => {
    expect(line.innerDiameter).toBeCloseTo(GAUGE.od - 2 * GAUGE.wall, 15);
    expect(line.innerDiameter).toBe(innerDiameter(GAUGE));
  });

  it('bendCount and totalBendAngle come from the router', () => {
    expect(line.bendCount).toBe(2);
    expect(line.totalBendAngle).toBeCloseTo(Math.PI, 12);
  });
});

describe('route legs → LineSpec.segments (M11.1)', () => {
  const geom = buildRoute(twoElbowRoute());
  const line = deriveLineSpec(geom, GAUGE);

  it('legs decompose the two-elbow route: two bend legs + the trailing straight', () => {
    expect(geom.legs.length).toBe(3);
    expect(geom.legs[0].bendAngle).toBeCloseTo(Math.PI / 2, 12);
    expect(geom.legs[1].bendAngle).toBeCloseTo(Math.PI / 2, 12);
    expect(geom.legs[2].bendAngle).toBe(0);
    expect(geom.legs[2].bendRadius).toBe(0);
  });

  it('Σ leg.bendAngle reproduces totalBendAngle in exact floats', () => {
    let sum = 0;
    for (const leg of geom.legs) sum += leg.bendAngle;
    expect(sum).toBe(geom.totalBendAngle);
  });

  it('Σ leg developed lengths matches developedLength to re-association precision', () => {
    let sum = 0;
    for (const leg of geom.legs) sum += leg.straightLength + leg.bendRadius * leg.bendAngle;
    expect(sum).toBeCloseTo(geom.developedLength, 12);
  });

  it('segments: one per leg; scalars derived FROM the segments in exact floats', () => {
    const segs = line.segments!;
    expect(segs.length).toBe(3);
    expect(segs.map((s) => s.bendCount)).toEqual([1, 1, 0]);
    let len = 0;
    let bends = 0;
    let angle = 0;
    for (const s of segs) {
      len += s.length;
      bends += s.bendCount;
      angle += s.totalBendAngle ?? 0;
    }
    // Exact identities — this is what makes the loader's 0.1% aggregate
    // check trivially pass for every router-authored spec.
    expect(len).toBe(line.length);
    expect(bends).toBe(line.bendCount);
    expect(angle).toBe(line.totalBendAngle);
    for (const s of segs) expect(s.innerDiameter).toBe(innerDiameter(GAUGE));
  });

  it('a straight route derives a single zero-bend segment', () => {
    const straight = buildRoute({
      start: pose([0, 0, 0], [1, 0, 0]),
      end: pose([1, 0, 0], [-1, 0, 0]),
      waypoints: [],
      minBendRadius: R,
      leadOut: LEAD,
    });
    const l = deriveLineSpec(straight, GAUGE);
    expect(l.segments!.length).toBe(1);
    expect(l.segments![0].bendCount).toBe(0);
    expect(l.segments![0].length).toBe(l.length);
  });

  it('re-derivation is stable and lineSpecEquals is segment-sensitive', () => {
    const again = deriveLineSpec(buildRoute(twoElbowRoute()), GAUGE);
    expect(lineSpecEquals(line, again)).toBe(true); // anti-loop guard holds

    // Same totals, segments absent → unequal (one migration write, then stable).
    const { segments: _drop, ...scalarsOnly } = line;
    expect(lineSpecEquals(line, scalarsOnly)).toBe(false);

    // Same totals, different segmentation → unequal.
    const merged: LineSpec = {
      ...line,
      segments: [
        {
          length: line.length,
          innerDiameter: line.innerDiameter,
          bendCount: line.bendCount,
          totalBendAngle: line.totalBendAngle,
        },
      ],
    };
    expect(lineSpecEquals(line, merged)).toBe(false);
  });
});

describe('createRouteWriteback — setEdgeLine receives the derived numbers', () => {
  it('flush pushes the exact LineSpec for the two-elbow route', () => {
    const setEdgeLine = vi.fn<SetEdgeLine>();
    const wb = createRouteWriteback(setEdgeLine);
    const geom = buildRoute(twoElbowRoute());

    wb.schedule('edge-A', geom, GAUGE);
    expect(setEdgeLine).not.toHaveBeenCalled(); // debounced — nothing yet

    wb.flush('edge-A');
    expect(setEdgeLine).toHaveBeenCalledTimes(1);
    const [edgeId, line] = setEdgeLine.mock.calls[0];
    expect(edgeId).toBe('edge-A');
    expect(line).toBeDefined();
    expect(line!.length).toBeCloseTo(EXPECTED_LENGTH, 12);
    expect(line!.innerDiameter).toBeCloseTo(GAUGE.od - 2 * GAUGE.wall, 15);
    expect(line!.bendCount).toBe(2);
    expect(line!.totalBendAngle).toBeCloseTo(Math.PI, 12);
  });

  it('debounces: only the latest scheduled geometry per edge is written', () => {
    const setEdgeLine = vi.fn<SetEdgeLine>();
    const wb = createRouteWriteback(setEdgeLine);

    // First schedule a straight route, then (before flush) a two-elbow route.
    const straight = buildRoute({
      start: pose([0, 0, 0], [1, 0, 0]),
      end: pose([1, 0, 0], [-1, 0, 0]),
      waypoints: [],
      minBendRadius: R,
      leadOut: LEAD,
    });
    wb.schedule('edge-A', straight, GAUGE);
    wb.schedule('edge-A', buildRoute(twoElbowRoute()), GAUGE);

    wb.flush('edge-A');
    expect(setEdgeLine).toHaveBeenCalledTimes(1);
    expect(setEdgeLine.mock.calls[0][1]!.bendCount).toBe(2); // the latest one
  });

  it('cancel drops a pending write; dispose clears all', () => {
    const setEdgeLine = vi.fn<SetEdgeLine>();
    const wb = createRouteWriteback(setEdgeLine);
    const geom = buildRoute(twoElbowRoute());

    wb.schedule('edge-A', geom, GAUGE);
    wb.cancel('edge-A');
    wb.flush('edge-A');
    expect(setEdgeLine).not.toHaveBeenCalled();

    wb.schedule('edge-B', geom, GAUGE);
    wb.dispose();
    wb.flush();
    expect(setEdgeLine).not.toHaveBeenCalled();
  });

  it('flush-then-dispose (the unmount path) delivers every pending write exactly once', () => {
    // Regression: WorkshopView's cleanup used to dispose() only, silently
    // DROPPING any route commit made within the 300 ms debounce window before
    // a view switch — the engine kept a stale LineSpec with no stale flag.
    // Unmount must flush first; dispose afterwards is pure timer hygiene.
    const setEdgeLine = vi.fn<SetEdgeLine>();
    const wb = createRouteWriteback(setEdgeLine);
    const geom = buildRoute(twoElbowRoute());

    wb.schedule('edge-A', geom, GAUGE);
    wb.schedule('edge-B', geom, GAUGE);

    wb.flush();
    wb.dispose();
    expect(setEdgeLine).toHaveBeenCalledTimes(2);
    expect(setEdgeLine.mock.calls.map((c) => c[0]).sort()).toEqual(['edge-A', 'edge-B']);

    // Nothing left behind: a later flush writes nothing more.
    wb.flush();
    expect(setEdgeLine).toHaveBeenCalledTimes(2);
  });

  it('fires through the real timer after the debounce window', () => {
    vi.useFakeTimers();
    try {
      const setEdgeLine = vi.fn<SetEdgeLine>();
      const wb = createRouteWriteback(setEdgeLine);
      wb.schedule('edge-A', buildRoute(twoElbowRoute()), GAUGE);
      vi.advanceTimersByTime(WRITEBACK_DEBOUNCE_MS - 1);
      expect(setEdgeLine).not.toHaveBeenCalled();
      vi.advanceTimersByTime(1);
      expect(setEdgeLine).toHaveBeenCalledTimes(1);
      expect(setEdgeLine.mock.calls[0][1]!.bendCount).toBe(2);
    } finally {
      vi.useRealTimers();
    }
  });
});
