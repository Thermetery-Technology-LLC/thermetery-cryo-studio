/**
 * Test 5 — parseSTL round trip: ASCII and binary encodings of the same tiny
 * mesh parse to identical triangles. Plus format-detection edge cases and
 * degenerate-triangle dropping.
 */
import { describe, expect, it } from 'vitest';
import type { TriangleMesh } from '../types';
import { makeBoxMesh } from './sample';
import {
  loadFaceRotation,
  meshBounds,
  parseSTL,
  rotateMesh90,
  scaleMesh,
  splitComponents,
  translateMesh,
} from './stl';

function toAsciiSTL(mesh: TriangleMesh, extraFacet?: number[]): ArrayBuffer {
  const p = mesh.positions;
  let s = 'solid test\n';
  const emit = (v: ArrayLike<number>, off: number) => {
    s += '  facet normal 0 0 0\n    outer loop\n';
    for (let a = 0; a < 3; a++) {
      s += `      vertex ${v[off + 3 * a]} ${v[off + 3 * a + 1]} ${v[off + 3 * a + 2]}\n`;
    }
    s += '    endloop\n  endfacet\n';
  };
  for (let t = 0; t < p.length; t += 9) emit(p, t);
  if (extraFacet) emit(extraFacet, 0);
  s += 'endsolid test\n';
  const bytes = new TextEncoder().encode(s);
  return bytes.buffer.slice(0, bytes.byteLength) as ArrayBuffer;
}

function toBinarySTL(mesh: TriangleMesh, header = ''): ArrayBuffer {
  const p = mesh.positions;
  const n = p.length / 9;
  const buf = new ArrayBuffer(84 + 50 * n);
  const dv = new DataView(buf);
  const headerBytes = new TextEncoder().encode(header);
  new Uint8Array(buf, 0, Math.min(80, headerBytes.length)).set(headerBytes.subarray(0, 80));
  dv.setUint32(80, n, true);
  for (let t = 0; t < n; t++) {
    const base = 84 + 50 * t + 12; // 12-byte normal left zero
    for (let a = 0; a < 9; a++) dv.setFloat32(base + 4 * a, p[t * 9 + a], true);
  }
  return buf;
}

describe('parseSTL', () => {
  const mesh = makeBoxMesh([0, -0.002, 0.001], [0.01, 0.008, 0.011]); // 12 triangles

  it('round-trips ASCII and binary to identical triangles', () => {
    const fromAscii = parseSTL(toAsciiSTL(mesh));
    const fromBinary = parseSTL(toBinarySTL(mesh));
    expect(fromAscii.positions.length).toBe(mesh.positions.length);
    expect(fromBinary.positions.length).toBe(mesh.positions.length);
    expect(Array.from(fromAscii.positions)).toEqual(Array.from(mesh.positions));
    expect(Array.from(fromBinary.positions)).toEqual(Array.from(mesh.positions));
  });

  it('detects binary even when the 80-byte header starts with "solid"', () => {
    const parsed = parseSTL(toBinarySTL(mesh, 'solid exported-by-cad'));
    expect(parsed.positions.length).toBe(mesh.positions.length);
  });

  it('drops degenerate (zero-area) triangles', () => {
    // extra facet with two identical vertices
    const buf = toAsciiSTL(mesh, [0, 0, 0, 0, 0, 0, 1, 1, 1]);
    const parsed = parseSTL(buf);
    expect(parsed.positions.length).toBe(mesh.positions.length); // extra one dropped
  });

  it('rejects garbage input', () => {
    expect(() => parseSTL(new TextEncoder().encode('not an stl at all').buffer as ArrayBuffer)).toThrow(
      /unrecognized/i,
    );
  });
});

describe('scaleMesh', () => {
  it('scales positions into a new mesh (e.g. mm → m)', () => {
    const mm = makeBoxMesh([0, 0, 0], [60, 60, 8]);
    const m = scaleMesh(mm, 1e-3);
    expect(m.positions).not.toBe(mm.positions);
    const b = meshBounds(m);
    // float32 storage → ~1e-9 absolute rounding at this magnitude
    expect(b.max[0]).toBeCloseTo(0.06, 7);
    expect(b.max[2]).toBeCloseTo(0.008, 7);
    // original untouched
    expect(meshBounds(mm).max[0]).toBe(60);
  });
});

