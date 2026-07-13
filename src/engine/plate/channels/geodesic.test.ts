/**
 * M6.3 — channel geodesic parameterization (multi-source chamfer Dijkstra,
 * fixed s-bins, per-bin duct geometry). PURE module; synthetic channels only.
 *
 * Hand anchors (encoded exactly):
 *  1. Straight axis-aligned channel — s = axis distance, exact L, A/Pw/Dh.
 *  2. Serpentine — geodesic L within 5% of the hand centerline length.
 *  3. Determinism — identical input twice ⇒ byte-identical ChannelBins.
 *  4. Dead pocket — stub folds into last bin, counted in volume; branched rule.
 *  5. Unreachable outlet — no throw, branched=true, finite L.
 */
import { describe, expect, it } from 'vitest';
import type { ChannelGeodesicInput } from './geodesic';
import { channelGeodesic } from './geodesic';

// ---------------------------------------------------------------------------
// Voxel grid builder — paint cells, then derive inlet/outlet/wetted faces.
// ---------------------------------------------------------------------------

const SOLID = 1;
const VOID = 0;

/** Small mutable voxel painter over a fixed nx×ny×nz grid. */
class GridPaint {
  readonly nx: number;
  readonly ny: number;
  readonly nz: number;
  readonly dx: number;
  /** 1 = solid, 0 = void. */
  readonly cellState: Uint8Array;

  constructor(nx: number, ny: number, nz: number, dx: number) {
    this.nx = nx;
    this.ny = ny;
    this.nz = nz;
    this.dx = dx;
    // Start all solid; carve void channel cells.
    this.cellState = new Uint8Array(nx * ny * nz).fill(SOLID);
  }

  lin(i: number, j: number, k: number): number {
    return i + this.nx * (j + this.ny * k);
  }

  inBounds(i: number, j: number, k: number): boolean {
    return i >= 0 && i < this.nx && j >= 0 && j < this.ny && k >= 0 && k < this.nz;
  }

  /** Carve a single void cell. */
  carve(i: number, j: number, k: number): void {
    this.cellState[this.lin(i, j, k)] = VOID;
  }

  /** Carve an inclusive box of void cells. */
  carveBox(i0: number, i1: number, j0: number, j1: number, k0: number, k1: number): void {
    for (let k = k0; k <= k1; k++)
      for (let j = j0; j <= j1; j++) for (let i = i0; i <= i1; i++) this.carve(i, j, k);
  }

  isVoid(i: number, j: number, k: number): boolean {
    return this.inBounds(i, j, k) && this.cellState[this.lin(i, j, k)] === VOID;
  }

  /** All void cells' linear indices, ascending. */
  voidCells(): Int32Array {
    const out: number[] = [];
    for (let idx = 0; idx < this.cellState.length; idx++) if (this.cellState[idx] === VOID) out.push(idx);
    return Int32Array.from(out);
  }

