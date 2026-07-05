/**
 * Live-physics binding tests (PLAN-v2 §2.6 GATE) — pure mapping over a MOCKED
 * SystemResult and a hand-built graph. No CoolProp, no three.js, no React.
 *
 * Covers:
 *   - segments.ts `classifyEdges`: edge → { loopId, segment } over a single loop
 *     and a cascade, reusing compile.ts's hop-role authority (loopId === the
 *     compressor node id). Invalid/incomplete graphs classify to nothing.
 *   - liveValues.ts `liveEdgeValues`: segment → state-point value mapping
 *     (discharge '2', liquid '3', twoPhase '4', suction '1'), the suction
 *     gradient (TevapOut → T1), pressure (flange P1/P2), mass flow, line drops,
 *     per-loop temperature range, and stale pass-through.
 *   - liveValues.ts `partTint`: condenser '2'→'3', evaporator '4'→'1'.
 */
import { describe, expect, it } from 'vitest';
import type {
  LoopResult,
  StatePoint,
  SystemResult,
} from '../../../engine/types';
import type {
  CompressorData,
  PartEdge,
  PartKind,
  PartNode,
} from '../../../store/graphTypes';
import { defaultPartData } from '../../../store/graphTypes';
import { classifyEdges } from './segments';
import { liveEdgeValues, partTint } from './liveValues';

// ---------------------------------------------------------------------------
// Graph builders
// ---------------------------------------------------------------------------

function node(id: string, kind: PartKind): PartNode {
  return { id, type: kind, position: { x: 0, y: 0 }, data: defaultPartData(kind) };
}

/** Compressor node with an explicit refrigerant (so the loop compiles). */
function compressor(id: string, refrigerant = 'R290'): PartNode {
  const data = { ...(defaultPartData('compressor') as CompressorData), refrigerant };
  return { id, type: 'compressor', position: { x: 0, y: 0 }, data };
}

function edge(
  source: string,
  target: string,
  sourceHandle = 'out',
  targetHandle = 'in',
): PartEdge {
  return {
    id: `e:${source}:${sourceHandle}->${target}:${targetHandle}`,
    source,
    target,
    sourceHandle,
    targetHandle,
  };
}

/** A minimal valid single loop: comp → cond → txv → evap → comp. */
function singleLoopGraph(): { nodes: PartNode[]; edges: PartEdge[]; ids: Record<string, string> } {
  const nodes = [
    compressor('compressor-1'),
    node('condenser-1', 'condenser'),
    node('txv-1', 'txv'),
    node('evaporator-1', 'evaporator'),
  ];
  const edges = [
    edge('compressor-1', 'condenser-1'), // discharge
    edge('condenser-1', 'txv-1'), // liquid
    edge('txv-1', 'evaporator-1'), // twoPhase
    edge('evaporator-1', 'compressor-1'), // suction
  ];
  return {
    nodes,
    edges,
    ids: {
      discharge: edges[0].id,
      liquid: edges[1].id,
      twoPhase: edges[2].id,
      suction: edges[3].id,
    },
  };
}

// ---------------------------------------------------------------------------
// Mocked cycle result
// ---------------------------------------------------------------------------

function sp(id: string, T: number, P: number): StatePoint {
  return { id, label: id, P, T, h: 0, s: 0, rho: 1, quality: null };
}

interface LoopOverrides {
  loopId?: string;
  refrigerant?: string;
  Pe?: number;
  Pc?: number;
  Te?: number;
  suctionSuperheat?: number;
  T1?: number;
  T2?: number;
  T3?: number;
  T4?: number;
  TevapOut?: number;
  massFlow?: number;
  P1?: number;
  P2?: number;
  withLineDrops?: boolean;
}

/** A LoopResult with controllable state-point temperatures for the binding. */
function mockLoop(o: LoopOverrides = {}): LoopResult {
  const Pe = o.Pe ?? 3e5;
  const Pc = o.Pc ?? 15e5;
  const Te = o.Te ?? 260;
  const T1 = o.T1 ?? 270; // suction (Te + SH landing, after suction gain)
  const T2 = o.T2 ?? 360; // discharge (hot)
  const T3 = o.T3 ?? 310; // condenser outlet (subcooled)
  const T4 = o.T4 ?? 258; // evaporator inlet (flash)
  const loop: LoopResult = {
    loopId: o.loopId ?? 'compressor-1',
    refrigerant: o.refrigerant ?? 'R290',
    Pe,
    Pc,
    Te,
    Tc: 315,
    massFlow: o.massFlow ?? 0.02,
    Qevap: 1000,
    Qcond: 1300,
    Wcomp: 300,
    COP: 3.3,
    pressureRatio: Pc / Pe,
    dischargeT: T2,
    suctionSuperheat: o.suctionSuperheat ?? 7,
    subcooling: 5,
    statePoints: [sp('1', T1, Pe), sp('2', T2, Pc), sp('3', T3, Pc), sp('4', T4, Pe)],
    warnings: [],
  };
  if (o.P1 !== undefined) loop.P1 = o.P1;
  if (o.P2 !== undefined) loop.P2 = o.P2;
  if (o.TevapOut !== undefined) loop.TevapOut = o.TevapOut;
  if (o.withLineDrops) {
    loop.lineDrops = { suction: 1000, discharge: 2000, liquid: 500, twoPhase: 300 };
  }
  return loop;
}