describe('rotateMesh90', () => {
  // One asymmetric triangle: vertex components are all distinct so a wrong
  // axis/sign shows up immediately.
  const mesh: TriangleMesh = { positions: new Float32Array([1, 2, 3, 4, 5, 6, 7, 8, 9]) };

  it('rotates 1 turn about x: (x,y,z) -> (x,-z,y)', () => {
    const r = rotateMesh90(mesh, 'x', 1);
    expect(Array.from(r.positions)).toEqual([1, -3, 2, 4, -6, 5, 7, -9, 8]);
  });

  it('rotates 1 turn about y: (x,y,z) -> (z,y,-x)', () => {
    const r = rotateMesh90(mesh, 'y', 1);
    expect(Array.from(r.positions)).toEqual([3, 2, -1, 6, 5, -4, 9, 8, -7]);
  });

  it('rotates 1 turn about z: (x,y,z) -> (-y,x,z)', () => {
    const r = rotateMesh90(mesh, 'z', 1);
    expect(Array.from(r.positions)).toEqual([-2, 1, 3, -5, 4, 6, -8, 7, 9]);
  });

  it('4 turns is the identity (exact values, bit-identical)', () => {
    const r = rotateMesh90(mesh, 'x', 4);
    expect(Array.from(r.positions)).toEqual(Array.from(mesh.positions));
    expect(r.positions).not.toBe(mesh.positions);
  });

  it('0 turns returns a fresh copy, never the same array identity', () => {
    const r = rotateMesh90(mesh, 'z', 0);
    expect(Array.from(r.positions)).toEqual(Array.from(mesh.positions));
    expect(r.positions).not.toBe(mesh.positions);
  });

  it('negative turns normalize mod 4: turns -1 === turns 3', () => {
    for (const axis of ['x', 'y', 'z'] as const) {
      const neg = rotateMesh90(mesh, axis, -1);
      const pos3 = rotateMesh90(mesh, axis, 3);
      expect(Array.from(neg.positions)).toEqual(Array.from(pos3.positions));
    }
  });
});

describe('loadFaceRotation', () => {
  it('matches the pinned table', () => {
    expect(loadFaceRotation('-z')).toEqual({ axis: 'x', turns: 0 });
    expect(loadFaceRotation('+z')).toEqual({ axis: 'x', turns: 2 });
    expect(loadFaceRotation('-y')).toEqual({ axis: 'x', turns: 1 });
    expect(loadFaceRotation('+y')).toEqual({ axis: 'x', turns: 3 });
    expect(loadFaceRotation('+x')).toEqual({ axis: 'y', turns: 1 });
    expect(loadFaceRotation('-x')).toEqual({ axis: 'y', turns: 3 });
  });

  // For every face, a marker sitting on that face's outward side must land at
  // min-z after applying the mapped rotation — pins signs, not just literals.
  const markers: Record<'-z' | '+z' | '-x' | '+x' | '-y' | '+y', [number, number, number]> = {
    '-z': [0, 0, -1],
    '+z': [0, 0, 1],
    '-y': [0, -1, 0],
    '+y': [0, 1, 0],
    '-x': [-1, 0, 0],
    '+x': [1, 0, 0],
  };

  for (const face of Object.keys(markers) as Array<keyof typeof markers>) {
    it(`brings the ${face} face's outward marker to min-z`, () => {
      const [mx, my, mz] = markers[face];
      const marker: TriangleMesh = { positions: new Float32Array([mx, my, mz, mx, my, mz, mx, my, mz]) };
      const { axis, turns } = loadFaceRotation(face);
      const rotated = rotateMesh90(marker, axis, turns);
      expect(rotated.positions[2]).toBe(-1);
    });
  }
});

describe('translateMesh', () => {
  it('adds the offset per axis into a new mesh', () => {
    const mesh = makeBoxMesh([0, 0, 0], [1, 1, 1]);
    const moved = translateMesh(mesh, 1, 2, 3);
    expect(moved.positions).not.toBe(mesh.positions);
    const b = meshBounds(moved);
    expect(b.min).toEqual([1, 2, 3]);
    expect(b.max).toEqual([2, 3, 4]);
    // original untouched
    expect(meshBounds(mesh).min).toEqual([0, 0, 0]);
  });

  it('applies f32 store rounding on the add (matches Math.fround(orig + d))', () => {
    const mesh: TriangleMesh = { positions: new Float32Array([1, 0, 0, 0, 0, 0, 0, 0, 0]) };
    const moved = translateMesh(mesh, 0.1, 0, 0);
    expect(moved.positions[0]).toBe(Math.fround(mesh.positions[0] + 0.1));
  });
});

