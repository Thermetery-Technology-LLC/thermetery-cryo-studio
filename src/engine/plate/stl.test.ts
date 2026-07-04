/**
 * Test 5 — parseSTL round trip: ASCII and binary encodings of the same tiny
 * mesh parse to identical triangles. Plus format-detection edge cases and
 * degenerate-triangle dropping.
 */
import { describe, expect, it } from 'vitest';
import type { TriangleMesh } from '../types';
import { makeBoxMesh } from './sample';
import { meshBounds, parseSTL, scaleMesh } from './stl';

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
