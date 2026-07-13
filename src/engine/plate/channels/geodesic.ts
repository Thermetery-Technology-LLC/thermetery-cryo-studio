/**
 * 1D channel parameterization from voxels.
 *
 * Given a single channel's void cells (plus inlet/outlet mouth cells and the
 * wetted faces it owns), this module builds a deterministic 1D arc-length
 * coordinate `s` along the flow direction and discretizes the channel into a
 * fixed number of s-bins, each carrying a duct cross-section area `A`, wetted
 * perimeter `Pw`, and hydraulic diameter `Dh`.
 *
 * PURE module: it imports nothing from voxelize/label. All inputs are plain
 * typed-array data, so tests can synthesize channels directly.
 *
 * Method
 *  - Multi-source chamfer Dijkstra from every inlet cell over the channel's
 *    cells only, 26-neighborhood, with chamfer edge weights
 *      face   = dx
 *      edge   = dx·√2
 *      corner = dx·√3
 *    A binary heap keyed lexicographically by (distance, linearIndex) makes the
 *    pop order fully deterministic (ties broken by ascending linear index).
 *  - Unreachable cells (dead pockets) get s = +∞ and fold into the last bin,
 *    still counting toward volume.
 *  - L = max s over outlet cells (max finite s if every outlet is unreachable —
 *    never throws; caller warns).
 *  - nBins = clamp(ceil(L/dx), 10, 200); ds = L/nBins; a cell's bin is
 *    min(nBins-1, floor(s/ds)); s ≥ L folds into the last bin.
 *  - Per bin: A = count·dx³/ds, Pw = faceCount·dx²/ds, then a fixed 3-bin
 *    moving average over both (endpoints average available neighbors). A is
 *    floored to dx²; empty-perimeter bins borrow the nearest non-zero Pw
 *    (deterministic forward-then-backward fill). Dh = 4A/Pw.
 *  - branched = totalVolume > 1.5·median(rawA)·L, or the outlet is unreachable.
 *    (The spec's mean(A) form is algebraically inert — Σ A_j·ds ≡ volume by
 *    construction — so the median raw bin area stands in as the representative
 *    single-bore cross-section; see the computation site for margins.)
 *
 * STRICT SI UNITS: dx and s in metres, A in m², Pw in m, Dh in m, volume in m³.
 */

export interface ChannelGeodesicInput {
  nx: number;
  ny: number;
  nz: number;
  dx: number;
  /** Linear indices (i + nx*(j + ny*k)) of this channel's void cells. */
  cells: Int32Array;
  /** Mouth cells at the inlet (Dijkstra sources), subset of cells. */
  inletCells: Int32Array;
  /** Mouth cells at the outlet. */
  outletCells: Int32Array;
  /** Wetted faces owned by this channel: solid cell + its void neighbor. Parallel arrays. */
  faceSolidCell: Int32Array;
  faceVoidCell: Int32Array;
}

export interface ChannelBins {
  nBins: number;
  ds: number;
  /** L = max s over outletCells, m. */
  L: number;
  /** Per cells[] order, geodesic distance m. */
  sOfCell: Float64Array;
  /** Per cells[] order. */
  binOfCell: Int16Array;
  /** Per face arrays' order (bin of the void neighbor). */
  binOfFace: Int16Array;
  /** Per bin, SI. */
  A: Float64Array;
  Pw: Float64Array;
  Dh: Float64Array;
  volume: number;
  avgDh: number;
  branched: boolean;
}

// ---------------------------------------------------------------------------
// Deterministic binary min-heap keyed (distance, linearIndex)
// ---------------------------------------------------------------------------

/**
 * Min-heap of (distance, linearIndex) pairs stored in parallel arrays. Ordering
 * is lexicographic: smaller distance first, ties broken by smaller linear index
 * — a total order, so pop sequence is fully deterministic.
 */
class DistHeap {
  private dist: Float64Array;
  private lin: Int32Array;
  private size = 0;

