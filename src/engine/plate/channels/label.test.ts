/**
 * M6.2 — void-component labeling + port-region sealing (E1 per-channel march).
 *
 * Covers: pointInRegion, classifyVoidsSealed (seal semantics vs. plain
 * classifyVoids), labelComponents (deterministic ids, equal channel counts),
 * resolvePorts (fed channels, leak, sphere snap, unfed) and determinism.
 */
import { describe, expect, it } from 'vitest';
import type { PortRegion } from '../../types';
import { generateSamplePlate } from '../sample';
import { classifyVoids, VOID_INTERNAL, VOID_OUTSIDE, voxelize, type VoxelGrid } from '../voxelize';
import {
  classifyVoidsSealed,
  labelComponents,
  pointInRegion,
  resolveChannelPorts,
  resolvePorts,
} from './label';

/** Voxelize the sample plate at 1 mm or throw. */
function sampleGrid(): VoxelGrid {
  const out = voxelize(generateSamplePlate(), 1e-3);
  if (!out.ok) throw new Error(`voxelize failed: ${out.error}`);
  return out.grid;
}

/**
 * Build a synthetic grid directly: fully solid block with a single straight
 * void channel of one cell cross-section at (jChan,kChan) running the full x
 * length (so it is OPEN to the domain boundary at i=0 and i=nx-1).
 */
function openChannelGrid(nx: number, ny: number, nz: number, jChan: number, kChan: number): VoxelGrid {
  const solid = new Uint8Array(nx * ny * nz).fill(1);
  for (let i = 0; i < nx; i++) {
    const idx = i + nx * jChan + nx * ny * kChan;
    solid[idx] = 0;
  }
  return { nx, ny, nz, dx: 1e-3, origin: [0, 0, 0], solid };
}

/** JSON-stable snapshot of a resolvePorts result (typed arrays → plain arrays). */
function snapshot(r: ReturnType<typeof resolvePorts>): string {
  return JSON.stringify({
    fedChannelIds: r.fedChannelIds,
    inletCells: r.inletCells.map((a) => Array.from(a)),
    outletCells: r.outletCells.map((a) => Array.from(a)),
    warnings: r.warnings,
  });
}

// ---------------------------------------------------------------------------
// pointInRegion
// ---------------------------------------------------------------------------

describe('pointInRegion', () => {
  it('box: inclusive bounds, outside rejected', () => {
    const box: PortRegion = { shape: 'box', min: [0, 0, 0], max: [1, 1, 1] };
    expect(pointInRegion(box, 0.5, 0.5, 0.5)).toBe(true);
    expect(pointInRegion(box, 0, 0, 0)).toBe(true); // corner inclusive
    expect(pointInRegion(box, 1, 1, 1)).toBe(true);
    expect(pointInRegion(box, 1.0001, 0.5, 0.5)).toBe(false);
    expect(pointInRegion(box, -1e-6, 0.5, 0.5)).toBe(false);
  });

  it('sphere: surface counts as inside', () => {
    const sph: PortRegion = { shape: 'sphere', center: [0, 0, 0], radius: 1 };
    expect(pointInRegion(sph, 0, 0, 0)).toBe(true);
    expect(pointInRegion(sph, 1, 0, 0)).toBe(true); // on surface
    expect(pointInRegion(sph, 0.5, 0.5, 0.5)).toBe(true);
    expect(pointInRegion(sph, 1.0001, 0, 0)).toBe(false);
  });
});

// ---------------------------------------------------------------------------
// Test 1 — sealed classify on the closed sample plate == plain classify;
//          labelComponents finds 5 equal components ordered by ascending y.
// ---------------------------------------------------------------------------

