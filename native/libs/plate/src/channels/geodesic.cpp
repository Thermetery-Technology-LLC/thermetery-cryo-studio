// ============================================================================================
// geodesic.cpp — N4.1 [O] channel geodesic parameterization.
// 1:1 verbatim port of src/engine/plate/channels/geodesic.ts (namespace cryo::plate).
//
// Bit-exact module gate: sOfCell/A/Pw/Dh doubles bit-equal; binOfCell/binOfFace/nBins ints
// equal; branched bool equal. Float addition order is observable — the accumulation order and
// arithmetic association below mirror the TS exactly (do NOT re-bracket).
//
// The TS `cellPos` Map<linearIndex, position> is replaced by a dense int32 position map keyed
// by linear index (value -1 = absent), so lookups are index-ordered and iteration order can
// never leak into the output.
// ============================================================================================
#include "cryo/plate/channels/geodesic.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace cryo::plate {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// ---------------------------------------------------------------------------
// Deterministic binary min-heap keyed (distance, linearIndex)
// ---------------------------------------------------------------------------
//
// Min-heap of (distance, linearIndex) pairs stored in parallel arrays. Ordering is
// lexicographic: smaller distance first, ties broken by smaller linear index — a total order,
// so pop sequence is fully deterministic.
class DistHeap {
 public:
  explicit DistHeap(int32_t capacity)
      : dist(static_cast<size_t>(capacity)), lin(static_cast<size_t>(capacity)) {}

  int32_t length() const { return size; }

  void push(double distance, int32_t linIdx) {
    if (static_cast<size_t>(size) == dist.size()) grow();
    int32_t c = size++;
    dist[static_cast<size_t>(c)] = distance;
    lin[static_cast<size_t>(c)] = linIdx;
    while (c > 0) {
      const int32_t p = (c - 1) >> 1;
      if (precedes(dist[static_cast<size_t>(c)], lin[static_cast<size_t>(c)],
                   dist[static_cast<size_t>(p)], lin[static_cast<size_t>(p)])) {
        swap(c, p);
        c = p;
      } else {
        break;
      }
    }
  }

  // Returns the linear index of the minimum (and its distance via poppedDist).
  int32_t popLin() {
    const int32_t linTop = lin[0];
    poppedDist = dist[0];
    const int32_t last = --size;
    if (last > 0) {
      dist[0] = dist[static_cast<size_t>(last)];
      lin[0] = lin[static_cast<size_t>(last)];
      siftDown(0);
    }
    return linTop;
  }

  // Distance of the element most recently returned by popLin().
  double poppedDist = 0;

 private:
  std::vector<double> dist;
  std::vector<int32_t> lin;
  int32_t size = 0;

  // True when a precedes b in the (distance, linearIndex) order.
  static bool precedes(double da, int32_t la, double db, int32_t lb) {
    return da < db || (da == db && la < lb);
  }

  void siftDown(int32_t start) {
    const int32_t n = size;
    int32_t c = start;
    for (;;) {
      const int32_t l = 2 * c + 1;
      const int32_t r = l + 1;
      int32_t m = c;
      if (l < n && precedes(dist[static_cast<size_t>(l)], lin[static_cast<size_t>(l)],
                            dist[static_cast<size_t>(m)], lin[static_cast<size_t>(m)]))
        m = l;
      if (r < n && precedes(dist[static_cast<size_t>(r)], lin[static_cast<size_t>(r)],
                            dist[static_cast<size_t>(m)], lin[static_cast<size_t>(m)]))
        m = r;
      if (m == c) break;
      swap(c, m);
      c = m;
    }
  }

  void swap(int32_t a, int32_t b) {
    const double td = dist[static_cast<size_t>(a)];
    dist[static_cast<size_t>(a)] = dist[static_cast<size_t>(b)];
    dist[static_cast<size_t>(b)] = td;
    const int32_t tl = lin[static_cast<size_t>(a)];
    lin[static_cast<size_t>(a)] = lin[static_cast<size_t>(b)];
    lin[static_cast<size_t>(b)] = tl;
  }

  // Grow the backing arrays when full. This is a push-on-improve (no decrease-key) Dijkstra, so
  // the number of simultaneous live + stale entries can exceed the seed-based initial capacity (a
  // wide full inlet face feeding a thin cavity is the pathological case: peak entries outrun
  // nCells). Doubling preserves every element in its slot, so the (distance, linearIndex) pop
  // order — and therefore all output — is unchanged; only formerly-out-of-bounds pushes are now
  // retained. Mirrors DistHeap.grow() in geodesic.ts.
  void grow() {
    const size_t nextCap = dist.empty() ? 1 : dist.size() * 2;
    dist.resize(nextCap);
    lin.resize(nextCap);
  }
};