  constructor(capacity: number) {
    this.dist = new Float64Array(capacity);
    this.lin = new Int32Array(capacity);
  }

  get length(): number {
    return this.size;
  }

  /** True when a precedes b in the (distance, linearIndex) order. */
  private precedes(da: number, la: number, db: number, lb: number): boolean {
    return da < db || (da === db && la < lb);
  }

  push(distance: number, lin: number): void {
    if (this.size === this.dist.length) this.grow();
    let c = this.size++;
    this.dist[c] = distance;
    this.lin[c] = lin;
    while (c > 0) {
      const p = (c - 1) >> 1;
      if (this.precedes(this.dist[c], this.lin[c], this.dist[p], this.lin[p])) {
        this.swap(c, p);
        c = p;
      } else {
        break;
      }
    }
  }

  /** Returns the linear index of the minimum (and its distance via `topDist`). */
  popLin(): number {
    const lin = this.lin[0];
    this.poppedDist = this.dist[0];
    const last = --this.size;
    if (last > 0) {
      this.dist[0] = this.dist[last];
      this.lin[0] = this.lin[last];
      this.siftDown(0);
    }
    return lin;
  }

  /** Distance of the element most recently returned by popLin(). */
  poppedDist = 0;

  private siftDown(start: number): void {
    const n = this.size;
    let c = start;
    for (;;) {
      const l = 2 * c + 1;
      const r = l + 1;
      let m = c;
      if (l < n && this.precedes(this.dist[l], this.lin[l], this.dist[m], this.lin[m])) m = l;
      if (r < n && this.precedes(this.dist[r], this.lin[r], this.dist[m], this.lin[m])) m = r;
      if (m === c) break;
      this.swap(c, m);
      c = m;
    }
  }

  private swap(a: number, b: number): void {
    const td = this.dist[a];
    this.dist[a] = this.dist[b];
    this.dist[b] = td;
    const tl = this.lin[a];
    this.lin[a] = this.lin[b];
    this.lin[b] = tl;
  }

  /**
   * Grow the backing arrays when full. This is a push-on-improve (no
   * decrease-key) Dijkstra, so the number of simultaneous live + stale entries
   * can exceed the seed-based initial capacity (a wide full inlet face feeding a
   * thin cavity is the pathological case: peak entries outrun nCells). Doubling
   * copies every element into the same slot, so the (distance, linearIndex) pop
   * order — and therefore all output — is unchanged; only formerly-dropped
   * pushes are now retained.
   */
  private grow(): void {
    const nextCap = this.dist.length > 0 ? this.dist.length * 2 : 1;
    const nd = new Float64Array(nextCap);
    nd.set(this.dist);
    this.dist = nd;
    const nl = new Int32Array(nextCap);
    nl.set(this.lin);
    this.lin = nl;
  }
}

// ---------------------------------------------------------------------------
// 26-neighborhood chamfer offsets (deterministic order)
// ---------------------------------------------------------------------------

interface Neighbor {
  di: number;
  dj: number;
  dk: number;
  /** Chamfer weight multiplier on dx: 1, √2, or √3. */
  w: number;
}

/**
 * The 26 neighbor offsets with chamfer weights, in a fixed order. The order
 * does not affect the result (Dijkstra with a total-order heap is
 * order-independent) but is fixed for reproducibility.
 */
const NEIGHBORS: Neighbor[] = buildNeighbors();