describe('classifyVoidsSealed + labelComponents — closed sample plate', () => {
  // Box regions spanning the channel mouths at the two x-ends. Inlet covers the
  // i=2 cells (center x = 2.5 mm ∈ [2,3] mm); outlet covers i=57 (57.5 ∈ [57,58]).
  const inlet: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };
  const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };

  it('sealing a closed mesh changes nothing (== classifyVoids)', () => {
    const grid = sampleGrid();
    const plain = classifyVoids(grid);
    const sealed = classifyVoidsSealed(grid, inlet, outlet);
    expect(sealed.length).toBe(plain.length);
    let diffs = 0;
    for (let i = 0; i < plain.length; i++) if (plain[i] !== sealed[i]) diffs++;
    expect(diffs).toBe(0);
    // sanity: the 5 channels are internal (5600 cells)
    let internal = 0;
    for (let i = 0; i < sealed.length; i++) if (sealed[i] === VOID_INTERNAL) internal++;
    expect(internal).toBe(5600);
  });

  it('labelComponents finds exactly 5 components, ascending-y first cells, equal counts', () => {
    const grid = sampleGrid();
    const cls = classifyVoidsSealed(grid, inlet, outlet);
    const { compId, count } = labelComponents(grid, cls);
    expect(count).toBe(5);

    // Per-component cell counts and first-encounter linear index.
    const counts = new Array<number>(count).fill(0);
    const firstIdx = new Array<number>(count).fill(-1);
    for (let idx = 0; idx < compId.length; idx++) {
      const c = compId[idx];
      if (c < 0) continue;
      counts[c]++;
      if (firstIdx[c] === -1) firstIdx[c] = idx;
    }
    // Equal counts: 56 (x) × 5 (y) × 4 (z) = 1120 each.
    for (const n of counts) expect(n).toBe(1120);

    // ids assigned in first-encounter order ⇒ firstIdx strictly ascending.
    for (let c = 1; c < count; c++) expect(firstIdx[c]).toBeGreaterThan(firstIdx[c - 1]);

    // ordered by ascending y of each component's first cell: decode j and check.
    const { nx, ny } = grid;
    let prevJ = -1;
    for (let c = 0; c < count; c++) {
      const idx = firstIdx[c];
      const i = idx % nx;
      const j = ((idx - i) / nx) % ny;
      expect(j).toBeGreaterThan(prevJ);
      prevJ = j;
    }
  });
});

// ---------------------------------------------------------------------------
// Test 2 — resolvePorts on the sample plate: all 5 fed, no warnings (or info).
// ---------------------------------------------------------------------------

describe('resolvePorts — closed sample plate, band regions', () => {
  const inlet: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };
  const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };

  it('feeds all five channels with no warning/critical', () => {
    const grid = sampleGrid();
    const cls = classifyVoidsSealed(grid, inlet, outlet);
    const { compId, count } = labelComponents(grid, cls);
    const res = resolvePorts(grid, cls, compId, count, inlet, outlet);
    expect(res.fedChannelIds).toEqual([0, 1, 2, 3, 4]);
    expect(res.inletCells).toHaveLength(5);
    expect(res.outletCells).toHaveLength(5);
    // Each mouth band is 5 (y) × 4 (z) = 20 cells at i=2 / i=57.
    for (const arr of res.inletCells) expect(arr.length).toBe(20);
    for (const arr of res.outletCells) expect(arr.length).toBe(20);
    // Only info severities allowed (no warning/critical).
    expect(res.warnings.every((w) => w.severity === 'info')).toBe(true);
    // Mouth linear indices ascending within each channel.
    for (const arr of res.inletCells) {
      for (let m = 1; m < arr.length; m++) expect(arr[m]).toBeGreaterThan(arr[m - 1]);
    }
  });
});

// ---------------------------------------------------------------------------
// Test 3 — open channel: plain classify floods outside; sealed → internal + fed.
// ---------------------------------------------------------------------------

describe('classifyVoidsSealed — open channel sealed by port regions', () => {
  it('plain classify floods VOID_OUTSIDE; sealed marks internal and it is fed', () => {
    const grid = openChannelGrid(10, 5, 5, 2, 2);

    // Without sealing the whole channel is connected to the domain boundary.
    const plain = classifyVoids(grid);
    let plainOutside = 0;
    for (let i = 0; i < plain.length; i++) if (plain[i] === VOID_OUTSIDE) plainOutside++;
    expect(plainOutside).toBe(10); // full channel is outside-connected
    let plainInternal = 0;
    for (let i = 0; i < plain.length; i++) if (plain[i] === VOID_INTERNAL) plainInternal++;
    expect(plainInternal).toBe(0);

    // Box ports covering the two openings: i=0 (x∈[-1,1] mm → center 0.5) and
    // i=9 (x∈[9,10] mm → center 9.5).
    const inlet: PortRegion = { shape: 'box', min: [-0.001, -1, -1], max: [0.001, 1, 1] };
    const outlet: PortRegion = { shape: 'box', min: [0.009, -1, -1], max: [0.01, 1, 1] };
    const sealed = classifyVoidsSealed(grid, inlet, outlet);
    let internal = 0;
    for (let i = 0; i < sealed.length; i++) if (sealed[i] === VOID_INTERNAL) internal++;
    expect(internal).toBe(10); // the whole channel is now internal
    let outside = 0;
    for (let i = 0; i < sealed.length; i++) if (sealed[i] === VOID_OUTSIDE) outside++;
    expect(outside).toBe(0);

    const { compId, count } = labelComponents(grid, sealed);
    expect(count).toBe(1);
    const res = resolvePorts(grid, sealed, compId, count, inlet, outlet);
    expect(res.fedChannelIds).toEqual([0]);
    expect(res.warnings.some((w) => w.code === 'CHANNEL_PORT_LEAK')).toBe(false);
    expect(res.warnings.some((w) => w.severity === 'critical')).toBe(false);
  });
});

