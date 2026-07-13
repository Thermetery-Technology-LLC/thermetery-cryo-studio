/**
 * Route → engine writeback (PLAN-v2 §3.5) — pure derivation + a debounced
 * writer, no React.
 *
 * On a route commit, a gauge change, or a re-route after a part move, the
 * developed geometry is turned into a LineSpec and pushed to the graph store
 * via `appStore.setEdgeLine(edgeId, line)` (which marks the cycle stale). The
 * physical write is debounced 300 ms so a burst of updates (e.g. re-routes
 * while dragging a part) collapses into one store mutation per edge.
 *
 * `deriveLineSpec` is the pure heart (fully unit-tested): it maps a
 * RouteGeometry + gauge to the four engine numbers
 *   { length, innerDiameter = od − 2·wall, bendCount, totalBendAngle }.
 *
 * Strict SI: meters, radians.
 */
import type { LineSegment, LineSpec } from '../../../engine/types';
import type { TubeGauge } from '../../../domain/workshop/gauges';
import { innerDiameter } from '../../../domain/workshop/gauges';
import type { RouteGeometry } from './routeMath';

/** The setEdgeLine action shape from appStore (line undefined clears the spec). */
export type SetEdgeLine = (edgeId: string, line: LineSpec | undefined) => void;

/** Debounce window before a pending route write reaches the store, ms (§3.5). */
export const WRITEBACK_DEBOUNCE_MS = 300;

/**
 * Derive the engine LineSpec from a routed geometry + tube gauge (M11: with
 * per-leg segments). One segment per route leg (straight run + trailing
 * fillet); consecutive zero-bend legs merge (defensive — only the final leg
 * is zero-bend by construction). The denormalized scalars are derived FROM
 * the segments in the same fold order, so the loader's 0.1%
 * aggregate-consistency check is exact for router-authored specs. A geometry
 * with no legs (degenerate route) falls back to the lumped scalars only.
 */
export function deriveLineSpec(geometry: RouteGeometry, gauge: TubeGauge): LineSpec {
  const id = innerDiameter(gauge);
  if (geometry.legs.length === 0) {
    return {
      length: geometry.developedLength,
      innerDiameter: id,
      bendCount: geometry.bendCount,
      totalBendAngle: geometry.totalBendAngle,
    };
  }
  const segments: LineSegment[] = [];
  for (const leg of geometry.legs) {
    const segLength = leg.straightLength + leg.bendRadius * leg.bendAngle;
    const hasBend = leg.bendAngle > 0;
    const prev = segments[segments.length - 1];
    if (!hasBend && prev !== undefined && prev.bendCount === 0) {
      prev.length += segLength;
      continue;
    }
    if (!hasBend && segLength <= 0) continue; // empty trailing leg
    segments.push({
      length: segLength,
      innerDiameter: id,
      bendCount: hasBend ? 1 : 0,
      totalBendAngle: hasBend ? leg.bendAngle : 0,
    });
  }
  let length = 0;
  let bendCount = 0;
  let totalBendAngle = 0;
  for (const s of segments) {
    length += s.length;
    bendCount += s.bendCount;
    totalBendAngle += s.totalBendAngle ?? 0;
  }
  return { length, innerDiameter: id, bendCount, totalBendAngle, segments };
}

/**
 * Equality on the engine-facing LineSpec fields a route writeback derives
 * (length, innerDiameter, bendCount, totalBendAngle). Used to SKIP redundant
 * writes: re-deriving from unchanged inputs is deterministic, so equal numbers
 * mean "nothing new to tell the engine" — without the skip, the re-route
 * effect's schedule → debounced setEdgeLine (new `edges` identity +
 * cycleStale) → effect re-run would loop forever at the debounce period.
 * `heatGain` is deliberately ignored: the router never derives it, so a
 * manually-authored value on the edge must not defeat the comparison.
 */
export function lineSpecEquals(a: LineSpec | undefined, b: LineSpec | undefined): boolean {
  if (a === undefined || b === undefined) return a === b;
  return (
    a.length === b.length &&
    a.innerDiameter === b.innerDiameter &&
    a.bendCount === b.bendCount &&
    a.totalBendAngle === b.totalBendAngle &&
    lineSegmentsEqual(a.segments, b.segments)
  );
}

/**
 * Exact element-wise equality on LineSpec.segments (M11). undefined-vs-array
 * is UNEQUAL by design: the first re-derive after this feature lands migrates
 * a pre-segments edge with one extra write, then the anti-loop guard holds.
 */
export function lineSegmentsEqual(
  a: LineSegment[] | undefined,
  b: LineSegment[] | undefined,
): boolean {
  if (a === undefined || b === undefined) return a === b;
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) {
    const x = a[i];
    const y = b[i];
    if (
      x.length !== y.length ||
      x.innerDiameter !== y.innerDiameter ||
      x.bendCount !== y.bendCount ||
      x.totalBendAngle !== y.totalBendAngle ||
      x.heatGain !== y.heatGain
    ) {
      return false;
    }
  }
  return true;
}

/** A per-edge debounced writer over a store's setEdgeLine action. */
export interface RouteWriteback {
  /** Queue a derived write for an edge, resetting its debounce window. */
  schedule(edgeId: string, geometry: RouteGeometry, gauge: TubeGauge): void;
  /** Immediately flush a single edge's pending write (or all when omitted). */
  flush(edgeId?: string): void;
  /** Drop a pending write without flushing (e.g. edge deleted). */
  cancel(edgeId: string): void;
  /** Drop every pending write without flushing (unmount). */
  dispose(): void;
}

interface Pending {
  line: LineSpec;
  timer: ReturnType<typeof setTimeout> | null;
}

/**
 * Build a debounced route-writeback bound to a `setEdgeLine` action. Timers are
 * per edge, so concurrent tube edits don't clobber each other; `flush`/`cancel`
 * make the timing testable (the test flushes synchronously through a mock).
 */
export function createRouteWriteback(
  setEdgeLine: SetEdgeLine,
  debounceMs: number = WRITEBACK_DEBOUNCE_MS,
): RouteWriteback {
  const pending = new Map<string, Pending>();

  const write = (edgeId: string): void => {
    const p = pending.get(edgeId);
    if (!p) return;
    pending.delete(edgeId);
    setEdgeLine(edgeId, p.line);
  };

  return {
    schedule(edgeId, geometry, gauge) {
      const line = deriveLineSpec(geometry, gauge);
      const existing = pending.get(edgeId);
      if (existing?.timer) clearTimeout(existing.timer);
      const entry: Pending = { line, timer: null };
      entry.timer = setTimeout(() => {
        entry.timer = null;
        write(edgeId);
      }, debounceMs);
      pending.set(edgeId, entry);
    },
    flush(edgeId) {
      if (edgeId !== undefined) {
        const p = pending.get(edgeId);
        if (p?.timer) clearTimeout(p.timer);
        write(edgeId);
        return;
      }
      for (const [id, p] of [...pending]) {
        if (p.timer) clearTimeout(p.timer);
        write(id);
      }
    },
    cancel(edgeId) {
      const p = pending.get(edgeId);
      if (p?.timer) clearTimeout(p.timer);
      pending.delete(edgeId);
    },
    dispose() {
      for (const p of pending.values()) {
        if (p.timer) clearTimeout(p.timer);
      }
      pending.clear();
    },
  };
}
