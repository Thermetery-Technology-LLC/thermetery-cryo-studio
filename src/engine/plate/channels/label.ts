/**
 * Void-component labeling + port-region sealing for the E1 per-channel march.
 *
 * Design of record (sealed flood fill):
 *  - A user-designated port region (box or sphere, plate-local meters) doubles
 *    as a flood-fill SEAL. Void cells whose center lies inside the inlet or
 *    outlet region are never seeded by, and never traversed by, the boundary
 *    flood fill. So a channel that is open to the exterior ONLY through its
 *    ports still classifies as VOID_INTERNAL — the seal caps the openings.
 *  - Internal voids are then split into 6-connected components (channels), each
 *    with a deterministic 0-based id assigned by first-encounter order in a
 *    single ascending linear scan (x-fastest, then y, then z).
 *  - Ports are resolved onto components: a port-region void cell 6-adjacent to
 *    a component-c cell joins component c (a "mouth" cell). A region may feed
 *    several components (a manifold band across N channel mouths). A component
 *    fed by BOTH the inlet and the outlet region is a real flow channel.
 *
 * Determinism: fixed iteration structure, ascending-linear-index scan orders,
 * iterative stack fills (never recursion), no Date.now / Math.random. Failures
 * surface as SimWarning entries — never NaN, never a throw.
 *
 * Coordinate convention (matches voxelize.ts exactly): cell center of (i,j,k)
 * is origin + ((i+0.5)·dx, (j+0.5)·dx, (k+0.5)·dx); linear index is
 * i + nx·j + nx·ny·k (x-fastest).
 */
import type { PortRegion, SimWarning } from '../../types';
import { CELL_SOLID, VOID_INTERNAL, VOID_OUTSIDE, type VoxelGrid } from '../voxelize';

// Re-exported so callers can reason about classifyVoidsSealed's output with the
// same constants voxelize.ts uses (imported here, not mirrored, so the two can
// never drift). See voxelize.ts for the authoritative definitions.
export { CELL_SOLID, VOID_INTERNAL, VOID_OUTSIDE } from '../voxelize';

/**
 * Cell-center point-in-region test, plate-local meters. `x`,`y`,`z` are the
 * world/plate-local coordinates of a cell center. Box bounds are inclusive;
 * sphere uses squared distance (<=) so the surface counts as inside.
 */
export function pointInRegion(r: PortRegion, x: number, y: number, z: number): boolean {
  if (r.shape === 'box') {
    return (
      x >= r.min[0] &&
      x <= r.max[0] &&
      y >= r.min[1] &&
      y <= r.max[1] &&
      z >= r.min[2] &&
      z <= r.max[2]
    );
  }
  const dx = x - r.center[0];
  const dy = y - r.center[1];
  const dz = z - r.center[2];
  return dx * dx + dy * dy + dz * dz <= r.radius * r.radius;
}

/** True iff the center of cell (i,j,k) lies inside `r`. */
function cellCenterInRegion(grid: VoxelGrid, r: PortRegion, i: number, j: number, k: number): boolean {
  const { dx, origin } = grid;
  const cx = origin[0] + (i + 0.5) * dx;
  const cy = origin[1] + (j + 0.5) * dx;
  const cz = origin[2] + (k + 0.5) * dx;
  return pointInRegion(r, cx, cy, cz);
}

/**
 * Classify every cell exactly like voxelize.classifyVoids (CELL_SOLID=0,
 * VOID_OUTSIDE=1, VOID_INTERNAL=2), EXCEPT that a void cell whose center lies
 * inside the inlet or outlet region acts as a SEAL: it is never seeded by the
 * boundary flood fill and is never traversed by it. Unvisited voids end up
 * VOID_INTERNAL. Sealed void cells therefore always classify VOID_INTERNAL
 * (they are voids and the outside fill can never reach them), which is what lets
 * an open-port channel read as internal.
 *
 * On a closed mesh (ports over solid end walls, cavities already enclosed) the
 * seal changes nothing: the outside fill never reaches those cells regardless.
 */