function mockResult(loops: LoopResult[], ok = true): SystemResult {
  return {
    ok,
    loops,
    netCapacity: 1000,
    systemCOP: 3.3,
    iterations: 5,
    residual: 1e-9,
    warnings: [],
  };
}

// ===========================================================================
// segments.ts
// ===========================================================================

describe('classifyEdges', () => {
  it('maps each hop of a single loop to its segment, keyed by edge id', () => {
    const { nodes, edges, ids } = singleLoopGraph();
    const seg = classifyEdges(nodes, edges);

    expect(seg[ids.discharge]).toEqual({ loopId: 'compressor-1', segment: 'discharge' });
    expect(seg[ids.liquid]).toEqual({ loopId: 'compressor-1', segment: 'liquid' });
    expect(seg[ids.twoPhase]).toEqual({ loopId: 'compressor-1', segment: 'twoPhase' });
    expect(seg[ids.suction]).toEqual({ loopId: 'compressor-1', segment: 'suction' });
    expect(Object.keys(seg)).toHaveLength(4);
  });

  it('uses the compressor node id as loopId (matches LoopResult.loopId)', () => {
    const nodes = [
      compressor('compressor-7'),
      node('condenser-1', 'condenser'),
      node('captube-1', 'captube'),
      node('coldplate-1', 'coldplate'),
    ];
    const edges = [
      edge('compressor-7', 'condenser-1'),
      edge('condenser-1', 'captube-1'),
      edge('captube-1', 'coldplate-1'),
      edge('coldplate-1', 'compressor-7'),
    ];
    const seg = classifyEdges(nodes, edges);
    for (const es of Object.values(seg)) expect(es.loopId).toBe('compressor-7');
    // cap tube is an expansion device too — liquid feeds it, twoPhase leaves it.
    expect(seg[edges[1].id].segment).toBe('liquid');
    expect(seg[edges[2].id].segment).toBe('twoPhase');
  });

  it('returns an empty map for a graph that does not compile', () => {
    // Missing expansion device → compileGraph returns spec: null.
    const nodes = [
      compressor('compressor-1'),
      node('condenser-1', 'condenser'),
      node('evaporator-1', 'evaporator'),
    ];
    const edges = [
      edge('compressor-1', 'condenser-1'),
      edge('condenser-1', 'evaporator-1'),
      edge('evaporator-1', 'compressor-1'),
    ];
    expect(classifyEdges(nodes, edges)).toEqual({});
  });

  it('does not classify a dangling edge not on any loop', () => {
    const { nodes, edges } = singleLoopGraph();
    const orphan = node('condenser-9', 'condenser');
    // orphan condenser connected off the compressor's (already used) out handle
    // would branch — instead wire a stray edge between two orphan nodes.
    const orphan2 = node('txv-9', 'txv');
    const stray = edge('condenser-9', 'txv-9');
    const seg = classifyEdges([...nodes, orphan, orphan2], [...edges, stray]);
    expect(seg[stray.id]).toBeUndefined();
    expect(Object.keys(seg)).toHaveLength(4);
  });

  it('classifies a cascade: two loops through one HX, each hop tagged to its compressor', () => {
    // Low stage: comp-lo → hx(hot) → txv-lo → evap → comp-lo
    // High stage: comp-hi → cond → txv-hi → hx(cold) → comp-hi
    const nodes = [
      compressor('compressor-lo'),
      compressor('compressor-hi', 'R507A'),
      node('cascadehx-1', 'cascadehx'),
      node('txv-lo', 'txv'),
      node('evaporator-1', 'evaporator'),
      node('condenser-1', 'condenser'),
      node('txv-hi', 'txv'),
    ];
    const edges = [
      // low stage
      edge('compressor-lo', 'cascadehx-1', 'out', 'hot-in'), // discharge (lo)
      edge('cascadehx-1', 'txv-lo', 'hot-out', 'in'), // liquid (lo)
      edge('txv-lo', 'evaporator-1'), // twoPhase (lo)
      edge('evaporator-1', 'compressor-lo'), // suction (lo)
      // high stage
      edge('compressor-hi', 'condenser-1'), // discharge (hi)
      edge('condenser-1', 'txv-hi'), // liquid (hi)
      edge('txv-hi', 'cascadehx-1', 'out', 'cold-in'), // twoPhase (hi)
      edge('cascadehx-1', 'compressor-hi', 'cold-out', 'in'), // suction (hi)
    ];
    const seg = classifyEdges(nodes, edges);

    expect(seg[edges[0].id]).toEqual({ loopId: 'compressor-lo', segment: 'discharge' });
    expect(seg[edges[1].id]).toEqual({ loopId: 'compressor-lo', segment: 'liquid' });
    expect(seg[edges[2].id]).toEqual({ loopId: 'compressor-lo', segment: 'twoPhase' });
    expect(seg[edges[3].id]).toEqual({ loopId: 'compressor-lo', segment: 'suction' });

    expect(seg[edges[4].id]).toEqual({ loopId: 'compressor-hi', segment: 'discharge' });
    expect(seg[edges[5].id]).toEqual({ loopId: 'compressor-hi', segment: 'liquid' });
    expect(seg[edges[6].id]).toEqual({ loopId: 'compressor-hi', segment: 'twoPhase' });
    expect(seg[edges[7].id]).toEqual({ loopId: 'compressor-hi', segment: 'suction' });
    expect(Object.keys(seg)).toHaveLength(8);
  });
});