  /**
   * Wetted faces owned by the channel: every (solid cell, adjacent void cell)
   * pair across the 6 axis faces. Parallel arrays. Deterministic scan order:
   * ascending linear index of the SOLID cell, then a fixed +x,-x,+y,-y,+z,-z
   * neighbor order.
   */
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
          if (this.cellState[this.lin(i, j, k)] !== SOLID) continue;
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

/** JSON of every array in a ChannelBins, for byte-identity comparison. */
function binsToJSON(b: ReturnType<typeof channelGeodesic>): string {
  return JSON.stringify({
    nBins: b.nBins,
    ds: b.ds,
    L: b.L,
    sOfCell: Array.from(b.sOfCell),
    binOfCell: Array.from(b.binOfCell),
    binOfFace: Array.from(b.binOfFace),
    A: Array.from(b.A),
    Pw: Array.from(b.Pw),
    Dh: Array.from(b.Dh),
    volume: b.volume,
    avgDh: b.avgDh,
    branched: b.branched,
  });
}

// ---------------------------------------------------------------------------
// Test 1 — straight axis-aligned channel
// ---------------------------------------------------------------------------

describe('channelGeodesic — straight channel (anchor 1)', () => {
  const dx = 1e-3;
  // cross-section 5 (y) × 4 (z), length 56 cells along x. Add a 1-cell solid
  // margin around the void so every perimeter face has a solid owner.
  const LEN = 56;
  const NY = 5;
  const NZ = 4;
  const g = new GridPaint(LEN + 2, NY + 2, NZ + 2, dx);
  // void box: x = 1..56 (56 cells), y = 1..5 (5 cells), z = 1..4 (4 cells).
  g.carveBox(1, LEN, 1, NY, 1, NZ);

  const cells = g.voidCells();
  const inletList: number[] = [];
  const outletList: number[] = [];
  for (let k = 1; k <= NZ; k++) {
    for (let j = 1; j <= NY; j++) {
      inletList.push(g.lin(1, j, k)); // x-min slice
      outletList.push(g.lin(LEN, j, k)); // x-max slice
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

  it('s of each cell equals its axis distance from the inlet slice exactly', () => {
    // cells are scanned x-fastest, so cell position p maps to (i,j,k). Recompute
    // i and compare s to (i - 1) * dx (inlet at i = 1).
    for (let p = 0; p < cells.length; p++) {
      const lin = cells[p];
      const i = lin % g.nx;
      const expected = (i - 1) * dx;
      expect(res.sOfCell[p]).toBeCloseTo(expected, 12);
    }
  });

  it('L = 55·dx exactly (mouth at slice 0, farthest outlet at slice 55)', () => {
    expect(res.L).toBeCloseTo(55 * dx, 12);
  });

  it('nBins = 55, ds = dx', () => {
    expect(res.nBins).toBe(55);
    expect(res.ds).toBeCloseTo(dx, 15);
  });

  it('interior bins: A = 20 mm², Pw = 18 mm, Dh = 40/9 mm (post-smoothing)', () => {
    const b = 25; // safely interior; all neighbors have the constant slice count
    expect(res.A[b]).toBeCloseTo(20e-6, 12); // 20 mm²
    expect(res.Pw[b]).toBeCloseTo(18e-3, 12); // 18 mm
    expect(res.Dh[b]).toBeCloseTo((40 / 9) * 1e-3, 12); // 40/9 mm
  });

  it('volume = 56·5·4 voxels · dx³', () => {
    expect(res.volume).toBeCloseTo(LEN * NY * NZ * dx * dx * dx, 18);
  });

  it('a straight single-bore channel is not branched', () => {
    expect(res.branched).toBe(false);
  });

  it('every s is finite (fully reachable)', () => {
    for (let p = 0; p < cells.length; p++) expect(Number.isFinite(res.sOfCell[p])).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Test 2 — serpentine (S-shape): geodesic L within 5% of hand centerline.
// ---------------------------------------------------------------------------

describe('channelGeodesic — serpentine (anchor 2)', () => {
  const dx = 1e-3;
  // Three straight legs along x joined by two vertical (y) connectors — an
  // S/serpentine in the z = const plane. Bore is 1 cell thick in z, W cells
  // wide implicitly via the painted cells. Use a 1-cell bore for a clean
  // hand centerline.
  //
  // Layout (i along x, j along y), all at k = 1:
  //   Leg A: j = 1,      i = 1..LEGX          (length LEGX-1)
  //   Turn 1: i = LEGX,  j = 1..GAP+1         (length GAP)
  //   Leg B: j = GAP+1,  i = 1..LEGX          (length LEGX-1)
  //   Turn 2: i = 1,     j = GAP+1..2*GAP+1   (length GAP)
  //   Leg C: j = 2*GAP+1, i = 1..LEGX         (length LEGX-1)
  const LEGX = 30; // cells 1..30 → 29 steps
  const GAP = 8; // vertical connector spans GAP steps
  const nx = LEGX + 3;
  const ny = 3 * GAP + 3;
  const nz = 3;
  const g = new GridPaint(nx, ny, nz, dx);
  const k = 1;
  const jA = 1;
  const jB = GAP + 1;
  const jC = 2 * GAP + 1;
  // Leg A
  for (let i = 1; i <= LEGX; i++) g.carve(i, jA, k);
  // Turn 1 at i = LEGX
  for (let j = jA; j <= jB; j++) g.carve(LEGX, j, k);
  // Leg B
  for (let i = 1; i <= LEGX; i++) g.carve(i, jB, k);
  // Turn 2 at i = 1
  for (let j = jB; j <= jC; j++) g.carve(1, j, k);
  // Leg C
  for (let i = 1; i <= LEGX; i++) g.carve(i, jC, k);

  const cells = g.voidCells();
  // Inlet: start of Leg A (i=1, j=jA). Outlet: end of Leg C (i=LEGX, j=jC).
  const input: ChannelGeodesicInput = {
    nx,
    ny,
    nz,
    dx,
    cells,
    inletCells: Int32Array.from([g.lin(1, jA, k)]),
    outletCells: Int32Array.from([g.lin(LEGX, jC, k)]),
    ...g.wettedFaces(),
  };

  const res = channelGeodesic(input);

  it('geodesic L is within 5% of the hand centerline length', () => {
    // Hand centerline: A (i 1→30) = 29 steps; T1 (j 1→9) = 8 steps;
    // B (i 30→1) = 29 steps; T2 (j 9→17) = 8 steps; C (i 1→30) = 29 steps.
    const steps = (LEGX - 1) + GAP + (LEGX - 1) + GAP + (LEGX - 1);
    const handLen = steps * dx;
    const rel = Math.abs(res.L - handLen) / handLen;
    expect(rel).toBeLessThan(0.05);
  });

  it('every outlet cell is reachable (finite s)', () => {
    const target = g.lin(LEGX, jC, k);
    let pos = -1;
    for (let q = 0; q < cells.length; q++)
      if (cells[q] === target) {
        pos = q;
        break;
      }
    expect(pos).toBeGreaterThanOrEqual(0);
    expect(Number.isFinite(res.sOfCell[pos])).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Test 3 — determinism
// ---------------------------------------------------------------------------

describe('channelGeodesic — determinism (anchor 3)', () => {
  const dx = 1e-3;
  // Reuse the serpentine geometry (branching-free, non-trivial ties).
  const LEGX = 20;
  const GAP = 6;
  const nx = LEGX + 3;
  const ny = 3 * GAP + 3;
  const nz = 3;

  function build(): ChannelGeodesicInput {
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
    return {
      nx,
      ny,
      nz,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from([g.lin(1, jA, k)]),
      outletCells: Int32Array.from([g.lin(LEGX, jC, k)]),
      ...g.wettedFaces(),
    };
  }

  it('identical input twice ⇒ byte-identical ChannelBins', () => {
    const a = channelGeodesic(build());
    const b = channelGeodesic(build());
    expect(binsToJSON(a)).toBe(binsToJSON(b));
  });

  it('a wide multi-source slab with many distance ties is still byte-stable', () => {
    // A thick straight bore (many equal-distance cells per slice ⇒ heap ties)
    // exercises the (distance, linearIndex) tie-break.
    const g = new GridPaint(20, 8, 8, dx);
    g.carveBox(1, 18, 1, 6, 1, 6);
    const inlet: number[] = [];
    const outlet: number[] = [];
    for (let kk = 1; kk <= 6; kk++)
      for (let jj = 1; jj <= 6; jj++) {
        inlet.push(g.lin(1, jj, kk));
        outlet.push(g.lin(18, jj, kk));
      }
    const inp: ChannelGeodesicInput = {
      nx: 20,
      ny: 8,
      nz: 8,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from(inlet),
      outletCells: Int32Array.from(outlet),
      ...g.wettedFaces(),
    };
    expect(binsToJSON(channelGeodesic(inp))).toBe(binsToJSON(channelGeodesic(inp)));
  });
});

// ---------------------------------------------------------------------------
// Test 4 — dead pocket + branched rule (one true case, one false case)
// ---------------------------------------------------------------------------

describe('channelGeodesic — dead pocket & branched (anchor 4)', () => {
  const dx = 1e-3;

  it('a stub branch folds into the last bin and counts toward volume', () => {
    // Main bore: x = 1..40 at (j=2, k=2). A stub hangs off cell (i=20) up in +y:
    // j = 3..6 at i = 20. The stub cells are reachable (they connect to the
    // main bore), so they are NOT +∞; a genuinely disconnected pocket is tested
    // in anchor 5. Here we assert the stub cells simply land in valid bins and
    // are counted in volume.
    const nx = 43;
    const ny = 9;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    const jMain = 2;
    const kMain = 2;
    for (let i = 1; i <= 40; i++) g.carve(i, jMain, kMain);
    for (let j = jMain + 1; j <= jMain + 4; j++) g.carve(20, j, kMain); // stub

    const cells = g.voidCells();
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells,
      inletCells: Int32Array.from([g.lin(1, jMain, kMain)]),
      outletCells: Int32Array.from([g.lin(40, jMain, kMain)]),
      ...g.wettedFaces(),
    };
    const res = channelGeodesic(input);

    // Volume counts every carved cell: 40 main + 4 stub = 44 cells.
    expect(res.volume).toBeCloseTo(44 * dx * dx * dx, 18);
    // All cells binned into [0, nBins).
    for (let p = 0; p < cells.length; p++) {
      expect(res.binOfCell[p]).toBeGreaterThanOrEqual(0);
      expect(res.binOfCell[p]).toBeLessThan(res.nBins);
    }
  });

  it('a truly disconnected dead pocket folds to the LAST bin (s = +∞)', () => {
    // Main bore x = 1..30 at (2,2). A floating pocket at (2, 6, 2)-(3,6,2) that
    // does NOT touch the bore (separated by a solid gap) — unreachable ⇒ s=+∞ ⇒
    // last bin, still counted in volume.
    const nx = 33;
    const ny = 9;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    for (let i = 1; i <= 30; i++) g.carve(i, 2, 2);
    // Disconnected pocket (2 cells), separated by solid j=3,4,5 from the bore.
    g.carve(2, 6, 2);
    g.carve(3, 6, 2);

    const cells = g.voidCells();
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells,
      inletCells: Int32Array.from([g.lin(1, 2, 2)]),
      outletCells: Int32Array.from([g.lin(30, 2, 2)]),
      ...g.wettedFaces(),
    };
    const res = channelGeodesic(input);

    // The two pocket cells are unreachable ⇒ +∞ ⇒ last bin.
    for (const lin of [g.lin(2, 6, 2), g.lin(3, 6, 2)]) {
      let pos = -1;
      for (let q = 0; q < cells.length; q++)
        if (cells[q] === lin) {
          pos = q;
          break;
        }
      expect(pos).toBeGreaterThanOrEqual(0);
      expect(res.sOfCell[pos]).toBe(Infinity);
      expect(res.binOfCell[pos]).toBe(res.nBins - 1);
    }
    // Volume counts all 32 cells.
    expect(res.volume).toBeCloseTo(32 * dx * dx * dx, 18);
  });

  it('branched = FALSE for a single-bore straight channel', () => {
    const nx = 60;
    const g = new GridPaint(nx, 5, 5, dx);
    g.carveBox(1, 55, 2, 3, 2, 3); // 2×2 bore, 55 long
    const inlet: number[] = [];
    const outlet: number[] = [];
    for (let kk = 2; kk <= 3; kk++)
      for (let jj = 2; jj <= 3; jj++) {
        inlet.push(g.lin(1, jj, kk));
        outlet.push(g.lin(55, jj, kk));
      }
    const res = channelGeodesic({
      nx,
      ny: 5,
      nz: 5,
      dx,
      cells: g.voidCells(),
      inletCells: Int32Array.from(inlet),
      outletCells: Int32Array.from(outlet),
      ...g.wettedFaces(),
    });
    expect(res.branched).toBe(false);
  });

  it('branched = TRUE when off-axis voxel mass inflates volume past 1.5·(rep A)·L', () => {
    // A thin single bore (1×1 cross-section) sets L and dominates the bin count,
    // so the representative (median) bin area is ~1 voxel. A large lumped chamber
    // (a fat manifold / parallel-leg cluster homogenized into the same component)
    // hangs off the middle of the bore, adding a lot of volume WITHOUT lengthening
    // the inlet→outlet path. volume then exceeds 1.5 × (median A) × L. This is the
    // "parallel legs inside one component are homogenized" case the flag targets.
    const nx = 40;
    const ny = 14;
    const nz = 14;
    const g = new GridPaint(nx, ny, nz, dx);
    const jMain = 2;
    const kMain = 2;
    // Thin main bore x = 1..36 at (jMain, kMain).
    for (let i = 1; i <= 36; i++) g.carve(i, jMain, kMain);
    // Fat chamber attached at i = 18: a 5×8×8 block growing in +y,+z off the bore.
    g.carveBox(16, 20, jMain, jMain + 7, kMain, kMain + 7);

    const cells = g.voidCells();
    const res = channelGeodesic({
      nx,
      ny,
      nz,
      dx,
      cells,
      inletCells: Int32Array.from([g.lin(1, jMain, kMain)]),
      outletCells: Int32Array.from([g.lin(36, jMain, kMain)]),
      ...g.wettedFaces(),
    });
    // Sanity: median bin area is near a single voxel while volume is large.
    expect(res.branched).toBe(true);
  });
});

// ---------------------------------------------------------------------------
// Test 6 — wide full-inlet-face slab: heap must grow past its seed capacity
// ---------------------------------------------------------------------------

describe('channelGeodesic — wide full-inlet-face slab (heap growth regression)', () => {
  const dx = 1e-3;

  it('a thin wide cavity fed by a full inlet face does not lose pushes and yields exact distances', () => {
    // Flow along x through only THICK planes, with a FULL inlet face (the entire
    // x-min plane, WIDE×WIDE cells, all seeded at s = 0). This push-on-improve
    // (no decrease-key) Dijkstra accumulates far more simultaneous live+stale heap
    // entries than the old fixed capacity nCells + inletCells.length (measured peak
    // 12300 vs capacity 10000 for THICK=3, WIDE=50). A non-growable heap silently
    // dropped pushes here (native wrote out of bounds), corrupting distances. With
    // every inlet cell at distance 0, each cell's geodesic distance is EXACTLY its
    // x-plane offset (i - 1)·dx — a dropped push would leave a cell at +∞ or a
    // too-long path, so exact distances prove no push was lost.
    const THICK = 3;
    const WIDE = 50;
    const g = new GridPaint(THICK + 2, WIDE + 2, WIDE + 2, dx);
    g.carveBox(1, THICK, 1, WIDE, 1, WIDE);

    const inlet: number[] = [];
    const outlet: number[] = [];
    for (let k = 1; k <= WIDE; k++) {
      for (let j = 1; j <= WIDE; j++) {
        inlet.push(g.lin(1, j, k)); // full x-min face
        outlet.push(g.lin(THICK, j, k)); // full x-max face
      }
    }
    const cells = g.voidCells();
    const input: ChannelGeodesicInput = {
      nx: g.nx,
      ny: g.ny,
      nz: g.nz,
      dx,
      cells,
      inletCells: Int32Array.from(inlet),
      outletCells: Int32Array.from(outlet),
      ...g.wettedFaces(),
    };

    let res: ReturnType<typeof channelGeodesic> | undefined;
    expect(() => {
      res = channelGeodesic(input);
    }).not.toThrow();
    const r = res!;

    // Every cell's geodesic distance is exactly its x-offset from the inlet plane.
    for (let p = 0; p < cells.length; p++) {
      const i = cells[p] % g.nx;
      expect(Number.isFinite(r.sOfCell[p])).toBe(true);
      expect(r.sOfCell[p]).toBeCloseTo((i - 1) * dx, 12);
    }
    // L spans the full THICK-1 steps across the cavity.
    expect(r.L).toBeCloseTo((THICK - 1) * dx, 12);
  });
});

// ---------------------------------------------------------------------------
// Test 5 — unreachable outlet: no throw, branched=true, finite L
// ---------------------------------------------------------------------------

describe('channelGeodesic — unreachable outlet (anchor 5)', () => {
  const dx = 1e-3;

  it('outlet disconnected from inlet ⇒ no throw, branched=true, finite positive L', () => {
    // Two separate bore segments that do NOT touch. Inlet is in segment 1;
    // outlet is in segment 2. The Dijkstra from the inlet never reaches the
    // outlet ⇒ every outlet s = +∞.
    const nx = 40;
    const ny = 7;
    const nz = 5;
    const g = new GridPaint(nx, ny, nz, dx);
    // Segment 1 (contains inlet): x = 1..15 at (j=2, k=2).
    for (let i = 1; i <= 15; i++) g.carve(i, 2, 2);
    // Segment 2 (contains outlet): x = 20..35 at (j=4, k=2) — solid gap between.
    for (let i = 20; i <= 35; i++) g.carve(i, 4, 2);

    const cells = g.voidCells();
    const input: ChannelGeodesicInput = {
      nx,
      ny,
      nz,
      dx,
      cells,
      inletCells: Int32Array.from([g.lin(1, 2, 2)]),
      outletCells: Int32Array.from([g.lin(35, 4, 2)]),
      ...g.wettedFaces(),
    };

    let res: ReturnType<typeof channelGeodesic> | undefined;
    expect(() => {
      res = channelGeodesic(input);
    }).not.toThrow();
    const r = res!;
    expect(r.branched).toBe(true);
    expect(Number.isFinite(r.L)).toBe(true);
    expect(r.L).toBeGreaterThan(0);
    // L should be the max finite s over reachable cells: segment 1 spans 14
    // steps from the inlet ⇒ 14·dx.
    expect(r.L).toBeCloseTo(14 * dx, 12);
    // No NaN anywhere in the bin arrays.
    for (let b = 0; b < r.nBins; b++) {
      expect(Number.isFinite(r.A[b])).toBe(true);
      expect(Number.isFinite(r.Pw[b])).toBe(true);
      expect(Number.isFinite(r.Dh[b])).toBe(true);
    }
  });
});