export function classifyVoidsSealed(grid: VoxelGrid, inlet: PortRegion, outlet: PortRegion): Uint8Array {
  const { nx, ny, nz, solid } = grid;
  const total = nx * ny * nz;
  const nxny = nx * ny;
  const cls = new Uint8Array(total); // 0 = CELL_SOLID initially

  // Precompute the seal mask: 1 where a void cell center lies in inlet/outlet.
  // Sealed cells are excluded from the outside flood fill entirely.
  const sealed = new Uint8Array(total);
  for (let k = 0; k < nz; k++) {
    for (let j = 0; j < ny; j++) {
      for (let i = 0; i < nx; i++) {
        const idx = i + nx * j + nxny * k;
        if (solid[idx] !== 0) continue;
        if (cellCenterInRegion(grid, inlet, i, j, k) || cellCenterInRegion(grid, outlet, i, j, k)) {
          sealed[idx] = 1;
        }
      }
    }
  }

  const stack: number[] = [];
  const seed = (idx: number): void => {
    // Seed only non-solid, non-sealed, not-yet-visited cells.
    if (solid[idx] === CELL_SOLID && sealed[idx] === 0 && cls[idx] === CELL_SOLID) {
      cls[idx] = VOID_OUTSIDE;
      stack.push(idx);
    }
  };

  // Seed from every domain-boundary void cell (same scan order as voxelize).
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

  // Every remaining void (unvisited by the outside fill, including all sealed
  // cells) is internal.
  for (let idx = 0; idx < total; idx++) {
    if (solid[idx] === CELL_SOLID && cls[idx] === CELL_SOLID) cls[idx] = VOID_INTERNAL;
  }
  return cls;
}

/**
 * Split the VOID_INTERNAL cells of `cls` into 6-connected components.
 * compId[idx] = -1 for every cell that is not VOID_INTERNAL; component ids run
 * 0..count-1 in first-encounter order of a single ascending linear scan
 * (idx = 0..total). Fill is an iterative 6-connected stack fill (same style as
 * the flood fills in voxelize.ts / fdm.ts).
 */
export function labelComponents(
  grid: VoxelGrid,
  cls: Uint8Array,
): { compId: Int32Array; count: number } {
  const { nx, ny, nz } = grid;
  const total = nx * ny * nz;
  const nxny = nx * ny;
  const compId = new Int32Array(total).fill(-1);
  const stack: number[] = [];
  let count = 0;

  for (let s = 0; s < total; s++) {
    if (cls[s] !== VOID_INTERNAL || compId[s] !== -1) continue;
    const c = count++;
    compId[s] = c;
    stack.push(s);
    while (stack.length > 0) {
      const idx = stack.pop() as number;
      const i = idx % nx;
      const j = ((idx - i) / nx) % ny;
      const k = (idx - i - nx * j) / nxny;
      const nbs = [
        i > 0 ? idx - 1 : -1,
        i < nx - 1 ? idx + 1 : -1,
        j > 0 ? idx - nx : -1,
        j < ny - 1 ? idx + nx : -1,
        k > 0 ? idx - nxny : -1,
        k < nz - 1 ? idx + nxny : -1,
      ];
      for (const nb of nbs) {
        if (nb >= 0 && cls[nb] === VOID_INTERNAL && compId[nb] === -1) {
          compId[nb] = c;
          stack.push(nb);
        }
      }
    }
  }
  return { compId, count };
}

/** 6-neighbor linear indices of `idx` (in-grid only), ascending-dir order. */
function neighbors6(grid: VoxelGrid, idx: number): number[] {
  const { nx, ny, nz } = grid;
  const nxny = nx * ny;
  const i = idx % nx;
  const j = ((idx - i) / nx) % ny;
  const k = (idx - i - nx * j) / nxny;
  const out: number[] = [];
  if (i > 0) out.push(idx - 1);
  if (i < nx - 1) out.push(idx + 1);
  if (j > 0) out.push(idx - nx);
  if (j < ny - 1) out.push(idx + nx);
  if (k > 0) out.push(idx - nxny);
  if (k < nz - 1) out.push(idx + nxny);
  return out;
}

/** Decompose a linear index into (i,j,k). */
function ijk(grid: VoxelGrid, idx: number): [number, number, number] {
  const { nx, ny } = grid;
  const nxny = nx * ny;
  const i = idx % nx;
  const j = ((idx - i) / nx) % ny;
  const k = (idx - i - nx * j) / nxny;
  return [i, j, k];
}

