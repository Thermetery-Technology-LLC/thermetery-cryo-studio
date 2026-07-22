/**
 * M10.4 — per-module E1 port-parity golden fixtures (design
 * docs/design/v3alpha-native-app.md §2.2/§2.3).
 *
 * These fixtures are what the native C++ port's ctest suites (N4.1/N4.2)
 * consume module-by-module — each committed file is SELF-CONTAINED: inputs
 * embed everything needed to re-run that ONE module in isolation (no shared
 * generator references, unlike the system-level validation ledger in
 * `validation/golden/cases`). Every case builder below is pure/deterministic
 * (no Date.now / Math.random — LCG/Halton with fixed seeds only) and reuses
 * the M10.1 canonicalizer (`goldens.ts`) so a case solved here and re-solved
 * by the Node generator or the vitest byte-gate canonicalize to identical
 * text.
 *
 * One builder function per module, returning an array of named cases
 * `{ caseId, input, expected, marginWaiver? }`; `scripts/export-e1-goldens.mjs`
 * and `moduleGoldens.test.ts` both drive `MODULE_BUILDERS` so the fixture set
 * cannot drift between the writer and the checker.
 */
import type { PortRegion, SatTable } from '../types';
import {
  cooperPoolH,
  convectionNumber,
  dittusBoelterNu,
  froudeL,
  gnielinskiNu,
  gungorWinterton,
  gwFactors,
  kandlikar,
  kandlikarFfl,
  singlePhaseNu,
  zuberCHF,
  type GungorWintertonInput,
} from '../plate/channels/correlations';
import { E1_ENGINE_VERSION, runCoupledChannels, type CoupleArgs } from '../plate/channels/couple';
import { solveConduction, type NeumannSource, type RobinFace } from '../plate/fdm';
import { buildFloodedRobin } from '../plate/flooded/robin';
import { channelGeodesic, type ChannelGeodesicInput } from '../plate/channels/geodesic';
import { classifyVoidsSealed, labelComponents, resolvePorts } from '../plate/channels/label';
import { marchChannel, type MarchInput } from '../plate/channels/march';
import { buildSatTable, type SatInterp, type SatSample } from '../plate/channels/satTable';
import { splitFlow } from '../plate/channels/flowSplit';
import { generateSamplePlate, makeBoxMesh } from '../plate/sample';
import { parseSTL, scaleMesh } from '../plate/stl';
import {
  classifyVoids,
  collectBoundaryFaces,
  findLoadedCells,
  voxelize,
  type VoxelGrid,
} from '../plate/voxelize';
import type { PropsAPI } from '../props/api';
import { canonicalize } from './goldens';
import { Q_HARD_CAP, solveWallFlux, type WallFluxInput } from '../plate/channels/wallFlux';

export const MODULE_SCHEMA = 'cryobench-module-golden-v1';

/** Modules covered, in the design §2.2 order (E4/P2 'flooded' appended after 'couple';
 * E9/α 'fdm' appended last — the D-E9-3 mass-term primitive parity gate). */
export const MODULE_NAMES = [
  'stl',
  'voxelize',
  'label',
  'geodesic',
  'correlations',
  'wallFlux',
  'march',
  'flowSplit',
  'couple',
  'flooded',
  'fdm',
] as const;
export type ModuleName = (typeof MODULE_NAMES)[number];

/** One committed fixture file's shape (before canonicalization). */
export interface ModuleGoldenFile {
  schema: typeof MODULE_SCHEMA;
  module: ModuleName;
  caseId: string;
  engine: { e1: string };
  /**
   * OS platform (process.platform) that generated the fixture. Module byte
   * gates run only on a matching platform (policy D3 — cross-OS V8 libm
   * drift is ulp-real); the native ctest consumer reads tolerance metadata,
   * never bytes (D-N7), and Linux CI cross-certifies at the system level.
   */
  platform: string;
  inputs: unknown;
  expected: unknown;
  /** Present only when a warning-margin rule cannot be met (design mandate). */
  marginWaiver?: string;
}

/** In-memory case before file assembly — `synchronous` builders only (no CoolProp needed beyond an injected PropsAPI for the couple/R134a case). */
export interface ModuleCase {
  caseId: string;
  inputs: unknown;
  expected: unknown;
  marginWaiver?: string;
}

// ---------------------------------------------------------------------------
// Deterministic PRNG helpers (design mandate: fixed-seed LCG, never Math.random)
// ---------------------------------------------------------------------------

/**
 * Numerical-Recipes LCG (m = 2^32, a = 1664525, c = 1013904223). Fixed seed,
 * fixed constants — reproducible across every run and both toolchains (the
 * native ctest re-derives the same sequence from the embedded seed if it ever
 * needs to, though the fixtures below store the resulting values directly).
 */
function makeLcg(seed: number): () => number {
  let state = seed >>> 0;
  return () => {
    state = (Math.imul(state, 1664525) + 1013904223) >>> 0;
    return state / 4294967296;
  };
}

/** Map a [0,1) LCG draw into [lo, hi]. */
function lcgRange(rng: () => number, lo: number, hi: number): number {
  return lo + rng() * (hi - lo);
}

// ---------------------------------------------------------------------------
// engine version
// ---------------------------------------------------------------------------

/** Current E1 engine-version block, embedded in every committed fixture file. */
export function engineBlock(): { e1: string } {
  return { e1: E1_ENGINE_VERSION };
}

function finish(caseId: string, inputs: unknown, expectedRaw: unknown, marginWaiver?: string): ModuleCase {
  return { caseId, inputs: canonicalize(inputs), expected: canonicalize(expectedRaw), marginWaiver };
}

// ---------------------------------------------------------------------------
// stl/
// ---------------------------------------------------------------------------

function toAsciiSTLBytes(positions: Float32Array): Uint8Array {
  let s = 'solid test\n';
  for (let t = 0; t < positions.length; t += 9) {
    s += '  facet normal 0 0 0\n    outer loop\n';
    for (let a = 0; a < 3; a++) {
      s += `      vertex ${positions[t + 3 * a]} ${positions[t + 3 * a + 1]} ${positions[t + 3 * a + 2]}\n`;
    }
    s += '    endloop\n  endfacet\n';
  }
  s += 'endsolid test\n';
  return new TextEncoder().encode(s);
}

function toBinarySTLBytes(positions: Float32Array, header = ''): Uint8Array {
  const n = positions.length / 9;
  const buf = new ArrayBuffer(84 + 50 * n);
  const dv = new DataView(buf);
  const headerBytes = new TextEncoder().encode(header);
  new Uint8Array(buf, 0, Math.min(80, headerBytes.length)).set(headerBytes.subarray(0, 80));
  dv.setUint32(80, n, true);
  for (let t = 0; t < n; t++) {
    const base = 84 + 50 * t + 12;
    for (let a = 0; a < 9; a++) dv.setFloat32(base + 4 * a, positions[t * 9 + a], true);
  }
  return new Uint8Array(buf);
}

function bytesToNumArray(bytes: Uint8Array): number[] {
  return Array.from(bytes);
}

