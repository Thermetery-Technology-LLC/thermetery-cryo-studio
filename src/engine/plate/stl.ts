/**
 * STL parsing (binary + ASCII) and mesh utilities.
 *
 * Coordinates are kept exactly as authored in the file (no unit scaling here);
 * the caller decides whether to apply e.g. mm→m via scaleMesh().
 *
 * Format detection:
 *  1. Binary: byteLength >= 84 and byteLength === 84 + 50·triangleCount, where
 *     triangleCount is the little-endian uint32 at offset 80. This check runs
 *     FIRST because some binary exporters write headers that begin with "solid".
 *  2. ASCII: the text starts with "solid" (after leading whitespace) AND the
 *     body parses into whole triangles (3 vertices each).
 * Anything else is rejected with an Error.
 *
 * Degenerate triangles (any non-finite coordinate, or zero-area — i.e. the
 * cross product of two edges has exactly zero squared magnitude) are dropped.
 */
import type { TriangleMesh } from '../types';

/** Scratch buffer for one triangle (9 coords). */
const TRI = new Float64Array(9);

/** True when the 9-coordinate triangle in `v` is unusable (non-finite or zero area). */
function isDegenerate(v: ArrayLike<number>): boolean {
  for (let a = 0; a < 9; a++) {
    if (!Number.isFinite(v[a])) return true;
  }
  const e1x = v[3] - v[0];
  const e1y = v[4] - v[1];
  const e1z = v[5] - v[2];
  const e2x = v[6] - v[0];
  const e2y = v[7] - v[1];
  const e2z = v[8] - v[2];
  const cx = e1y * e2z - e1z * e2y;
  const cy = e1z * e2x - e1x * e2z;
  const cz = e1x * e2y - e1y * e2x;
  return !(cx * cx + cy * cy + cz * cz > 0);
}

function parseBinary(buffer: ArrayBuffer, count: number): TriangleMesh {
  const dv = new DataView(buffer);
  const positions = new Float32Array(count * 9);
  let w = 0;
  for (let t = 0; t < count; t++) {
    // 84-byte preamble, 50 bytes per triangle: 12-byte normal (ignored),
    // 36 bytes of vertices, 2-byte attribute. Offsets are not 4-aligned → DataView.
    const base = 84 + 50 * t + 12;
    for (let a = 0; a < 9; a++) TRI[a] = dv.getFloat32(base + 4 * a, true);
    if (!isDegenerate(TRI)) {
      for (let a = 0; a < 9; a++) positions[w + a] = TRI[a];
      w += 9;
    }
  }
  return { positions: w === positions.length ? positions : positions.slice(0, w) };
}

const VERTEX_RE = /\bvertex\s+([^\s]+)\s+([^\s]+)\s+([^\s]+)/g;

function parseASCII(text: string): TriangleMesh {
  const coords: number[] = [];
  VERTEX_RE.lastIndex = 0;
  let m: RegExpExecArray | null;
  while ((m = VERTEX_RE.exec(text)) !== null) {
    const x = Number(m[1]);
    const y = Number(m[2]);
    const z = Number(m[3]);
    if (!Number.isFinite(x) || !Number.isFinite(y) || !Number.isFinite(z)) {
      throw new Error(`Malformed ASCII STL: non-numeric vertex "${m[0]}"`);
    }
    coords.push(x, y, z);
  }
  if (coords.length === 0) {
    throw new Error('Malformed ASCII STL: no vertices found');
  }
  if (coords.length % 9 !== 0) {
    throw new Error('Malformed ASCII STL: vertex count is not a multiple of 3');
  }
  const positions = new Float32Array(coords.length);
  let w = 0;
  for (let t = 0; t < coords.length; t += 9) {
    for (let a = 0; a < 9; a++) TRI[a] = coords[t + a];
    if (!isDegenerate(TRI)) {
      for (let a = 0; a < 9; a++) positions[w + a] = TRI[a];
      w += 9;
    }
  }
  return { positions: w === positions.length ? positions : positions.slice(0, w) };
}

