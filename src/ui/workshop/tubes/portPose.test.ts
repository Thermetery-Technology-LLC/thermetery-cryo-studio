/**
 * Port world-pose derivation tests (PLAN-v2 §2.4, §3.1). Pure geometry.
 */
import { describe, expect, it } from 'vitest';
import { Vector3 } from 'three';
import type { PartTransform } from '../../../store/workshopStore';
import type { PartEdge, PartNode } from '../../../store/graphTypes';
import { anchorWorldPose, edgePorts, portWorldPose } from './portPose';
import { portAnchor } from '../parts/ports';

const IDENTITY: PartTransform = { position: [0, 0, 0], rotationY: 0 };

describe('anchorWorldPose', () => {
  it('identity transform passes the anchor through unchanged', () => {
    const a = { id: 'out', pos: new Vector3(0.09, 0.15, 0), dir: new Vector3(1, 0, 0) };
    const pose = anchorWorldPose(a, IDENTITY);
    expect(pose.position.distanceTo(new Vector3(0.09, 0.15, 0))).toBeLessThan(1e-12);
    expect(pose.direction.distanceTo(new Vector3(1, 0, 0))).toBeLessThan(1e-12);
  });

  it('translation shifts the position but not the direction', () => {
    const a = { id: 'out', pos: new Vector3(0.1, 0, 0), dir: new Vector3(1, 0, 0) };
    const pose = anchorWorldPose(a, { position: [1, 0.5, -2], rotationY: 0 });
    expect(pose.position.distanceTo(new Vector3(1.1, 0.5, -2))).toBeLessThan(1e-12);
    expect(pose.direction.distanceTo(new Vector3(1, 0, 0))).toBeLessThan(1e-12);
  });

  it('90° Y rotation maps +x local to −z world (right-handed)', () => {
    const a = { id: 'out', pos: new Vector3(0.1, 0, 0), dir: new Vector3(1, 0, 0) };
    const pose = anchorWorldPose(a, { position: [0, 0, 0], rotationY: Math.PI / 2 });
    // Rx=[x·c + z·s, y, −x·s + z·c]; at 90°: (0.1,0,0) → (0,0,−0.1).
    expect(pose.position.distanceTo(new Vector3(0, 0, -0.1))).toBeLessThan(1e-12);
    expect(pose.direction.distanceTo(new Vector3(0, 0, -1))).toBeLessThan(1e-12);
    expect(Math.abs(pose.direction.length() - 1)).toBeLessThan(1e-12);
  });
});

describe('portWorldPose', () => {
  it('resolves a known compressor port and matches the anchor pose', () => {
    const pose = portWorldPose('compressor', 'out', IDENTITY);
    const a = portAnchor('compressor', 'out')!;
    expect(pose).toBeDefined();
    expect(pose!.position.distanceTo(a.pos)).toBeLessThan(1e-12);
  });

  it('returns undefined for an unknown port id', () => {
    expect(portWorldPose('compressor', 'nope', IDENTITY)).toBeUndefined();
  });
});

describe('edgePorts', () => {
  function node(id: string, kind: PartNode['data']['kind']): PartNode {
    return { id, type: kind, position: { x: 0, y: 0 }, data: { kind } as PartNode['data'] };
  }
  const nodes = [node('compressor-1', 'compressor'), node('condenser-1', 'condenser')];
  const nodeById = new Map(nodes.map((n) => [n.id, n] as const));
  const transforms: Record<string, PartTransform> = {
    'compressor-1': { position: [0, 0, 0], rotationY: 0 },
    'condenser-1': { position: [0.6, 0, 0], rotationY: 0 },
  };
  const edge: PartEdge = {
    id: 'e1',
    source: 'compressor-1',
    sourceHandle: 'out',
    target: 'condenser-1',
    targetHandle: 'in',
  };

  it('resolves both endpoint poses from transforms + anchors', () => {
    const ports = edgePorts(edge, nodeById, transforms);
    expect(ports).toBeDefined();
    // start = compressor 'out' anchor at origin; end = condenser 'in' + [0.6,0,0]
    const outA = portAnchor('compressor', 'out')!;
    const inA = portAnchor('condenser', 'in')!;
    expect(ports!.start.position.distanceTo(outA.pos)).toBeLessThan(1e-12);
    expect(
      ports!.end.position.distanceTo(inA.pos.clone().add(new Vector3(0.6, 0, 0))),
    ).toBeLessThan(1e-12);
  });

  it('returns undefined when an endpoint transform is missing', () => {
    expect(edgePorts(edge, nodeById, { 'compressor-1': transforms['compressor-1'] })).toBeUndefined();
  });
});
