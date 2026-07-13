import { describe, expect, it } from 'vitest';
import { compileGraph, compileGraphWithTrace } from './compile';
import {
  defaultPartData,
  type PartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from '../../store/graphTypes';
import type { LineSpec } from '../../engine/types';

// ---------------------------------------------------------------------------
// Fixture helpers
// ---------------------------------------------------------------------------

function part(kind: PartKind, id: string, patch?: Partial<PartData>): PartNode {
  return {
    id,
    type: kind,
    position: { x: 0, y: 0 },
    data: { ...defaultPartData(kind), ...(patch ?? {}) } as PartData,
  };
}

function edge(
  source: string,
  sourceHandle: string,
  target: string,
  targetHandle: string,
): PartEdge {
  return {
    id: `e-${source}:${sourceHandle}->${target}:${targetHandle}`,
    source,
    sourceHandle,
    target,
    targetHandle,
  };
}

/** compressor → condenser → txv → coldplate → compressor */
function singleStageFixture() {
  const nodes = [
    part('compressor', 'compressor-1', { refrigerant: 'R290' }),
    part('condenser', 'condenser-1'),
    part('txv', 'txv-1'),
    part('coldplate', 'coldplate-1', { Q: 400, linkedToPlateLab: false }),
  ];
  const edges = [
    edge('compressor-1', 'out', 'condenser-1', 'in'),
    edge('condenser-1', 'out', 'txv-1', 'in'),
    edge('txv-1', 'out', 'coldplate-1', 'in'),
    edge('coldplate-1', 'out', 'compressor-1', 'in'),
  ];
  return { nodes, edges };
}

/**
 * Low stage:  compressor-1 → hx.hot → txv-1 → coldplate-1 → compressor-1
 * High stage: compressor-2 → condenser-1 → txv-2 → hx.cold → compressor-2
 */
function cascadeFixture() {
  const nodes = [
    part('compressor', 'compressor-1', { refrigerant: 'R23' }),
    part('compressor', 'compressor-2', { refrigerant: 'R290' }),
    part('condenser', 'condenser-1'),
    part('txv', 'txv-1', { superheat: 5 }),
    part('txv', 'txv-2', { superheat: 8 }),
    part('coldplate', 'coldplate-1', { Q: 400, linkedToPlateLab: false }),
    part('cascadehx', 'cascadehx-1', { UA: 80 }),
  ];
  const edges = [
    // low stage
    edge('compressor-1', 'out', 'cascadehx-1', 'hot-in'),
    edge('cascadehx-1', 'hot-out', 'txv-1', 'in'),
    edge('txv-1', 'out', 'coldplate-1', 'in'),
    edge('coldplate-1', 'out', 'compressor-1', 'in'),
    // high stage
    edge('compressor-2', 'out', 'condenser-1', 'in'),
    edge('condenser-1', 'out', 'txv-2', 'in'),
    edge('txv-2', 'out', 'cascadehx-1', 'cold-in'),
    edge('cascadehx-1', 'cold-out', 'compressor-2', 'in'),
  ];
  return { nodes, edges };
}

// ---------------------------------------------------------------------------
// Valid systems
// ---------------------------------------------------------------------------

describe('compileGraph — valid single stage', () => {
  it('compiles compressor → condenser → txv → coldplate into a single-stage spec', () => {
    const { nodes, edges } = singleStageFixture();
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec).not.toBeNull();
    expect(spec!.kind).toBe('single');
    expect(spec!.loops).toHaveLength(1);
    expect(spec!.cascadeHX).toBeUndefined();

    const loop = spec!.loops[0];
    expect(loop.id).toBe('compressor-1');
    expect(loop.refrigerant).toBe('R290');
    // condenser params verbatim (defaults from graphTypes)
    expect(loop.condenser).toEqual({
      UA: 120,
      mediumInletT: 298.15,
      mediumFlowCapacity: 500,
      subcooling: 3,
    });
    // coldplate → imposedLoad
    expect(loop.evaporator).toEqual({ mode: 'imposedLoad', Q: 400 });
    // txv → fixed superheat
    expect(loop.expansion).toEqual({ kind: 'txv', superheat: 7 });
    // compressor params verbatim
    expect(loop.compressor).toEqual({
      displacement: 12e-6,
      speed: 2900 / 60,
      etaVolumetric: 0.88,
      etaVolSlope: 0.02,
      etaIsentropic: 0.65,
      heatLossFraction: 0.1,
    });
  });

  it('maps evaporator to thermal mode and captube to a captube expansion', () => {
    const nodes = [
      part('compressor', 'compressor-1', { refrigerant: 'R134a' }),
      part('condenser', 'condenser-1', { mediumFlowCapacity: Number.POSITIVE_INFINITY }),
      part('captube', 'captube-1', { diameter: 1.1e-3, length: 3.2 }),
      part('evaporator', 'evaporator-1', { UA: 200, mediumInletT: 290.15, mediumFlowCapacity: 350 }),
    ];
    const edges = [
      edge('compressor-1', 'out', 'condenser-1', 'in'),
      edge('condenser-1', 'out', 'captube-1', 'in'),
      edge('captube-1', 'out', 'evaporator-1', 'in'),
      edge('evaporator-1', 'out', 'compressor-1', 'in'),
    ];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec!.kind).toBe('single');
    const loop = spec!.loops[0];
    expect(loop.expansion).toEqual({ kind: 'captube', diameter: 1.1e-3, length: 3.2 });
    expect(loop.evaporator).toEqual({
      mode: 'thermal',
      UA: 200,
      mediumInletT: 290.15,
      mediumFlowCapacity: 350,
    });
    // Infinity reservoir preserved verbatim
    expect(loop.condenser!.mediumFlowCapacity).toBe(Number.POSITIVE_INFINITY);
  });

  it('returns the spec with warning-level errors when orphan parts are present', () => {
    const { nodes, edges } = singleStageFixture();
    nodes.push(part('evaporator', 'evaporator-9'));
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).not.toBeNull();
    expect(spec!.kind).toBe('single');
    expect(errors).toHaveLength(1);
    expect(errors[0]).toMatch(/Unused part/i);
    expect(errors[0]).toMatch(/Evaporator 9/);
  });
});

