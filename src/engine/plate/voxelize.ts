/**
 * Mesh → uniform voxel grid, void classification, boundary-face enumeration and
 * heat-load placement. Everything here is geometric plumbing for the FDM core.
 *
 * Voxelization approach (z-column ray parity):
 *  - The grid covers the mesh bounding box; origin = bbox min;
 *    n = ceil(extent/dx) per axis (with a tiny relative epsilon so float32
 *    rounding of authored coordinates like 0.008 → 0.008000000379 does not
 *    produce a spurious extra layer).
 *  - Triangles are bucketed into an (nx × ny) XY grid by their XY bounding box
 *    so each column only tests nearby triangles.
 *  - For each (i,j) column, a +z ray is cast through the column CENTER and the
 *    z values of all triangle crossings are collected (triangles that project
 *    to zero XY area — vertical walls — never cross a vertical ray and are
 *    skipped via a denominator threshold). Sorted crossings pair up into
 *    inside intervals; voxels whose center z lies STRICTLY inside an interval
 *    are marked solid.
 *  - Ray-through-edge robustness: for a watertight mesh the crossing count of
 *    a generic vertical ray is even. Rays that pass exactly through a shared
 *    edge/vertex register the SAME geometric crossing once per incident
 *    triangle (e.g. the diagonal edge of a triangulated rectangle yields two
 *    crossings at identical z, turning a real interval into a zero-width one).
 *    So crossings are first sorted and DEDUPLICATED with a tolerance of
 *    1e-6·dx — coincident hits collapse to a single crossing. If the count is
 *    still odd after dedup (edge graze / vertex hit), the column center is
 *    re-cast with a small jitter (1e-7·dx first, then a few progressively
 *    larger offsets, in x and y with incommensurate factors to escape diagonal
 *    edges). If every attempt stays odd (genuinely non-watertight mesh) the
 *    last unpaired crossing is dropped and a MESH_PARITY warning is emitted
 *    once.
 */
import type { HeatSourceRect, SimWarning, TriangleMesh, VoxelGridInfo, WettedMode } from '../types';
import { meshBounds } from './stl';

/** Hard cap on total grid cells (memory / runtime guard). */
export const MAX_TOTAL_CELLS = 2_500_000;
/** Hard cap on solid (unknown) cells for the linear solve. */
export const MAX_SOLID_CELLS = 600_000;

export interface VoxelGrid extends VoxelGridInfo {
  /** 1 = solid, 0 = void; length nx·ny·nz, x-fastest (i + nx*(j + ny*k)). */
  solid: Uint8Array;
}

export type VoxelizeOutcome =
  | { ok: true; grid: VoxelGrid; solidCount: number; warnings: SimWarning[] }
  | { ok: false; error: string; warnings: SimWarning[] };

/** ceil(extent/dx) with a relative epsilon guarding float32-rounded extents. */
function gridDim(extent: number, dx: number): number {
  const ratio = extent / dx;
  return Math.max(1, Math.ceil(ratio - Math.max(1e-9, 1e-6 * ratio)));
}

/** Jitter multipliers (× dx) tried in order until the crossing parity is even. */
const JITTERS = [0, 1e-7, -3e-7, 1e-5, -3e-5, 1e-3];
/** Incommensurate y-jitter factor so diagonal edges are escaped too. */
const JITTER_Y_FACTOR = 0.7548776662466927;

