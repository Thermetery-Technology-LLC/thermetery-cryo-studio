import { describe, expect, it } from 'vitest';
import { PART_PORTS, type PartKind } from '../../../store/graphTypes';
import { PART_VISUALS } from './registry';
import { PORT_ANCHORS } from './ports';

const ALL_KINDS = Object.keys(PART_PORTS) as PartKind[];

describe('PART_VISUALS registry', () => {
  it('has a visual entry for every PartKind', () => {
    for (const kind of ALL_KINDS) {
      expect(PART_VISUALS[kind], `missing PART_VISUALS[${kind}]`).toBeDefined();
      expect(PART_VISUALS[kind].Component, `missing Component for ${kind}`).toBeTypeOf('function');
    }
  });

  it('has a positive footprint for every PartKind', () => {
    for (const kind of ALL_KINDS) {
      const { width, height, depth } = PART_VISUALS[kind].footprint;
      expect(width, `${kind} footprint.width`).toBeGreaterThan(0);
      expect(height, `${kind} footprint.height`).toBeGreaterThan(0);
      expect(depth, `${kind} footprint.depth`).toBeGreaterThan(0);
    }
  });

  it('every PartVisual.ports matches PORT_ANCHORS for its kind', () => {
    for (const kind of ALL_KINDS) {
      expect(PART_VISUALS[kind].ports).toBe(PORT_ANCHORS[kind]);
    }
  });
});

describe('PORT_ANCHORS', () => {
  it('has an anchor for every PART_PORTS handle id, per PartKind', () => {
    for (const kind of ALL_KINDS) {
      const handleIds = [...PART_PORTS[kind].inputs, ...PART_PORTS[kind].outputs];
      const anchorIds = new Set(PORT_ANCHORS[kind].map((a) => a.id));
      for (const id of handleIds) {
        expect(anchorIds.has(id), `${kind} missing anchor for handle id '${id}'`).toBe(true);
      }
    }
  });

  it('has no stray anchors beyond the PART_PORTS handle ids', () => {
    for (const kind of ALL_KINDS) {
      const handleIds = new Set([...PART_PORTS[kind].inputs, ...PART_PORTS[kind].outputs]);
      for (const anchor of PORT_ANCHORS[kind]) {
        expect(handleIds.has(anchor.id), `${kind} has stray anchor '${anchor.id}'`).toBe(true);
      }
    }
  });

  it('every anchor has a finite position and a nonzero outward direction', () => {
    for (const kind of ALL_KINDS) {
      for (const anchor of PORT_ANCHORS[kind]) {
        expect(Number.isFinite(anchor.pos.x)).toBe(true);
        expect(Number.isFinite(anchor.pos.y)).toBe(true);
        expect(Number.isFinite(anchor.pos.z)).toBe(true);
        const len = anchor.dir.length();
        expect(len, `${kind}.${anchor.id} direction length`).toBeGreaterThan(0.99);
        expect(len, `${kind}.${anchor.id} direction length`).toBeLessThan(1.01);
      }
    }
  });

  it('anchor positions sit within a plausible metric part scale (<=0.5 m from origin)', () => {
    for (const kind of ALL_KINDS) {
      for (const anchor of PORT_ANCHORS[kind]) {
        expect(anchor.pos.length(), `${kind}.${anchor.id} pos magnitude`).toBeLessThanOrEqual(0.5);
      }
    }
  });
});