describe('compileGraph trace', () => {
  it('emits all four edge roles from the authoritative classified walk', () => {
    const { nodes, edges } = singleStageFixture();
    const { output, trace } = compileGraphWithTrace(nodes, edges);

    expect(output.spec?.kind).toBe('single');
    expect(trace.edgeSegments).toEqual({
      'e-compressor-1:out->condenser-1:in': {
        loopId: 'compressor-1',
        segment: 'discharge',
      },
      'e-condenser-1:out->txv-1:in': { loopId: 'compressor-1', segment: 'liquid' },
      'e-txv-1:out->coldplate-1:in': { loopId: 'compressor-1', segment: 'twoPhase' },
      'e-coldplate-1:out->compressor-1:in': { loopId: 'compressor-1', segment: 'suction' },
    });
  });

  it('keeps the public output shape unchanged and emits no partial trace on failure', () => {
    const { nodes, edges } = singleStageFixture();
    expect(Object.keys(compileGraph(nodes, edges)).sort()).toEqual(['errors', 'spec']);

    const failed = compileGraphWithTrace(nodes, edges.slice(0, -1));
    expect(failed.output.spec).toBeNull();
    expect(failed.trace.edgeSegments).toEqual({});
  });
});

describe('compileGraph — valid cascade', () => {
  it('compiles two loops sharing one cascade HX into [low, high]', () => {
    const { nodes, edges } = cascadeFixture();
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec).not.toBeNull();
    expect(spec!.kind).toBe('cascade');
    expect(spec!.loops).toHaveLength(2);
    expect(spec!.cascadeHX).toEqual({ UA: 80 });

    const [low, high] = spec!.loops;
    // low stage: no condenser, has the cold-plate load, R23
    expect(low.id).toBe('compressor-1');
    expect(low.refrigerant).toBe('R23');
    expect(low.condenser).toBeUndefined();
    expect(low.evaporator).toEqual({ mode: 'imposedLoad', Q: 400 });
    expect(low.expansion).toEqual({ kind: 'txv', superheat: 5 });
    // high stage: has condenser, no evaporator, R290
    expect(high.id).toBe('compressor-2');
    expect(high.refrigerant).toBe('R290');
    expect(high.condenser).toBeDefined();
    expect(high.evaporator).toBeUndefined();
    expect(high.expansion).toEqual({ kind: 'txv', superheat: 8 });
  });
});

// ---------------------------------------------------------------------------
// Routed line specs on edges (v2)
// ---------------------------------------------------------------------------