// ===========================================================================
// liveValues.ts — liveEdgeValues
// ===========================================================================

describe('liveEdgeValues', () => {
  const { nodes, edges, ids } = singleLoopGraph();
  const edgeSegments = classifyEdges(nodes, edges);

  it('maps each segment to its named state point (2/3/4/1)', () => {
    const loop = mockLoop({ T1: 270, T2: 360, T3: 310, T4: 258 });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);

    expect(segments[ids.discharge].tPoint).toBe(360); // '2'
    expect(segments[ids.liquid].tPoint).toBe(310); // '3'
    expect(segments[ids.twoPhase].tPoint).toBe(258); // '4'
    expect(segments[ids.suction].tPoint).toBe(270); // '1'
  });

  it('paints the suction line as a gradient TevapOut → T1', () => {
    // Real engine contract: suctionSuperheat = T1 − Te (flange superheat), so
    // Te + suctionSuperheat is algebraically T1 — the true evaporator outlet
    // must come from LoopResult.TevapOut. Here a 4 K suction heat gain
    // separates them: TevapOut = 259, T1 = 263.
    const loop = mockLoop({ Te: 251, T1: 263, suctionSuperheat: 263 - 251, TevapOut: 259 });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    const suc = segments[ids.suction];
    expect(suc.tStart).toBe(259); // TevapOut (real evaporator outlet)
    expect(suc.tEnd).toBe(263); // state 1 (after the suction heat gain)
    expect(suc.tEnd - suc.tStart).toBeGreaterThan(3); // a real painted span
  });

  it('regression: never reconstructs the outlet as Te + suctionSuperheat (≡ T1)', () => {
    // A LoopResult that honors the report.ts invariant (SH = T1 − Te) but has
    // no TevapOut (v1 / no-lines solve): the outlet genuinely IS state 1, so
    // the gradient is flat at T1 — NOT at Te + SH interpreted as an outlet.
    const flat = mockLoop({ Te: 251, T1: 263, suctionSuperheat: 12 });
    const flatSeg = liveEdgeValues(mockResult([flat]), edgeSegments, false).segments[ids.suction];
    expect(flatSeg.tStart).toBe(263);
    expect(flatSeg.tEnd).toBe(263);

    // With lines active the engine exports TevapOut; the same invariant-true
    // loop must now paint the TevapOut → T1 span instead of collapsing to T1.
    const gained = mockLoop({ Te: 251, T1: 263, suctionSuperheat: 12, TevapOut: 259 });
    const seg = liveEdgeValues(mockResult([gained]), edgeSegments, false).segments[ids.suction];
    expect(seg.tStart).not.toBe(seg.tEnd);
    expect(seg.tStart).toBe(259);
  });

  it('paints discharge/liquid/twoPhase as flat gradients at their state', () => {
    const loop = mockLoop({ T2: 360, T3: 310, T4: 258 });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    expect(segments[ids.discharge]).toMatchObject({ tStart: 360, tEnd: 360 });
    expect(segments[ids.liquid]).toMatchObject({ tStart: 310, tEnd: 310 });
    expect(segments[ids.twoPhase]).toMatchObject({ tStart: 258, tEnd: 258 });
  });

  it('reports segment pressure, preferring flange P1/P2 when present', () => {
    const loop = mockLoop({ Pe: 3e5, Pc: 15e5, P1: 2.9e5, P2: 15.2e5 });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    expect(segments[ids.discharge].pressure).toBe(15.2e5); // P2
    expect(segments[ids.suction].pressure).toBe(2.9e5); // P1
    expect(segments[ids.liquid].pressure).toBe(15e5); // Pc
    expect(segments[ids.twoPhase].pressure).toBe(3e5); // Pe
  });

  it('falls back to Pe/Pc when no flange pressures were reported', () => {
    const loop = mockLoop({ Pe: 3e5, Pc: 15e5 }); // no P1/P2
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    expect(segments[ids.discharge].pressure).toBe(15e5);
    expect(segments[ids.suction].pressure).toBe(3e5);
  });

  it('carries mass flow and per-segment line drops onto every edge', () => {
    const loop = mockLoop({ massFlow: 0.031, withLineDrops: true });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    for (const s of Object.values(segments)) expect(s.massFlow).toBe(0.031);
    expect(segments[ids.suction].pressureDrop).toBe(1000);
    expect(segments[ids.discharge].pressureDrop).toBe(2000);
    expect(segments[ids.liquid].pressureDrop).toBe(500);
    expect(segments[ids.twoPhase].pressureDrop).toBe(300);
  });

  it('omits pressureDrop when the solve reported no line drops', () => {
    const loop = mockLoop({ withLineDrops: false });
    const { segments } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    expect(segments[ids.suction].pressureDrop).toBeUndefined();
  });

  it('computes a per-loop temperature range spanning all state points', () => {
    const loop = mockLoop({ Te: 260, suctionSuperheat: 7, T1: 270, T2: 360, T3: 310, T4: 258 });
    const { ranges } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    // min over {T1,T2,T3,T4, evap outlet (= T1 without TevapOut)} = T4 258; max = T2 360
    expect(ranges['compressor-1']).toEqual({ tMin: 258, tMax: 360 });
  });

  it('includes TevapOut in the per-loop range when it extends the span', () => {
    const loop = mockLoop({ T1: 270, T2: 360, T3: 310, T4: 258, TevapOut: 255 });
    const { ranges } = liveEdgeValues(mockResult([loop]), edgeSegments, false);
    expect(ranges['compressor-1']).toEqual({ tMin: 255, tMax: 360 });
  });

  it('passes cycleStale straight through', () => {
    const loop = mockLoop();
    expect(liveEdgeValues(mockResult([loop]), edgeSegments, true).stale).toBe(true);
    expect(liveEdgeValues(mockResult([loop]), edgeSegments, false).stale).toBe(false);
  });

  it('emits nothing for a null or failed result', () => {
    expect(liveEdgeValues(null, edgeSegments, false).segments).toEqual({});
    const failed = mockResult([], false);
    failed.error = 'no convergence';
    expect(liveEdgeValues(failed, edgeSegments, false).segments).toEqual({});
  });

  it('skips edges whose loop is absent from the result', () => {
    const otherLoop = mockLoop({ loopId: 'compressor-other' });
    const { segments } = liveEdgeValues(mockResult([otherLoop]), edgeSegments, false);
    expect(segments).toEqual({}); // none of the single-loop edges belong to compressor-other
  });
});

// ===========================================================================
// liveValues.ts — partTint
// ===========================================================================

describe('partTint', () => {
  const loop = mockLoop({ T1: 270, T2: 360, T3: 310, T4: 258 });

  it('tints the condenser at the mean of discharge (2) and outlet (3)', () => {
    expect(partTint('condenser', loop)).toBe((360 + 310) / 2);
  });

  it('tints the evaporator/cold plate at the mean of inlet (4) and outlet (1)', () => {
    expect(partTint('evaporator', loop)).toBe((258 + 270) / 2);
    expect(partTint('coldplate', loop)).toBe((258 + 270) / 2);
  });

  it('tints the compressor at the discharge state, expansion at the liquid state', () => {
    expect(partTint('compressor', loop)).toBe(360); // '2'
    expect(partTint('txv', loop)).toBe(310); // '3'
    expect(partTint('captube', loop)).toBe(310); // '3'
  });

  it('returns NaN when the part has no solved loop', () => {
    expect(Number.isNaN(partTint('condenser', undefined))).toBe(true);
  });
});