/** Parse a binary or ASCII STL file. Units are as-authored — caller scales. */
export function parseSTL(buffer: ArrayBuffer): TriangleMesh {
  const byteLength = buffer.byteLength;
  if (byteLength >= 84) {
    const count = new DataView(buffer).getUint32(80, true);
    if (84 + 50 * count === byteLength) return parseBinary(buffer, count);
  }
  const bytes = new Uint8Array(buffer);
  const headLen = Math.min(bytes.length, 256);
  const head = new TextDecoder('utf-8')
    .decode(bytes.subarray(0, headLen))
    .trimStart()
    .toLowerCase();
  if (head.startsWith('solid')) {
    return parseASCII(new TextDecoder('utf-8').decode(bytes));
  }
  throw new Error(
    'Unrecognized STL file: not a valid binary STL (84 + 50·n byte layout) and not ASCII (does not start with "solid")',
  );
}

/** Returns a NEW mesh with every coordinate multiplied by `factor`. */
export function scaleMesh(mesh: TriangleMesh, factor: number): TriangleMesh {
  const p = mesh.positions;
  const out = new Float32Array(p.length);
  for (let i = 0; i < p.length; i++) out[i] = p[i] * factor;
  return { positions: out };
}

export type RotAxis = 'x' | 'y' | 'z';

/**
 * Returns a NEW mesh with every vertex rotated by `turns` × 90° right-handed
 * about `axis`, through the origin. PINNED: implemented as exact coordinate
 * permutation + negation — no trig, no matrix multiply — so f32 values pass
 * through bit-identically (the native port bit-compares this). One +90° turn:
 *   x: (x, y, z) → (x, −z, y)
 *   y: (x, y, z) → (z, y, −x)
 *   z: (x, y, z) → (−y, x, z)
 * `turns` may be any integer (negative included) and is normalized mod 4.
 * Triangle order and winding are whatever the permutation yields — this does
 * NOT re-wind degenerate-looking results. Always returns a fresh
 * Float32Array, even for 0 turns (matches scaleMesh's fresh-mesh convention).
 */
export function rotateMesh90(mesh: TriangleMesh, axis: RotAxis, turns: number): TriangleMesh {
  const n = ((turns % 4) + 4) % 4;
  const p = mesh.positions;
  const out = new Float32Array(p.length);
  out.set(p);
  for (let step = 0; step < n; step++) {
    for (let i = 0; i < out.length; i += 3) {
      const x = out[i];
      const y = out[i + 1];
      const z = out[i + 2];
      if (axis === 'x') {
        out[i + 1] = -z;
        out[i + 2] = y;
      } else if (axis === 'y') {
        out[i] = z;
        out[i + 2] = -x;
      } else {
        out[i] = -y;
        out[i + 1] = x;
      }
    }
  }
  return { positions: out };
}

/**
 * Returns a NEW mesh with (dx, dy, dz) meters added per-axis. PINNED: a
 * single f64 add followed by one f32 store rounding — `out[i] = p[i] + d`
 * into a Float32Array — exactly what the native port does with
 * `static_cast<float>(double + double)`.
 */
export function translateMesh(mesh: TriangleMesh, dx: number, dy: number, dz: number): TriangleMesh {
  const p = mesh.positions;
  const out = new Float32Array(p.length);
  const d = [dx, dy, dz];
  for (let i = 0; i < p.length; i++) out[i] = p[i] + d[i % 3];
  return { positions: out };
}

/**
 * Splits a mesh into connected components. PINNED semantics:
 *  - Weld key: the EXACT f32 coordinate triple (the stored Float32Array
 *    values, no epsilon) — STL files repeat shared vertices byte-identically
 *    so exact welding is sufficient and intentional.
 *  - Triangles sharing >= 1 welded vertex are connected.
 *  - Component order: ascending by each component's smallest triangle index
 *    in the input mesh; triangle order WITHIN a component is preserved
 *    (input order). This makes the persisted `hiddenBodies` indices
 *    deterministic across re-imports.
 *  - Empty mesh -> []. Single component -> one entry (a fresh mesh, not the
 *    input identity).
 */