// ---------------------------------------------------------------------------
// 26-neighborhood chamfer offsets (deterministic order)
// ---------------------------------------------------------------------------

struct Neighbor {
  int32_t di;
  int32_t dj;
  int32_t dk;
  // Chamfer weight multiplier on dx: 1, √2, or √3.
  double w;
};

// The 26 neighbor offsets with chamfer weights, in a fixed order. The order does not affect the
// result (Dijkstra with a total-order heap is order-independent) but is fixed for
// reproducibility.
std::vector<Neighbor> buildNeighbors() {
  std::vector<Neighbor> out;
  const double SQRT2 = std::sqrt(2.0);  // Math.SQRT2
  const double SQRT3 = std::sqrt(3.0);  // Math.sqrt(3)
  for (int32_t dk = -1; dk <= 1; dk++) {
    for (int32_t dj = -1; dj <= 1; dj++) {
      for (int32_t di = -1; di <= 1; di++) {
        if (di == 0 && dj == 0 && dk == 0) continue;
        const int32_t nAxes = std::abs(di) + std::abs(dj) + std::abs(dk);
        const double w = nAxes == 1 ? 1.0 : nAxes == 2 ? SQRT2 : SQRT3;
        out.push_back({di, dj, dk, w});
      }
    }
  }
  return out;
}

const std::vector<Neighbor> NEIGHBORS = buildNeighbors();

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

// Bin index for a geodesic distance s: min(nBins-1, floor(s/ds)); ∞ → last.
int32_t binOfS(double s, double ds, int32_t nBins) {
  if (!std::isfinite(s)) return nBins - 1;  // dead pocket → last bin
  int32_t b = static_cast<int32_t>(std::floor(s / ds));
  if (b < 0) b = 0;
  if (b > nBins - 1) b = nBins - 1;
  return b;
}

// Largest finite value in a f64 vector, or -Infinity if none is finite.
double maxFiniteReachable(const std::vector<double>& arr) {
  double m = -kInf;
  for (size_t p = 0; p < arr.size(); p++) {
    const double v = arr[p];
    if (std::isfinite(v) && v > m) m = v;
  }
  return m;
}

// Median of a f64 vector (0 when empty). Deterministic: sorts a copy numerically ascending; the
// mean-of-two-middles for even lengths.
double median(const std::vector<double>& arr) {
  const size_t n = arr.size();
  if (n == 0) return 0;
  std::vector<double> sorted(arr);
  std::sort(sorted.begin(), sorted.end());
  const size_t mid = n >> 1;
  return n % 2 == 1 ? sorted[mid] : (sorted[mid - 1] + sorted[mid]) / 2;
}

// Fixed 3-bin moving average. Interior bins average [b-1, b, b+1]; the two endpoints average
// only the available neighbors (2 samples). Returns a new array — the input is left untouched.
std::vector<double> smooth3(const std::vector<double>& src) {
  const size_t n = src.size();
  std::vector<double> out(n, 0.0);
  if (n == 1) {
    out[0] = src[0];
    return out;
  }
  for (size_t b = 0; b < n; b++) {
    if (b == 0) {
      out[b] = (src[0] + src[1]) / 2;
    } else if (b == n - 1) {
      out[b] = (src[n - 2] + src[n - 1]) / 2;
    } else {
      out[b] = (src[b - 1] + src[b] + src[b + 1]) / 3;
    }
  }
  return out;
}