export function buildStlCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];
  const mesh = makeBoxMesh([0, -0.002, 0.001], [0.01, 0.008, 0.011]); // 12 triangles

  // 1. small ASCII STL
  {
    const bytes = toAsciiSTLBytes(mesh.positions);
    const parsed = parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    cases.push(
      finish('stl-ascii-box', { format: 'ascii', bytes: bytesToNumArray(bytes) }, {
        ok: true,
        triangleCount: parsed.positions.length / 9,
        positions: Array.from(parsed.positions),
      }),
    );
  }

  // 2. small binary STL
  {
    const bytes = toBinarySTLBytes(mesh.positions);
    const parsed = parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    cases.push(
      finish('stl-binary-box', { format: 'binary', bytes: bytesToNumArray(bytes) }, {
        ok: true,
        triangleCount: parsed.positions.length / 9,
        positions: Array.from(parsed.positions),
      }),
    );
  }

  // 3. binary with a header that starts with "solid" (detection-order trap)
  {
    const bytes = toBinarySTLBytes(mesh.positions, 'solid exported-by-cad');
    const parsed = parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    cases.push(
      finish(
        'stl-binary-header-says-solid',
        { format: 'binary', bytes: bytesToNumArray(bytes) },
        { ok: true, triangleCount: parsed.positions.length / 9, positions: Array.from(parsed.positions) },
      ),
    );
  }

  // 4. degenerate triangle dropped (ASCII, extra zero-area facet)
  {
    let s = 'solid test\n';
    const emit = (v: number[]) => {
      s += '  facet normal 0 0 0\n    outer loop\n';
      for (let a = 0; a < 3; a++) s += `      vertex ${v[3 * a]} ${v[3 * a + 1]} ${v[3 * a + 2]}\n`;
      s += '    endloop\n  endfacet\n';
    };
    for (let t = 0; t < mesh.positions.length; t += 9) emit(Array.from(mesh.positions.slice(t, t + 9)));
    emit([0, 0, 0, 0, 0, 0, 1, 1, 1]); // degenerate (two identical vertices)
    s += 'endsolid test\n';
    const bytes = new TextEncoder().encode(s);
    const parsed = parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    cases.push(
      finish(
        'stl-ascii-drops-degenerate',
        { format: 'ascii', bytes: bytesToNumArray(bytes) },
        { ok: true, triangleCount: parsed.positions.length / 9, positions: Array.from(parsed.positions) },
      ),
    );
  }

  // 5. pathological ASCII tokens: 1e+5, leading +, scientific notation.
  {
    const s =
      'solid tokens\n' +
      '  facet normal 0 0 0\n    outer loop\n' +
      '      vertex 0 0 0\n' +
      '      vertex 1e-5 0 0\n' +
      '      vertex +0.00001 +0.00001 0\n' +
      '    endloop\n  endfacet\n' +
      'endsolid tokens\n';
    const bytes = new TextEncoder().encode(s);
    const parsed = parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    cases.push(
      finish(
        'stl-ascii-pathological-tokens',
        { format: 'ascii', bytes: bytesToNumArray(bytes) },
        { ok: true, triangleCount: parsed.positions.length / 9, positions: Array.from(parsed.positions) },
      ),
    );
  }

  // 6. error case — garbage input (neither binary nor ascii)
  {
    const bytes = new TextEncoder().encode('not an stl at all');
    let threw = false;
    try {
      parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    } catch {
      threw = true;
    }
    cases.push(finish('stl-error-garbage', { format: 'error', bytes: bytesToNumArray(bytes) }, { ok: false, threw }));
  }

  // 7. error case — empty ASCII vertex list.
  {
    const s = 'solid empty\nendsolid empty\n';
    const bytes = new TextEncoder().encode(s);
    let threw = false;
    try {
      parseSTL(bytes.buffer.slice(0) as ArrayBuffer);
    } catch {
      threw = true;
    }
    cases.push(finish('stl-error-empty-ascii', { format: 'error', bytes: bytesToNumArray(bytes) }, { ok: false, threw }));
  }

  // 8. scaleMesh sanity (mm -> m), byte round trip through parse+scale.
  {
    const mm = makeBoxMesh([0, 0, 0], [60, 60, 8]);
    const m = scaleMesh(mm, 1e-3);
    cases.push(
      finish(
        'stl-scale-mm-to-m',
        { positions: Array.from(mm.positions), factor: 1e-3 },
        { positions: Array.from(m.positions) },
      ),
    );
  }

  return cases;
}

// ---------------------------------------------------------------------------
// voxelize/
// ---------------------------------------------------------------------------

function serializeVoxelizeOutcome(mesh: { positions: Float32Array }, voxelSize: number, hashOnly: boolean) {
  const out = voxelize({ positions: mesh.positions }, voxelSize);
  if (!out.ok) {
    return { ok: false as const, error: out.error, warnings: out.warnings };
  }
  const cls = classifyVoids(out.grid);
  const facesInternal = collectBoundaryFaces(out.grid, cls, 'internalChannels');
  const facesAllExceptBase = collectBoundaryFaces(out.grid, cls, 'allExceptBase');
  const rect = { x: 0.01, y: 0.01, w: 0.02, d: 0.02, power: 10 };
  const loaded = findLoadedCells(out.grid, rect);
  const base = {
    ok: true as const,
    nx: out.grid.nx,
    ny: out.grid.ny,
    nz: out.grid.nz,
    origin: out.grid.origin,
    dx: out.grid.dx,
    solidCount: out.solidCount,
    warnings: out.warnings,
    cls: Array.from(cls),
    wetted: facesInternal.wetted,
    wettedVoid: facesInternal.wettedVoid,
    exteriorUnwetted: facesInternal.exteriorUnwetted,
    allExceptBaseWetted: facesAllExceptBase.wetted,
    allExceptBaseExteriorUnwetted: facesAllExceptBase.exteriorUnwetted,
    findLoadedCellsRect: rect,
    loadedCells: loaded,
  };
  if (hashOnly) {
    return { ...base, solid: undefined, solidHash: fnv1a(out.grid.solid) };
  }
  return { ...base, solid: Array.from(out.grid.solid), solidHash: fnv1a(out.grid.solid) };
}

/** FNV-1a 32-bit hash over a Uint8Array — deterministic, dependency-free. */
function fnv1a(bytes: Uint8Array): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < bytes.length; i++) {
    h ^= bytes[i];
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 0).toString(16).padStart(8, '0');
}

export function buildVoxelizeCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  // 1. sample plate at 1 mm (large — hash only, no full solid array).
  {
    const mesh = generateSamplePlate();
    const res = serializeVoxelizeOutcome(mesh, 0.001, true);
    cases.push(finish('voxelize-sample-plate-1mm', { meshPositions: null, generator: 'samplePlate', voxelSize: 0.001 }, res));
  }

  // 2. sample plate at 0.5 mm (large — hash only).
  {
    const mesh = generateSamplePlate();
    const res = serializeVoxelizeOutcome(mesh, 0.0005, true);
    cases.push(
      finish('voxelize-sample-plate-0_5mm', { meshPositions: null, generator: 'samplePlate', voxelSize: 0.0005 }, res),
    );
  }

  // 3. small synthetic box (full solid array embedded — small enough).
  {
    const mesh = makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]);
    const res = serializeVoxelizeOutcome(mesh, 1e-3, false);
    cases.push(
      finish('voxelize-small-box-1mm', { meshPositions: Array.from(mesh.positions), voxelSize: 1e-3 }, res),
    );
  }

  // 4. small synthetic box, allExceptBase mode is exercised in the same result
  //    above; add a shifted-origin case (full array — small).
  {
    const min: [number, number, number] = [0.0032, -0.0047, 0.0011];
    const max: [number, number, number] = [min[0] + 0.01, min[1] + 0.01, min[2] + 0.01];
    const mesh = makeBoxMesh(min, max);
    const res = serializeVoxelizeOutcome(mesh, 1e-3, false);
    cases.push(
      finish('voxelize-small-box-shifted-origin', { meshPositions: Array.from(mesh.positions), voxelSize: 1e-3 }, res),
    );
  }

  // 5. oversized grid — GRID_TOO_LARGE critical error path (deliberate).
  {
    const mesh = makeBoxMesh([0, 0, 0], [1, 1, 1]);
    const res = serializeVoxelizeOutcome(mesh, 1e-3, true);
    cases.push(
      finish(
        'voxelize-oversized-grid',
        { meshPositions: null, voxelSize: 1e-3 },
        res,
        'GRID_TOO_LARGE is the case under test — a hard cell-count cap (MAX_TOTAL_CELLS), not a continuous ' +
          'threshold with a margin to sit away from; the 1 m³ mesh at 1 mm voxels is chosen to exceed the ' +
          '2.5M-cell cap by many orders of magnitude so the trip is unambiguous.',
      ),
    );
  }

  return cases;
}

// ---------------------------------------------------------------------------
// label/
// ---------------------------------------------------------------------------

function sampleGrid(voxelSize = 1e-3): VoxelGrid {
  const out = voxelize(generateSamplePlate(), voxelSize);
  if (!out.ok) throw new Error(`voxelize failed: ${out.error}`);
  return out.grid;
}

function openChannelGrid(nx: number, ny: number, nz: number, jChan: number, kChan: number): VoxelGrid {
  const solid = new Uint8Array(nx * ny * nz).fill(1);
  for (let i = 0; i < nx; i++) solid[i + nx * jChan + nx * ny * kChan] = 0;
  return { nx, ny, nz, dx: 1e-3, origin: [0, 0, 0], solid };
}

function serializeLabelRun(grid: VoxelGrid, inlet: PortRegion, outlet: PortRegion) {
  const cls = classifyVoidsSealed(grid, inlet, outlet);
  const { compId, count } = labelComponents(grid, cls);
  const res = resolvePorts(grid, cls, compId, count, inlet, outlet);
  return {
    nx: grid.nx,
    ny: grid.ny,
    nz: grid.nz,
    origin: grid.origin,
    dx: grid.dx,
    solid: Array.from(grid.solid),
    cls: Array.from(cls),
    compId: Array.from(compId),
    count,
    fedChannelIds: res.fedChannelIds,
    inletCells: res.inletCells.map((a) => Array.from(a)),
    outletCells: res.outletCells.map((a) => Array.from(a)),
    warnings: res.warnings,
  };
}