describe('splitComponents', () => {
  function concatMeshes(meshes: TriangleMesh[]): TriangleMesh {
    const total = meshes.reduce((s, m) => s + m.positions.length, 0);
    const out = new Float32Array(total);
    let w = 0;
    for (const m of meshes) {
      out.set(m.positions, w);
      w += m.positions.length;
    }
    return { positions: out };
  }

  it('splits two disjoint cubes into two components, ordered by min triangle index', () => {
    const cubeA = makeBoxMesh([0, 0, 0], [1, 1, 1]);
    const cubeB = makeBoxMesh([10, 10, 10], [11, 11, 11]);
    const combined = concatMeshes([cubeA, cubeB]);
    const parts = splitComponents(combined);
    expect(parts.length).toBe(2);
    expect(parts[0].positions.length).toBe(cubeA.positions.length);
    expect(parts[1].positions.length).toBe(cubeB.positions.length);
    // triangle order within each component matches input order
    expect(Array.from(parts[0].positions)).toEqual(Array.from(cubeA.positions));
    expect(Array.from(parts[1].positions)).toEqual(Array.from(cubeB.positions));
  });

  it('unions triangles across two fans that share exactly one exact vertex', () => {
    // fan 1: t0, t1 share (0,0,0) and (1,1,0) with each other
    // fan 2: t2, t3 share (0,0,0) and (10,1,0) with each other
    // fan1 <-> fan2 bridge solely through the shared vertex (0,0,0)
    const positions = new Float32Array([
      0, 0, 0, 1, 0, 0, 1, 1, 0, // t0
      0, 0, 0, 1, 1, 0, 0, 1, 0, // t1
      0, 0, 0, 10, 0, 0, 10, 1, 0, // t2
      0, 0, 0, 10, 1, 0, 9, 1, 0, // t3
    ]);
    const parts = splitComponents({ positions });
    expect(parts.length).toBe(1);
    expect(Array.from(parts[0].positions)).toEqual(Array.from(positions));
  });

  it('returns [] for an empty mesh', () => {
    expect(splitComponents({ positions: new Float32Array(0) })).toEqual([]);
  });

  it('welds -0 with +0 (the string weld key renders both as "0")', () => {
    // Two triangles whose only shared vertex is +0,0,0 in one and -0,0,0 in the other.
    // `${-0}` === '0' in JS, so they weld into ONE component — the native bit_cast key
    // normalizes -0.0f to +0.0f to mirror exactly this.
    const positions = new Float32Array([
      0, 0, 0, 1, 0, 0, 0, 1, 0,
      -0, 0, 0, -1, 0, 0, 0, -1, 0,
    ]);
    expect(splitComponents({ positions }).length).toBe(1);
  });

  it('does NOT weld near-but-not-exact vertices (no epsilon)', () => {
    const a = Math.fround(1);
    const b = Math.fround(1 + 1e-7);
    expect(b).not.toBe(a); // precondition: distinguishable at f32 precision here
    const positions = new Float32Array([
      100, 100, 100, 101, 100, 100, 100, 101, 100, // t0: isolated
      a, 0, 0, 1, 5, 0, 1, 6, 0, // t1: first vertex is `a`
      b, 0, 0, 2, 5, 0, 2, 6, 0, // t2: first vertex is `b` (near a, not equal)
    ]);
    const parts = splitComponents({ positions });
    expect(parts.length).toBe(3);
  });

  it('is deterministic across repeated calls', () => {
    const cubeA = makeBoxMesh([0, 0, 0], [1, 1, 1]);
    const cubeB = makeBoxMesh([10, 10, 10], [11, 11, 11]);
    const combined = concatMeshes([cubeA, cubeB]);
    const first = splitComponents(combined);
    const second = splitComponents(combined);
    expect(second.length).toBe(first.length);
    for (let i = 0; i < first.length; i++) {
      expect(Array.from(second[i].positions)).toEqual(Array.from(first[i].positions));
    }
  });
});