describe('compileGraph — routed line specs (v2)', () => {
  /** Distinct, recognizable line specs keyed by developed length. */
  function line(length: number, extra?: Partial<LineSpec>): LineSpec {
    return { length, innerDiameter: 7.899e-3, bendCount: 2, ...extra };
  }
  /** Attach a line spec to the edge from source:handle to target:handle. */
  function withLine(edges: PartEdge[], source: string, target: string, l: LineSpec): void {
    const e = edges.find((x) => x.source === source && x.target === target);
    e!.data = { line: l };
  }

  it('assigns LoopSpec.lines from edge.data.line by segment role (single stage)', () => {
    const { nodes, edges } = singleStageFixture();
    const discharge = line(0.8);
    const liquid = line(2.5);
    const twoPhase = line(0.4);
    const suction = line(1.6, { totalBendAngle: Math.PI, heatGain: 12 });
    withLine(edges, 'compressor-1', 'condenser-1', discharge);
    withLine(edges, 'condenser-1', 'txv-1', liquid);
    withLine(edges, 'txv-1', 'coldplate-1', twoPhase);
    withLine(edges, 'coldplate-1', 'compressor-1', suction);

    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec!.loops[0].lines).toEqual({ suction, discharge, liquid, twoPhase });
  });

  it('cascade: the compressor → cascade HX hot-side hop is the low-stage discharge line', () => {
    const { nodes, edges } = cascadeFixture();
    const lowDischarge = line(0.5);
    const lowLiquid = line(1.2);
    const highTwoPhase = line(0.3);
    const highSuction = line(0.9);
    // low stage: comp-1 → hx hot (discharge), hx hot-out → txv-1 (liquid)
    withLine(edges, 'compressor-1', 'cascadehx-1', lowDischarge);
    withLine(edges, 'cascadehx-1', 'txv-1', lowLiquid);
    // high stage: txv-2 → hx cold (twoPhase), hx cold-out → comp-2 (suction)
    withLine(edges, 'txv-2', 'cascadehx-1', highTwoPhase);
    // the cold-out → compressor-2 edge shares source 'cascadehx-1' with the
    // hot-out → txv-1 edge, so match on the handle explicitly
    const suctionEdge = edges.find(
      (e) => e.source === 'cascadehx-1' && e.sourceHandle === 'cold-out',
    );
    suctionEdge!.data = { line: highSuction };

    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    const [low, high] = spec!.loops;
    expect(low.lines).toEqual({ discharge: lowDischarge, liquid: lowLiquid });
    expect(high.lines).toEqual({ twoPhase: highTwoPhase, suction: highSuction });
  });

  it('deep-copies LineSpec.segments per role (M11.1)', () => {
    const { nodes, edges } = singleStageFixture();
    const suction = line(1.6, {
      totalBendAngle: Math.PI / 2,
      segments: [
        { length: 1.0, innerDiameter: 7.899e-3, bendCount: 2, totalBendAngle: Math.PI / 2 },
        { length: 0.6, innerDiameter: 7.899e-3, bendCount: 0, totalBendAngle: 0 },
      ],
    });
    withLine(edges, 'coldplate-1', 'compressor-1', suction);

    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    const compiled = spec!.loops[0].lines!.suction!;
    expect(compiled.segments).toEqual(suction.segments);
    // Known-fields deep copy — mutating the graph edge must not reach the spec.
    expect(compiled.segments).not.toBe(suction.segments);
    expect(compiled.segments![0]).not.toBe(suction.segments![0]);
  });

  it('edges without line data leave LoopSpec.lines (or the segment) absent', () => {
    // no lines at all → the field itself is absent (engine v1 path, byte-identical)
    const bare = singleStageFixture();
    const { spec: bareSpec, errors: bareErrors } = compileGraph(bare.nodes, bare.edges);
    expect(bareErrors).toEqual([]);
    expect(bareSpec!.loops[0].lines).toBeUndefined();
    expect('lines' in bareSpec!.loops[0]).toBe(false);

    // one lined hop → only that segment key is present
    const partial = singleStageFixture();
    const suction = line(3.1);
    withLine(partial.edges, 'coldplate-1', 'compressor-1', suction);
    const { spec, errors } = compileGraph(partial.nodes, partial.edges);
    expect(errors).toEqual([]);
    expect(spec!.loops[0].lines).toEqual({ suction });
  });
});

// ---------------------------------------------------------------------------
// Broken graphs
// ---------------------------------------------------------------------------