export function buildLabelCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  // 1. sealed sample plate — closed mesh, 5 fed channels, only info warnings.
  {
    const grid = sampleGrid();
    const inlet: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };
    const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };
    const res = serializeLabelRun(grid, inlet, outlet);
    cases.push(
      finish(
        'label-sample-plate-sealed',
        { generator: 'samplePlate', voxelSize: 1e-3, inlet, outlet },
        res,
      ),
    );
  }

  // 2. open channel sealed by port regions — plain classify would flood outside.
  {
    const grid = openChannelGrid(10, 5, 5, 2, 2);
    const inlet: PortRegion = { shape: 'box', min: [-0.001, -1, -1], max: [0.001, 1, 1] };
    const outlet: PortRegion = { shape: 'box', min: [0.009, -1, -1], max: [0.01, 1, 1] };
    const res = serializeLabelRun(grid, inlet, outlet);
    cases.push(
      finish(
        'label-open-channel-sealed',
        { grid: { nx: grid.nx, ny: grid.ny, nz: grid.nz, dx: grid.dx, origin: grid.origin, solid: Array.from(grid.solid) }, inlet, outlet },
        res,
      ),
    );
  }

  // 3. leak case — undersized outlet misses its mouth.
  {
    const grid = openChannelGrid(10, 5, 5, 2, 2);
    const inlet: PortRegion = { shape: 'box', min: [-0.001, -1, -1], max: [0.001, 1, 1] };
    const outlet: PortRegion = { shape: 'box', min: [0.0044, 0.0044, 0.0044], max: [0.0046, 0.0046, 0.0046] };
    const res = serializeLabelRun(grid, inlet, outlet);
    cases.push(
      finish(
        'label-leak-undersized-outlet',
        { grid: { nx: grid.nx, ny: grid.ny, nz: grid.nz, dx: grid.dx, origin: grid.origin, solid: Array.from(grid.solid) }, inlet, outlet },
        res,
        'CHANNEL_PORT_LEAK is the case under test — a critical warning is the expected/asserted outcome, not an accidental threshold trip.',
      ),
    );
  }

  // 4. sphere-snap case — inlet sphere misses directly, snaps within 3x radius.
  {
    const grid = sampleGrid();
    const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };
    const inlet: PortRegion = { shape: 'sphere', center: [0.0015, 0.0065, 0.0045], radius: 0.0006 };
    const res = serializeLabelRun(grid, inlet, outlet);
    cases.push(
      finish(
        'label-sphere-snap',
        { generator: 'samplePlate', voxelSize: 1e-3, inlet, outlet },
        res,
        'CHANNEL_PORT_SNAPPED is the case under test — an info-severity warning is the expected/asserted outcome.',
      ),
    );
  }

  // 5. unfed-component case — one channel's outlet region does not reach it.
  {
    // Two independent straight channels; only channel 0 gets a real outlet
    // match, channel 1's mouth is left un-sealed by a tiny outlet elsewhere,
    // so it is VOID_OUTSIDE (not even internal) OR internal-but-unfed. Use
    // two DISJOINT sealed channels so one is fed and one is internal-unfed:
    // build a grid with two parallel bores; only bore 0 is spanned by both
    // port regions (bore 1's y is outside the box regions but it is sealed by
    // its own end walls being solid, so its mouths are never open at all —
    // instead carve BOTH ends of bore1 open and seal only bore0's ends).
    const nx = 12;
    const ny = 8;
    const nz = 5;
    const solid = new Uint8Array(nx * ny * nz).fill(1);
    const carveRow = (j: number, k: number) => {
      for (let i = 0; i < nx; i++) solid[i + nx * j + nx * ny * k] = 0;
    };
    carveRow(2, 2); // bore 0 — fed
    carveRow(5, 2); // bore 1 — internal (sealed by same regions) but NOT fed (regions only cover bore 0's y)
    const grid: VoxelGrid = { nx, ny, nz, dx: 1e-3, origin: [0, 0, 0], solid };
    // Regions seal bore 0's mouths (j=2) AND bore 1's mouths (j=5) so bore 1
    // stays internal (sealed) but is NOT fed by name because... regions need
    // to physically be big enough to cap BOTH y=2 and y=5 mouths so both are
    // internal; but resolvePorts assigns per-cell inside the region, so if the
    // region covers only y=2, bore 1's mouth (y=5) is left open -> bore 1
    // floods VOID_OUTSIDE. To keep bore 1 INTERNAL AND UNFED (the case we
    // want), make its mouths sealed too by widening the region's y-range but
    // its cells never "inside" match — actually per label.ts, sealing and
    // feeding both key off the SAME cellCenterInRegion test, so a region wide
    // enough to seal bore 1 also feeds it. Instead: cap bore 1's ends with an
    // explicit extra solid wall one cell narrower, i.e. shrink bore 1 to stop
    // one cell short of each domain edge so it is enclosed WITHOUT any port
    // region — always internal, never fed.
    for (const kEnd of [0, nx - 1]) solid[kEnd + nx * 5 + nx * ny * 2] = 1; // cap bore 1's own ends
    const inlet: PortRegion = { shape: 'box', min: [-0.001, 0.0015, 0.0015], max: [0.001, 0.0025, 0.0025] };
    const outlet: PortRegion = {
      shape: 'box',
      min: [(nx - 1) * 1e-3 - 0.0005, 0.0015, 0.0015],
      max: [(nx - 1) * 1e-3 + 0.0005, 0.0025, 0.0025],
    };
    const res = serializeLabelRun(grid, inlet, outlet);
    cases.push(
      finish(
        'label-unfed-component',
        { grid: { nx, ny, nz, dx: grid.dx, origin: grid.origin, solid: Array.from(solid) }, inlet, outlet },
        res,
        'CHANNEL_UNFED is the case under test — a warning-severity flag on the enclosed-but-unfed bore is the expected outcome.',
      ),
    );
  }

  return cases;
}

// ---------------------------------------------------------------------------
// geodesic/
// ---------------------------------------------------------------------------

class GridPaint {
  readonly nx: number;
  readonly ny: number;
  readonly nz: number;
  readonly dx: number;
  readonly cellState: Uint8Array;
  constructor(nx: number, ny: number, nz: number, dx: number) {
    this.nx = nx;
    this.ny = ny;
    this.nz = nz;
    this.dx = dx;
    this.cellState = new Uint8Array(nx * ny * nz).fill(1);
  }
  lin(i: number, j: number, k: number): number {
    return i + this.nx * (j + this.ny * k);
  }
  carve(i: number, j: number, k: number): void {
    this.cellState[this.lin(i, j, k)] = 0;
  }
  carveBox(i0: number, i1: number, j0: number, j1: number, k0: number, k1: number): void {
    for (let k = k0; k <= k1; k++) for (let j = j0; j <= j1; j++) for (let i = i0; i <= i1; i++) this.carve(i, j, k);
  }
  isVoid(i: number, j: number, k: number): boolean {
    return i >= 0 && i < this.nx && j >= 0 && j < this.ny && k >= 0 && k < this.nz && this.cellState[this.lin(i, j, k)] === 0;
  }
  voidCells(): Int32Array {
    const out: number[] = [];
    for (let idx = 0; idx < this.cellState.length; idx++) if (this.cellState[idx] === 0) out.push(idx);
    return Int32Array.from(out);
  }
  wettedFaces(): { faceSolidCell: Int32Array; faceVoidCell: Int32Array } {
    const solidArr: number[] = [];
    const voidArr: number[] = [];
    const dirs: Array<[number, number, number]> = [
      [1, 0, 0],
      [-1, 0, 0],
      [0, 1, 0],
      [0, -1, 0],
      [0, 0, 1],
      [0, 0, -1],
    ];
    for (let k = 0; k < this.nz; k++) {
      for (let j = 0; j < this.ny; j++) {
        for (let i = 0; i < this.nx; i++) {
          if (this.cellState[this.lin(i, j, k)] !== 1) continue;
          for (const [di, dj, dk] of dirs) {
            const ni = i + di;
            const nj = j + dj;
            const nk = k + dk;
            if (this.isVoid(ni, nj, nk)) {
              solidArr.push(this.lin(i, j, k));
              voidArr.push(this.lin(ni, nj, nk));
            }
          }
        }
      }
    }
    return { faceSolidCell: Int32Array.from(solidArr), faceVoidCell: Int32Array.from(voidArr) };
  }
}

function serializeChannelBins(input: ChannelGeodesicInput) {
  const res = channelGeodesic(input);
  // sOfCell legitimately carries +Infinity at unreachable (dead-pocket) cells
  // per the geodesic.ts contract — pass the typed array THROUGH so the
  // canonicalizer's typed-array NaN/Infinity→null policy applies (goldens.ts),
  // instead of pre-flattening with Array.from (which would make canonicalize
  // treat it as a plain-number path and throw on the non-finite scalar).
  return {
    nBins: res.nBins,
    ds: res.ds,
    L: res.L,
    sOfCell: res.sOfCell,
    binOfCell: res.binOfCell,
    binOfFace: res.binOfFace,
    A: res.A,
    Pw: res.Pw,
    Dh: res.Dh,
    volume: res.volume,
    avgDh: res.avgDh,
    branched: res.branched,
  };
}

function serializeInput(input: ChannelGeodesicInput) {
  return {
    nx: input.nx,
    ny: input.ny,
    nz: input.nz,
    dx: input.dx,
    cells: Array.from(input.cells),
    inletCells: Array.from(input.inletCells),
    outletCells: Array.from(input.outletCells),
    faceSolidCell: Array.from(input.faceSolidCell),
    faceVoidCell: Array.from(input.faceVoidCell),
  };
}