export interface ResolvePortsResult {
  /** Component ids fed by BOTH regions, ascending. */
  fedChannelIds: number[];
  /** Parallel to fedChannelIds: ascending inlet-mouth linear indices per channel. */
  inletCells: Int32Array[];
  /** Parallel to fedChannelIds: ascending outlet-mouth linear indices per channel. */
  outletCells: Int32Array[];
  warnings: SimWarning[];
}

/**
 * Resolve inlet/outlet port regions onto the labeled components.
 *
 * Port-cell assignment: a void cell whose center lies in a region and which is
 * 6-adjacent to a component-c internal cell is a MOUTH of component c — its
 * compId is written to c (so downstream marchers see the mouth as part of the
 * channel). One region may feed several components (a manifold band across N
 * channel mouths is intended). A component with >=1 inlet-region mouth AND
 * >=1 outlet-region mouth is a fed channel.
 *
 * Warnings (all deterministic, ascending scan order / linear-index tie-breaks):
 *  - CHANNEL_UNFED (warning): a component with wetted potential (>=1 internal
 *    cell) that is NOT fed by both regions.
 *  - CHANNEL_PORT_SNAPPED (info): a SPHERE region that matched zero void cells
 *    is snapped to the nearest VOID_INTERNAL cell within 3× its radius
 *    (euclidean, linear-index tie-break); that cell's component is then treated
 *    as fed from this region.
 *  - CHANNEL_PORT_UNMATCHED (critical): a region that still matches nothing.
 *  - CHANNEL_PORT_LEAK (critical): a void component that intersects a port
 *    region but is classified VOID_OUTSIDE after sealing — the region failed to
 *    cap the opening, so the channel leaked to the exterior.
 */
