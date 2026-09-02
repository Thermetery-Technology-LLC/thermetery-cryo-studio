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
 *  - For each (i,j) column, a +z ray is cast through the column CENTER and
 *    every triangle crossing is collected as a SIGNED event: entering the
 *    solid (triangle normal pointing down — negative projected XY area) or
 *    exiting it (normal pointing up). Triangles that project to zero XY area —
 *    vertical walls — never cross a vertical ray and are skipped via a
 *    denominator threshold. Crossings are sorted by z and accumulated as a
 *    winding depth (+1 enter, −1 exit); voxels whose center z lies STRICTLY
 *    inside a depth > 0 interval are marked solid. Signed winding makes
 *    multi-body meshes (two watertight bodies stacked face-to-face or
 *    overlapping, as in CAD assembly exports) voxelize as their union:
 *    coincident exit/enter pairs at a mating plane cancel through the depth
 *    instead of breaking parity.
 *  - Ray-through-edge robustness: a ray that passes exactly through a shared
 *    edge/vertex of two coplanar-adjacent triangles of the SAME surface
 *    registers the same geometric crossing once per incident triangle (e.g.
 *    the diagonal edge of a triangulated rectangle). SAME-orientation
 *    crossings closer than 1e-6·dx therefore collapse to a single crossing;
 *    opposite-orientation crossings are always kept (mating faces of separate
 *    bodies cancel via the winding depth). If the crossings are still
 *    unbalanced (edge graze / vertex hit), the column center is re-cast with a
 *    small jitter (1e-7·dx first, then a few progressively larger offsets, in
 *    x and y with incommensurate factors to escape diagonal edges). If every
 *    attempt stays unbalanced (genuinely non-watertight mesh) the unmatched
 *    crossings are dropped and a MESH_PARITY warning is emitted once.
 */
import { formatCount } from '../format';
import type { HeatSourceRect, IhsBlockSpec, SimWarning, TriangleMesh, VoxelGridInfo, WettedMode } from '../types';
import { meshBounds } from './stl';

/** Default cap on total grid cells (memory / runtime guard). Absent `maxTotalCells` ⇒ this. */
export const MAX_TOTAL_CELLS = 2_500_000;
/**
 * D-V4-2 STRUCTURAL ceiling on the total cell count — the largest `maxTotalCells` override the
 * ENGINE will honor (both engines, identically). This is a correctness limit, NOT the memory/
 * latency guard the default 2.5M cap is: the linear cell index `i + nx·(j + ny·k)` must stay a
 * signed-32-bit integer, because the web FDM workspaces (`fdm.ts` comp/active/nbTable) are
 * `Int32Array` and the native int paths mirror them, so a total ≥ 2^31 would overflow index
 * arithmetic and silently corrupt the solve. A cap above this is REFUSED (GRID_CAP_UNSUPPORTED);
 * below it, exceeding available memory fails LOUDLY (allocation error / OOM), which is the user's
 * accepted risk when they raise the cap. 2^31 − 1 = 2,147,483,647.
 */
export const MAX_STRUCTURAL_CELLS = 2_147_483_647;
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
  const dim = Math.max(1, Math.ceil(ratio - Math.max(1e-9, 1e-6 * ratio)));
  // This is an overflow sentinel, not a voxel-size floor. Any grid reaching it exceeds every
  // legal cell cap, so retaining a larger/Infinite dimension cannot change the solve verdict.
  return Number.isFinite(dim) ? Math.min(dim, MAX_STRUCTURAL_CELLS + 1) : MAX_STRUCTURAL_CELLS + 1;
}

export interface VoxelGridEstimate {
  nx: number;
  ny: number;
  nz: number;
  total: number;
}

/** Exact grid shape used by voxelize, exposed so presentation never duplicates its epsilon rule. */
export function voxelGridEstimate(
  extents: readonly [number, number, number],
  voxelSize: number,
): VoxelGridEstimate {
  const nx = gridDim(extents[0], voxelSize);
  const ny = gridDim(extents[1], voxelSize);
  const nz = gridDim(extents[2], voxelSize);
  return { nx, ny, nz, total: Math.min(MAX_STRUCTURAL_CELLS + 1, nx * ny * nz) };
}