export function buildGeodesicCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];
  const dx = 1e-3;

  // 1. straight channel — hand anchors A=2e-5, Pw=0.018, Dh=40/9mm, L=0.056.
  {
    const LEN = 56;
    const NY = 5;
    const NZ = 4;
    const g = new GridPaint(LEN + 2, NY + 2, NZ + 2, dx);
    g.carveBox(1, LEN, 1, NY, 1, NZ);
    const cells = g.voidCells();
    const inletList: number[] = [];
    const outletList: number[] = [];
    for (let k = 1; k <= NZ; k++) {
      for (let j = 1; j <= NY; j++) {
        inletList.push(g.lin(1, j, k));
        outletList.push(g.lin(LEN, j, k));
      }
    }
    const { faceSolidCell, faceVoidCell } = g.wettedFaces();
    const input: ChannelGeodesicInput = {
      nx: g.nx,
      ny: g.ny,
      nz: g.nz,
      dx,
      cells,
      inletCells: Int32Array.from(inletList),
      outletCells: Int32Array.from(outletList),
      faceSolidCell,
      faceVoidCell,
    };
    const res = channelGeodesic(input);
    cases.push(
      finish('geodesic-straight-channel', serializeInput(input), {
        ...serializeChannelBins(input),
        anchors: {
          A_m2: 2e-5,
          Pw_m: 0.018,
          Dh_m: 40 / 9 / 1000,
          L_m: 0.056,
          A_actual: res.A[25],
          Pw_actual: res.Pw[25],
          Dh_actual: res.Dh[25],
          L_actual: res.L,
        },
      }),
    );
  }

  // 2. serpentine — 3 legs joined by 2 turns.
  {
    const LEGX = 30;
    const GAP = 8;
    const nx = LEGX + 3;
    const ny = 3 * GAP + 3;
    const nz = 3;
    const g = new GridPaint(nx, ny, nz, dx);
    const k = 1;
    const jA = 1;
    const jB = GAP + 1;
    const jC = 2 * GAP + 1;
    for (let i = 1; i <= LEGX; i++) g.carve(i, jA, k);
    for (let j = jA; j <= jB; j++) g.carve(LEGX, j, k);
    for (let i = 1; i <= LEGX; i++) g.carve(i, jB, k);
    for (let j = jB; j <= jC; j++) g.carve(1, j, k);
    for (let i = 1; i <= LEGX; i++) g.carve(i, jC, k);
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, jA, k)]),
      outletCells: Int32Array.from([g.lin(LEGX, jC, k)]),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-serpentine', serializeInput(input), serializeChannelBins(input)));
  }

  // 3. dead pocket (stub, reachable) — folds into last-bin-adjacent bins.
  {
    const nx = 43;
    const ny = 9;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    const jMain = 2;
    const kMain = 2;
    for (let i = 1; i <= 40; i++) g.carve(i, jMain, kMain);
    for (let j = jMain + 1; j <= jMain + 4; j++) g.carve(20, j, kMain);
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, jMain, kMain)]),
      outletCells: Int32Array.from([g.lin(40, jMain, kMain)]),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-dead-pocket-reachable', serializeInput(input), serializeChannelBins(input)));
  }

  // 4. disconnected dead pocket — s = +Infinity folds to last bin.
  {
    const nx = 33;
    const ny = 9;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    for (let i = 1; i <= 30; i++) g.carve(i, 2, 2);
    g.carve(2, 6, 2);
    g.carve(3, 6, 2);
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, 2, 2)]),
      outletCells: Int32Array.from([g.lin(30, 2, 2)]),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-disconnected-pocket', serializeInput(input), serializeChannelBins(input)));
  }

  // 5. branched (parallel-leg lump inflates volume past 1.5x rep-area x L).
  {
    const nx = 40;
    const ny = 14;
    const nz = 14;
    const g = new GridPaint(nx, ny, nz, dx);
    const jMain = 2;
    const kMain = 2;
    for (let i = 1; i <= 36; i++) g.carve(i, jMain, kMain);
    g.carveBox(16, 20, jMain, jMain + 7, kMain, kMain + 7);
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, jMain, kMain)]),
      outletCells: Int32Array.from([g.lin(36, jMain, kMain)]),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-branched', serializeInput(input), serializeChannelBins(input)));
  }

  // 6. unreachable outlet — no throw, branched=true, finite positive L.
  {
    const nx = 40;
    const ny = 7;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    for (let i = 1; i <= 15; i++) g.carve(i, 2, 2);
    for (let i = 20; i <= 35; i++) g.carve(i, 4, 2);
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, 2, 2)]),
      outletCells: Int32Array.from([g.lin(35, 4, 2)]),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-unreachable-outlet', serializeInput(input), serializeChannelBins(input)));
  }

  // 7. wide multi-source slab — heap tie-break stress.
  {
    const g = new GridPaint(20, 8, 8, dx);
    g.carveBox(1, 18, 1, 6, 1, 6);
    const inlet: number[] = [];
    const outlet: number[] = [];
    for (let kk = 1; kk <= 6; kk++)
      for (let jj = 1; jj <= 6; jj++) {
        inlet.push(g.lin(1, jj, kk));
        outlet.push(g.lin(18, jj, kk));
      }
    const input: ChannelGeodesicInput = {
      nx: 20,
      ny: 8,
      nz: 8,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from(inlet),
      outletCells: Int32Array.from(outlet),
      ...g.wettedFaces(),
    };
    cases.push(finish('geodesic-wide-slab-ties', serializeInput(input), serializeChannelBins(input)));
  }

  return cases;
}

// ---------------------------------------------------------------------------
// correlations/
// ---------------------------------------------------------------------------

const GW1_STATE = {
  Dh: 0.005,
  G: 300,
  x: 0.2,
  qpp: 20000,
  rhoF: 1295,
  rhoG: 14.4,
  muF: 2.67e-4,
  muG: 1.07e-5,
  kF: 0.092,
  PrF: 3.8,
  hfg: 1.986e5,
  pr: 0.072,
  mGramsPerMol: 102,
};

function correlationPanelPoint(inp: typeof GW1_STATE & { horizontal: boolean; G?: number }) {
  const state = { ...GW1_STATE, ...inp };
  const gwFull: GungorWintertonInput = { ...state };
  const factors = gwFactors(gwFull);
  const gw = gungorWinterton(gwFull);
  const cooper = cooperPoolH(state.pr, state.mGramsPerMol, state.qpp);
  const Co = convectionNumber(state.x, state.rhoG, state.rhoF);
  const Bo = factors.Bo;
  const FrL = froudeL(state.G, state.rhoF, state.Dh);
  const kandRes = kandlikar({ Co, Bo, FrL, hL: factors.hL, ffl: 1.63, horizontal: state.horizontal });
  const dbNu = dittusBoelterNu(factors.ReL, state.PrF);
  const gnNu = gnielinskiNu(1e4, state.PrF);
  const spNu2300 = singlePhaseNu(2300, state.PrF);
  const spNu4000 = singlePhaseNu(4000, state.PrF);
  const zuber = zuberCHF(state.rhoF, state.rhoG, state.hfg, 0.0106);
  return {
    state,
    intermediates: { ReL: factors.ReL, hL: factors.hL, Bo, Xtt: factors.Xtt, E: factors.E, S: factors.S, Fr: factors.Fr, Co, FrL, dbNu, gnNu, spNu2300, spNu4000, zuber },
    gwFinal: gw.h,
    cooperFinal: cooper,
    kandFinal: kandRes.h,
    kandConvective: kandRes.convective,
    kandNucleate: kandRes.nucleate,
  };
}