export function resolvePorts(
  grid: VoxelGrid,
  cls: Uint8Array,
  compId: Int32Array,
  count: number,
  inlet: PortRegion,
  outlet: PortRegion,
): ResolvePortsResult {
  const { solid } = grid;
  const total = grid.nx * grid.ny * grid.nz;
  const warnings: SimWarning[] = [];
  // Per-cell index math goes through the ijk() / neighbors6() helpers below.

  // --- Leak detection ---------------------------------------------------------
  // A void component that INTERSECTS a port region but classifies VOID_OUTSIDE
  // after sealing means the seal did not cover the opening: the outside flood
  // reached the channel through an uncapped mouth. "Intersects the region" is
  // tested at cell granularity as either (a) a VOID_OUTSIDE cell whose center
  // lies in the region, or (b) a VOID_OUTSIDE cell 6-adjacent to a cell whose
  // center lies in the region (catches the case where the region sealed only a
  // one-cell tip while the rest of that same void body leaked). One critical
  // warning per leaking region. Deterministic: ascending linear scan, first hit
  // wins, inlet before outlet.
  const regions: Array<{ name: 'inlet' | 'outlet'; region: PortRegion }> = [
    { name: 'inlet', region: inlet },
    { name: 'outlet', region: outlet },
  ];
  for (const { name, region } of regions) {
    let leaks = false;
    for (let idx = 0; idx < total && !leaks; idx++) {
      if (solid[idx] !== CELL_SOLID) continue;
      if (cls[idx] !== VOID_OUTSIDE) continue;
      const [i, j, k] = ijk(grid, idx);
      if (cellCenterInRegion(grid, region, i, j, k)) {
        leaks = true;
        break;
      }
      // (b) adjacent to a region cell — the sealed tip of this leaked body.
      for (const nb of neighbors6(grid, idx)) {
        const [ni, nj, nk] = ijk(grid, nb);
        if (cellCenterInRegion(grid, region, ni, nj, nk)) {
          leaks = true;
          break;
        }
      }
    }
    if (leaks) {
      warnings.push({
        code: 'CHANNEL_PORT_LEAK',
        severity: 'critical',
        message:
          `The ${name} port region touches a void that stays connected to the exterior ` +
          `after sealing — the region does not cap the channel opening, so refrigerant ` +
          `would leak out of the plate. Widen the ${name} region to cover the mouth.`,
      });
    }
  }

  // --- Collect region mouths per component -----------------------------------
  // For each region, find internal-void cells whose center is inside the region
  // that are 6-adjacent to a labeled component; assign the mouth to that
  // component and record which components the region feeds.
  //
  // A region-cell may itself be internal void (its center inside the region) OR
  // it may be an internal void cell adjacent to a region cell — but the sealed
  // classifier already made every sealed void internal, so region void cells
  // are internal and already carry a compId if 6-connected to a component. We
  // therefore assign by scanning region-internal cells that lack a compId and
  // joining them to an adjacent component, then also count region cells that
  // already carry a compId. Ascending linear scan ⇒ deterministic ids.

  const assignRegion = (region: PortRegion): Map<number, number[]> => {
    // component id -> ascending mouth linear indices
    const byComp = new Map<number, number[]>();
    for (let idx = 0; idx < total; idx++) {
      if (solid[idx] !== CELL_SOLID) continue;
      if (cls[idx] !== VOID_INTERNAL) continue;
      const [i, j, k] = ijk(grid, idx);
      if (!cellCenterInRegion(grid, region, i, j, k)) continue;
      // This internal cell is inside the region. Determine its component: if it
      // already has one, use it; else adopt the smallest-id adjacent component
      // (mouth cell) and write compId so downstream marchers see it.
      let c = compId[idx];
      if (c < 0) {
        let best = -1;
        for (const nb of neighbors6(grid, idx)) {
          const nc = compId[nb];
          if (nc >= 0 && (best < 0 || nc < best)) best = nc;
        }
        if (best < 0) continue; // isolated region void with no component — skip
        c = best;
        compId[idx] = c;
      }
      const arr = byComp.get(c);
      if (arr) arr.push(idx);
      else byComp.set(c, [idx]);
    }
    return byComp;
  };

  const inletByComp = assignRegion(inlet);
  const outletByComp = assignRegion(outlet);

  // --- Sphere snap when a region matched nothing ------------------------------
  // Only sphere regions snap (per spec). Snap to the nearest VOID_INTERNAL cell
  // within 3× radius (euclidean center distance, linear-index tie-break).
  const snapRegion = (
    region: PortRegion,
    byComp: Map<number, number[]>,
    name: 'inlet' | 'outlet',
  ): void => {
    if (byComp.size > 0) return; // already matched
    if (region.shape !== 'sphere') return; // only spheres snap
    const maxR = 3 * region.radius;
    const maxR2 = maxR * maxR;
    let bestIdx = -1;
    let bestD2 = Infinity;
    for (let idx = 0; idx < total; idx++) {
      if (cls[idx] !== VOID_INTERNAL) continue;
      const [i, j, k] = ijk(grid, idx);
      const cx = grid.origin[0] + (i + 0.5) * grid.dx;
      const cy = grid.origin[1] + (j + 0.5) * grid.dx;
      const cz = grid.origin[2] + (k + 0.5) * grid.dx;
      const ddx = cx - region.center[0];
      const ddy = cy - region.center[1];
      const ddz = cz - region.center[2];
      const d2 = ddx * ddx + ddy * ddy + ddz * ddz;
      // Strictly-less keeps the first (lowest linear index) on ties.
      if (d2 <= maxR2 && d2 < bestD2) {
        bestD2 = d2;
        bestIdx = idx;
      }
    }
    if (bestIdx < 0) return; // nothing within range — CHANNEL_PORT_UNMATCHED below
    const c = compId[bestIdx];
    if (c < 0) return; // snapped onto an unlabeled cell (shouldn't happen) — skip
    byComp.set(c, [bestIdx]);
    warnings.push({
      code: 'CHANNEL_PORT_SNAPPED',
      severity: 'info',
      message:
        `The ${name} sphere port matched no channel cell directly and was snapped to the ` +
        `nearest internal channel cell within 3× its radius.`,
    });
  };

  snapRegion(inlet, inletByComp, 'inlet');
  snapRegion(outlet, outletByComp, 'outlet');

  // --- Unmatched regions (critical) -------------------------------------------
  if (inletByComp.size === 0) {
    warnings.push({
      code: 'CHANNEL_PORT_UNMATCHED',
      severity: 'critical',
      message: 'The inlet port region matched no channel cell (and could not be snapped to one).',
    });
  }
  if (outletByComp.size === 0) {
    warnings.push({
      code: 'CHANNEL_PORT_UNMATCHED',
      severity: 'critical',
      message: 'The outlet port region matched no channel cell (and could not be snapped to one).',
    });
  }

  // --- Fed channels: components in BOTH maps ----------------------------------
  const fedChannelIds: number[] = [];
  const inletCells: Int32Array[] = [];
  const outletCells: Int32Array[] = [];
  for (let c = 0; c < count; c++) {
    const inArr = inletByComp.get(c);
    const outArr = outletByComp.get(c);
    if (inArr && outArr) {
      fedChannelIds.push(c);
      // assignRegion pushes mouth cells in ascending linear-index order (single
      // idx=0..total scan), and the sphere-snap path sets a one-element array,
      // so both arrays are already ascending — no re-sort needed.
      inletCells.push(Int32Array.from(inArr));
      outletCells.push(Int32Array.from(outArr));
    }
  }

  // --- Unfed channels: internal components with wetted potential, not fed -----
  const fedSet = new Set(fedChannelIds);
  // Which components actually have >=1 internal cell (wetted potential)?
  const hasInternal = new Uint8Array(count);
  for (let idx = 0; idx < total; idx++) {
    if (cls[idx] === VOID_INTERNAL) {
      const c = compId[idx];
      if (c >= 0 && c < count) hasInternal[c] = 1;
    }
  }
  for (let c = 0; c < count; c++) {
    if (hasInternal[c] === 1 && !fedSet.has(c)) {
      warnings.push({
        code: 'CHANNEL_UNFED',
        severity: 'warning',
        message:
          `Channel component ${c} has wetted internal volume but is not fed by both the inlet ` +
          `and outlet regions — it carries no refrigerant flow.`,
      });
    }
  }

  return { fedChannelIds, inletCells, outletCells, warnings };
}

