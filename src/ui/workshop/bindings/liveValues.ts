/**
 * SystemResult → per-edge live display values (PLAN-v2 §2.6) — pure, no React,
 * no three.js. The join between the solved cycle and the 3D tubes/parts.
 *
 * Two products:
 *   - {@link liveEdgeValues}: per-edge segment display values (temperature at
 *     each end for the gradient paint, mass flow for the flow animation, the
 *     line pressure & pressure drop for the tooltip/inspector, and the loop's
 *     mean temperature for a flat fallback).
 *   - {@link partTint}: the single temperature a part body is tinted with —
 *     condenser desuperheats '2'→'3', evaporator boils '4'→'1'; other parts use
 *     the segment temperature at their inlet.
 *
 * Segment ↔ state-point mapping (PLAN-v2 §2.6): a segment carries refrigerant
 * from one solved state point to the next, so the gradient runs between them:
 *
 *     discharge  : compressor out (state 2)  →  rejecter in  (≈ state 2)     [hot gas, ~flat at Pc/T2]
 *     liquid     : rejecter out   (state 3)  →  expansion in (≈ state 3)     [subcooled liquid, ~flat]
 *     twoPhase   : expansion out  (state 4)  →  absorber in  (≈ state 4)     [flash, ~flat]
 *     suction    : absorber out  (TevapOut)  →  compressor in (state 1)      [gradient TevapOut → T1]
 *
 * The named single point per segment (2/3/4/1) is the value the plan pins for
 * readouts and the diagram; the gradient endpoints refine the paint. For the
 * discharge/liquid/twoPhase lines the two endpoints coincide with one solved
 * state (the line is between two components at the same solved point, modulo the
 * line ΔP the engine already folded into P1/P2), so their gradient is flat. The
 * suction line genuinely spans two temperatures — the evaporator outlet
 * (LoopResult.TevapOut, exported when lines are active) and the compressor-inlet
 * state 1 — and paints a real gradient whenever a suction heat gain separates them.
 *
 * SI units throughout: K, Pa, kg/s. Display conversion is the caller's job
 * (src/ui/units.ts).
 */
import type { LoopResult, StatePoint, SystemResult } from '../../../engine/types';
import type { EdgeSegment, SegmentRole } from './segments';

/** Live values for painting one routed tube (a segment of one loop). */
export interface SegmentLive {
  loopId: string;
  segment: SegmentRole;
  /** Temperature at the upstream (flow-in) end of the tube, K. */
  tStart: number;
  /** Temperature at the downstream (flow-out) end of the tube, K. */
  tEnd: number;
  /** The plan's single named point value for this segment (2/3/4/1), K. */
  tPoint: number;
  /** Line pressure, Pa (compressor-flange P2/P1 when the engine reported them). */
  pressure: number;
  /** Refrigerant mass flow through the segment, kg/s (drives the flow animation). */
  massFlow: number;
  /** This segment's line pressure drop, Pa, when the solve reported line drops. */
  pressureDrop?: number;
}

/** A per-loop temperature range used to normalize the tube/part paint colormap. */
export interface LoopTempRange {
  tMin: number;
  tMax: number;
}

/** Result of binding a SystemResult to a set of classified edges. */
export interface LiveBinding {
  /** Per-edge live segment values, keyed by edge id. */
  segments: Record<string, SegmentLive>;
  /**
   * Per-loop [tMin, tMax] over all solved state points, keyed by loopId. The
   * colormap normalization range so a loop's coldest→hottest span uses the full
   * blue→red ramp. Empty when a loop had no finite state points.
   */
  ranges: Record<string, LoopTempRange>;
  /** True when the solve is stale (desaturate paint + show a stale badge, §2.6). */
  stale: boolean;
}

// ---------------------------------------------------------------------------
// State-point access
// ---------------------------------------------------------------------------

/** State point by id ('1','2','3','4') on a loop, or undefined. */
function point(loop: LoopResult, id: string): StatePoint | undefined {
  return loop.statePoints.find((p) => p.id === id);
}

/** Finite temperature of a state point, or NaN. */
function pointT(loop: LoopResult, id: string): number {
  const p = point(loop, id);
  return p && Number.isFinite(p.T) ? p.T : NaN;
}

/**
 * Evaporator-outlet temperature — the suction line's upstream end (state 1 is
 * the compressor-inlet end, after any suction-line ΔP/heat gain). The engine
 * exports it as LoopResult.TevapOut whenever lines were active. It must NOT be
 * reconstructed as `Te + suctionSuperheat`: report.ts defines suctionSuperheat
 * at the compressor flange (T1 − Te), so that sum is algebraically T1 for every
 * real LoopResult and would paint the suction gradient identically flat.
 * Without TevapOut (v1 / no-lines result) the outlet genuinely IS state 1.
 */
function evapOutletT(loop: LoopResult): number {
  if (loop.TevapOut !== undefined && Number.isFinite(loop.TevapOut)) {
    return loop.TevapOut;
  }
  return pointT(loop, '1');
}

/** The [Pe/Pc] segment pressure the tooltip shows. Uses flange P1/P2 when present. */
function segmentPressure(loop: LoopResult, segment: SegmentRole): number {
  switch (segment) {
    case 'discharge':
      return loop.P2 ?? loop.Pc;
    case 'liquid':
      return loop.Pc;
    case 'twoPhase':
      return loop.Pe;
    case 'suction':
      return loop.P1 ?? loop.Pe;
  }
}

/** The plan's single named state-point id per segment (§2.6). */
function pointIdFor(segment: SegmentRole): '1' | '2' | '3' | '4' {
  switch (segment) {
    case 'discharge':
      return '2';
    case 'liquid':
      return '3';
    case 'twoPhase':
      return '4';
    case 'suction':
      return '1';
  }
}