export function buildCorrelationsCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  // 5 hand-anchored panel vectors (correlations.test.ts, copied constants).
  const panels: Array<{ id: string; overrides: Partial<typeof GW1_STATE> & { horizontal: boolean } }> = [
    { id: 'gw1-vertical', overrides: { horizontal: false } },
    { id: 'gw2-horizontal-lowG', overrides: { G: 50, horizontal: true } },
    { id: 'gw3-qpp-zero', overrides: { qpp: 0, horizontal: false } },
    { id: 'gw4-x-near-zero', overrides: { x: 1e-6, horizontal: false } },
    { id: 'gw5-x-near-one', overrides: { x: 1 - 1e-6, horizontal: false } },
  ];
  for (const p of panels) {
    const merged = { ...GW1_STATE, ...p.overrides };
    const point = correlationPanelPoint(merged as typeof GW1_STATE & { horizontal: boolean });
    cases.push(finish(`correlations-panel-${p.id}`, point.state, point));
  }

  // 200-point deterministic quasi-random sweep over the validity envelope
  // (design §2.2: Fr<0.05 branch, ReL clamp, x clamps, qpp=0, pr→1). Fixed
  // integer-seeded LCG (Numerical-Recipes constants) — never Math.random.
  const sweep: Array<Record<string, number>> = [];
  const N = 200;
  const rng = makeLcg(0xc0ffee);
  for (let n = 0; n < N; n++) {
    // A few boundary points are pinned exactly (qpp=0, pr near 1, x near 0/1)
    // so the envelope edges named in the design are always covered, not left
    // to chance; the remaining draws fill the interior.
    const G = n === 0 ? 20 : lcgRange(rng, 20, 4000);
    const x = n === 1 ? 1e-6 : n === 2 ? 1 - 1e-6 : lcgRange(rng, 1e-6, 1 - 1e-6);
    const Dh = lcgRange(rng, 1e-3, 2e-2);
    const qpp = n === 3 ? 0 : lcgRange(rng, 0, 3e5);
    const pr = n === 4 ? 0.999 : lcgRange(rng, 1e-4, 0.999);
    const horizontal = rng() < 0.5;
    const point = correlationPanelPoint({ ...GW1_STATE, G, x, Dh, qpp, pr, horizontal });
    sweep.push({
      n,
      G,
      x,
      Dh,
      qpp,
      pr,
      horizontal: horizontal ? 1 : 0,
      gwFinal: point.gwFinal,
      cooperFinal: point.cooperFinal,
      kandFinal: point.kandFinal,
      ReL: point.intermediates.ReL,
      Bo: point.intermediates.Bo,
      Xtt: point.intermediates.Xtt,
      E: point.intermediates.E,
      S: point.intermediates.S,
      Fr: point.intermediates.Fr,
      Co: point.intermediates.Co,
    });
  }
  cases.push(
    finish(
      'correlations-sweep-200',
      {
        generator: 'LCG(seed=0xc0ffee, a=1664525, c=1013904223, m=2^32), N=200',
        ranges: { G: [20, 4000], x: [1e-6, 1 - 1e-6], Dh: [1e-3, 2e-2], qpp: [0, 3e5], pr: [1e-4, 0.999] },
      },
      { points: sweep },
    ),
  );

  // Ffl table + fallback lookups (exact, no sweep needed).
  cases.push(
    finish(
      'correlations-kandlikar-ffl-table',
      { fluids: ['R11', 'R12', 'R22', 'R113', 'R114', 'R134a', 'R152a', 'water', 'R290'] },
      {
        R11: kandlikarFfl('R11'),
        R12: kandlikarFfl('R12'),
        R22: kandlikarFfl('R22'),
        R113: kandlikarFfl('R113'),
        R114: kandlikarFfl('R114'),
        R134a: kandlikarFfl('R134a'),
        R152a: kandlikarFfl('R152a'),
        water: kandlikarFfl('water'),
        R290: kandlikarFfl('R290'),
      },
    ),
  );

  return cases;
}

// ---------------------------------------------------------------------------
// wallFlux/
// ---------------------------------------------------------------------------

const WF_STATE = {
  G: 300,
  x: 0.2,
  Dh: 0.005,
  rhoF: 1295,
  rhoG: 14.4,
  muF: 2.67e-4,
  muG: 1.07e-5,
  kF: 0.092,
  PrF: 3.8,
  hfg: 1.986e5,
  pr: 0.072,
  mGramsPerMol: 102,
  horizontal: false,
} as const;

/** Relative distance of a solved qpp from the bracket cap (margin-rule check). */
function marginFromCap(qpp: number, cap: number): number {
  return Math.abs(qpp - cap) / cap;
}

export function buildWallFluxCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  const runCase = (id: string, inp: WallFluxInput, marginWaiver?: string) => {
    const r = solveWallFlux(inp);
    // Generator margin rule: reject/regenerate any case whose root sits
    // within 1e-6 relative of the bracket cap (sign-flip ambiguity), UNLESS
    // it's the deliberately-tripped runaway/chf case (waived explicitly).
    if (!marginWaiver) {
      let cap = Q_HARD_CAP;
      if (inp.sigma > 0) {
        const chfCap = 0.8 * zuberCHF(inp.state.rhoF, inp.state.rhoG, inp.state.hfg, inp.sigma);
        if (chfCap < cap) cap = chfCap;
      }
      const margin = marginFromCap(r.qpp, cap);
      if (margin < 1e-6) {
        throw new Error(`wallFlux case '${id}': root within 1e-6 rel of the bracket cap (margin=${margin}) — regenerate with a different input.`);
      }
    }
    cases.push(
      finish(
        id,
        inp,
        {
          qpp: r.qpp,
          h: r.h,
          chf: r.chf,
          factors: r.factors,
        },
        marginWaiver,
      ),
    );
  };

  // 1. baseline solve (self-consistent root).
  runCase('wallflux-baseline', { Tw: 253.15 + 4, Tf: 253.15, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0.0106 });

  // 2. dT <= 0 (two sub-cases).
  runCase('wallflux-dt-zero', { Tw: 250, Tf: 250, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0.0106 });
  runCase('wallflux-dt-negative', { Tw: 245, Tf: 250, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0.0106 });

  // 3. runaway / CHF cap (deliberately tripped — waived from the margin rule).
  runCase(
    'wallflux-runaway-chf',
    { Tw: 340, Tf: 260, state: { ...WF_STATE, hfg: 5e4 }, laggedQpp: 20_000, sigma: 0.001 },
    'Deliberately-tripped runaway/CHF case (design mandate) — qpp is clamped to the bracket cap by construction, so it necessarily sits at margin 0 from the cap.',
  );

  // 4. sigma <= 0 disables the CHF cap (hard cap only).
  runCase('wallflux-sigma-zero', { Tw: 253.15 + 4, Tf: 253.15, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0 });

  // 5. low-G boiling-dominated regime (the case the lagged-E freeze exists for).
  runCase('wallflux-low-g', { Tw: 254, Tf: 250, state: { ...WF_STATE, G: 50 }, laggedQpp: 40_000, sigma: 0.0106 });

  // 6. moderate superheat sweep points (monotonicity spot checks).
  runCase('wallflux-dt-0_5K', { Tw: 260.5, Tf: 260, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0.0106 });
  runCase('wallflux-dt-8K', { Tw: 268, Tf: 260, state: { ...WF_STATE }, laggedQpp: 20_000, sigma: 0.0106 });

  return cases;
}

// ---------------------------------------------------------------------------
// march/
// ---------------------------------------------------------------------------

const MARCH_BASE: SatSample = {
  Tbubble: 250,
  Tdew: 250,
  hF: 200_000,
  hG: 400_000,
  hfg: 200_000,
  rhoF: 1200,
  rhoG: 10,
  muF: 2e-4,
  muG: 1e-5,
  kF: 0.09,
  kG: 0.012,
  cpF: 1400,
  cpG: 900,
  sigma: 0.01,
};

function marchFakeInterp(tSlopePerPa = 0, pRef = 300_000): SatInterp {
  return {
    at(P: number): SatSample {
      const T = 250 + tSlopePerPa * (P - pRef);
      return { ...MARCH_BASE, Tbubble: T, Tdew: T };
    },
    clampedLow: false,
    clampedHigh: false,
  };
}

function marchUniformBins(nBins: number, ds: number, A: number, Dh: number) {
  const mk = (v: number) => {
    const a = new Float64Array(nBins);
    a.fill(v);
    return a;
  };
  return {
    nBins,
    ds,
    L: nBins * ds,
    sOfCell: new Float64Array(0),
    binOfCell: new Int16Array(0),
    binOfFace: new Int16Array(0),
    A: mk(A),
    Pw: mk((4 * A) / Dh),
    Dh: mk(Dh),
    volume: nBins * ds * A,
    avgDh: Dh,
    branched: false,
  };
}

const MARCH_A0 = 2e-5;
const MARCH_DH0 = (4 * MARCH_A0) / 0.018;

function serializeMarchResult(r: ReturnType<typeof marchChannel>) {
  return {
    P: Array.from(r.P),
    h: Array.from(r.h),
    x: Array.from(r.x),
    Tf: Array.from(r.Tf),
    G: Array.from(r.G),
    exit: r.exit,
    dP: r.dP,
    charge: r.charge,
    pressureFloored: r.pressureFloored,
  };
}

function serializeMarchInputForFixture(inp: MarchInput, tSlopePerPa: number) {
  return {
    mdot: inp.mdot,
    bins: {
      nBins: inp.bins.nBins,
      ds: inp.bins.ds,
      L: inp.bins.L,
      A: Array.from(inp.bins.A),
      Pw: Array.from(inp.bins.Pw),
      Dh: Array.from(inp.bins.Dh),
      volume: inp.bins.volume,
      avgDh: inp.bins.avgDh,
      branched: inp.bins.branched,
    },
    inletP: inp.inletP,
    inletH: inp.inletH,
    Q: Array.from(inp.Q),
    pFloor: inp.pFloor,
    satSample: MARCH_BASE,
    tSlopePerPa,
  };
}