/** The three port-resolution results, from one call (E18 2B.1). */
export interface ResolveChannelPortsResult {
  /** classifyVoidsSealed output (CELL_SOLID / VOID_OUTSIDE / VOID_INTERNAL per cell). */
  cls: Uint8Array;
  /** labelComponents output over `cls`. */
  labeled: { compId: Int32Array; count: number };
  /** resolvePorts output (fed channels, mouths, warnings). */
  ports: ResolvePortsResult;
}

/** E18 2B.1: a plate-local port region moved into the mesh frame (adds meshMin; radius kept). */
function shiftPortRegion(r: PortRegion, meshMin: readonly [number, number, number]): PortRegion {
  if (r.shape === 'box') {
    return {
      shape: 'box',
      min: [r.min[0] + meshMin[0], r.min[1] + meshMin[1], r.min[2] + meshMin[2]],
      max: [r.max[0] + meshMin[0], r.max[1] + meshMin[1], r.max[2] + meshMin[2]],
    };
  }
  return {
    shape: 'sphere',
    center: [r.center[0] + meshMin[0], r.center[1] + meshMin[1], r.center[2] + meshMin[2]],
    radius: r.radius,
  };
}

/**
 * E18 2B.1 (spec 2B "Coordinate frame"): the one place a solver path resolves channel ports.
 * Mirror of native cryo::plate::resolveChannelPorts (channels/label.cpp).
 *
 * Ports are PLATE-LOCAL: stored relative to the plate mesh's bounding-box minimum. The voxel grid
 * is in the mesh frame, so the caller passes `meshMin` = meshBounds(plate mesh).min (never
 * grid.origin, which a grid augment such as the IHS slab moves). Each region is shifted into the mesh frame (a box's
 * min and max, a sphere's centre; the radius is unchanged), then classifyVoidsSealed,
 * labelComponents and resolvePorts run exactly as before. A mesh whose minimum is (0,0,0) gives
 * byte-identical results to the unshifted trio, because adding 0 leaves every coordinate unchanged.
 */
export function resolveChannelPorts(
  grid: VoxelGrid,
  inlet: PortRegion,
  outlet: PortRegion,
  meshMin: readonly [number, number, number],
): ResolveChannelPortsResult {
  const inletMesh = shiftPortRegion(inlet, meshMin);
  const outletMesh = shiftPortRegion(outlet, meshMin);
  const cls = classifyVoidsSealed(grid, inletMesh, outletMesh);
  const labeled = labelComponents(grid, cls);
  const ports = resolvePorts(grid, cls, labeled.compId, labeled.count, inletMesh, outletMesh);
  return { cls, labeled, ports };
}
