/**
 * Tests 2 & 4 — voxelizer correctness and wetted-face enumeration.
 */
import { describe, expect, it } from 'vitest';
import { formatCount } from '../format';
import type { TriangleMesh } from '../types';
import { generateSamplePlate, makeBoxMesh } from './sample';
import {
  classifyVoids,
  collectBoundaryFaces,
  findLoadedCells,
  MAX_SOLID_CELLS,
  MAX_STRUCTURAL_CELLS,
  MAX_TOTAL_CELLS,
  VOID_INTERNAL,
  VOID_OUTSIDE,
  voxelGridEstimate,
  voxelize,
} from './voxelize';

function voxelizeOk(mesh: ReturnType<typeof makeBoxMesh>, dx: number) {
  const out = voxelize(mesh, dx);
  if (!out.ok) throw new Error(`voxelize failed: ${out.error}`);
  return out;
}

/** Concatenate two meshes into one TriangleMesh (multi-body STL export). */
function concatMeshes(a: TriangleMesh, b: TriangleMesh): TriangleMesh {
  const positions = new Float32Array(a.positions.length + b.positions.length);
  positions.set(a.positions, 0);
  positions.set(b.positions, a.positions.length);
  return { positions };
}

describe('voxelize', () => {
  it('shares the float32-relative grid epsilon with presentation callers', () => {
    expect(voxelGridEstimate([0.06000000238418579, 0.04, 0.01], 0.001)).toEqual({
      nx: 60,
      ny: 40,
      nz: 10,
      total: 24_000,
    });
  });

  it('saturates arbitrarily fine grid estimates instead of overflowing before the cell-cap gate', () => {
    const overflow = MAX_STRUCTURAL_CELLS + 1;
    expect(voxelGridEstimate([1, 1, 1], 1e-300)).toEqual({
      nx: overflow,
      ny: overflow,
      nz: overflow,
      total: overflow,
    });
    const out = voxelize(makeBoxMesh([0, 0, 0], [1, 1, 1]), 1e-300);
    expect(out.ok).toBe(false);
    expect(out.warnings.some((warning) => warning.code === 'GRID_TOO_LARGE')).toBe(true);
  });

  it('fills a 10×10×10 mm box at 1 mm with exactly 1000 solid voxels', () => {
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    expect(out.grid.nx).toBe(10);
    expect(out.grid.ny).toBe(10);
    expect(out.grid.nz).toBe(10);
    expect(out.solidCount).toBe(1000);
    for (let i = 0; i < out.grid.solid.length; i++) expect(out.grid.solid[i]).toBe(1);
    expect(out.warnings).toHaveLength(0);
  });

  it('handles a shifted origin (bbox min ≠ 0)', () => {
    const min: [number, number, number] = [0.0032, -0.0047, 0.0011];
    const max: [number, number, number] = [min[0] + 0.01, min[1] + 0.01, min[2] + 0.01];
    const out = voxelizeOk(makeBoxMesh(min, max), 1e-3);
    expect(out.grid.nx).toBe(10);
    expect(out.grid.ny).toBe(10);
    expect(out.grid.nz).toBe(10);
    expect(out.solidCount).toBe(1000);
    for (let a = 0; a < 3; a++) expect(out.grid.origin[a]).toBeCloseTo(min[a], 6);
  });

  it('two stacked watertight boxes sharing a face voxelize as their union (1000/1000)', () => {
    // Two 10×10×5 mm boxes stacked at the z = 5 mm plane — the mating plane
    // produces coincident exit/enter crossings that must cancel via signed
    // winding, not get deduplicated away (multi-body CAD assembly export).
    const mesh = concatMeshes(
      makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.005]),
      makeBoxMesh([0, 0, 0.005], [0.01, 0.01, 0.01]),
    );
    const out = voxelizeOk(mesh, 1e-3);
    expect(out.grid.nz).toBe(10);
    expect(out.solidCount).toBe(1000);
    for (let i = 0; i < out.grid.solid.length; i++) expect(out.grid.solid[i]).toBe(1);
    expect(out.warnings).toHaveLength(0);
  });

  it('two overlapping boxes voxelize as their union with no hole in the overlap', () => {
    // 10×10 mm footprint, z ∈ [0,6] and [4,10] mm — the winding depth reaches 2
    // inside the overlap band and every layer must stay solid.
    const mesh = concatMeshes(
      makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.006]),
      makeBoxMesh([0, 0, 0.004], [0.01, 0.01, 0.01]),
    );
    const out = voxelizeOk(mesh, 1e-3);
    expect(out.grid.nz).toBe(10);
    expect(out.solidCount).toBe(1000);
    for (let i = 0; i < out.grid.solid.length; i++) expect(out.grid.solid[i]).toBe(1);
    expect(out.warnings).toHaveLength(0);
  });

  it('rejects an oversized grid with a coarser-voxel suggestion', () => {
    const out = voxelize(makeBoxMesh([0, 0, 0], [1, 1, 1]), 1e-3); // 1e9 cells
    expect(out.ok).toBe(false);
    expect(out.warnings.some((w) => w.code === 'GRID_TOO_LARGE')).toBe(true);
    expect(out.warnings[0].message).toMatch(/coarser/i);
  });

  it('D-V4-2: maxTotalCells raises the total-cell gate (GRID_TOO_LARGE clears above 2.5M)', () => {
    const mesh = makeBoxMesh([0, 0, 0], [0.15, 0.15, 0.15]); // 150×150×150 = 3.375M cells at 1mm
    const def = voxelize(mesh, 1e-3);
    expect(def.ok).toBe(false);
    expect(def.warnings.some((w) => w.code === 'GRID_TOO_LARGE')).toBe(true); // default 2.5M refuses on total
    // The raised cap clears the TOTAL-cell gate (no GRID_TOO_LARGE). A separate solid-cell cap may
    // still apply to a fully-solid box, but the total-grid cap override took effect.
    const raised = voxelize(mesh, 1e-3, 4_000_000);
    expect(raised.warnings.some((w) => w.code === 'GRID_TOO_LARGE')).toBe(false);
  });

  it('D-V4-2: absent maxTotalCells is byte-identical to the default cap (message text unchanged)', () => {
    const mesh = makeBoxMesh([0, 0, 0], [1, 1, 1]); // 1e9 cells
    const a = voxelize(mesh, 1e-3);
    const b = voxelize(mesh, 1e-3, MAX_TOTAL_CELLS);
    expect(a.ok).toBe(false);
    expect(b.ok).toBe(false);
    expect(a.warnings[0].message).toBe(b.warnings[0].message); // absent ⇒ default, identical text
  });

  it('D-V4-2: the engine REFUSES a cap above the structural int32 ceiling (GRID_CAP_UNSUPPORTED)', () => {
    // The linear cell index must fit a signed 32-bit integer; MAX_STRUCTURAL_CELLS = 2^31 − 1.
    expect(MAX_STRUCTURAL_CELLS).toBe(2_147_483_647);
    const ok = voxelize(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3, MAX_STRUCTURAL_CELLS);
    expect(ok.ok).toBe(true); // exactly at the ceiling is allowed
    const over = voxelize(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3, MAX_STRUCTURAL_CELLS + 1);
    expect(over.ok).toBe(false);
    expect(over.warnings.some((w) => w.code === 'GRID_CAP_UNSUPPORTED' && w.severity === 'critical')).toBe(true);
  });

  it('D-V4-7: maxSolidCells parameterizes TOO_MANY_SOLID_CELLS — a downward cap refuses (small grid, no giant mesh)', () => {
    const box = makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]); // 10×10×10 = 1000 solid voxels
    // Absent ⇒ default 600k: a 1000-solid grid passes.
    expect(voxelize(box, 1e-3).ok).toBe(true);
    // A DOWNWARD override (100 < 1000) refuses with the parameterized cap + suggested voxel size.
    const down = voxelize(box, 1e-3, undefined, 100);
    expect(down.ok).toBe(false);
    const w = down.warnings.find((x) => x.code === 'TOO_MANY_SOLID_CELLS');
    expect(w?.severity).toBe('critical');
    expect(w?.message).toContain('100-cell'); // the OVERRIDE cap, not 600,000
    // Suggested voxel size = voxelSize · cbrt(solidCount / cap) = 1e-3 · cbrt(1000/100).
    const suggestedMm = (1e-3 * Math.cbrt(1000 / 100)) * 1000;
    expect(w?.message).toContain(`${suggestedMm.toFixed(2)} mm`);
    // An UPWARD override (2000 > 1000) clears the refusal on the same small grid.
    expect(voxelize(box, 1e-3, undefined, 2000).ok).toBe(true);
  });

  it('D-V4-7: absent maxSolidCells is byte-identical to the default 600k cap (message text embeds the default)', () => {
    const box = makeBoxMesh([0, 0, 0], [0.09, 0.09, 0.09]); // 90³ = 729,000 solid > 600,000
    const a = voxelize(box, 1e-3);
    const b = voxelize(box, 1e-3, undefined, MAX_SOLID_CELLS);
    expect(a.ok).toBe(false);
    expect(b.ok).toBe(false);
    const wa = a.warnings.find((x) => x.code === 'TOO_MANY_SOLID_CELLS');
    const wb = b.warnings.find((x) => x.code === 'TOO_MANY_SOLID_CELLS');
    expect(wa?.message).toBe(wb?.message); // absent ⇒ default, identical text
    // Default cap embedded. The expectation is built with formatCount too, NOT a bare
    // toLocaleString(): a bare call here would follow the host locale and agree with a
    // regressed bare call in the source, hiding exactly the environment leak that broke
    // the byte-gated voxelize-oversized-grid module golden.
    expect(wa?.message).toContain(formatCount(MAX_SOLID_CELLS)); // "600,000"
    // A raised solid cap above the solid count clears the same >600k grid.
    expect(voxelize(box, 1e-3, undefined, 800_000).ok).toBe(true);
  });

  it('D-V4-7: the engine REFUSES a solid cap above the structural int32 ceiling (GRID_CAP_UNSUPPORTED)', () => {
    const box = makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]);
    const ok = voxelize(box, 1e-3, undefined, MAX_STRUCTURAL_CELLS);
    expect(ok.ok).toBe(true); // exactly at the ceiling is allowed
    const over = voxelize(box, 1e-3, undefined, MAX_STRUCTURAL_CELLS + 1);
    expect(over.ok).toBe(false);
    expect(over.warnings.some((w) => w.code === 'GRID_CAP_UNSUPPORTED' && w.severity === 'critical')).toBe(true);
  });
});