export function splitComponents(mesh: TriangleMesh): TriangleMesh[] {
  const p = mesh.positions;
  const triCount = p.length / 9;
  if (triCount === 0) return [];

  // Union-find over triangle indices.
  const parent = new Int32Array(triCount);
  for (let t = 0; t < triCount; t++) parent[t] = t;
  function find(a: number): number {
    while (parent[a] !== a) {
      parent[a] = parent[parent[a]];
      a = parent[a];
    }
    return a;
  }
  function union(a: number, b: number): void {
    const ra = find(a);
    const rb = find(b);
    if (ra !== rb) parent[ra] = rb;
  }

  // Weld: first triangle to touch each exact vertex key is unioned with every
  // later triangle that touches the same key.
  const vertexFirstTri = new Map<string, number>();
  for (let t = 0; t < triCount; t++) {
    for (let v = 0; v < 3; v++) {
      const base = t * 9 + v * 3;
      const key = `${p[base]},${p[base + 1]},${p[base + 2]}`;
      const first = vertexFirstTri.get(key);
      if (first === undefined) {
        vertexFirstTri.set(key, t);
      } else {
        union(t, first);
      }
    }
  }

  // Group by DSU root; iterating t ascending means each group's array is
  // already in input order, and its first entry is its smallest triangle index.
  const rootTriangles = new Map<number, number[]>();
  for (let t = 0; t < triCount; t++) {
    const r = find(t);
    let list = rootTriangles.get(r);
    if (!list) {
      list = [];
      rootTriangles.set(r, list);
    }
    list.push(t);
  }

  const components = Array.from(rootTriangles.values());
  components.sort((a, b) => a[0] - b[0]);

  return components.map((triList) => {
    const out = new Float32Array(triList.length * 9);
    for (let i = 0; i < triList.length; i++) {
      const src = triList[i] * 9;
      for (let a = 0; a < 9; a++) out[i * 9 + a] = p[src + a];
    }
    return { positions: out };
  });
}

const FACE_ROTATIONS: Record<'-z' | '+z' | '-x' | '+x' | '-y' | '+y', { axis: RotAxis; turns: number }> = {
  '-z': { axis: 'x', turns: 0 },
  '+z': { axis: 'x', turns: 2 },
  '-y': { axis: 'x', turns: 1 },
  '+y': { axis: 'x', turns: 3 },
  '+x': { axis: 'y', turns: 1 },
  '-x': { axis: 'y', turns: 3 },
};

/**
 * Returns the rotateMesh90 (axis, turns) that brings the named face's
 * outward normal to −z, i.e. moves that face onto the solver's base (the
 * solver's base = z-min contract itself is untouched; this only picks the
 * rotation that lands a given face there).
 * This face union intentionally mirrors `LoadFace` in store/plateMeshState.ts, but is
 * redeclared here — the engine layer must not import from the store.
 */
export function loadFaceRotation(face: '-z' | '+z' | '-x' | '+x' | '-y' | '+y'): { axis: RotAxis; turns: number } {
  return FACE_ROTATIONS[face];
}

/** Axis-aligned bounding box of a mesh. Throws on an empty mesh. */
export function meshBounds(mesh: TriangleMesh): { min: [number, number, number]; max: [number, number, number] } {
  const p = mesh.positions;
  if (p.length === 0) throw new Error('meshBounds: empty mesh');
  const min: [number, number, number] = [Infinity, Infinity, Infinity];
  const max: [number, number, number] = [-Infinity, -Infinity, -Infinity];
  for (let i = 0; i < p.length; i += 3) {
    for (let a = 0; a < 3; a++) {
      const v = p[i + a];
      if (v < min[a]) min[a] = v;
      if (v > max[a]) max[a] = v;
    }
  }
  return { min, max };
}