export function voxelize(mesh: TriangleMesh, voxelSize: number): VoxelizeOutcome {
  const warnings: SimWarning[] = [];
  if (!Number.isFinite(voxelSize) || voxelSize <= 0) {
    return { ok: false, error: `Invalid voxel size ${voxelSize} m`, warnings };
  }
  if (mesh.positions.length === 0) {
    return { ok: false, error: 'Mesh has no triangles', warnings };
  }
  const { min, max } = meshBounds(mesh);
  for (let a = 0; a < 3; a++) {
    if (!Number.isFinite(min[a]) || !Number.isFinite(max[a])) {
      return { ok: false, error: 'Mesh bounding box is not finite', warnings };
    }
  }
  const dx = voxelSize;
  const nx = gridDim(max[0] - min[0], dx);
  const ny = gridDim(max[1] - min[1], dx);
  const nz = gridDim(max[2] - min[2], dx);
  const total = nx * ny * nz;
  if (total > MAX_TOTAL_CELLS) {
    const suggested = voxelSize * Math.cbrt(total / MAX_TOTAL_CELLS);
    warnings.push({
      code: 'GRID_TOO_LARGE',
      severity: 'critical',
      message:
        `Voxel grid ${nx}×${ny}×${nz} = ${total.toLocaleString()} cells exceeds the ` +
        `${MAX_TOTAL_CELLS.toLocaleString()}-cell cap. Use a coarser voxel size ` +
        `(≥ ~${(suggested * 1000).toFixed(2)} mm).`,
    });
    return { ok: false, error: 'Voxel grid too large', warnings };
  }

  const positions = mesh.positions;
  const triCount = positions.length / 9;
  const ox = min[0];
  const oy = min[1];
  const oz = min[2];

  // --- bucket triangles into the XY grid by XY bbox ---------------------------
  const buckets: Array<number[] | undefined> = new Array<number[] | undefined>(nx * ny);
  for (let t = 0; t < triCount; t++) {
    const b = t * 9;
    const x0 = Math.min(positions[b], positions[b + 3], positions[b + 6]);
    const x1 = Math.max(positions[b], positions[b + 3], positions[b + 6]);
    const y0 = Math.min(positions[b + 1], positions[b + 4], positions[b + 7]);
    const y1 = Math.max(positions[b + 1], positions[b + 4], positions[b + 7]);
    const i0 = Math.max(0, Math.floor((x0 - ox) / dx));
    const i1 = Math.min(nx - 1, Math.floor((x1 - ox) / dx));
    const j0 = Math.max(0, Math.floor((y0 - oy) / dx));
    const j1 = Math.min(ny - 1, Math.floor((y1 - oy) / dx));
    for (let j = j0; j <= j1; j++) {
      for (let i = i0; i <= i1; i++) {
        const bi = i + nx * j;
        (buckets[bi] ??= []).push(t);
      }
    }
  }

  // Triangles whose XY projection is thinner than this are treated as vertical
  // walls (a vertical ray cannot generically cross them).
  const xyScale = Math.max(max[0] - min[0], max[1] - min[1], dx);
  const denomEps = 1e-14 * xyScale * xyScale;

  /** Collect z crossings of the +z ray through (px,py) against bucket triangles. */
  const castColumn = (px: number, py: number, tris: number[], out: number[]): void => {
    out.length = 0;
    for (const t of tris) {
      const b = t * 9;
      const x1 = positions[b];
      const y1 = positions[b + 1];
      const z1 = positions[b + 2];
      const x2 = positions[b + 3];
      const y2 = positions[b + 4];
      const z2 = positions[b + 5];
      const x3 = positions[b + 6];
      const y3 = positions[b + 7];
      const z3 = positions[b + 8];
      const denom = (y2 - y3) * (x1 - x3) + (x3 - x2) * (y1 - y3);
      if (Math.abs(denom) < denomEps) continue; // vertical wall
      const wa = ((y2 - y3) * (px - x3) + (x3 - x2) * (py - y3)) / denom;
      const wb = ((y3 - y1) * (px - x3) + (x1 - x3) * (py - y3)) / denom;
      const wc = 1 - wa - wb;
      if (wa >= 0 && wb >= 0 && wc >= 0) {
        out.push(wa * z1 + wb * z2 + wc * z3);
      }
    }
  };

  const solid = new Uint8Array(total);
  let solidCount = 0;
  let parityColumns = 0;
  const crossings: number[] = [];
  const nxny = nx * ny;
  const zEps = 1e-6 * dx;

  /** Collapse crossings closer than zEps (same edge/vertex hit by several triangles). */
  const dedupe = (arr: number[]): void => {
    let w = 0;
    for (let r = 0; r < arr.length; r++) {
      if (w === 0 || arr[r] - arr[w - 1] > zEps) arr[w++] = arr[r];
    }
    arr.length = w;
  };

  for (let j = 0; j < ny; j++) {
    for (let i = 0; i < nx; i++) {
      const tris = buckets[i + nx * j];
      if (!tris) continue;
      const cx = ox + (i + 0.5) * dx;
      const cy = oy + (j + 0.5) * dx;
      let even = false;
      for (const jit of JITTERS) {
        castColumn(cx + jit * dx, cy + jit * JITTER_Y_FACTOR * dx, tris, crossings);
        crossings.sort((a, b) => a - b);
        dedupe(crossings);
        if (crossings.length % 2 === 0) {
          even = true;
          break;
        }
      }
      if (!even) {
        // Non-watertight mesh: drop the unpaired last crossing.
        parityColumns++;
        crossings.pop();
      }
      for (let m = 0; m + 1 < crossings.length; m += 2) {
        const z0 = crossings[m];
        const z1 = crossings[m + 1];
        // voxel centers STRICTLY inside (z0, z1)
        let kLo = Math.floor((z0 - oz) / dx - 0.5) + 1;
        let kHi = Math.ceil((z1 - oz) / dx - 0.5) - 1;
        if (kLo < 0) kLo = 0;
        if (kHi > nz - 1) kHi = nz - 1;
        for (let k = kLo; k <= kHi; k++) {
          const idx = i + nx * j + nxny * k;
          if (solid[idx] === 0) {
            solid[idx] = 1;
            solidCount++;
          }
        }
      }
    }
  }

  if (parityColumns > 0) {
    warnings.push({
      code: 'MESH_PARITY',
      severity: 'warning',
      message:
        `${parityColumns} voxel column(s) had an odd ray-crossing count even after jittering; ` +
        `the mesh may not be watertight. The unpaired crossing was dropped in those columns.`,
    });
  }
  if (solidCount > MAX_SOLID_CELLS) {
    const suggested = voxelSize * Math.cbrt(solidCount / MAX_SOLID_CELLS);
    warnings.push({
      code: 'TOO_MANY_SOLID_CELLS',
      severity: 'critical',
      message:
        `${solidCount.toLocaleString()} solid voxels exceed the ${MAX_SOLID_CELLS.toLocaleString()}-cell ` +
        `solver cap. Use a coarser voxel size (≥ ~${(suggested * 1000).toFixed(2)} mm).`,
    });
    return { ok: false, error: 'Too many solid voxels', warnings };
  }

  return {
    ok: true,
    grid: { nx, ny, nz, dx, origin: [ox, oy, oz], solid },
    solidCount,
    warnings,
  };
}

