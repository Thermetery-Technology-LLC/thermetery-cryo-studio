/**
 * Z-layered tube decks (deckHeights.ts): every (role, loop) pair gets its own
 * deck height, so plan-view crossings between auto-routes are vertically
 * separated in 3D. Pure — no React/three renderer.
 */
import { describe, expect, it } from 'vitest';
import type { CompressorData, PartEdge, PartKind, PartNode } from '../../../store/graphTypes';
import { defaultPartData } from '../../../store/graphTypes';
import { DECK_HEIGHT } from './defaultRoute';
import { assignDeckHeights, LAYER_STEP, LOOP_STEP } from './deckHeights';

function node(id: string, kind: PartKind): PartNode {
  return { id, type: kind, position: { x: 0, y: 0 }, data: defaultPartData(kind) };
}

function compressor(id: string, refrigerant = 'R290'): PartNode {
  const data = { ...(defaultPartData('compressor') as CompressorData), refrigerant };
  return { id, type: 'compressor', position: { x: 0, y: 0 }, data };
}

function edge(source: string, target: string, sourceHandle = 'out', targetHandle = 'in'): PartEdge {
  return {
    id: `e:${source}:${sourceHandle}->${target}:${targetHandle}`,
    source,
    target,
    sourceHandle,
    targetHandle,
  };
}

/** comp → cond → txv → evap → comp. */
function singleLoop(): { nodes: PartNode[]; edges: PartEdge[] } {
  const nodes = [compressor('comp'), node('cond', 'condenser'), node('txv', 'txv'), node('evap', 'evaporator')];
  const edges = [
    edge('comp', 'cond'), // discharge
    edge('cond', 'txv'), // liquid
    edge('txv', 'evap'), // twoPhase
    edge('evap', 'comp'), // suction
  ];
  return { nodes, edges };
}

describe('assignDeckHeights', () => {
  it('gives each segment role of a loop a distinct deck, ordered liquid < twoPhase < suction < discharge', () => {
    const { nodes, edges } = singleLoop();
    const decks = assignDeckHeights(nodes, edges);
    const [discharge, liquid, twoPhase, suction] = edges.map((e) => decks[e.id]);
    expect(liquid).toBeCloseTo(DECK_HEIGHT, 9);
    expect(twoPhase).toBeCloseTo(DECK_HEIGHT + LAYER_STEP, 9);
    expect(suction).toBeCloseTo(DECK_HEIGHT + 2 * LAYER_STEP, 9);
    expect(discharge).toBeCloseTo(DECK_HEIGHT + 3 * LAYER_STEP, 9);
  });

  it('separates every pair of decks by at least LOOP_STEP in a cascade (8 unique decks)', () => {
    const nodes = [
      compressor('lowComp', 'R507A'),
      compressor('highComp', 'R290'),
      node('hx', 'cascadehx'),
      node('cond', 'condenser'),
      node('txvL', 'txv'),
      node('txvH', 'txv'),
      node('plate', 'coldplate'),
    ];
    const edges = [
      // low stage: comp → hx(hot) → txv → coldplate → comp
      edge('lowComp', 'hx', 'out', 'hot-in'),
      edge('hx', 'txvL', 'hot-out', 'in'),
      edge('txvL', 'plate'),
      edge('plate', 'lowComp'),
      // high stage: comp → cond → txv → hx(cold) → comp
      edge('highComp', 'cond'),
      edge('cond', 'txvH'),
      edge('txvH', 'hx', 'out', 'cold-in'),
      edge('hx', 'highComp', 'cold-out', 'in'),
    ];
    const decks = assignDeckHeights(nodes, edges);
    const heights = edges.map((e) => decks[e.id]).sort((a, b) => a - b);
    expect(new Set(heights.map((h) => h.toFixed(6))).size).toBe(8);
    for (let i = 1; i < heights.length; i++) {
      expect(heights[i] - heights[i - 1]).toBeGreaterThanOrEqual(LOOP_STEP - 1e-9);
    }
    // clearance beats the fattest tube pair (7/8" OD = 22.2 mm)
    expect(LOOP_STEP).toBeGreaterThan(0.0223);
  });

  it('falls back to the legacy shared deck for unclassifiable edges', () => {
    const nodes = [compressor('comp'), node('cond', 'condenser')];
    const dangling = [edge('comp', 'cond')]; // open loop — classifies to nothing
    const decks = assignDeckHeights(nodes, dangling);
    expect(decks[dangling[0].id]).toBe(DECK_HEIGHT);
  });
});