export function buildMarchCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  const run = (id: string, over: Partial<MarchInput> & { tSlopePerPa?: number } = {}) => {
    const { tSlopePerPa, ...marchOver } = over;
    const bins = marchUniformBins(20, 0.005, MARCH_A0, MARCH_DH0);
    const inp: MarchInput = {
      mdot: 0.01,
      bins,
      inletP: 300_000,
      inletH: 240_000,
      Q: new Float64Array(bins.nBins).fill(10),
      interp: marchFakeInterp(tSlopePerPa ?? 0),
      pFloor: 50_000,
      ...marchOver,
    };
    const r = marchChannel(inp);
    cases.push(finish(id, serializeMarchInputForFixture(inp, tSlopePerPa ?? 0), serializeMarchResult(r)));
  };

  // 1. energy invariant / linear h,x (base case).
  run('march-energy-invariant-linear');

  // 2. all-liquid, adiabatic (subcooled 5K).
  run('march-all-liquid-adiabatic', { inletH: 200_000 - 1400 * 5, Q: new Float64Array(20) });

  // 3. two-phase, P-dependent Tsat glide.
  run('march-two-phase-glide', { Q: new Float64Array(20), tSlopePerPa: 1e-4 });

  // 4. vapor charge ordering (superheated inlet, adiabatic).
  run('march-vapor-adiabatic', { inletH: 410_000, Q: new Float64Array(20) });

  // 5. pressure floor clamp (absurdly tight channel).
  {
    const bins = marchUniformBins(20, 0.005, 1e-8, 1e-4);
    const inp: MarchInput = {
      mdot: 0.05,
      bins,
      inletP: 300_000,
      inletH: 240_000,
      Q: new Float64Array(bins.nBins).fill(10),
      interp: marchFakeInterp(),
      pFloor: 50_000,
    };
    const r = marchChannel(inp);
    cases.push(
      finish(
        'march-pressure-floor-clamp',
        serializeMarchInputForFixture(inp, 0),
        serializeMarchResult(r),
        'pressureFloored=true is the case under test — the march is deliberately given an absurdly tight channel to trip the floor clamp.',
      ),
    );
  }

  // 6. superheated exit (quality null + positive superheat).
  run('march-superheated-exit', { inletH: 390_000, Q: new Float64Array(20).fill(20) });

  return cases;
}

// ---------------------------------------------------------------------------
// flowSplit/
// ---------------------------------------------------------------------------

const FS_BASE: SatSample = {
  Tbubble: 250,
  Tdew: 250,
  hF: 200_000,
  hG: 400_000,
  hfg: 200_000,
  rhoF: 1200,
  rhoG: 10,
  muF: 2e-4,
  muG: 1e-5,
  kF: 0.09,
  kG: 0.012,
  cpF: 1400,
  cpG: 900,
  sigma: 0.01,
};
const FS_INTERP: SatInterp = { at: () => ({ ...FS_BASE }), clampedLow: false, clampedHigh: false };
const FS_A0 = 2e-5;
const FS_DH0 = (4 * FS_A0) / 0.018;

function fsUniformBins(nBins: number, ds: number, A: number, Dh: number) {
  const mk = (v: number) => {
    const a = new Float64Array(nBins);
    a.fill(v);
    return a;
  };
  return {
    nBins,
    ds,
    L: nBins * ds,
    sOfCell: new Float64Array(0),
    binOfCell: new Int16Array(0),
    binOfFace: new Int16Array(0),
    A: mk(A),
    Pw: mk((4 * A) / Dh),
    Dh: mk(Dh),
    volume: nBins * ds * A,
    avgDh: Dh,
    branched: false,
  };
}

function serializeSplitResult(r: ReturnType<typeof splitFlow>) {
  return {
    mdot: Array.from(r.mdot),
    dP: Array.from(r.dP),
    dPCommon: r.dPCommon,
    spread: r.spread,
    iterations: r.iterations,
    converged: r.converged,
    ledinegg: r.ledinegg,
    ratio: r.ratio,
  };
}

/** Fake march result carrying only dP (splitFlow reads nothing else from it). */
function fakeMarchResult(dP: number) {
  const z = new Float64Array(0);
  return { P: z, h: z, x: z, Tf: z, G: z, exit: { P: 0, h: 0, quality: 0, superheat: 0 }, dP, charge: 0, pressureFloored: false };
}

export function buildFlowSplitCases(): ModuleCase[] {
  const cases: ModuleCase[] = [];

  const checkMargin = (id: string, r: ReturnType<typeof splitFlow>, tol: number) => {
    if (r.converged && r.spread >= 0.9 * tol) {
      throw new Error(`flowSplit case '${id}': exit spread ${r.spread} not < 0.9x tolerance ${tol} — adjust the case.`);
    }
  };

  // 1. two identical channels — exact halves, converges immediately.
  {
    const bins = [fsUniformBins(20, 0.005, FS_A0, FS_DH0), fsUniformBins(20, 0.005, FS_A0, FS_DH0)];
    const evalFn = (i: number, mdot: number) =>
      marchChannel({ mdot, bins: bins[i], inletP: 300_000, inletH: 220_000, Q: new Float64Array(bins[i].nBins).fill(5), interp: FS_INTERP, pFloor: 50_000 });
    const r = splitFlow(0.02, new Float64Array([FS_A0, FS_A0]), evalFn);
    checkMargin('flowsplit-two-identical', r, 1e-3);
    cases.push(
      finish(
        'flowsplit-two-identical',
        { mdotTotal: 0.02, meanAreas: [FS_A0, FS_A0], qPerBin: 5, channelBins: [20, 20] },
        serializeSplitResult(r),
      ),
    );
  }

  // 2. three channels, different lengths.
  {
    const bins = [fsUniformBins(20, 0.005, FS_A0, FS_DH0), fsUniformBins(30, 0.005, FS_A0, FS_DH0), fsUniformBins(40, 0.005, FS_A0, FS_DH0)];
    const evalFn = (i: number, mdot: number) =>
      marchChannel({ mdot, bins: bins[i], inletP: 300_000, inletH: 220_000, Q: new Float64Array(bins[i].nBins).fill(4), interp: FS_INTERP, pFloor: 50_000 });
    const r = splitFlow(0.03, new Float64Array([FS_A0, FS_A0, FS_A0]), evalFn);
    checkMargin('flowsplit-three-lengths', r, 1e-3);
    cases.push(
      finish(
        'flowsplit-three-lengths',
        { mdotTotal: 0.03, meanAreas: [FS_A0, FS_A0, FS_A0], qPerBin: 4, channelBins: [20, 30, 40] },
        serializeSplitResult(r),
      ),
    );
  }

  // 3. Ledinegg non-monotone (N-shaped dP(mdot)).
  {
    const nShape = (m: number): number => 2e5 - 1e7 * m + 4e8 * m * m;
    const evalFn = (i: number, m: number) => fakeMarchResult(i === 0 ? nShape(m) : 8e6 * m);
    const r = splitFlow(0.02, new Float64Array([FS_A0, FS_A0]), evalFn);
    cases.push(
      finish(
        'flowsplit-ledinegg-nshape',
        { mdotTotal: 0.02, meanAreas: [FS_A0, FS_A0], shape: 'nShape ch0 = 2e5 - 1e7*m + 4e8*m^2; ch1 = 8e6*m' },
        serializeSplitResult(r),
        'ledinegg=true is the case under test (deliberately non-monotone characteristic) — the spread-margin rule does not apply since the map is intentionally pathological.',
      ),
    );
  }

  // 4. near-blocked channel — floor respected.
  {
    const bins = [fsUniformBins(20, 0.005, FS_A0, FS_DH0), fsUniformBins(200, 0.005, FS_A0 / 6, FS_DH0 / 3)];
    const evalFn = (i: number, mdot: number) =>
      marchChannel({ mdot, bins: bins[i], inletP: 300_000, inletH: 220_000, Q: new Float64Array(bins[i].nBins).fill(2), interp: FS_INTERP, pFloor: 50_000 });
    const r = splitFlow(0.02, new Float64Array([FS_A0, FS_A0 / 6]), evalFn);
    cases.push(
      finish(
        'flowsplit-near-blocked-floor',
        { mdotTotal: 0.02, meanAreas: [FS_A0, FS_A0 / 6], qPerBin: 2, channelBins: [20, 200] },
        serializeSplitResult(r),
        'ratio > 2 (large maldistribution) is the case under test — the near-blocked channel deliberately sits far from the spread-convergence margin story (it tests the floor, not the spread tolerance).',
      ),
    );
  }

  // 5. single channel — trivial, zero iterations.
  {
    const bins = [fsUniformBins(20, 0.005, FS_A0, FS_DH0)];
    const evalFn = (i: number, mdot: number) =>
      marchChannel({ mdot, bins: bins[i], inletP: 300_000, inletH: 220_000, Q: new Float64Array(bins[i].nBins).fill(5), interp: FS_INTERP, pFloor: 50_000 });
    const r = splitFlow(0.01, new Float64Array([FS_A0]), evalFn);
    cases.push(
      finish('flowsplit-single-channel', { mdotTotal: 0.01, meanAreas: [FS_A0], qPerBin: 5, channelBins: [20] }, serializeSplitResult(r)),
    );
  }

  // 6. sample-plate-shaped split: 5 channels, uneven Q per bin (mirrors couple's heating).
  {
    const nCh = 5;
    const binsList = Array.from({ length: nCh }, () => fsUniformBins(56, 0.001, FS_A0, FS_DH0));
    const qPerCh = [3, 6, 8, 6, 3]; // mirror-symmetric uneven heating, W/bin
    const evalFn = (i: number, mdot: number) =>
      marchChannel({ mdot, bins: binsList[i], inletP: 300_000, inletH: 220_000, Q: new Float64Array(binsList[i].nBins).fill(qPerCh[i]), interp: FS_INTERP, pFloor: 50_000 });
    const meanAreas = new Float64Array(nCh).fill(FS_A0);
    const r = splitFlow(0.005, meanAreas, evalFn);
    checkMargin('flowsplit-sample-plate-shaped', r, 1e-3);
    cases.push(
      finish(
        'flowsplit-sample-plate-shaped',
        { mdotTotal: 0.005, meanAreas: Array.from(meanAreas), qPerBinPerChannel: qPerCh, channelBins: binsList.map((b) => b.nBins) },
        serializeSplitResult(r),
      ),
    );
  }

  return cases;
}