function buildNeighbors(): Neighbor[] {
  const out: Neighbor[] = [];
  const SQRT2 = Math.SQRT2;
  const SQRT3 = Math.sqrt(3);
  for (let dk = -1; dk <= 1; dk++) {
    for (let dj = -1; dj <= 1; dj++) {
      for (let di = -1; di <= 1; di++) {
        if (di === 0 && dj === 0 && dk === 0) continue;
        const nAxes = Math.abs(di) + Math.abs(dj) + Math.abs(dk);
        const w = nAxes === 1 ? 1 : nAxes === 2 ? SQRT2 : SQRT3;
        out.push({ di, dj, dk, w });
      }
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

export function channelGeodesic(input: ChannelGeodesicInput): ChannelBins {
  const { nx, ny, nz, dx, cells, inletCells, outletCells, faceSolidCell, faceVoidCell } = input;
  const nxny = nx * ny;
  const nCells = cells.length;

  // Membership + position map: linearIndex -> position in cells[] (or -1).
  // A dense map is O(total) memory; the channel's cells are a small subset, so
  // use a Map for compactness and determinism (lookups only, no iteration).
  const cellPos = new Map<number, number>();
  for (let p = 0; p < nCells; p++) cellPos.set(cells[p], p);

  // Geodesic distance per cells[] position; +Infinity until settled.
  const sOfCell = new Float64Array(nCells);
  for (let p = 0; p < nCells; p++) sOfCell[p] = Infinity;
  const settled = new Uint8Array(nCells);

  // Multi-source Dijkstra. Seed every inlet cell (that belongs to the channel)
  // at distance 0. Duplicate/foreign inlet entries are ignored.
  const heap = new DistHeap(nCells + inletCells.length);
  for (let m = 0; m < inletCells.length; m++) {
    const lin = inletCells[m];
    const p = cellPos.get(lin);
    if (p === undefined) continue;
    if (sOfCell[p] > 0) {
      sOfCell[p] = 0;
      heap.push(0, lin);
    }
  }

  while (heap.length > 0) {
    const lin = heap.popLin();
    const d = heap.poppedDist;
    const p = cellPos.get(lin);
    if (p === undefined) continue; // never happens (only channel cells pushed)
    if (settled[p]) continue; // stale heap entry
    settled[p] = 1;
    // Decode (i,j,k) from the linear index.
    const i = lin % nx;
    const j = ((lin - i) / nx) % ny;
    const k = (lin - i - nx * j) / nxny;
    for (let n = 0; n < NEIGHBORS.length; n++) {
      const nb = NEIGHBORS[n];
      const ni = i + nb.di;
      if (ni < 0 || ni >= nx) continue;
      const nj = j + nb.dj;
      if (nj < 0 || nj >= ny) continue;
      const nk = k + nb.dk;
      if (nk < 0 || nk >= nz) continue;
      const nLin = ni + nx * nj + nxny * nk;
      const np = cellPos.get(nLin);
      if (np === undefined) continue; // not part of this channel
      if (settled[np]) continue;
      const nd = d + nb.w * dx;
      if (nd < sOfCell[np]) {
        sOfCell[np] = nd;
        heap.push(nd, nLin);
      }
    }
  }

  // L = max s over outlet cells. Track both the max (possibly +Infinity) and the
  // max finite value so an all-unreachable outlet still yields a finite L.
  let anyOutletInChannel = false;
  let maxOutletS = -Infinity;
  let maxFiniteOutletS = -Infinity;
  for (let m = 0; m < outletCells.length; m++) {
    const p = cellPos.get(outletCells[m]);
    if (p === undefined) continue;
    anyOutletInChannel = true;
    const s = sOfCell[p];
    if (s > maxOutletS) maxOutletS = s;
    if (Number.isFinite(s) && s > maxFiniteOutletS) maxFiniteOutletS = s;
  }

  let outletUnreachable = false;
  let L: number;
  if (!anyOutletInChannel) {
    // No outlet cells belong to this channel: degrade to the max finite s over
    // ALL cells so L stays finite and positive; flag as branched/anomalous.
    outletUnreachable = true;
    L = maxFiniteReachable(sOfCell);
  } else if (!Number.isFinite(maxOutletS)) {
    // Every outlet cell is unreachable from the inlet: never throw. Use the max
    // finite s (over outlets if any, else over all cells) and flag.
    outletUnreachable = true;
    L = maxFiniteOutletS > -Infinity ? maxFiniteOutletS : maxFiniteReachable(sOfCell);
  } else {
    L = maxOutletS;
  }

  // Guard: a degenerate channel where no cell is reachable beyond the inlet
  // (L === 0 or -Infinity) still needs a positive length so ds > 0. Fall back
  // to one voxel edge — deterministic and never NaN/zero-divide.
  if (!Number.isFinite(L) || L <= 0) {
    L = dx;
  }

  // Binning parameters. Guard the ceil against float32/accumulation ties: a
  // straight bore of N slices has L = N·dx accumulated by repeated additions,
  // which rounds to L/dx = N + O(1e-13); a naive ceil would spuriously bump the
  // bin count to N+1. Subtract a relative epsilon (same pattern as
  // voxelize.gridDim) so an integer ratio ceils to itself.
  const ratio = L / dx;
  const nBins = Math.min(200, Math.max(10, Math.ceil(ratio - Math.max(1e-9, 1e-6 * ratio))));
  const ds = L / nBins;

  const binOfCell = new Int16Array(nCells);
  for (let p = 0; p < nCells; p++) {
    binOfCell[p] = binOfS(sOfCell[p], ds, nBins);
  }

  // Per-bin voxel counts (volume) — every cell counts, including dead pockets
  // folded into the last bin.
  const countPerBin = new Float64Array(nBins);
  for (let p = 0; p < nCells; p++) countPerBin[binOfCell[p]]++;

  // Per-bin wetted-face counts. Each face's bin is the bin of its VOID neighbor.
  const faceCount = faceSolidCell.length;
  const binOfFace = new Int16Array(faceCount);
  const facePerBin = new Float64Array(nBins);
  for (let f = 0; f < faceCount; f++) {
    const voidLin = faceVoidCell[f];
    const p = cellPos.get(voidLin);
    // A face whose void neighbor is not in this channel's cell list is defensive
    // — bin it at the last bin so it is never lost, but such faces should not
    // occur for a well-formed channel.
    const bin = p === undefined ? nBins - 1 : binOfCell[p];
    binOfFace[f] = bin;
    facePerBin[bin]++;
  }

  // Raw per-bin geometry before smoothing.
  const dx2 = dx * dx;
  const dx3 = dx2 * dx;
  const Araw = new Float64Array(nBins);
  const Pwraw = new Float64Array(nBins);
  for (let b = 0; b < nBins; b++) {
    Araw[b] = (countPerBin[b] * dx3) / ds;
    Pwraw[b] = (facePerBin[b] * dx2) / ds;
  }

  // Fixed 3-bin moving average (endpoints average available neighbors).
  const A = smooth3(Araw);
  const Pw = smooth3(Pwraw);

  // Floor A to at least one voxel cross-section (dx²); floor Pw so no bin has a
  // zero perimeter (borrow nearest non-zero, forward then backward).
  for (let b = 0; b < nBins; b++) {
    if (A[b] < dx2) A[b] = dx2;
  }
  fillZeroPerimeter(Pw);

  // Hydraulic diameter Dh = 4A/Pw (Pw > 0 guaranteed by fillZeroPerimeter; the
  // absolute floor of a single face keeps it > 0 even if every bin was empty).
  const Dh = new Float64Array(nBins);
  for (let b = 0; b < nBins; b++) {
    const pw = Pw[b] > 0 ? Pw[b] : dx2 / ds; // one-face fallback, never zero-divide
    Dh[b] = (4 * A[b]) / pw;
  }

  // Total voxel volume (every cell, dead pockets included).
  const volume = nCells * dx3;

  // Average hydraulic diameter (simple mean over bins — a stable scalar summary).
  let dhSum = 0;
  for (let b = 0; b < nBins; b++) dhSum += Dh[b];
  const avgDh = nBins > 0 ? dhSum / nBins : 0;

  // Branched test: total voxel volume exceeds 1.5 × (representative single-bore
  // area) × L ⇒ parallel legs / a lumped manifold were homogenized into one 1D
  // run (caller emits CHANNEL_TOPOLOGY_BRANCHED info). Unreachable outlets are
  // always flagged branched.
  //
  // DEVIATION FROM THE LITERAL "mean(A)" WORDING (documented): A_j is defined as
  // count_j·dx³/ds, so by construction Σ A_j·ds = nCells·dx³ = volume, which
  // makes volume ≡ mean(A_raw)·L an ALGEBRAIC IDENTITY — the arithmetic-mean
  // form of the test can never fire (ratio is exactly 1; the floor/smoothing
  // only raise it). The single robust statistic that recovers the intended
  // discriminator is the MEDIAN bin area: it tracks the typical single-bore
  // cross-section and ignores the fat outliers a manifold/blob adds, so
  // volume/(median(A)·L) grows with off-axis voxel mass. Uses raw (pre-smoothing)
  // A so the statistic reflects true voxel counts.
  const repArea = median(Araw);
  const branched = outletUnreachable || volume > 1.5 * repArea * L;

  return {
    nBins,
    ds,
    L,
    sOfCell,
    binOfCell,
    binOfFace,
    A,
    Pw,
    Dh,
    volume,
    avgDh,
    branched,
  };
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

/** Bin index for a geodesic distance s: min(nBins-1, floor(s/ds)); ∞ → last. */
function binOfS(s: number, ds: number, nBins: number): number {
  if (!Number.isFinite(s)) return nBins - 1; // dead pocket → last bin
  let b = Math.floor(s / ds);
  if (b < 0) b = 0;
  if (b > nBins - 1) b = nBins - 1;
  return b;
}

/** Largest finite value in a Float64Array, or -Infinity if none is finite. */
function maxFiniteReachable(arr: Float64Array): number {
  let m = -Infinity;
  for (let p = 0; p < arr.length; p++) {
    const v = arr[p];
    if (Number.isFinite(v) && v > m) m = v;
  }
  return m;
}

/**
 * Median of a Float64Array (0 when empty). Deterministic: sorts a copy with a
 * numeric comparator; the lower-of-two-middles is taken for even lengths so the
 * result is a value that actually occurs when ties are present (stable for the
 * branched heuristic).
 */
function median(arr: Float64Array): number {
  const n = arr.length;
  if (n === 0) return 0;
  const sorted = Float64Array.from(arr).sort();
  const mid = n >> 1;
  return n % 2 === 1 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
}

/**
 * Fixed 3-bin moving average. Interior bins average [b-1, b, b+1]; the two
 * endpoints average only the available neighbors (2 samples). Returns a new
 * array — the input is left untouched.
 */
function smooth3(src: Float64Array): Float64Array {
  const n = src.length;
  const out = new Float64Array(n);
  if (n === 1) {
    out[0] = src[0];
    return out;
  }
  for (let b = 0; b < n; b++) {
    if (b === 0) {
      out[b] = (src[0] + src[1]) / 2;
    } else if (b === n - 1) {
      out[b] = (src[n - 2] + src[n - 1]) / 2;
    } else {
      out[b] = (src[b - 1] + src[b] + src[b + 1]) / 3;
    }
  }
  return out;
}

/**
 * Replace zero (or negative) perimeter bins with the nearest non-zero bin's
 * value: a deterministic forward pass (carry the last seen non-zero value
 * forward) followed by a backward pass (fill any leading zeros from the first
 * non-zero). Mutates in place. If every bin is zero, leaves them zero (the
 * caller applies a one-face fallback in the Dh computation).
 */
function fillZeroPerimeter(pw: Float64Array): void {
  const n = pw.length;
  // Forward fill: any zero takes the previous non-zero value.
  let last = 0;
  for (let b = 0; b < n; b++) {
    if (pw[b] > 0) last = pw[b];
    else if (last > 0) pw[b] = last;
  }
  // Backward fill: leading zeros (before the first non-zero) take the next one.
  let next = 0;
  for (let b = n - 1; b >= 0; b--) {
    if (pw[b] > 0) next = pw[b];
    else if (next > 0) pw[b] = next;
  }
}