describe('compileGraph — broken graphs', () => {
  it('empty canvas → spec null with a helpful message', () => {
    const { spec, errors } = compileGraph([], []);
    expect(spec).toBeNull();
    expect(errors).toHaveLength(1);
    expect(errors[0]).toMatch(/canvas is empty/i);
  });

  it('no compressor → error naming the missing part and counting parts present', () => {
    const nodes = [
      part('condenser', 'condenser-1'),
      part('condenser', 'condenser-2'),
      part('txv', 'txv-1'),
    ];
    const { spec, errors } = compileGraph(nodes, []);
    expect(spec).toBeNull();
    expect(errors).toHaveLength(1);
    expect(errors[0]).toMatch(/No compressor/i);
    expect(errors[0]).toContain('2 × Condenser');
    expect(errors[0]).toContain('1 × TXV');
  });

  it('unconnected compressor discharge → specific error', () => {
    const nodes = [part('compressor', 'compressor-1'), part('condenser', 'condenser-1')];
    const { spec, errors } = compileGraph(nodes, []);
    expect(spec).toBeNull();
    expect(errors.some((e) => /Compressor 1 discharge line is not connected/.test(e))).toBe(true);
  });

  it('dangling chain (condenser outlet unconnected) → specific error', () => {
    const nodes = [part('compressor', 'compressor-1'), part('condenser', 'condenser-1')];
    const edges = [edge('compressor-1', 'out', 'condenser-1', 'in')];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /Condenser 1 outlet is not connected/.test(e))).toBe(true);
  });

  it('cascade HX hot side fed by a condenser → specific error', () => {
    const nodes = [
      part('compressor', 'compressor-1'),
      part('condenser', 'condenser-1'),
      part('txv', 'txv-1'),
      part('evaporator', 'evaporator-1'),
      part('cascadehx', 'cascadehx-1'),
    ];
    const edges = [
      edge('compressor-1', 'out', 'condenser-1', 'in'),
      edge('condenser-1', 'out', 'cascadehx-1', 'hot-in'),
      edge('cascadehx-1', 'hot-out', 'txv-1', 'in'),
      edge('txv-1', 'out', 'evaporator-1', 'in'),
      edge('evaporator-1', 'out', 'compressor-1', 'in'),
    ];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /Cascade HX hot side must be fed by a compressor/.test(e))).toBe(
      true,
    );
  });

  it('missing expansion device → specific error', () => {
    const nodes = [
      part('compressor', 'compressor-1'),
      part('condenser', 'condenser-1'),
      part('evaporator', 'evaporator-1'),
    ];
    const edges = [
      edge('compressor-1', 'out', 'condenser-1', 'in'),
      edge('condenser-1', 'out', 'evaporator-1', 'in'),
      edge('evaporator-1', 'out', 'compressor-1', 'in'),
    ];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /no expansion device/i.test(e))).toBe(true);
  });

  it('two expansion devices in one loop → specific error', () => {
    const nodes = [
      part('compressor', 'compressor-1'),
      part('condenser', 'condenser-1'),
      part('txv', 'txv-1'),
      part('captube', 'captube-1'),
      part('coldplate', 'coldplate-1'),
    ];
    const edges = [
      edge('compressor-1', 'out', 'condenser-1', 'in'),
      edge('condenser-1', 'out', 'txv-1', 'in'),
      edge('txv-1', 'out', 'captube-1', 'in'),
      edge('captube-1', 'out', 'coldplate-1', 'in'),
      edge('coldplate-1', 'out', 'compressor-1', 'in'),
    ];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /2 expansion devices/.test(e) && /exactly one/.test(e))).toBe(true);
  });

  it('two loops sharing one circuit → specific error', () => {
    const { nodes, edges } = singleStageFixture();
    nodes.push(part('compressor', 'compressor-2'));
    // second compressor discharging into the same condenser inlet
    edges.push(edge('compressor-2', 'out', 'condenser-1', 'in'));
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /share the same refrigerant circuit/i.test(e))).toBe(true);
  });

  it('cascade with only the low stage → spec null, names the missing high stage', () => {
    const { nodes, edges } = cascadeFixture();
    // drop the entire high stage
    const highIds = new Set(['compressor-2', 'condenser-1', 'txv-2']);
    const n2 = nodes.filter((n) => !highIds.has(n.id));
    const e2 = edges.filter((e) => !highIds.has(e.source) && !highIds.has(e.target));
    const { spec, errors } = compileGraph(n2, e2);
    expect(spec).toBeNull();
    expect(errors.some((e) => /cold side is not part of any loop/i.test(e))).toBe(true);
    expect(errors.some((e) => /high-stage/i.test(e))).toBe(true);
  });

  it('parts plumbed in the wrong order → specific error', () => {
    // compressor → txv → condenser → coldplate → compressor
    const nodes = [
      part('compressor', 'compressor-1'),
      part('txv', 'txv-1'),
      part('condenser', 'condenser-1'),
      part('coldplate', 'coldplate-1'),
    ];
    const edges = [
      edge('compressor-1', 'out', 'txv-1', 'in'),
      edge('txv-1', 'out', 'condenser-1', 'in'),
      edge('condenser-1', 'out', 'coldplate-1', 'in'),
      edge('coldplate-1', 'out', 'compressor-1', 'in'),
    ];
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /wrong order/i.test(e))).toBe(true);
  });

  it('three compressor loops → unsupported system error', () => {
    const nodes: PartNode[] = [];
    const edges: PartEdge[] = [];
    for (let i = 1; i <= 3; i++) {
      nodes.push(
        part('compressor', `compressor-${i}`),
        part('condenser', `condenser-${i}`),
        part('txv', `txv-${i}`),
        part('coldplate', `coldplate-${i}`),
      );
      edges.push(
        edge(`compressor-${i}`, 'out', `condenser-${i}`, 'in'),
        edge(`condenser-${i}`, 'out', `txv-${i}`, 'in'),
        edge(`txv-${i}`, 'out', `coldplate-${i}`, 'in'),
        edge(`coldplate-${i}`, 'out', `compressor-${i}`, 'in'),
      );
    }
    const { spec, errors } = compileGraph(nodes, edges);
    expect(spec).toBeNull();
    expect(errors.some((e) => /found 3 compressor loops/i.test(e))).toBe(true);
  });

  it('two loops on two different cascade HXs → specific error', () => {
    const { nodes, edges } = cascadeFixture();
    // give the high stage its own HX
    nodes.push(part('cascadehx', 'cascadehx-2'));
    const e2 = edges.map((e) => {
      if (e.target === 'cascadehx-1' && e.targetHandle === 'cold-in') {
        return edge(e.source, e.sourceHandle!, 'cascadehx-2', 'cold-in');
      }
      if (e.source === 'cascadehx-1' && e.sourceHandle === 'cold-out') {
        return edge('cascadehx-2', 'cold-out', e.target, e.targetHandle!);
      }
      return e;
    });
    const { spec, errors } = compileGraph(nodes, e2);
    expect(spec).toBeNull();
    expect(errors.some((e) => /different cascade HXs/i.test(e))).toBe(true);
  });
});