// ---------------------------------------------------------------------------
// couple/
// ---------------------------------------------------------------------------

function syntheticCoupleTable(): SatTable {
  const n = 16;
  const P = new Float64Array(n);
  const pLo = 5e4;
  const pHi = 5e5;
  for (let i = 0; i < n; i++) P[i] = Math.exp(Math.log(pLo) + ((Math.log(pHi) - Math.log(pLo)) * i) / (n - 1));
  const c = (v: number) => {
    const a = new Float64Array(n);
    a.fill(v);
    return a;
  };
  return {
    fluid: 'TESTFLUID',
    Pcrit: 4e6,
    Tcrit: 374,
    molarMass: 0.102,
    P,
    Tbubble: c(250),
    Tdew: c(250),
    hF: c(200_000),
    hG: c(400_000),
    rhoF: c(1200),
    rhoG: c(10),
    muF: c(2e-4),
    muG: c(1e-5),
    kF: c(0.09),
    kG: c(0.012),
    cpF: c(1400),
    cpG: c(900),
    sigma: c(0.01),
  };
}

function serializeSatTable(t: SatTable) {
  return {
    fluid: t.fluid,
    Pcrit: t.Pcrit,
    Tcrit: t.Tcrit,
    molarMass: t.molarMass,
    P: Array.from(t.P),
    Tbubble: Array.from(t.Tbubble),
    Tdew: Array.from(t.Tdew),
    hF: Array.from(t.hF),
    hG: Array.from(t.hG),
    rhoF: Array.from(t.rhoF),
    rhoG: Array.from(t.rhoG),
    muF: Array.from(t.muF),
    muG: Array.from(t.muG),
    kF: Array.from(t.kF),
    kG: Array.from(t.kG),
    cpF: Array.from(t.cpF),
    cpG: Array.from(t.cpG),
    sigma: Array.from(t.sigma),
  };
}

interface CoupleSetup {
  input: import('../types').PlateSimInput;
  grid: VoxelGrid;
  neumann: NeumannSource[];
}

function coupleSetup(): CoupleSetup {
  const mesh = generateSamplePlate();
  const vox = voxelize(mesh, 0.001);
  if (!vox.ok) throw new Error('sample plate voxelization failed');
  const grid = vox.grid;
  const rect = { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200 };
  const cells = findLoadedCells(grid, rect);
  const perCell = rect.power / cells.length;
  const neumann: NeumannSource[] = cells.map((cell) => ({ cell, Q: perCell }));
  const input: import('../types').PlateSimInput = {
    mesh,
    voxelSize: 0.001,
    material: { name: 'copper', k: 390 },
    hCoolant: 5000,
    Tcoolant: 250,
    wettedMode: 'internalChannels',
    load: { sources: [rect] },
    channels: {
      refrigerant: 'TESTFLUID',
      mdotTotal: 0.005,
      inletPressure: 3e5,
      inletEnthalpy: 220_000,
      inlet: { shape: 'box', min: [0.0015, 0, 0], max: [0.004, 0.06, 0.008] },
      outlet: { shape: 'box', min: [0.056, 0, 0], max: [0.0585, 0.06, 0.008] },
    },
  };
  return { input, grid, neumann };
}

/** Deterministic 200-cell sample-index list over the full voxel field. */
function sampleIndices(total: number, count: number): number[] {
  if (total <= count) return Array.from({ length: total }, (_, i) => i);
  const out: number[] = [];
  const stride = total / count;
  for (let i = 0; i < count; i++) out.push(Math.floor(i * stride));
  return out;
}

function serializePlateChannelsResult(ch: import('../types').PlateChannelsResult) {
  return {
    channels: ch.channels.map((c) => ({
      id: c.id,
      cellCount: c.cellCount,
      length: c.length,
      volume: c.volume,
      avgHydraulicDiameter: c.avgHydraulicDiameter,
      mdot: c.mdot,
      dP: c.dP,
      exitQuality: c.exitQuality,
      exitSuperheat: c.exitSuperheat,
      dryout: c.dryout,
      dryoutS: c.dryoutS,
      dryoutMarginK: c.dryoutMarginK,
      hMean: c.hMean,
      charge: c.charge,
      s: Array.from(c.s),
      h: Array.from(c.h),
      x: Array.from(c.x),
      P: Array.from(c.P),
      Tf: Array.from(c.Tf),
      qpp: Array.from(c.qpp),
    })),
    nBins: ch.nBins,
    totalDP: ch.totalDP,
    mixedExitEnthalpy: ch.mixedExitEnthalpy,
    mixedExitSuperheat: ch.mixedExitSuperheat,
    duty: ch.duty,
    outerIterations: ch.outerIterations,
    converged: ch.converged,
    channelIdAtSample: undefined as number[] | undefined,
    sBinAtSample: undefined as number[] | undefined,
  };
}

/**
 * Encode a scalar that may legitimately be +Infinity (couple.ts's bootstrap
 * eval reports fNorm=qRes=+Infinity — there is no previous iterate to diff
 * against yet) as a JSON-safe value. `null` matches the canonicalizer's
 * typed-array NaN/Infinity policy (goldens.ts) so both encodings agree on one
 * convention across this fixture set.
 */
function encodeMaybeInfinite(n: number): number | null {
  return Number.isFinite(n) ? n : null;
}

/** Run couple for a given table, capturing the outer trajectory. */
function runCoupleFixture(table: SatTable) {
  const { input, grid, neumann } = coupleSetup();
  const trajectory: Array<{ evalIndex: number; fNorm: number | null; qRes: number | null; cgIterations: number }> = [];
  const args: CoupleArgs = {
    input,
    grid,
    table,
    neumann,
    appliedPower: 200,
    onOuterEvaluation: (step) =>
      trajectory.push({
        evalIndex: step.evalIndex,
        fNorm: encodeMaybeInfinite(step.fNorm),
        qRes: encodeMaybeInfinite(step.qRes),
        cgIterations: step.cgIterations,
      }),
  };
  const out = runCoupledChannels(args);
  if (!out.ok) throw new Error(`couple fixture: runCoupledChannels returned ok:false (${out.warnings.map((w) => w.code).join(', ')})`);

  const total = grid.nx * grid.ny * grid.nz;
  const idxList = sampleIndices(total, 200);
  const Tsample = idxList.map((idx) => {
    const v = out.sol.T[idx];
    return Number.isFinite(v) ? v : null;
  });
  const Thash = fnv1aFloat64(out.sol.T);

  return {
    input: {
      voxelSize: input.voxelSize,
      material: input.material,
      hCoolant: input.hCoolant,
      Tcoolant: input.Tcoolant,
      wettedMode: input.wettedMode,
      load: input.load,
      channels: input.channels,
      generator: 'samplePlate',
      satTable: serializeSatTable(table),
      neumannRect: { x: 0.01, y: 0.01, w: 0.04, d: 0.04, power: 200 },
      appliedPower: 200,
    },
    expected: {
      trajectory,
      channels: serializePlateChannelsResult(out.channels),
      warningCodes: out.warnings.map((w) => w.code).sort(),
      provenance: out.provenance,
      wettedArea: out.wettedArea,
      grid: { nx: grid.nx, ny: grid.ny, nz: grid.nz, dx: grid.dx, origin: grid.origin },
      TSampleIndices: idxList,
      TSample: Tsample,
      TFullFieldHash: Thash,
      solOk: out.sol.ok,
      solIterations: out.sol.iterations,
      solResidual: out.sol.residual,
    },
  };
}

/** FNV-1a over a Float64Array's raw bytes (NaN-safe: hashes the bit pattern). */
function fnv1aFloat64(arr: Float64Array): string {
  const bytes = new Uint8Array(arr.buffer, arr.byteOffset, arr.byteLength);
  return fnv1a(bytes);
}

export function buildCoupleCasesSynthetic(): ModuleCase[] {
  const { input, expected } = runCoupleFixture(syntheticCoupleTable());
  return [finish('couple-sample-plate-synthetic', input, expected)];
}

/** R134a variant needs a real PropsAPI — called separately by the exporter (async). */
export async function buildCoupleCaseR134a(props: PropsAPI): Promise<ModuleCase> {
  const { table, warnings } = buildSatTable(props, 'R134a', 1.2e5, 4.8e5);
  if (!table) {
    throw new Error(`couple R134a fixture: buildSatTable failed (${warnings.map((w) => w.code).join(', ')})`);
  }
  const { input, expected } = runCoupleFixture(table);
  return finish('couple-sample-plate-r134a', input, expected);
}