// ---------------------------------------------------------------------------
// Void classification
// ---------------------------------------------------------------------------

export const CELL_SOLID = 0;
export const VOID_OUTSIDE = 1;
export const VOID_INTERNAL = 2;

/**
 * Classify every cell: CELL_SOLID for solid cells; void cells 6-connected to
 * any void cell on the domain boundary are VOID_OUTSIDE; the rest (enclosed
 * cavities = coolant channels) are VOID_INTERNAL.
 */
export function classifyVoids(grid: VoxelGrid): Uint8Array {
  const { nx, ny, nz, solid } = grid;
  const total = nx * ny * nz;
  const nxny = nx * ny;
  const cls = new Uint8Array(total); // 0 initially
  const stack: number[] = [];

  const seed = (idx: number): void => {
    if (solid[idx] === 0 && cls[idx] === 0) {
      cls[idx] = VOID_OUTSIDE;
      stack.push(idx);
    }
  };
  for (let k = 0; k < nz; k++) {
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        if (i === 0 || i === nx - 1 || j === 0 || j === ny - 1 || k === 0 || k === nz - 1) {
          seed(i + nx * j + nxny * k);
        }
      }
    }
  }
  while (stack.length > 0) {
    const idx = stack.pop() as number;
    const i = idx % nx;
    const j = ((idx - i) / nx) % ny;
    const k = (idx - i - nx * j) / nxny;
    if (i > 0) seed(idx - 1);
    if (i < nx - 1) seed(idx + 1);
    if (j > 0) seed(idx - nx);
    if (j < ny - 1) seed(idx + nx);
    if (k > 0) seed(idx - nxny);
    if (k < nz - 1) seed(idx + nxny);
  }
  for (let idx = 0; idx < total; idx++) {
    if (solid[idx] === 0 && cls[idx] === 0) cls[idx] = VOID_INTERNAL;
  }
  return cls;
}