describe('classifyVoids / collectBoundaryFaces', () => {
  it("'allExceptBase' on a plain box wets sides + top but never the bottom", () => {
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    const cls = classifyVoids(out.grid);
    const faces = collectBoundaryFaces(out.grid, cls, 'allExceptBase');
    // 4 sides × 100 + top 100 = 500 faces; the 100 bottom faces are excluded
    // entirely (not even ambient candidates).
    expect(faces.wetted.length).toBe(500);
    expect(faces.exteriorUnwetted.length).toBe(0);
    expect(faces.wetted.length * out.grid.dx * out.grid.dx).toBeCloseTo(5e-4, 9);
  });

  it("'internalChannels' on a solid box finds nothing wetted, exterior stays ambient-eligible", () => {
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    const cls = classifyVoids(out.grid);
    let internal = 0;
    for (let i = 0; i < cls.length; i++) if (cls[i] === VOID_INTERNAL) internal++;
    expect(internal).toBe(0);
    const faces = collectBoundaryFaces(out.grid, cls, 'internalChannels');
    expect(faces.wetted.length).toBe(0);
    expect(faces.exteriorUnwetted.length).toBe(500); // everything but the bottom plane
  });

  it("M6.4: wettedVoid on the sample plate ('internalChannels') indexes the adjacent VOID_INTERNAL cell", () => {
    const out = voxelizeOk(generateSamplePlate(), 1e-3);
    const cls = classifyVoids(out.grid);
    const faces = collectBoundaryFaces(out.grid, cls, 'internalChannels');
    const { nx, ny } = out.grid;
    const nxny = nx * ny;

    expect(faces.wetted.length).toBeGreaterThan(0);
    expect(faces.wettedVoid.length).toBe(faces.wetted.length);

    for (let m = 0; m < faces.wetted.length; m++) {
      const solidIdx = faces.wetted[m];
      const voidIdx = faces.wettedVoid[m];

      // Every void neighbor must be classified VOID_INTERNAL in this mode.
      expect(cls[voidIdx]).toBe(VOID_INTERNAL);

      // The void cell must be 6-adjacent to the solid cell (differ by exactly
      // one of the three linear-index steps, i.e. a valid ±x/±y/±z neighbor).
      const si = solidIdx % nx;
      const sj = ((solidIdx - si) / nx) % ny;
      const sk = (solidIdx - si - nx * sj) / nxny;
      const vi = voidIdx % nx;
      const vj = ((voidIdx - vi) / nx) % ny;
      const vk = (voidIdx - vi - nx * vj) / nxny;
      const dist = Math.abs(si - vi) + Math.abs(sj - vj) + Math.abs(sk - vk);
      expect(dist).toBe(1);
    }
  });

  it('M6.4: wettedVoid on a solid box (allExceptBase) is VOID_OUTSIDE, or -1 on the domain boundary', () => {
    // A single solid box fills the whole grid, so every wetted face's void
    // neighbor is either outside the grid entirely (-1 sentinel, documented in
    // the BoundaryFaces JSDoc) or a VOID_OUTSIDE cell — there are no
    // VOID_INTERNAL cells to find since the box has no internal cavity.
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    const cls = classifyVoids(out.grid);
    const faces = collectBoundaryFaces(out.grid, cls, 'allExceptBase');
    expect(faces.wettedVoid.length).toBe(faces.wetted.length);
    expect(faces.wetted.length).toBeGreaterThan(0);

    let sentinelCount = 0;
    for (let m = 0; m < faces.wettedVoid.length; m++) {
      const v = faces.wettedVoid[m];
      if (v === -1) {
        sentinelCount++;
      } else {
        expect(cls[v]).toBe(VOID_OUTSIDE);
      }
    }
    // This grid is exactly the mesh bounding box (10×10×10 voxels with no
    // margin), so every non-bottom face of the box sits exactly on the domain
    // boundary and has no in-grid neighbor cell: all entries are the -1
    // sentinel. Assert the convention explicitly rather than just "some -1".
    expect(sentinelCount).toBe(faces.wetted.length);
  });

  it('M6.4: collectBoundaryFaces (including wettedVoid) is deterministic across repeated calls', () => {
    const out = voxelizeOk(generateSamplePlate(), 1e-3);
    const cls = classifyVoids(out.grid);
    const a = collectBoundaryFaces(out.grid, cls, 'internalChannels');
    const b = collectBoundaryFaces(out.grid, cls, 'internalChannels');
    expect(a.wetted).toEqual(b.wetted);
    expect(a.wettedVoid).toEqual(b.wettedVoid);
    expect(a.exteriorUnwetted).toEqual(b.exteriorUnwetted);

    const c = collectBoundaryFaces(out.grid, cls, 'allExceptBase');
    const d = collectBoundaryFaces(out.grid, cls, 'allExceptBase');
    expect(c.wetted).toEqual(d.wetted);
    expect(c.wettedVoid).toEqual(d.wettedVoid);
    expect(c.exteriorUnwetted).toEqual(d.exteriorUnwetted);
  });
});

describe('findLoadedCells', () => {
  it('selects the lowest solid voxel of each column under the rect', () => {
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    // 4×4 mm rect at (3,3) mm → columns i,j ∈ {3..6} (16 columns), k = 0
    const cells = findLoadedCells(out.grid, { x: 0.003, y: 0.003, w: 0.004, d: 0.004, power: 10 });
    expect(cells.length).toBe(16);
    for (const c of cells) expect(c).toBeLessThan(out.grid.nx * out.grid.ny); // k = 0 layer
  });

  it('returns no cells for a rect fully outside the plate', () => {
    const out = voxelizeOk(makeBoxMesh([0, 0, 0], [0.01, 0.01, 0.01]), 1e-3);
    const cells = findLoadedCells(out.grid, { x: 1, y: 1, w: 0.01, d: 0.01, power: 10 });
    expect(cells.length).toBe(0);
  });
});