// ---------------------------------------------------------------------------
// Test 4 — undersized inlet port misses the opening → channel leaks → LEAK.
// ---------------------------------------------------------------------------

describe('resolvePorts — undersized port leaks', () => {
  it('a port region that misses its opening → CHANNEL_PORT_LEAK critical', () => {
    const grid = openChannelGrid(10, 5, 5, 2, 2);
    // Inlet correctly seals the i=0 mouth (box x∈[-1,1] mm → center 0.5 mm).
    const inlet: PortRegion = { shape: 'box', min: [-0.001, -1, -1], max: [0.001, 1, 1] };
    // Outlet placed over solid away from the i=9 mouth (covers no channel
    // cell), so i=9 stays a boundary void → the channel floods outside from
    // that end. Only the sealed i=0 tip stays internal.
    const outlet: PortRegion = {
      shape: 'box',
      min: [0.0044, 0.0044, 0.0044],
      max: [0.0046, 0.0046, 0.0046],
    };

    const sealed = classifyVoidsSealed(grid, inlet, outlet);
    // Only the single sealed i=0 tip remains internal; i=1..9 leaked outside.
    let internal = 0;
    for (let i = 0; i < sealed.length; i++) if (sealed[i] === VOID_INTERNAL) internal++;
    expect(internal).toBe(1);

    const { compId, count } = labelComponents(grid, sealed);
    const res = resolvePorts(grid, sealed, compId, count, inlet, outlet);
    // The inlet region caps a tip whose channel body is VOID_OUTSIDE → leak.
    expect(res.warnings.some((w) => w.code === 'CHANNEL_PORT_LEAK' && w.severity === 'critical')).toBe(
      true,
    );
    // Nothing is fed by both ends.
    expect(res.fedChannelIds).toEqual([]);
  });
});

// ---------------------------------------------------------------------------
// Test 5 — sphere port 1 mm off a channel mouth snaps + still feeds.
// ---------------------------------------------------------------------------

describe('resolvePorts — sphere snap', () => {
  it('sphere 1 mm off the mouth → CHANNEL_PORT_SNAPPED info + still fed', () => {
    const grid = sampleGrid();
    // Outlet: normal band over i=57 mouths (feeds all channels).
    const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };
    // Inlet sphere centered 1 mm before channel-0's mouth (channel 0 y-band is
    // [4,9] mm → cell centers y=4.5..8.5; z-band [2,6] mm → 2.5..5.5). Center at
    // x=1.5 mm sits in the solid end wall, 1 mm from the nearest void center
    // (i=2 → x=2.5 mm). radius 0.6 mm: no void center within 0.6 mm (i=2 is
    // 1 mm away, i=1 is solid) → 0 direct matches; 3×0.6 = 1.8 mm ≥ 1 mm → snaps.
    const inlet: PortRegion = { shape: 'sphere', center: [0.0015, 0.0065, 0.0045], radius: 0.0006 };

    const cls = classifyVoidsSealed(grid, inlet, outlet);
    const { compId, count } = labelComponents(grid, cls);
    const res = resolvePorts(grid, cls, compId, count, inlet, outlet);

    expect(res.warnings.some((w) => w.code === 'CHANNEL_PORT_SNAPPED' && w.severity === 'info')).toBe(
      true,
    );
    // The snapped inlet lands on channel 0 (lowest-y channel), which is fed.
    expect(res.fedChannelIds).toContain(0);
    expect(res.warnings.some((w) => w.code === 'CHANNEL_PORT_UNMATCHED')).toBe(false);
  });
});

// ---------------------------------------------------------------------------
// Test 6 — determinism: repeat call is JSON.stringify-identical.
// ---------------------------------------------------------------------------