// Replace zero (or negative) perimeter bins with the nearest non-zero bin's value: a
// deterministic forward pass (carry the last seen non-zero value forward) followed by a backward
// pass (fill any leading zeros from the first non-zero). Mutates in place.
void fillZeroPerimeter(std::vector<double>& pw) {
  const size_t n = pw.size();
  // Forward fill: any zero takes the previous non-zero value.
  double last = 0;
  for (size_t b = 0; b < n; b++) {
    if (pw[b] > 0)
      last = pw[b];
    else if (last > 0)
      pw[b] = last;
  }
  // Backward fill: leading zeros (before the first non-zero) take the next one.
  double next = 0;
  for (size_t b = n; b-- > 0;) {
    if (pw[b] > 0)
      next = pw[b];
    else if (next > 0)
      pw[b] = next;
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

ChannelBins channelGeodesic(const ChannelGeodesicInput& input) {
  const int64_t nx = input.nx;
  const int64_t ny = input.ny;
  const int64_t nz = input.nz;
  const double dx = input.dx;
  const std::vector<int32_t>& cells = input.cells;
  const std::vector<int32_t>& inletCells = input.inletCells;
  const std::vector<int32_t>& outletCells = input.outletCells;
  const std::vector<int32_t>& faceSolidCell = input.faceSolidCell;
  const std::vector<int32_t>& faceVoidCell = input.faceVoidCell;

  const int64_t nxny = nx * ny;
  const int32_t nCells = static_cast<int32_t>(cells.size());

  // Membership + position map: linearIndex -> position in cells[] (or -1). Dense int32 map keyed
  // by linear index (replaces the TS cellPos Map; lookups only, order-independent).
  std::vector<int32_t> cellPos(static_cast<size_t>(nx * ny * nz), -1);
  for (int32_t p = 0; p < nCells; p++) cellPos[static_cast<size_t>(cells[static_cast<size_t>(p)])] = p;

  // Geodesic distance per cells[] position; +Infinity until settled.
  std::vector<double> sOfCell(static_cast<size_t>(nCells), kInf);
  std::vector<uint8_t> settled(static_cast<size_t>(nCells), 0);

  // Multi-source Dijkstra. Seed every inlet cell (that belongs to the channel) at distance 0.
  // Duplicate/foreign inlet entries are ignored.
  DistHeap heap(nCells + static_cast<int32_t>(inletCells.size()));
  for (size_t m = 0; m < inletCells.size(); m++) {
    const int32_t lin = inletCells[m];
    const int32_t p = cellPos[static_cast<size_t>(lin)];
    if (p == -1) continue;
    if (sOfCell[static_cast<size_t>(p)] > 0) {
      sOfCell[static_cast<size_t>(p)] = 0;
      heap.push(0, lin);
    }
  }

  while (heap.length() > 0) {
    const int32_t lin = heap.popLin();
    const double d = heap.poppedDist;
    const int32_t p = cellPos[static_cast<size_t>(lin)];
    if (p == -1) continue;                     // never happens (only channel cells pushed)
    if (settled[static_cast<size_t>(p)]) continue;  // stale heap entry
    settled[static_cast<size_t>(p)] = 1;
    // Decode (i,j,k) from the linear index.
    const int64_t i = lin % nx;
    const int64_t j = ((lin - i) / nx) % ny;
    const int64_t k = (lin - i - nx * j) / nxny;
    for (size_t n = 0; n < NEIGHBORS.size(); n++) {
      const Neighbor& nb = NEIGHBORS[n];
      const int64_t ni = i + nb.di;
      if (ni < 0 || ni >= nx) continue;
      const int64_t nj = j + nb.dj;
      if (nj < 0 || nj >= ny) continue;
      const int64_t nk = k + nb.dk;
      if (nk < 0 || nk >= nz) continue;
      const int64_t nLin = ni + nx * nj + nxny * nk;
      const int32_t np = cellPos[static_cast<size_t>(nLin)];
      if (np == -1) continue;                      // not part of this channel
      if (settled[static_cast<size_t>(np)]) continue;
      const double nd = d + nb.w * dx;
      if (nd < sOfCell[static_cast<size_t>(np)]) {
        sOfCell[static_cast<size_t>(np)] = nd;
        heap.push(nd, static_cast<int32_t>(nLin));
      }
    }
  }

  // L = max s over outlet cells. Track both the max (possibly +Infinity) and the max finite
  // value so an all-unreachable outlet still yields a finite L.
  bool anyOutletInChannel = false;
  double maxOutletS = -kInf;
  double maxFiniteOutletS = -kInf;
  for (size_t m = 0; m < outletCells.size(); m++) {
    const int32_t p = cellPos[static_cast<size_t>(outletCells[m])];
    if (p == -1) continue;
    anyOutletInChannel = true;
    const double s = sOfCell[static_cast<size_t>(p)];
    if (s > maxOutletS) maxOutletS = s;
    if (std::isfinite(s) && s > maxFiniteOutletS) maxFiniteOutletS = s;
  }

  bool outletUnreachable = false;
  double L;
  if (!anyOutletInChannel) {
    // No outlet cells belong to this channel: degrade to the max finite s over ALL cells so L
    // stays finite and positive; flag as branched/anomalous.
    outletUnreachable = true;
    L = maxFiniteReachable(sOfCell);
  } else if (!std::isfinite(maxOutletS)) {
    // Every outlet cell is unreachable from the inlet: never throw. Use the max finite s (over
    // outlets if any, else over all cells) and flag.
    outletUnreachable = true;
    L = maxFiniteOutletS > -kInf ? maxFiniteOutletS : maxFiniteReachable(sOfCell);
  } else {
    L = maxOutletS;
  }

  // Guard: a degenerate channel where no cell is reachable beyond the inlet (L === 0 or
  // -Infinity) still needs a positive length so ds > 0. Fall back to one voxel edge.
  if (!std::isfinite(L) || L <= 0) {
    L = dx;
  }

  // Binning parameters. Guard the ceil against float32/accumulation ties: subtract a relative
  // epsilon so an integer ratio ceils to itself.
  const double ratio = L / dx;
  const double nBinsD =
      std::min(200.0, std::max(10.0, std::ceil(ratio - std::max(1e-9, 1e-6 * ratio))));
  const int32_t nBins = static_cast<int32_t>(nBinsD);
  const double ds = L / nBins;

  std::vector<int16_t> binOfCell(static_cast<size_t>(nCells), 0);
  for (int32_t p = 0; p < nCells; p++) {
    binOfCell[static_cast<size_t>(p)] =
        static_cast<int16_t>(binOfS(sOfCell[static_cast<size_t>(p)], ds, nBins));
  }

  // Per-bin voxel counts (volume) — every cell counts, including dead pockets folded into the
  // last bin.
  std::vector<double> countPerBin(static_cast<size_t>(nBins), 0.0);
  for (int32_t p = 0; p < nCells; p++) countPerBin[static_cast<size_t>(binOfCell[static_cast<size_t>(p)])]++;

  // Per-bin wetted-face counts. Each face's bin is the bin of its VOID neighbor.
  const int32_t faceCount = static_cast<int32_t>(faceSolidCell.size());
  std::vector<int16_t> binOfFace(static_cast<size_t>(faceCount), 0);
  std::vector<double> facePerBin(static_cast<size_t>(nBins), 0.0);
  for (int32_t f = 0; f < faceCount; f++) {
    const int32_t voidLin = faceVoidCell[static_cast<size_t>(f)];
    const int32_t p = cellPos[static_cast<size_t>(voidLin)];
    // A face whose void neighbor is not in this channel's cell list is defensive — bin it at the
    // last bin so it is never lost.
    const int32_t bin = p == -1 ? nBins - 1 : binOfCell[static_cast<size_t>(p)];
    binOfFace[static_cast<size_t>(f)] = static_cast<int16_t>(bin);
    facePerBin[static_cast<size_t>(bin)]++;
  }

  // Raw per-bin geometry before smoothing.
  const double dx2 = dx * dx;
  const double dx3 = dx2 * dx;
  std::vector<double> Araw(static_cast<size_t>(nBins), 0.0);
  std::vector<double> Pwraw(static_cast<size_t>(nBins), 0.0);
  for (int32_t b = 0; b < nBins; b++) {
    Araw[static_cast<size_t>(b)] = (countPerBin[static_cast<size_t>(b)] * dx3) / ds;
    Pwraw[static_cast<size_t>(b)] = (facePerBin[static_cast<size_t>(b)] * dx2) / ds;
  }

  // Fixed 3-bin moving average (endpoints average available neighbors).
  std::vector<double> A = smooth3(Araw);
  std::vector<double> Pw = smooth3(Pwraw);

  // Floor A to at least one voxel cross-section (dx²); floor Pw so no bin has a zero perimeter
  // (borrow nearest non-zero, forward then backward).
  for (int32_t b = 0; b < nBins; b++) {
    if (A[static_cast<size_t>(b)] < dx2) A[static_cast<size_t>(b)] = dx2;
  }
  fillZeroPerimeter(Pw);

  // Hydraulic diameter Dh = 4A/Pw (Pw > 0 guaranteed by fillZeroPerimeter; the absolute floor of
  // a single face keeps it > 0 even if every bin was empty).
  std::vector<double> Dh(static_cast<size_t>(nBins), 0.0);
  for (int32_t b = 0; b < nBins; b++) {
    const double pw =
        Pw[static_cast<size_t>(b)] > 0 ? Pw[static_cast<size_t>(b)] : dx2 / ds;  // one-face fallback
    Dh[static_cast<size_t>(b)] = (4 * A[static_cast<size_t>(b)]) / pw;
  }

  // Total voxel volume (every cell, dead pockets included).
  const double volume = nCells * dx3;

  // Average hydraulic diameter (simple mean over bins — a stable scalar summary).
  double dhSum = 0;
  for (int32_t b = 0; b < nBins; b++) dhSum += Dh[static_cast<size_t>(b)];
  const double avgDh = nBins > 0 ? dhSum / nBins : 0;

  // Branched test: total voxel volume exceeds 1.5 × (representative single-bore area) × L.
  // Uses the MEDIAN raw (pre-smoothing) bin area as the representative single-bore cross-section.
  const double repArea = median(Araw);
  const bool branched = outletUnreachable || volume > 1.5 * repArea * L;

  ChannelBins out;
  out.nBins = nBins;
  out.ds = ds;
  out.L = L;
  out.sOfCell = std::move(sOfCell);
  out.binOfCell = std::move(binOfCell);
  out.binOfFace = std::move(binOfFace);
  out.A = std::move(A);
  out.Pw = std::move(Pw);
  out.Dh = std::move(Dh);
  out.volume = volume;
  out.avgDh = avgDh;
  out.branched = branched;
  return out;
}

}  // namespace cryo::plate