/** Gradient endpoints (tStart → tEnd, flow direction) for a segment. */
function gradient(loop: LoopResult, segment: SegmentRole): { tStart: number; tEnd: number } {
  const t1 = pointT(loop, '1');
  const t2 = pointT(loop, '2');
  const t3 = pointT(loop, '3');
  const t4 = pointT(loop, '4');
  switch (segment) {
    case 'discharge':
      // Compressor discharge (2) → condenser inlet (≈2). Flat at the hot state.
      return { tStart: t2, tEnd: t2 };
    case 'liquid':
      // Condenser outlet (3) → expansion inlet (≈3). Flat subcooled liquid.
      return { tStart: t3, tEnd: t3 };
    case 'twoPhase':
      // Expansion outlet (4) → evaporator inlet (≈4). Flat flash state.
      return { tStart: t4, tEnd: t4 };
    case 'suction':
      // Evaporator outlet (TevapOut) → compressor suction (1). Real gradient.
      return { tStart: evapOutletT(loop), tEnd: t1 };
  }
}

// ---------------------------------------------------------------------------
// Binding
// ---------------------------------------------------------------------------

/** Finite [min,max] over a loop's solved state-point temperatures (+ evap-outlet). */
function loopTempRange(loop: LoopResult): LoopTempRange | null {
  const ts = [
    pointT(loop, '1'),
    pointT(loop, '2'),
    pointT(loop, '3'),
    pointT(loop, '4'),
    evapOutletT(loop),
  ].filter((t) => Number.isFinite(t));
  if (ts.length === 0) return null;
  let tMin = ts[0];
  let tMax = ts[0];
  for (const t of ts) {
    if (t < tMin) tMin = t;
    if (t > tMax) tMax = t;
  }
  return { tMin, tMax };
}

/**
 * Bind a SystemResult to classified edges (from segments.ts). For every edge
 * whose loop actually solved (a LoopResult with a matching loopId exists),
 * emit its live segment values; edges whose loop is absent from the result are
 * skipped (no live paint). Also computes each solved loop's temperature range
 * for colormap normalization.
 *
 * `stale` is threaded straight through (the caller passes appStore.cycleStale)
 * so the tube/part paint can desaturate and the HUD can show a stale badge —
 * the same semantics as the Results view (§2.6).
 */
export function liveEdgeValues(
  result: SystemResult | null,
  edgeSegments: Record<string, EdgeSegment>,
  stale: boolean,
): LiveBinding {
  const segments: Record<string, SegmentLive> = {};
  const ranges: Record<string, LoopTempRange> = {};
  if (result === null || !result.ok) return { segments, ranges, stale };

  const loopById = new Map(result.loops.map((l) => [l.loopId, l] as const));
  for (const loop of result.loops) {
    const range = loopTempRange(loop);
    if (range) ranges[loop.loopId] = range;
  }

  for (const [edgeId, es] of Object.entries(edgeSegments)) {
    const loop = loopById.get(es.loopId);
    if (!loop) continue; // this loop didn't solve — leave the tube neutral
    const { tStart, tEnd } = gradient(loop, es.segment);
    const seg: SegmentLive = {
      loopId: es.loopId,
      segment: es.segment,
      tStart,
      tEnd,
      tPoint: pointT(loop, pointIdFor(es.segment)),
      pressure: segmentPressure(loop, es.segment),
      massFlow: Number.isFinite(loop.massFlow) ? loop.massFlow : 0,
    };
    if (loop.lineDrops) seg.pressureDrop = loop.lineDrops[es.segment];
    segments[edgeId] = seg;
  }

  return { segments, ranges, stale };
}

// ---------------------------------------------------------------------------
// Part tints (PLAN-v2 §2.6)
// ---------------------------------------------------------------------------

import type { PartKind } from '../../../store/graphTypes';

/**
 * The temperature a part body is tinted with, K, or NaN when the part's loop
 * didn't solve (→ neutral gray in the colormap). PLAN-v2 §2.6:
 *   - condenser: desuperheats from discharge '2' to outlet '3' — tint at the
 *     mean of T2 and T3 (the body straddles the whole condensing range).
 *   - evaporator / cold plate: boils from inlet '4' to outlet '1' — tint at the
 *     mean of T4 and T1.
 *   - compressor: the discharge state '2' (its hottest surface).
 *   - expansion device (txv/captube): the liquid state '3' at its inlet.
 *   - cascade HX: mid of the loop's range (it bridges both sides).
 * The named endpoints are the plan's '2'→'3' / '4'→'1'; the mean gives the body
 * a single representative tone rather than an arbitrary end.
 */
export function partTint(kind: PartKind, loop: LoopResult | undefined): number {
  if (!loop) return NaN;
  const t1 = pointT(loop, '1');
  const t2 = pointT(loop, '2');
  const t3 = pointT(loop, '3');
  const t4 = pointT(loop, '4');
  const mean = (a: number, b: number): number =>
    Number.isFinite(a) && Number.isFinite(b) ? (a + b) / 2 : Number.isFinite(a) ? a : b;
  switch (kind) {
    case 'condenser':
      return mean(t2, t3); // '2' → '3'
    case 'evaporator':
    case 'coldplate':
      return mean(t4, t1); // '4' → '1'
    case 'compressor':
      return t2;
    case 'txv':
    case 'captube':
      return t3;
    case 'cascadehx': {
      const r = loopTempRange(loop);
      return r ? (r.tMin + r.tMax) / 2 : NaN;
    }
  }
}