// ---------------------------------------------------------------------------
// flooded/ (E4/P2 M1 — buildFloodedRobin port-parity golden)
// ---------------------------------------------------------------------------

/**
 * Tiny voxelized box (mirrors buildVoxelizeCases' small-box construction):
 * a fully-solid closed box with no internal cavities, so every boundary face
 * (mode 'floodedPool' lands in the allExceptBase branch of
 * collectBoundaryFaces, per flooded/index.ts's integration-seam note) is
 * wetted except the bottom (-z, k=0) plane. Multiple z-layers (nz=5) so
 * floodLevel 0.6 splits the wetted set into a real submerged/above mix.
 */
function floodedGridSetup(): { grid: VoxelGrid; wetted: number[]; kminSolid: number; kmaxSolid: number } {
  const mesh = makeBoxMesh([0, 0, 0], [0.004, 0.003, 0.005]);
  const vox = voxelize(mesh, 0.001);
  if (!vox.ok) throw new Error(`flooded module case: voxelize failed (${vox.error})`);
  const grid = vox.grid;
  const cls = classifyVoids(grid);
  const faces = collectBoundaryFaces(grid, cls, 'floodedPool');

  // Solid z-extent (mirrors runFloodedPool's kminSolid/kmaxSolid scan).
  const { nx, ny, nz, solid } = grid;
  const nxny = nx * ny;
  const layerHasSolid = (k: number): boolean => {
    for (let c = k * nxny; c < (k + 1) * nxny; c++) {
      if (solid[c] === 1) return true;
    }
    return false;
  };
  let kminSolid = 0;
  for (let k = 0; k < nz; k++) {
    if (layerHasSolid(k)) {
      kminSolid = k;
      break;
    }
  }
  let kmaxSolid = nz - 1;
  for (let k = nz - 1; k >= 0; k--) {
    if (layerHasSolid(k)) {
      kmaxSolid = k;
      break;
    }
  }
  return { grid, wetted: faces.wetted, kminSolid, kmaxSolid };
}

/**
 * Pinned Cooper pool-boiling inputs (pr, molar mass — an R134a-like point) used
 * ONLY to derive a realistic, varied hFace vector; cooperPoolH itself is
 * already pinned exhaustively by the correlations/ module goldens above, so
 * this is not re-testing the correlation — it's feeding buildFloodedRobin a
 * non-uniform per-face h so the module golden exercises the zero-h skip rule
 * (qpp=0 ⇒ h=0) alongside genuinely submerged/above-level faces.
 */
const FLOODED_COOPER_PR = 0.15;
const FLOODED_COOPER_MOLAR_G = 97; // g/mol (R134a-like)
const FLOODED_QPP_CYCLE = [0, 5_000, 20_000, 50_000, 100_000]; // W/m², cycled per face index

function floodedHFace(nFaces: number): { qppPerFace: number[]; hFace: Float64Array } {
  const qppPerFace: number[] = [];
  const hFace = new Float64Array(nFaces);
  for (let i = 0; i < nFaces; i++) {
    const qpp = FLOODED_QPP_CYCLE[i % FLOODED_QPP_CYCLE.length];
    qppPerFace.push(qpp);
    hFace[i] = cooperPoolH(FLOODED_COOPER_PR, FLOODED_COOPER_MOLAR_G, qpp);
  }
  return { qppPerFace, hFace };
}

function serializeRobinFaces(faces: RobinFace[]) {
  return faces.map((f) => ({ cell: f.cell, h: f.h, Tf: f.Tf }));
}

export function buildFloodedCases(): ModuleCase[] {
  const { grid, wetted, kminSolid, kmaxSolid } = floodedGridSetup();
  const floodLevel = 0.6;
  const floodVaporH = 25;
  const Tsat = 250;
  const { qppPerFace, hFace } = floodedHFace(wetted.length);

  const robin = buildFloodedRobin({
    nx: grid.nx,
    ny: grid.ny,
    dx: grid.dx,
    wetted,
    kminSolid,
    kmaxSolid,
    floodLevel,
    floodVaporH,
    Tsat,
    hFace,
  });

  return [
    finish(
      'flooded-robin-box-mixed-level',
      {
        generator: 'makeBoxMesh',
        boxMin: [0, 0, 0],
        boxMax: [0.004, 0.003, 0.005],
        voxelSize: 0.001,
        nx: grid.nx,
        ny: grid.ny,
        nz: grid.nz,
        dx: grid.dx,
        wetted,
        kminSolid,
        kmaxSolid,
        floodLevel,
        floodVaporH,
        Tsat,
        cooperPr: FLOODED_COOPER_PR,
        cooperMolarG: FLOODED_COOPER_MOLAR_G,
        qppCycleWPerM2: FLOODED_QPP_CYCLE,
        qppPerFace,
        hFace: Array.from(hFace),
      },
      { robin: serializeRobinFaces(robin) },
    ),
  ];
}

// ---------------------------------------------------------------------------
// fdm/ (E9/α — one backward-Euler step of the D-E9-3 mass-term primitive)
// ---------------------------------------------------------------------------

/**
 * E9/α (D-E9-13 gate 1): ONE backward-Euler step on a small, fully-embedded grid — the
 * module-parity golden that gates the mirrored mass-term primitive (web `solveConduction`
 * with `{rhoCp, dt, prevT}` against the native twin). Self-contained per the module-fixture
 * rule: the inputs embed the grid, BCs, transient trio, and solver knobs verbatim, so the
 * native consumer (`cpu::conduction_transient`) re-runs the exact step from the fixture and
 * tolerance-gates the field (D-N7 — the native side never byte-compares; the WEB byte gate
 * is moduleGoldens.test.ts on win32/node24 like every module fixture). The grid carves one
 * interior void cell so the neighbor table has a hole (non-trivial deg + a NaN scatter slot),
 * and prevT is a non-uniform ramp so the per-cell `mC·prevT[idx]` RHS term is genuinely
 * exercised (a uniform prevT would hide an indexing bug).
 */
export function buildFdmCases(): ModuleCase[] {
  const nx = 5;
  const ny = 4;
  const nz = 3;
  const dx = 1e-3;
  const k = 390;
  const total = nx * ny * nz;
  const solid = new Uint8Array(total).fill(1);
  solid[2 + nx * (1 + ny * 1)] = 0; // interior void — deg hole + NaN scatter slot
  const robin: RobinFace[] = [];
  for (let j = 0; j < ny; j++) {
    for (let i = 0; i < nx; i++) {
      robin.push({ cell: i + nx * (j + ny * (nz - 1)), h: 2400, Tf: 250 });
    }
  }
  const neumann: NeumannSource[] = [];
  for (let j = 1; j <= 2; j++) {
    for (let i = 1; i <= 3; i++) neumann.push({ cell: i + nx * j, Q: 10 });
  }
  const rhoCp = 3449600; // 8960 kg/m³ · 385 J/(kg·K) — the copper preset product (D-E9-6)
  const dt = 0.05;
  const prevT = new Float64Array(total);
  for (let idx = 0; idx < total; idx++) prevT[idx] = 290 + 0.5 * idx;
  const tolerance = 1e-10;
  const maxIterations = 2000;

  const sol = solveConduction({
    nx,
    ny,
    nz,
    dx,
    solid,
    k,
    robin,
    neumann,
    tolerance,
    maxIterations,
    rhoCp,
    dt,
    prevT,
  });
  if (!sol.ok) throw new Error(`fdm module case: BE step did not converge (${sol.error})`);

  return [
    finish(
      'fdm-transient-be-step',
      {
        nx,
        ny,
        nz,
        dx,
        k,
        solid: Array.from(solid),
        robin: robin.map((f) => ({ cell: f.cell, h: f.h, Tf: f.Tf })),
        neumann: neumann.map((s) => ({ cell: s.cell, Q: s.Q })),
        tolerance,
        maxIterations,
        rhoCp,
        dt,
        prevT: Array.from(prevT),
      },
      {
        ok: sol.ok,
        // Typed array passed THROUGH so the canonicalizer's NaN→null policy covers the void
        // cell (the geodesic sOfCell precedent).
        T: sol.T,
        iterations: sol.iterations,
        residual: sol.residual,
        excludedSolidCells: sol.excludedSolidCells,
        excludedPower: sol.excludedPower,
      },
    ),
  ];
}

// ---------------------------------------------------------------------------
// Module builder registry — shared by the Node export script and the vitest
// byte-gate, so neither side can define a fixture set the other doesn't know
// about.
// ---------------------------------------------------------------------------

/** Every module's SYNCHRONOUS case builder (couple's R134a case is async — handled separately). */
export const SYNC_MODULE_BUILDERS: Record<Exclude<ModuleName, 'couple'>, () => ModuleCase[]> = {
  stl: buildStlCases,
  voxelize: buildVoxelizeCases,
  label: buildLabelCases,
  geodesic: buildGeodesicCases,
  correlations: buildCorrelationsCases,
  wallFlux: buildWallFluxCases,
  march: buildMarchCases,
  flowSplit: buildFlowSplitCases,
  flooded: buildFloodedCases,
  fdm: buildFdmCases, // E9/α (D-E9-3) — the mass-term primitive parity gate
};