describe('commanded charge (E4/P3 M2)', () => {
  it('compiles the compressor refrigerantCharge (grams) onto the loop in kg, iff > 0', () => {
    const { nodes, edges } = singleStageFixture();
    (nodes[0].data as Record<string, unknown>).refrigerantCharge = 250;
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec!.loops[0].refrigerantCharge).toBe(0.25);
  });

  it('absent or non-positive node charge leaves the spec key absent', () => {
    const base = singleStageFixture();
    const r1 = compileGraph(base.nodes, base.edges);
    expect('refrigerantCharge' in r1.spec!.loops[0]).toBe(false);

    const zero = singleStageFixture();
    (zero.nodes[0].data as Record<string, unknown>).refrigerantCharge = 0;
    const r2 = compileGraph(zero.nodes, zero.edges);
    expect('refrigerantCharge' in r2.spec!.loops[0]).toBe(false);
  });
});

describe('flooded cycle exit (E4/P4)', () => {
  it('coldplate flooded: true rides the imposedLoad evaporator spec', () => {
    const { nodes, edges } = singleStageFixture();
    (nodes[3].data as Record<string, unknown>).flooded = true;
    const { spec, errors } = compileGraph(nodes, edges);
    expect(errors).toEqual([]);
    expect(spec!.loops[0].evaporator).toEqual({ mode: 'imposedLoad', Q: 400, flooded: true });
  });

  it('absent / false / junk flooded leaves the spec key absent (canonical-absent)', () => {
    const base = singleStageFixture();
    const r1 = compileGraph(base.nodes, base.edges);
    expect('flooded' in r1.spec!.loops[0].evaporator!).toBe(false);

    const off = singleStageFixture();
    (off.nodes[3].data as Record<string, unknown>).flooded = false;
    const r2 = compileGraph(off.nodes, off.edges);
    expect('flooded' in r2.spec!.loops[0].evaporator!).toBe(false);

    const junk = singleStageFixture();
    (junk.nodes[3].data as Record<string, unknown>).flooded = 1;
    const r3 = compileGraph(junk.nodes, junk.edges);
    expect('flooded' in r3.spec!.loops[0].evaporator!).toBe(false);
  });
});
