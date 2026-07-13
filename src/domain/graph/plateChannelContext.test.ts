import { describe, expect, it } from 'vitest';
import type { LoopResult, SystemResult } from '../../engine/types';
import { demos } from '../../store/demos';
import {
  defaultPartData,
  type PartData,
  type PartEdge,
  type PartKind,
  type PartNode,
} from '../../store/graphTypes';
import { selectPlateChannelCycleContext } from './plateChannelContext';

function loop(loopId: string, Qevap: number): LoopResult {
  return {
    loopId,
    refrigerant: 'R290',
    Pe: 0,
    Pc: 0,
    Te: 0,
    Tc: 0,
    massFlow: 0,
    Qevap,
    Qcond: 0,
    Wcomp: 0,
    COP: 0,
    pressureRatio: 0,
    dischargeT: 0,
    suctionSuperheat: 0,
    subcooling: 0,
    statePoints: [],
    warnings: [],
  };
}

function solved(loops: LoopResult[]): SystemResult {
  return {
    ok: true,
    loops,
    netCapacity: loops[0]?.Qevap ?? 0,
    systemCOP: 0,
    iterations: 0,
    residual: 0,
    warnings: [],
  };
}

function part(kind: PartKind, id: string, patch?: Partial<PartData>): PartNode {
  return {
    id,
    type: kind,
    position: { x: 0, y: 0 },
    data: { ...defaultPartData(kind), ...(patch ?? {}) } as PartData,
  };
}

function edge(source: string, target: string): PartEdge {
  return {
    id: `e-${source}-${target}`,
    source,
    sourceHandle: 'out',
    target,
    targetHandle: 'in',
  };
}

function cascadeDemo() {
  const demo = demos.find((candidate) => candidate.id === 'cascade-minus45-400w');
  if (!demo) throw new Error('cascade demo fixture missing');
  return demo;
}

const cascadeResult = () =>
  solved([loop('demo2-comp-lo', 400), loop('demo2-comp-hi', 434.25)]);

describe('selectPlateChannelCycleContext', () => {
  it('binds the shipped cascade demo low loop to its 6 K TXV, not the first 5 K TXV node', () => {
    const demo = cascadeDemo();
    expect(demo.nodes.find((node) => node.data.kind === 'txv')?.id).toBe('demo2-txv-hi');

    expect(selectPlateChannelCycleContext(demo.nodes, demo.edges, cascadeResult())).toEqual({
      loopId: 'demo2-comp-lo',
      loopQevap: 400,
      txvSuperheat: 6,
    });
  });

  it('is invariant to node and edge array order', () => {
    const demo = cascadeDemo();
    expect(
      selectPlateChannelCycleContext(
        [...demo.nodes].reverse(),
        [...demo.edges].reverse(),
        cascadeResult(),
      ),
    ).toEqual({ loopId: 'demo2-comp-lo', loopQevap: 400, txvSuperheat: 6 });
  });

  it('does not borrow a sibling TXV when the coupled cascade loop uses a capillary tube', () => {
    const demo = cascadeDemo();
    const nodes = demo.nodes.map((node): PartNode =>
      node.id === 'demo2-txv-lo'
        ? {
            ...node,
            type: 'captube',
            data: { kind: 'captube', diameter: 1.3e-3, length: 2.5 },
          }
        : node,
    );

    expect(selectPlateChannelCycleContext(nodes, demo.edges, cascadeResult())).toEqual({
      loopId: 'demo2-comp-lo',
      loopQevap: 400,
      txvSuperheat: null,
    });
  });

  it('ignores an orphan TXV ahead of a single-stage capillary-tube circuit', () => {
    const nodes = [
      part('txv', 'orphan-txv', { superheat: 99 }),
      part('compressor', 'compressor-1'),
      part('condenser', 'condenser-1'),
      part('captube', 'captube-1'),
      part('coldplate', 'coldplate-1'),
    ];
    const edges = [
      edge('compressor-1', 'condenser-1'),
      edge('condenser-1', 'captube-1'),
      edge('captube-1', 'coldplate-1'),
      edge('coldplate-1', 'compressor-1'),
    ];

    expect(
      selectPlateChannelCycleContext(nodes, edges, solved([loop('compressor-1', 275)])),
    ).toEqual({ loopId: 'compressor-1', loopQevap: 275, txvSuperheat: null });
  });

  it('keeps the solved-loop duty context when the current graph is invalid or unmatched', () => {
    const demo = cascadeDemo();
    expect(
      selectPlateChannelCycleContext(demo.nodes, demo.edges.slice(1), cascadeResult()),
    ).toEqual({ loopId: 'demo2-comp-lo', loopQevap: 400, txvSuperheat: null });

    expect(
      selectPlateChannelCycleContext(
        demo.nodes,
        demo.edges,
        solved([loop('retired-compressor', 123)]),
      ),
    ).toEqual({ loopId: 'retired-compressor', loopQevap: 123, txvSuperheat: null });
  });

  it('has no context without a successful non-empty cycle result', () => {
    const demo = cascadeDemo();
    expect(selectPlateChannelCycleContext(demo.nodes, demo.edges, null)).toBeNull();
    expect(
      selectPlateChannelCycleContext(demo.nodes, demo.edges, { ...solved([]), ok: false }),
    ).toBeNull();
    expect(selectPlateChannelCycleContext(demo.nodes, demo.edges, solved([]))).toBeNull();
  });
});