// ---------------------------------------------------------------------------
// Boundary-face enumeration
// ---------------------------------------------------------------------------

export interface BoundaryFaces {
  /**
   * One entry per WETTED face: the owning solid cell's linear index (a cell
   * with several wetted faces appears several times). Every face has area dx².
   */
  wetted: number[];
  /**
   * One entry per EXTERIOR face (adjacent to outside void or domain boundary)
   * that is neither wetted nor on the bottom plane — candidates for the
   * optional ambient Robin BC.
   */
  exteriorUnwetted: number[];
}

/**
 * Enumerate solid boundary faces per WettedMode.
 *  - 'internalChannels': wetted = faces adjacent to VOID_INTERNAL cells.
 *  - 'allExceptBase':   wetted = faces adjacent to outside voids or the domain
 *    boundary, EXCEPT faces on the bottom plane (−z faces of k=0 cells).
 * In BOTH modes bottom-plane faces are never wetted and never ambient.
 */
export function collectBoundaryFaces(grid: VoxelGrid, cls: Uint8Array, mode: WettedMode): BoundaryFaces {
  const { nx, ny, nz, solid } = grid;
  const nxny = nx * ny;
  const wetted: number[] = [];
  const exteriorUnwetted: number[] = [];

  for (let k = 0; k < nz; k++) {
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        const idx = i + nx * j + nxny * k;
        if (solid[idx] === 0) continue;
        // dir: 0:-x 1:+x 2:-y 3:+y 4:-z 5:+z
        for (let dir = 0; dir < 6; dir++) {
          let nIdx = -1;
          let inGrid = true;
          switch (dir) {
            case 0:
              if (i === 0) inGrid = false;
              else nIdx = idx - 1;
              break;
            case 1:
              if (i === nx - 1) inGrid = false;
              else nIdx = idx + 1;
              break;
            case 2:
              if (j === 0) inGrid = false;
              else nIdx = idx - nx;
              break;
            case 3:
              if (j === ny - 1) inGrid = false;
              else nIdx = idx + nx;
              break;
            case 4:
              if (k === 0) inGrid = false;
              else nIdx = idx - nxny;
              break;
            default:
              if (k === nz - 1) inGrid = false;
              else nIdx = idx + nxny;
              break;
          }
          if (inGrid && solid[nIdx] === 1) continue; // interior face
          const isBottomPlane = dir === 4 && k === 0;
          const isExterior = !inGrid || cls[nIdx] === VOID_OUTSIDE;
          const isInternal = inGrid && cls[nIdx] === VOID_INTERNAL;
          const isWetted =
            mode === 'internalChannels' ? isInternal : isExterior && !isBottomPlane;
          if (isWetted) {
            wetted.push(idx);
          } else if (isExterior && !isBottomPlane) {
            exteriorUnwetted.push(idx);
          }
        }
      }
    }
  }
  return { wetted, exteriorUnwetted };
}

// ---------------------------------------------------------------------------
// Heat-load placement
// ---------------------------------------------------------------------------

/**
 * For a heat-source rectangle in plate-local coordinates (relative to the mesh
 * bounding-box min), find — for each (i,j) column whose center lies inside the
 * rectangle — the LOWEST solid voxel of that column. Returns the linear cell
 * indices (empty when the rect covers no solid columns).
 */
export function findLoadedCells(grid: VoxelGrid, rect: HeatSourceRect): number[] {
  const { nx, ny, nz, dx, solid } = grid;
  const nxny = nx * ny;
  const eps = 1e-9 * dx;
  let i0 = Math.ceil((rect.x - eps) / dx - 0.5);
  let i1 = Math.floor((rect.x + rect.w + eps) / dx - 0.5);
  let j0 = Math.ceil((rect.y - eps) / dx - 0.5);
  let j1 = Math.floor((rect.y + rect.d + eps) / dx - 0.5);
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  const cells: number[] = [];
  for (let j = j0; j <= j1; j++) {
    for (let i = i0; i <= i1; i++) {
      const col = i + nx * j;
      for (let k = 0; k < nz; k++) {
        const idx = col + nxny * k;
        if (solid[idx] === 1) {
          cells.push(idx);
          break;
        }
      }
    }
  }
  return cells;
}