describe('resolvePorts — determinism', () => {
  it('repeat call yields identical output (typed arrays via Array.from)', () => {
    const inlet: PortRegion = { shape: 'box', min: [0.002, -1, -1], max: [0.003, 1, 1] };
    const outlet: PortRegion = { shape: 'box', min: [0.057, -1, -1], max: [0.058, 1, 1] };

    const grid1 = sampleGrid();
    const cls1 = classifyVoidsSealed(grid1, inlet, outlet);
    const l1 = labelComponents(grid1, cls1);
    const r1 = resolvePorts(grid1, cls1, l1.compId, l1.count, inlet, outlet);

    const grid2 = sampleGrid();
    const cls2 = classifyVoidsSealed(grid2, inlet, outlet);
    const l2 = labelComponents(grid2, cls2);
    const r2 = resolvePorts(grid2, cls2, l2.compId, l2.count, inlet, outlet);

    expect(snapshot(r1)).toBe(snapshot(r2));
    // classify + label are also byte-stable.
    expect(Array.from(cls1)).toEqual(Array.from(cls2));
    expect(Array.from(l1.compId)).toEqual(Array.from(l2.compId));
    expect(l1.count).toBe(l2.count);
  });
});

// ---------------------------------------------------------------------------
// E18 2B.1, spec 2B acceptance test 1 (web mirror): ports resolve on an offset grid.
// A 32×16×8 grid at dx = 2^-10 m (every centre and bound is exact in binary), solid except one
// enclosed channel along x (i 4..27, j 6..9, k 3..4). Plate-local end-wall boxes reach two cells
// into the channel at each end. Moving the grid origin to (64dx, 64dx, 16dx), as a centred or
// offset import does, must not move the result when resolveChannelPorts gets the mesh minimum.
// ---------------------------------------------------------------------------

describe('resolveChannelPorts — offset grid (E18 2B.1)', () => {
  const dx = 1 / 1024;
  function offsetChannelGrid(origin: [number, number, number]): VoxelGrid {
    const nx = 32;
    const ny = 16;
    const nz = 8;
    const solid = new Uint8Array(nx * ny * nz).fill(1);
    for (let k = 3; k <= 4; k++)
      for (let j = 6; j <= 9; j++) for (let i = 4; i <= 27; i++) solid[i + nx * (j + ny * k)] = 0;
    return { nx, ny, nz, dx, origin, solid };
  }
  const inlet: PortRegion = { shape: 'box', min: [2 * dx, 0, 0], max: [6 * dx, 16 * dx, 8 * dx] };
  const outlet: PortRegion = { shape: 'box', min: [26 * dx, 0, 0], max: [30 * dx, 16 * dx, 8 * dx] };
  const zero: [number, number, number] = [0, 0, 0];
  const offset: [number, number, number] = [64 * dx, 64 * dx, 16 * dx];

  it('meshMin (0,0,0) is byte-identical to the unshifted trio', () => {
    const g = offsetChannelGrid(zero);
    const r = resolveChannelPorts(g, inlet, outlet, zero);
    const cls = classifyVoidsSealed(g, inlet, outlet);
    const { compId, count } = labelComponents(g, cls);
    const ports = resolvePorts(g, cls, compId, count, inlet, outlet);
    expect(Array.from(r.cls)).toEqual(Array.from(cls));
    expect(Array.from(r.labeled.compId)).toEqual(Array.from(compId));
    expect(r.labeled.count).toBe(count);
    expect(snapshot(r.ports)).toEqual(snapshot(ports));
    expect(r.ports.fedChannelIds).toEqual([0]);
  });

  it('meshMin = origin feeds channel 0 with the mouths of the origin-(0,0,0) run', () => {
    const ref = resolveChannelPorts(offsetChannelGrid(zero), inlet, outlet, zero);
    const moved = resolveChannelPorts(offsetChannelGrid(offset), inlet, outlet, offset);
    expect(moved.ports.fedChannelIds).toEqual([0]);
    expect(moved.ports.warnings.filter((w) => w.severity === 'critical')).toEqual([]);
    expect(moved.ports.inletCells[0].length).toBe(ref.ports.inletCells[0].length);
    expect(moved.ports.outletCells[0].length).toBe(ref.ports.outletCells[0].length);
    expect(ref.ports.inletCells[0].length).toBeGreaterThan(0);
    expect(snapshot(moved.ports)).toEqual(snapshot(ref.ports));
    expect(Array.from(moved.cls)).toEqual(Array.from(ref.cls));
  });

  it('meshMin = 0 on the offset grid gives CHANNEL_PORT_UNMATCHED (the pre-fix frame)', () => {
    const r = resolveChannelPorts(offsetChannelGrid(offset), inlet, outlet, zero);
    expect(r.ports.warnings.map((w) => w.code)).toContain('CHANNEL_PORT_UNMATCHED');
  });
});