/** Jitter multipliers (× dx) tried in order until the crossing parity is even. */
const JITTERS = [0, 1e-7, -3e-7, 1e-5, -3e-5, 1e-3];
/** Incommensurate y-jitter factor so diagonal edges are escaped too. */
const JITTER_Y_FACTOR = 0.7548776662466927;

export function voxelize(
  mesh: TriangleMesh,
  voxelSize: number,
  maxTotalCells?: number,
  maxSolidCells?: number,
): VoxelizeOutcome {
  const warnings: SimWarning[] = [];
  if (!Number.isFinite(voxelSize) || voxelSize <= 0) {
    return { ok: false, error: `Invalid voxel size ${voxelSize} m`, warnings };
  }
  if (mesh.positions.length === 0) {
    return { ok: false, error: 'Mesh has no triangles', warnings };
  }
  // D-V4-2: the effective total-cell cap. Absent ⇒ the 2.5M default (byte-identical, including the
  // GRID_TOO_LARGE message text below). The engine honors any explicit value up to the structural
  // ceiling; above it, index arithmetic would overflow, so refuse (both engines, identically).
  const cap = maxTotalCells ?? MAX_TOTAL_CELLS;
  if (cap > MAX_STRUCTURAL_CELLS) {
    warnings.push({
      code: 'GRID_CAP_UNSUPPORTED',
      severity: 'critical',
      message:
        `Grid cell cap ${formatCount(cap)} exceeds the ${formatCount(MAX_STRUCTURAL_CELLS)}-cell ` +
        `structural limit (linear cell indices must fit a signed 32-bit integer). Lower the cap.`,
    });
    return { ok: false, error: 'Grid cell cap exceeds structural limit', warnings };
  }
  // D-V4-7: the effective solid-cell cap. Absent ⇒ the 600k default (byte-identical, including the
  // TOO_MANY_SOLID_CELLS message text below). Like the total cap, an explicit value is honored up to
  // the structural ceiling; above it the same index arithmetic would overflow, so refuse with the
  // EXISTING GRID_CAP_UNSUPPORTED (no new code) — the message names the SOLID cap it rejected.
  const solidCap = maxSolidCells ?? MAX_SOLID_CELLS;
  if (solidCap > MAX_STRUCTURAL_CELLS) {
    warnings.push({
      code: 'GRID_CAP_UNSUPPORTED',
      severity: 'critical',
      message:
        `Solid cell cap ${formatCount(solidCap)} exceeds the ${formatCount(MAX_STRUCTURAL_CELLS)}-cell ` +
        `structural limit (linear cell indices must fit a signed 32-bit integer). Lower the cap.`,
    });
    return { ok: false, error: 'Solid cell cap exceeds structural limit', warnings };
  }
  const { min, max } = meshBounds(mesh);
  for (let a = 0; a < 3; a++) {
    if (!Number.isFinite(min[a]) || !Number.isFinite(max[a])) {
      return { ok: false, error: 'Mesh bounding box is not finite', warnings };
    }
  }
  const dx = voxelSize;
  const { nx, ny, nz, total } = voxelGridEstimate(
    [max[0] - min[0], max[1] - min[1], max[2] - min[2]],
    dx,
  );
  if (total > cap) {
    const suggested = voxelSize * Math.cbrt(total / cap);
    warnings.push({
      code: 'GRID_TOO_LARGE',
      severity: 'critical',
      message:
        `Voxel grid ${nx}×${ny}×${nz} = ${formatCount(total)} cells exceeds the ` +
        `${formatCount(cap)}-cell cap. Use a coarser voxel size ` +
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

  /**
   * Collect SIGNED z crossings of the +z ray through (px,py) against bucket
   * triangles into crossZ/crossS. `denom` is the z-component of the triangle
   * normal (twice the signed projected area), so its sign tells whether the
   * ray enters the solid (downward-facing triangle, denom < 0 → +1) or exits
   * it (upward-facing, denom > 0 → −1).
   */
  const crossZ: number[] = [];
  const crossS: number[] = [];
  const castColumn = (px: number, py: number, tris: number[]): void => {
    crossZ.length = 0;
    crossS.length = 0;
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
        crossZ.push(wa * z1 + wb * z2 + wc * z3);
        crossS.push(denom < 0 ? 1 : -1);
      }
    }
  };

  const solid = new Uint8Array(total);
  let solidCount = 0;
  let parityColumns = 0;
  const nxny = nx * ny;
  const zEps = 1e-6 * dx;

  // Crossing order (indices into crossZ/crossS): ascending z; at exactly equal
  // z process entering crossings first so a mating-plane exit/enter pair keeps
  // one continuous inside interval.
  const order: number[] = [];
  const byZThenEnterFirst = (a: number, b: number): number =>
    crossZ[a] - crossZ[b] || crossS[b] - crossS[a];

  /** Inside intervals [z0,z1] as flat pairs, rebuilt per cast. */
  const ivals: number[] = [];

  /**
   * Build the inside intervals of the current cast via winding depth
   * (increment on entering, decrement on exiting; inside where depth > 0).
   * SAME-orientation crossings closer than zEps collapse to one — a ray
   * through the shared edge/vertex of coplanar-adjacent triangles of one
   * surface registers the same geometric crossing once per triangle. Opposite
   * orientations are kept: coincident exit/enter pairs from mating faces of a
   * multi-body mesh cancel through the depth (the interval is stitched back
   * together when it would restart within zEps of where it ended).
   * Returns false when the column is degenerate — an exit with depth already
   * 0, or unmatched enters at the end — so the caller re-casts with jitter;
   * the (best-effort) intervals ignore such unmatched crossings.
   */
  const buildIntervals = (): boolean => {
    ivals.length = 0;
    const n = crossZ.length;
    order.length = n;
    for (let m = 0; m < n; m++) order[m] = m;
    order.sort(byZThenEnterFirst);
    let balanced = true;
    let depth = 0;
    let start = 0;
    let keptZ = Number.NEGATIVE_INFINITY;
    let keptS = 0;
    for (let m = 0; m < n; m++) {
      const z = crossZ[order[m]];
      const s = crossS[order[m]];
      if (s === keptS && z - keptZ <= zEps) continue; // shared-edge double hit
      keptZ = z;
      keptS = s;
      if (s > 0) {
        if (depth === 0) {
          if (ivals.length > 0 && z - ivals[ivals.length - 1] <= zEps) {
            // Re-entering right where the previous interval ended (mating
            // plane between two bodies): continue that interval instead.
            start = ivals[ivals.length - 2];
            ivals.length -= 2;
          } else {
            start = z;
          }
        }
        depth++;
      } else if (depth > 0) {
        depth--;
        if (depth === 0) ivals.push(start, z);
      } else {
        balanced = false; // exit with no matching enter — dropped
      }
    }
    if (depth !== 0) balanced = false; // unmatched enter(s) — interval dropped
    return balanced;
  };

  for (let j = 0; j < ny; j++) {
    for (let i = 0; i < nx; i++) {
      const tris = buckets[i + nx * j];
      if (!tris) continue;
      const cx = ox + (i + 0.5) * dx;
      const cy = oy + (j + 0.5) * dx;
      let balanced = false;
      for (const jit of JITTERS) {
        castColumn(cx + jit * dx, cy + jit * JITTER_Y_FACTOR * dx, tris);
        if (buildIntervals()) {
          balanced = true;
          break;
        }
      }
      // Non-watertight mesh: keep the last cast's best-effort intervals.
      if (!balanced) parityColumns++;
      for (let m = 0; m + 1 < ivals.length; m += 2) {
        const z0 = ivals[m];
        const z1 = ivals[m + 1];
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
        `${parityColumns} voxel column(s) had unbalanced enter/exit ray crossings even after ` +
        `jittering; the mesh may not be watertight. Unmatched crossings were dropped in those columns.`,
    });
  }
  // D-V4-7: gate on the EFFECTIVE solid cap (absent ⇒ MAX_SOLID_CELLS, byte-identical including the
  // message text and the suggested-voxel-size formula, both parameterized on `solidCap`).
  if (solidCount > solidCap) {
    const suggested = voxelSize * Math.cbrt(solidCount / solidCap);
    warnings.push({
      code: 'TOO_MANY_SOLID_CELLS',
      severity: 'critical',
      message:
        `${formatCount(solidCount)} solid voxels exceed the ${formatCount(solidCap)}-cell ` +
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
   * Parallel to `wetted` (same length and order): the linear index of the
   * VOID cell on the other side of that wetted face — the void neighbor whose
   * adjacency made the face wetted. -1 when that neighbor lies outside the
   * grid (the face is on the domain boundary with no neighbor cell to index).
   */
  wettedVoid: number[];
  /**
   * Parallel to `wetted` (same length and order): the outward FACE-NORMAL index
   * of that wetted face — dir 0:-x 1:+x 2:-y 3:+y 4:-z 5:+z (E7α, D-E7-19). The
   * bath natural-convection closure keys orientation off this (0–3 ⇒ vertical,
   * 4 ⇒ hot-face-down, 5 ⇒ hot-face-up); it cannot be recovered from
   * wettedVoid − wetted because wettedVoid = −1 on domain-boundary faces. The
   * `dir` value is computed by collectBoundaryFaces anyway (below) and merely
   * retained here. Additive: consumers that ignore it are unaffected.
   */
  dir: number[];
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
 *
 * E8/γ (D-E8γ-1): `baseLayers` (default 0) marks the meshed-IHS load-face REGION.
 * A boundary face is LOAD-FACE-EXCLUDED — never wetted, never an ambient candidate,
 * in EVERY collection mode — iff (a) its owning cell lies in a slab layer
 * (`k < baseLayers`, all six directions: flanks, slab underside, any exposed slab
 * top) or (b) it is a −z face at `k === baseLayers` (the ORIGINAL bottom plane,
 * restored to its pre-augmentation treatment). With `baseLayers = 0` clause (a) is
 * empty and clause (b) is byte-identically the old `isBottomPlane` rule — absent ⇒
 * identical. The slab and the plate's mounting annulus face the package/socket, not
 * the coolant (adiabatic), so augmentation adds NO wetted face and removes none: the
 * wetted multiset with an active slab equals the no-slab wetted multiset with every
 * linear index shifted by `nx·ny·baseLayers` (the γ shift-equality invariant).
 */
export function collectBoundaryFaces(
  grid: VoxelGrid,
  cls: Uint8Array,
  mode: WettedMode,
  baseLayers = 0,
): BoundaryFaces {
  const { nx, ny, nz, solid } = grid;
  const nxny = nx * ny;
  const wetted: number[] = [];
  const wettedVoid: number[] = [];
  const dirArr: number[] = [];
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
          // D-E8γ-1: load-face-region exclusion (baseLayers=0 ⇒ the old isBottomPlane rule).
          const loadFaceExcluded = k < baseLayers || (dir === 4 && k === baseLayers);
          const isExterior = !inGrid || cls[nIdx] === VOID_OUTSIDE;
          const isInternal = inGrid && cls[nIdx] === VOID_INTERNAL;
          const isWetted = loadFaceExcluded
            ? false
            : mode === 'internalChannels'
              ? isInternal
              : isExterior;
          if (isWetted) {
            wetted.push(idx);
            wettedVoid.push(inGrid ? nIdx : -1);
            dirArr.push(dir);
          } else if (isExterior && !loadFaceExcluded) {
            exteriorUnwetted.push(idx);
          }
        }
      }
    }
  }
  return { wetted, wettedVoid, dir: dirArr, exteriorUnwetted };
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

// ---------------------------------------------------------------------------
// E8/α — meshed IHS-slab augmentation (D-E8-1) + coverage geometry (D-E8-2/4)
// ---------------------------------------------------------------------------

export type SlabCoverage = 'inside' | 'outside' | 'partial';

/** A HeatSourceRect footprint that a coverage / spread computation reads (x,y,w,d in m). */
type RectFootprint = { x: number; y: number; w: number; d: number };

/**
 * D-E8-2 dedicated geometric PRE-PLACEMENT check (NOT findLoadedCells): classify a source rect's
 * footprint against the IHS slab footprint as fully 'inside', fully 'outside', or 'partial'. A
 * partial overlap refuses the solve (IHS_PARTIAL_OVERLAP). The 1e-9 m tolerance absorbs authored-
 * coordinate float noise; the same expression is used in both engines. Edge-flush (rect edge on a
 * slab edge) counts as inside.
 */
export function rectSlabCoverage(rect: RectFootprint, ihs: IhsBlockSpec): SlabCoverage {
  const eps = 1e-9;
  const rx0 = rect.x;
  const rx1 = rect.x + rect.w;
  const ry0 = rect.y;
  const ry1 = rect.y + rect.d;
  const sx0 = ihs.x;
  const sx1 = ihs.x + ihs.w;
  const sy0 = ihs.y;
  const sy1 = ihs.y + ihs.d;
  const inside = rx0 >= sx0 - eps && rx1 <= sx1 + eps && ry0 >= sy0 - eps && ry1 <= sy1 + eps;
  if (inside) return 'inside';
  const disjoint = rx1 <= sx0 + eps || rx0 >= sx1 - eps || ry1 <= sy0 + eps || ry0 >= sy1 - eps;
  if (disjoint) return 'outside';
  return 'partial';
}

/**
 * D-E8-4 clamped 45°-cone spread ratio (all lengths in METERS). Each side of the source rect
 * grows toward the slab edge by min(t, distance to that slab edge) — so an edge-adjacent die or a
 * cone that would exceed the lid is clamped honestly (unclamped growth is anti-conservative). Only
 * meaningful for an ON-slab rect (each growth term is then ≥ 0). `t = ihs.thicknessMm * 1e-3`.
 */
export function ihsSpreadRatio(rect: RectFootprint, ihs: IhsBlockSpec, t: number): number {
  const growL = Math.min(t, rect.x - ihs.x);
  const growR = Math.min(t, ihs.x + ihs.w - (rect.x + rect.w));
  const growB = Math.min(t, rect.y - ihs.y);
  const growT = Math.min(t, ihs.y + ihs.d - (rect.y + rect.d));
  const spreadW = rect.w + growL + growR;
  const spreadD = rect.d + growB + growT;
  return (spreadW * spreadD) / (rect.w * rect.d);
}

/**
 * D-E8-1 voxel-level IHS augmentation: extend the grid DOWNWARD by ceil(t/dx) layers (origin.z
 * shifts down by that many · dx), lift the existing solid mask up by those layers, and fill the
 * new bottom layers solid under the slab footprint. The fill is eps-EXCLUSIVE (center STRICTLY
 * inside — the OPPOSITE of findLoadedCells' eps-inclusive landing): a center exactly on the slab
 * edge is a grazing ray the voxelizer does not fill, so the strict rule keeps the augmented grid
 * equivalent to a fused-slab composite (D-E8-1). The landing/fill mismatch on edge-flush sources
 * is refused by `ihsLandingContained` (review engine MINOR-1). No STL mutation.
 * `t = ihs.thicknessMm * 1e-3`. Returns the new grid and the layer count (for the ≥2-layer guard).
 */
/**
 * D-E8-2 voxel-resolution pre-placement check (review engine MINOR-1): does every loaded column
 * of an on-slab source fall on a slab-FILLED column? `findLoadedCells` lands eps-INCLUSIVE while
 * the slab fill is eps-EXCLUSIVE, so an edge-flush "inside" source whose shared edge sits on a
 * column center would land boundary columns on the lifted plate base (k = addedLayers), not the
 * slab underside (k = 0) — mixing z-levels in the meshed anchor (anti-conservative). Pure column
 * arithmetic (the SAME expressions both functions use; solidity never enters), deterministic and
 * conservative: a violating source is refused with IHS_PARTIAL_OVERLAP — nudge the source or the
 * slab by half a voxel. Only meaningful for a rect whose continuous coverage is 'inside'.
 */
export function ihsLandingContained(
  grid: Pick<VoxelGrid, 'nx' | 'ny' | 'dx'>,
  rect: RectFootprint,
  ihs: IhsBlockSpec,
): boolean {
  const { nx, ny, dx } = grid;
  const eps = 1e-9 * dx;
  // Source landing columns — the same eps-INCLUSIVE expressions findLoadedCells uses.
  let i0 = Math.ceil((rect.x - eps) / dx - 0.5);
  let i1 = Math.floor((rect.x + rect.w + eps) / dx - 0.5);
  let j0 = Math.ceil((rect.y - eps) / dx - 0.5);
  let j1 = Math.floor((rect.y + rect.d + eps) / dx - 0.5);
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  if (i0 > i1 || j0 > j1) return true; // no loaded columns — LOAD_OUTSIDE_PLATE owns this case
  // Slab fill columns — the same strict eps-EXCLUSIVE expressions augmentGridForIhs uses.
  let si0 = Math.ceil((ihs.x + eps) / dx - 0.5);
  let si1 = Math.floor((ihs.x + ihs.w - eps) / dx - 0.5);
  let sj0 = Math.ceil((ihs.y + eps) / dx - 0.5);
  let sj1 = Math.floor((ihs.y + ihs.d - eps) / dx - 0.5);
  if (si0 < 0) si0 = 0;
  if (sj0 < 0) sj0 = 0;
  if (si1 > nx - 1) si1 = nx - 1;
  if (sj1 > ny - 1) sj1 = ny - 1;
  return i0 >= si0 && i1 <= si1 && j0 >= sj0 && j1 <= sj1;
}

export function augmentGridForIhs(grid: VoxelGrid, ihs: IhsBlockSpec): { grid: VoxelGrid; addedLayers: number } {
  const { nx, ny, nz, dx, origin, solid } = grid;
  const t = ihs.thicknessMm * 1e-3;
  const addedLayers = Math.max(1, Math.ceil(t / dx));
  const nz2 = nz + addedLayers;
  const nxny = nx * ny;
  const solid2 = new Uint8Array(nxny * nz2);
  // Lift the existing solid mask up by addedLayers (k -> k + addedLayers).
  solid2.set(solid, nxny * addedLayers);
  // Fill the slab under the footprint columns: a column is under the slab iff its center is
  // STRICTLY inside the footprint rectangle. The strict rule (edge-flush centers excluded)
  // reproduces the ray-cast voxelization of a fused slab box for edge-aligned footprints — a
  // center exactly on the slab edge is a grazing ray the voxelizer does not fill, so matching it
  // keeps the augmented grid equivalent to the memo's composite (D-E8-1: voxel-inject ≡ composite).
  const eps = 1e-9 * dx;
  let i0 = Math.ceil((ihs.x + eps) / dx - 0.5);
  let i1 = Math.floor((ihs.x + ihs.w - eps) / dx - 0.5);
  let j0 = Math.ceil((ihs.y + eps) / dx - 0.5);
  let j1 = Math.floor((ihs.y + ihs.d - eps) / dx - 0.5);
  if (i0 < 0) i0 = 0;
  if (j0 < 0) j0 = 0;
  if (i1 > nx - 1) i1 = nx - 1;
  if (j1 > ny - 1) j1 = ny - 1;
  for (let k = 0; k < addedLayers; k++) {
    for (let j = j0; j <= j1; j++) {
      for (let i = i0; i <= i1; i++) {
        solid2[i + nx * j + nxny * k] = 1;
      }
    }
  }
  const origin2: [number, number, number] = [origin[0], origin[1], origin[2] - addedLayers * dx];
  return { grid: { nx, ny, nz: nz2, dx, origin: origin2, solid: solid2 }, addedLayers };
}
